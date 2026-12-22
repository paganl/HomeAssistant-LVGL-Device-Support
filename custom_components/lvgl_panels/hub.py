"""The panel hub: the only component that talks to panels over MQTT."""

from __future__ import annotations

from collections import deque
from collections.abc import Awaitable, Callable
from datetime import timedelta
import hashlib
import json
import logging
from types import MappingProxyType
from typing import Any

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry, ConfigSubentry
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import (
    area_registry as ar,
    device_registry as dr,
    entity_registry as er,
    label_registry as lr,
)
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.event import (
    async_call_later,
    async_track_state_change_event,
    async_track_time_interval,
)
from homeassistant.helpers.storage import Store
from homeassistant.util import dt as dt_util

from .const import (
    COALESCE_SECONDS,
    COMMAND_LOG_SIZE,
    CONF_CAR,
    CONF_CAR_NOTIFY,
    CONF_CLIMATE,
    CONF_ENERGY,
    CONF_FAVOURITE_LIGHTS,
    CONF_LIGHT_AREAS,
    CONF_MUSIC_WATCHDOG,
    CONF_PANELS,
    CONF_PLAYERS,
    CONF_RAIN_ENTITY,
    CONF_SHOW_GROUP_MEMBERS,
    CONF_WEATHER_ENTITY,
    CONF_WINDER,
    CONTRACT_VERSION,
    DOMAIN,
    ENERGY_LIVE_SECONDS,
    ENERGY_TODAY_MINUTES,
    MANUFACTURER,
    MUSIC_LIBRARY_REFRESH_MINUTES,
    PAGE_CAR,
    PAGE_CLIMATE,
    PAGE_DISPLAY,
    PAGE_ENERGY,
    PAGE_LIGHTS,
    PAGE_MUSIC,
    PAGE_WINDER,
    PANEL_ID_PATTERN,
    RESEND_SECONDS,
    SAVER_AUTO,
    SIGNAL_PANEL_ADDED,
    SIGNAL_PANEL_UPDATABLE,
    SIGNAL_PANEL_UPDATED,
    STATUS_ONLINE,
    STORAGE_KEY,
    STORAGE_SAVE_DELAY,
    STORAGE_VERSION,
    SUBENTRY_PANEL,
)
from .models import Panel
from .pages import (
    car,
    climate,
    display,
    energy,
    lights,
    music,
    notify,
    watchdog,
    weather,
    winder,
)
from .pages.common import CommandDone, CommandError, opaque_key
from .topics import Topics
from .updates import OTA_TARGET_PATTERN, PanelUpdater

_LOGGER = logging.getLogger(__name__)

HELLO_SCHEMA = vol.Schema(
    {
        vol.Required("contract"): vol.All(int, vol.Range(min=1)),
        vol.Required("hw"): vol.All(str, vol.Length(min=1, max=64)),
        vol.Required("fw"): vol.All(str, vol.Length(min=1, max=32)),
        vol.Required("screen"): vol.All(
            [vol.All(int, vol.Range(min=1, max=10000))], vol.Length(min=2, max=2)
        ),
        vol.Optional("pages", default=list): [vol.All(str, vol.Length(max=32))],
        vol.Optional("languages", default=list): [vol.All(str, vol.Length(max=16))],
        vol.Optional("config_rev"): vol.Any(str, None),
        vol.Optional("ota"): vol.Any(str, None),
    },
    extra=vol.REMOVE_EXTRA,
)

UPDATE_STATE_SCHEMA = vol.Schema(
    {
        vol.Required("state"): "failed",
        vol.Required("version"): vol.All(str, vol.Length(min=1, max=32)),
        vol.Required("error"): vol.All(str, vol.Match(r"^[a-z_]{1,32}$")),
    },
    extra=vol.REMOVE_EXTRA,
)


class PanelHub:
    """Tracks panels and exchanges contract messages with them."""

    def __init__(
        self, hass: HomeAssistant, entry: ConfigEntry, base_topic: str
    ) -> None:
        """Initialise the hub."""
        self.hass = hass
        self.entry = entry
        self.topics = Topics(base_topic)
        self.panels: dict[str, Panel] = {}
        self.library = music.MusicLibrary(hass)
        self.updater = PanelUpdater(hass, self)
        self._store: Store[dict[str, Any]] = Store(hass, STORAGE_VERSION, STORAGE_KEY)
        self._unsubscribers: list[Callable[[], None]] = []
        # Per panel: the entities behind each page, and the listener on them.
        self._zones: dict[str, list[str]] = {}
        self._players: dict[str, list[str]] = {}
        self._trackers: dict[str, CALLBACK_TYPE] = {}
        # Shared: one listener for every media player any panel offers.
        self._shared_players: set[str] = set()
        self._player_tracker: CALLBACK_TYPE | None = None
        # The key each player was last published under, by entity ID.
        self._player_keys: dict[str, str] = {}
        # What panels asked for, newest last: who sent which command.
        self.commands: deque[dict[str, Any]] = deque(maxlen=COMMAND_LOG_SIZE)
        self._watchdog = watchdog.PlaybackWatchdog(hass, self._report_playback)
        self._watchdog.enabled = entry.options.get(CONF_MUSIC_WATCHDOG, True)
        # Lights: the rooms each panel offers, and one listener for all of them.
        self._rooms: dict[str, list[lights.Room]] = {}
        self._shared_rooms: dict[str, lights.Room] = {}
        self._light_tracker: CALLBACK_TYPE | None = None
        # Energy: the Energy dashboard's sources and a listener on live power.
        self._energy = energy.EnergySources()
        self._energy_tracker: CALLBACK_TYPE | None = None
        # Watch winder and car: listeners on the entities chosen in the options.
        self._winder_tracker: CALLBACK_TYPE | None = None
        self._car_tracker: CALLBACK_TYPE | None = None
        self._car_last: dict[str, Any] | None = None
        self._notification_count = 0
        # What the settings looked like at start, to tell real changes apart
        # from the sub-entries the hub adds for new panels.
        self.settings_snapshot: Any = None
        # Shared: the weather entity every panel shows, and its listener.
        self._weather_entity: str | None = None
        self._rain_entity: str | None = None
        self._weather_tracker: CALLBACK_TYPE | None = None
        # Coalescing and change detection, keyed by job name and by topic.
        self._pending: dict[str, CALLBACK_TYPE] = {}
        self._published: dict[str, str] = {}

    async def async_start(self) -> None:
        """Load known panels and subscribe to panel topics."""
        await self.updater.async_start()
        stored = await self._store.async_load()
        for data in (stored or {}).get("panels", []):
            panel = Panel.from_dict(data)
            self.panels[panel.panel_id] = panel
        for topic, handler in (
            (self.topics.hello_filter, self._handle_hello),
            (self.topics.status_filter, self._handle_status),
            (self.topics.cmd_filter, self._handle_command),
            (self.topics.update_state_filter, self._handle_update_state),
            (self.topics.screen_filter, self._handle_screen),
        ):
            self._unsubscribers.append(
                await mqtt.async_subscribe(self.hass, topic, handler)
            )
        for event_type in (
            ar.EVENT_AREA_REGISTRY_UPDATED,
            dr.EVENT_DEVICE_REGISTRY_UPDATED,
            er.EVENT_ENTITY_REGISTRY_UPDATED,
            lr.EVENT_LABEL_REGISTRY_UPDATED,
        ):
            self._unsubscribers.append(
                self.hass.bus.async_listen(event_type, self._handle_registry_update)
            )
        self._unsubscribers.append(
            async_track_time_interval(
                self.hass,
                self._handle_library_interval,
                timedelta(minutes=MUSIC_LIBRARY_REFRESH_MINUTES),
            )
        )
        self._unsubscribers.append(
            async_track_time_interval(
                self.hass, self._handle_weather_interval, weather.REFRESH_INTERVAL
            )
        )
        self._unsubscribers.append(
            async_track_time_interval(
                self.hass,
                self._handle_energy_interval,
                timedelta(minutes=ENERGY_TODAY_MINUTES),
            )
        )
        for panel in self.panels.values():
            self._ensure_subentry(panel.panel_id)
            self._register_device(panel)
        self.settings_snapshot = self.settings()
        for panel_id in self.panels:
            self._refresh_panel(panel_id)
        self._refresh_weather()
        self._refresh_winder()
        self._refresh_car()
        self._schedule("library", self._publish_library)
        self._schedule("energy", self._refresh_energy)

    async def async_stop(self) -> None:
        """Unsubscribe from panel topics and persist the known panels."""
        self.updater.async_stop()
        while self._unsubscribers:
            self._unsubscribers.pop()()
        for panel_id in list(self._trackers):
            self._stop_panel(panel_id)
        self._watchdog.stop()
        self._update_shared_players()
        self._update_shared_rooms()
        if self._weather_tracker is not None:
            self._weather_tracker()
            self._weather_tracker = None
        if self._energy_tracker is not None:
            self._energy_tracker()
            self._energy_tracker = None
        if self._winder_tracker is not None:
            self._winder_tracker()
            self._winder_tracker = None
        if self._car_tracker is not None:
            self._car_tracker()
            self._car_tracker = None
        for cancel in self._pending.values():
            cancel()
        self._pending.clear()
        await self._store.async_save(self._storage_data())

    async def async_forget_panel(self, panel_id: str) -> None:
        """Forget a panel and clear its retained topics."""
        if self.panels.pop(panel_id, None) is None:
            return
        self.updater.async_forget(panel_id)
        self._stop_panel(panel_id)
        self._update_shared_players()
        self._update_shared_rooms()
        for topic in (
            self.topics.config(panel_id),
            self.topics.state(panel_id, PAGE_CLIMATE),
            self.topics.state(panel_id, PAGE_MUSIC),
            self.topics.state(panel_id, PAGE_LIGHTS),
            self.topics.state(panel_id, PAGE_DISPLAY),
        ):
            self._published.pop(topic, None)
            await mqtt.async_publish(self.hass, topic, "", qos=1, retain=True)
        self._schedule_save()

    def build_config(self, panel: Panel) -> dict[str, Any]:
        """Build the config payload for a panel, including its revision."""
        if panel.contract != CONTRACT_VERSION:
            return {"contract": CONTRACT_VERSION, "error": "unsupported_contract"}
        config: dict[str, Any] = {
            "contract": CONTRACT_VERSION,
            "language": self._pick_language(panel),
            # What Home Assistant calls the panel, for its information screen.
            "name": self._panel_name(panel.panel_id),
            # The integration's version, which the panel shows beside its own.
            "hub_version": self.updater.version or "",
            "timezone": self.hass.config.time_zone,
            "pages": list(panel.pages),
            "shared": [],
        }
        digest = hashlib.sha256(
            json.dumps(config, sort_keys=True, separators=(",", ":")).encode()
        ).hexdigest()
        config["rev"] = digest[:8]
        return config

    def _panel_name(self, panel_id: str) -> str:
        """Return the name of a panel's device in Home Assistant."""
        device = dr.async_get(self.hass).async_get_device(
            identifiers={(DOMAIN, panel_id)}
        )
        return (device.name_by_user or device.name or "") if device else ""

    def _pick_language(self, panel: Panel) -> str:
        """Use Home Assistant's language if the firmware ships it."""
        language = self.hass.config.language.split("-")[0]
        if not panel.languages:
            return "en"
        if language in panel.languages:
            return language
        return "en" if "en" in panel.languages else panel.languages[0]

    # ---- Messages from panels -------------------------------------------

    @callback
    def _handle_status(self, msg: mqtt.ReceiveMessage) -> None:
        """Track panel availability."""
        panel_id = self.topics.panel_id_from(msg.topic)
        if panel_id is None or (panel := self.panels.get(panel_id)) is None:
            return
        online = msg.payload == STATUS_ONLINE
        if panel.online != online:
            panel.online = online
            async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))
        if online:
            self.updater.async_check(panel_id)

    @callback
    def _handle_update_state(self, msg: mqtt.ReceiveMessage) -> None:
        """Pass on a panel's report that its update failed."""
        panel_id = self.topics.panel_id_from(msg.topic)
        if panel_id is None or panel_id not in self.panels:
            return
        try:
            report = UPDATE_STATE_SCHEMA(json.loads(msg.payload))
        except (ValueError, TypeError, vol.Invalid) as err:
            _LOGGER.warning(
                "Ignoring malformed update report from %s: %s", panel_id, err
            )
            return
        self.updater.async_failed(panel_id, report["version"], report["error"])

    async def _handle_hello(self, msg: mqtt.ReceiveMessage) -> None:
        """Register or update a panel that announced itself."""
        panel_id = self.topics.panel_id_from(msg.topic)
        if panel_id is None or not PANEL_ID_PATTERN.match(panel_id):
            _LOGGER.warning("Ignoring hello on invalid topic %s", msg.topic)
            return
        try:
            hello = HELLO_SCHEMA(json.loads(msg.payload))
        except (ValueError, TypeError, vol.Invalid) as err:
            _LOGGER.warning("Ignoring malformed hello from panel %s: %s", panel_id, err)
            return

        existing = self.panels.get(panel_id)
        ota = hello.get("ota")
        panel = Panel(
            panel_id=panel_id,
            contract=hello["contract"],
            hardware=hello["hw"],
            firmware=hello["fw"],
            screen=(hello["screen"][0], hello["screen"][1]),
            pages=hello["pages"],
            languages=hello["languages"],
            ota=ota if ota and OTA_TARGET_PATTERN.match(ota) else None,
            # What was set from Home Assistant outlives the panel's restarts.
            brightness=existing.brightness if existing else None,
            saver=existing.saver if existing else SAVER_AUTO,
            online=True,
        )
        self.panels[panel_id] = panel
        self._ensure_subentry(panel_id)
        self._register_device(panel)
        self._schedule_save()

        if existing is None:
            async_dispatcher_send(self.hass, SIGNAL_PANEL_ADDED, panel_id)
        else:
            async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))
        if panel.ota is not None and (existing is None or existing.ota is None):
            async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATABLE, panel_id)
        self.updater.async_hello(panel)

        config = self.build_config(panel)
        if "rev" not in config or config["rev"] != hello.get("config_rev"):
            await mqtt.async_publish(
                self.hass,
                self.topics.config(panel_id),
                json.dumps(config, separators=(",", ":")),
                qos=1,
                retain=True,
            )
        self._refresh_panel(panel_id)
        self._schedule("weather", self._publish_weather)
        self._schedule("energy", self._refresh_energy)
        self._schedule("winder", self._publish_winder)
        self._schedule("car", self._publish_car)

    async def _handle_command(self, msg: mqtt.ReceiveMessage) -> None:
        """Validate an intent from a panel, carry it out and acknowledge it."""
        panel_id = self.topics.panel_id_from(msg.topic)
        if panel_id is None or panel_id not in self.panels:
            return
        try:
            command = json.loads(msg.payload)
        except (ValueError, TypeError):
            command = None
        if not isinstance(command, dict):
            _LOGGER.warning("Ignoring malformed command from panel %s", panel_id)
            return

        error: str | None = None
        message: str | None = None
        target = self._command_target(panel_id, command)
        try:
            done = await self._async_run_command(panel_id, command)
            message = str(done) if isinstance(done, CommandDone) else None
        except CommandError as err:
            error = str(err)
            _LOGGER.warning(
                "Refused %s.%s from panel %s: %s",
                command.get("page"),
                command.get("action"),
                panel_id,
                error,
            )
        except (HomeAssistantError, vol.Invalid) as err:
            _LOGGER.warning("Command from panel %s failed: %s", panel_id, err)
            error = "failed"
            message = str(err)[:120]

        self._log_command(panel_id, command, target, error, message)
        ack: dict[str, Any] = {"id": command.get("id"), "ok": error is None}
        if error:
            ack["error"] = error
        if message:
            # For the panel to show: what was started, or why it failed.
            ack["message"] = message
        await mqtt.async_publish(
            self.hass,
            self.topics.ack(panel_id),
            json.dumps(ack, separators=(",", ":")),
            qos=1,
            retain=False,
        )

    async def _async_run_command(
        self, panel_id: str, command: dict[str, Any]
    ) -> CommandDone | None:
        """Route an intent to the page it belongs to."""
        page = command.get("page")
        if page == PAGE_CLIMATE:
            await climate.async_handle_command(
                self.hass, self._zones.get(panel_id, []), command
            )
        elif page == PAGE_MUSIC:
            if command.get("action") == music.ACTION_REFRESH_LIBRARY:
                await self._publish_library()
                return None
            if command.get("action") == music.ACTION_SEARCH:
                # Results go only to the panel that asked, and are not kept.
                results = await self.library.async_search(command.get("value"))
                await mqtt.async_publish(
                    self.hass,
                    self.topics.search(panel_id),
                    json.dumps(results, separators=(",", ":")),
                    qos=1,
                    retain=False,
                )
                return None
            players = self._players.get(panel_id, [])
            entity_id = music.entity_for(self.hass, players, command.get("key"))
            group = (
                music.active_group_of(self.hass, entity_id)
                if entity_id and command.get("action") == music.ACTION_PLAY_ITEM
                else None
            )
            if entity_id:
                self._watchdog.note_command(entity_id)
            done = await music.async_handle_command(
                self.hass, players, self.library, command
            )
            if entity_id and group:
                # Music Assistant took the speaker out of its group to play
                # this: say so, as the rest of the group plays on.
                _LOGGER.info("%s left %s to play by itself", entity_id, group)
                await self.async_notify(
                    code=watchdog.LEFT_GROUP,
                    title=music.player_name(self.hass, entity_id),
                    panel_ids=[panel_id],
                )
            return done
        elif page == PAGE_CAR:
            await car.async_handle_command(self.hass, self._car_config(), command)
        elif page == PAGE_WINDER:
            await winder.async_handle_command(self.hass, self._winder_config(), command)
        elif page == PAGE_LIGHTS:
            await lights.async_handle_command(
                self.hass, self._rooms.get(panel_id, []), command
            )
        else:
            raise CommandError("unknown_page")
        return None

    # ---- Resolution and tracking ----------------------------------------

    def _command_target(self, panel_id: str, command: dict[str, Any]) -> str | None:
        """Return what a command is aimed at, in words, for the command log."""
        key = command.get("key")
        if command.get("page") == PAGE_MUSIC and (
            entity_id := music.entity_for(
                self.hass, self._players.get(panel_id, []), key
            )
        ):
            return music.player_name(self.hass, entity_id)
        return key if isinstance(key, str) else None

    def _log_command(
        self,
        panel_id: str,
        command: dict[str, Any],
        target: str | None,
        error: str | None,
        message: str | None,
    ) -> None:
        """Record which panel sent which command.

        Everything a panel does reaches Home Assistant, and Music Assistant,
        as the hub. This record is the only place that tells panels apart.
        What was typed into a search is left out.
        """
        value = command.get("value")
        entry: dict[str, Any] = {
            "at": dt_util.utcnow().isoformat(timespec="seconds"),
            "panel": panel_id,
            "page": command.get("page"),
            "action": command.get("action"),
            "target": target,
            "ok": error is None,
        }
        if isinstance(value, (bool, int, float)):
            entry["value"] = value
        if error:
            entry["error"] = error
        if message:
            entry["detail"] = message
        self.commands.append(entry)
        _LOGGER.info(
            "Panel %s sent %s.%s%s%s",
            panel_id,
            entry["page"],
            entry["action"],
            f" for {target}" if target else "",
            f" ({error})" if error else "",
        )

    async def _report_playback(
        self, entity_id: str, code: str, title: str | None
    ) -> None:
        """Tell the panels that offer a player what the watchdog found."""
        panel_ids = [
            panel_id
            for panel_id, players in self._players.items()
            if entity_id in players
        ]
        await self.async_notify(
            level=(
                notify.LEVEL_INFO
                if code == watchdog.TRACK_SKIPPED
                else notify.LEVEL_WARNING
            ),
            code=code,
            title=title or music.player_name(self.hass, entity_id),
            panel_ids=panel_ids,
        )

    @callback
    def _migrate_entity_id(self, old: str, new: str) -> None:
        """Follow an entity that was given another entity ID.

        A panel's settings name entities by entity ID. Without this, a
        renamed player, thermostat or light would drop off its panel.
        """
        for subentry in list(self.entry.subentries.values()):
            if subentry.subentry_type != SUBENTRY_PANEL:
                continue
            data = {
                key: (
                    [new if item == old else item for item in value]
                    if isinstance(value, list)
                    else value
                )
                for key, value in subentry.data.items()
            }
            if data != dict(subentry.data):
                self.hass.config_entries.async_update_subentry(
                    self.entry, subentry, data=data
                )

    @callback
    def _handle_registry_update(self, event: Event[Any]) -> None:
        """Re-resolve every panel when areas, labels or entities change."""
        old_entity_id = event.data.get("old_entity_id")
        if event.data.get("action") == "update" and isinstance(old_entity_id, str):
            self._migrate_entity_id(old_entity_id, event.data["entity_id"])
        for panel_id in self.panels:
            self._refresh_panel(panel_id)
        self._refresh_weather()

    @callback
    def _refresh_weather(self) -> None:
        """Resolve the weather entity, track it and publish the weather."""
        entity_id = weather.resolve(
            self.hass, self.entry.options.get(CONF_WEATHER_ENTITY)
        )
        rain_entity = self.entry.options.get(CONF_RAIN_ENTITY)
        if (
            entity_id != self._weather_entity
            or rain_entity != self._rain_entity
            or self._weather_tracker is None
        ):
            if self._weather_tracker is not None:
                self._weather_tracker()
            self._weather_entity = entity_id
            self._rain_entity = rain_entity

            @callback
            def weather_changed(event: Event[Any]) -> None:
                self._schedule("weather", self._publish_weather)
                if event.data["entity_id"] == weather.SUN_ENTITY:
                    # Day and night change every panel's brightness.
                    for panel_id in self.panels:
                        self._schedule(
                            f"display:{panel_id}",
                            lambda pid=panel_id: self._publish_display(pid),
                        )

            tracked = [weather.SUN_ENTITY] + [
                tracked_id for tracked_id in (entity_id, rain_entity) if tracked_id
            ]
            self._weather_tracker = async_track_state_change_event(
                self.hass, tracked, weather_changed
            )
        self._schedule("weather", self._publish_weather)

    @callback
    def _refresh_panel(self, panel_id: str) -> None:
        """Resolve the panel's entities, track them and publish its pages."""
        panel = self.panels[panel_id]
        supported = panel.contract == CONTRACT_VERSION
        device = dr.async_get(self.hass).async_get_device(
            identifiers={(DOMAIN, panel_id)}
        )
        area_id = device.area_id if device else None

        settings = self.panel_settings(panel_id)

        zones: list[str] = []
        if supported and PAGE_CLIMATE in panel.pages:
            zones = climate.resolve(self.hass, area_id, settings.get(CONF_CLIMATE))
        players: list[str] = []
        if supported and PAGE_MUSIC in panel.pages:
            players = music.resolve(
                self.hass,
                area_id,
                settings.get(CONF_PLAYERS),
                bool(settings.get(CONF_SHOW_GROUP_MEMBERS)),
            )

        if zones != self._zones.get(panel_id) or panel_id not in self._trackers:
            if tracker := self._trackers.pop(panel_id, None):
                tracker()
            self._zones[panel_id] = zones

            @callback
            def zone_changed(event: Event[Any]) -> None:
                self._schedule(
                    f"climate:{panel_id}", lambda: self._publish_climate(panel_id)
                )

            self._trackers[panel_id] = async_track_state_change_event(
                self.hass, zones, zone_changed
            )
        for entity_id in set(players) - set(self._players.get(panel_id, [])):
            self._resend(
                self.topics.shared_player(music.player_key(self.hass, entity_id)),
                f"player:{entity_id}",
                lambda eid=entity_id: self._publish_player(eid),
            )
        self._players[panel_id] = players
        self._update_shared_players()
        previous_rooms = {room.uid for room in self._rooms.get(panel_id, [])}
        self._rooms[panel_id] = (
            lights.resolve(
                self.hass,
                panel_id,
                area_id,
                settings.get(CONF_LIGHT_AREAS),
                settings.get(CONF_FAVOURITE_LIGHTS),
            )
            if supported and PAGE_LIGHTS in panel.pages
            else []
        )
        self._update_shared_rooms()
        for room in self._rooms[panel_id]:
            if room.uid not in previous_rooms:
                self._resend(
                    self.topics.shared_room(room.key),
                    f"room:{room.uid}",
                    lambda uid=room.uid: self._publish_room(uid),
                )

        self._schedule(f"climate:{panel_id}", lambda: self._publish_climate(panel_id))
        self._schedule(f"music:{panel_id}", lambda: self._publish_music(panel_id))
        self._schedule(f"lights:{panel_id}", lambda: self._publish_lights(panel_id))
        self._schedule(f"display:{panel_id}", lambda: self._publish_display(panel_id))

    @callback
    def _update_shared_rooms(self) -> None:
        """Track the lights of every room offered to panels; clear dropped rooms."""
        wanted = {
            room.uid: room
            for panel_id, rooms in self._rooms.items()
            if panel_id in self.panels
            for room in rooms
        }
        for uid in self._shared_rooms.keys() - wanted.keys():
            key = self._shared_rooms[uid].key
            self._schedule(
                f"clear-room:{uid}",
                lambda uid=uid, k=key: self._clear_room(uid, k),
            )
        if self._light_tracker is not None:
            self._light_tracker()
            self._light_tracker = None
        self._shared_rooms = wanted
        rooms_of: dict[str, list[str]] = {}
        for uid, room in wanted.items():
            for entity_id in [*room.lights, *room.covers]:
                rooms_of.setdefault(entity_id, []).append(uid)

        @callback
        def light_changed(event: Event[Any]) -> None:
            for uid in rooms_of[event.data["entity_id"]]:
                self._schedule(f"room:{uid}", lambda uid=uid: self._publish_room(uid))

        if rooms_of:
            self._light_tracker = async_track_state_change_event(
                self.hass, sorted(rooms_of), light_changed
            )
        for uid in wanted:
            self._schedule(f"room:{uid}", lambda uid=uid: self._publish_room(uid))

    @callback
    def _update_shared_players(self) -> None:
        """Track the union of players offered to panels; clear dropped ones."""
        wanted = {
            entity_id
            for panel_id, players in self._players.items()
            if panel_id in self.panels
            for entity_id in players
        }
        if wanted == self._shared_players and (
            self._player_tracker is not None or not wanted
        ):
            return
        for entity_id in self._shared_players - wanted:
            self._schedule(
                f"clear:{entity_id}", lambda eid=entity_id: self._clear_player(eid)
            )
        if self._player_tracker is not None:
            self._player_tracker()
            self._player_tracker = None
        self._shared_players = wanted

        @callback
        def player_changed(event: Event[Any]) -> None:
            entity_id = event.data["entity_id"]
            self._watchdog.handle(event)
            # Which players another can take into its group depends on what
            # each of them is doing, so every player is looked at again. Only
            # those whose state differs are published.
            for other in self._shared_players:
                self._schedule(
                    f"player:{other}", lambda eid=other: self._publish_player(eid)
                )
            # A renamed player changes the list each panel shows.
            for panel_id, players in self._players.items():
                if entity_id in players:
                    self._schedule(
                        f"music:{panel_id}",
                        lambda pid=panel_id: self._publish_music(pid),
                    )

        if wanted:
            self._player_tracker = async_track_state_change_event(
                self.hass, sorted(wanted), player_changed
            )
        for entity_id in wanted:
            self._schedule(
                f"player:{entity_id}", lambda eid=entity_id: self._publish_player(eid)
            )

    @callback
    def _stop_panel(self, panel_id: str) -> None:
        """Stop tracking and pending publishes for a panel."""
        if tracker := self._trackers.pop(panel_id, None):
            tracker()
        for job in (
            f"climate:{panel_id}",
            f"music:{panel_id}",
            f"lights:{panel_id}",
            f"display:{panel_id}",
        ):
            if pending := self._pending.pop(job, None):
                pending()
        self._zones.pop(panel_id, None)
        self._players.pop(panel_id, None)
        self._rooms.pop(panel_id, None)

    # ---- Publishing -----------------------------------------------------

    @callback
    def _schedule(
        self,
        job: str,
        publish: Callable[[], Awaitable[None]],
        delay: float = COALESCE_SECONDS,
    ) -> None:
        """Merge changes within a window into one publish."""
        if job in self._pending:
            return

        async def run(_now: Any) -> None:
            self._pending.pop(job, None)
            await publish()

        self._pending[job] = async_call_later(self.hass, delay, run)

    @callback
    def _resend(
        self, topic: str, job: str, publish: Callable[[], Awaitable[None]]
    ) -> None:
        """Send a shared topic again, a moment after a panel's list changed.

        A panel ignores shared state for things that are not on its list, so
        state that arrived before the list changed has to be sent once more.
        """
        self._published.pop(topic, None)
        self._schedule(f"resend-{job}", publish, RESEND_SECONDS)

    async def _publish_if_changed(self, topic: str, model: dict[str, Any]) -> None:
        """Publish a retained view model unless it equals the last one sent."""
        payload = json.dumps(model, separators=(",", ":"), sort_keys=True)
        if self._published.get(topic) == payload:
            return
        self._published[topic] = payload
        await mqtt.async_publish(self.hass, topic, payload, qos=1, retain=True)

    async def _publish_climate(self, panel_id: str) -> None:
        """Publish a panel's climate view model."""
        panel = self.panels.get(panel_id)
        if panel is None or PAGE_CLIMATE not in panel.pages:
            return
        await self._publish_if_changed(
            self.topics.state(panel_id, PAGE_CLIMATE),
            climate.build(self.hass, self._zones.get(panel_id, [])),
        )

    async def _publish_music(self, panel_id: str) -> None:
        """Publish the players a panel offers."""
        panel = self.panels.get(panel_id)
        if panel is None or PAGE_MUSIC not in panel.pages:
            return
        await self._publish_if_changed(
            self.topics.state(panel_id, PAGE_MUSIC),
            music.build_panel(self.hass, self._players.get(panel_id, [])),
        )

    async def _publish_lights(self, panel_id: str) -> None:
        """Publish the rooms a panel offers."""
        panel = self.panels.get(panel_id)
        if panel is None or PAGE_LIGHTS not in panel.pages:
            return
        await self._publish_if_changed(
            self.topics.state(panel_id, PAGE_LIGHTS),
            lights.build_panel(self._rooms.get(panel_id, [])),
        )

    async def _publish_room(self, uid: str) -> None:
        """Publish the state of one room's lights."""
        if (room := self._shared_rooms.get(uid)) is None:
            return
        await self._publish_if_changed(
            self.topics.shared_room(room.key), lights.build_room(self.hass, room)
        )

    async def _clear_room(self, uid: str, room_key: str) -> None:
        """Clear the retained state of a room no panel offers any more."""
        if uid in self._shared_rooms:
            return
        topic = self.topics.shared_room(room_key)
        if self._published.pop(topic, None) is not None:
            await mqtt.async_publish(self.hass, topic, "", qos=1, retain=True)

    async def _publish_player(self, entity_id: str) -> None:
        """Publish the shared state of one media player."""
        if entity_id not in self._shared_players:
            return
        key = music.player_key(self.hass, entity_id)
        # Clear what was published under another key: the entity ID, which
        # earlier versions used, or the key from before the player was
        # registered again.
        previous = self._player_keys.get(entity_id, opaque_key(entity_id))
        self._player_keys[entity_id] = key
        if previous != key:
            await self._clear_topic(self.topics.shared_player(previous), force=True)
        await self._publish_if_changed(
            self.topics.shared_player(key),
            music.build_player(
                self.hass,
                entity_id,
                self.library.requested.get(entity_id),
                sorted(self._shared_players),
            ),
        )

    async def _clear_topic(self, topic: str, force: bool = False) -> None:
        """Clear a retained topic the hub published, or may have."""
        if self._published.pop(topic, None) is not None or force:
            await mqtt.async_publish(self.hass, topic, "", qos=1, retain=True)

    async def _clear_player(self, entity_id: str) -> None:
        """Clear the retained state of a player no panel offers any more."""
        if entity_id in self._shared_players:
            return
        key = self._player_keys.pop(entity_id, None)
        await self._clear_topic(
            self.topics.shared_player(key or music.player_key(self.hass, entity_id))
        )

    async def _handle_library_interval(self, _now: Any) -> None:
        """Refresh the music library periodically."""
        await self._publish_library()

    async def _publish_library(self) -> None:
        """Fetch the music library and publish it for all panels."""
        if not any(PAGE_MUSIC in panel.pages for panel in self.panels.values()):
            return
        await self._publish_if_changed(
            self.topics.shared_library, await self.library.async_refresh()
        )

    # ---- Settings -------------------------------------------------------

    def settings(self) -> dict[str, Any]:
        """Return everything the user can change: options and panel settings."""
        return {
            "options": dict(self.entry.options),
            "panels": {
                subentry.unique_id: dict(subentry.data)
                for subentry in self.entry.subentries.values()
                if subentry.subentry_type == SUBENTRY_PANEL
            },
        }

    def _subentry(self, panel_id: str) -> ConfigSubentry | None:
        """Return the sub-entry that holds a panel's settings."""
        for subentry in self.entry.subentries.values():
            if (
                subentry.subentry_type == SUBENTRY_PANEL
                and subentry.unique_id == panel_id
            ):
                return subentry
        return None

    def subentry_id(self, panel_id: str) -> str | None:
        """Return the ID of a panel's sub-entry, for its device and entities."""
        subentry = self._subentry(panel_id)
        return subentry.subentry_id if subentry else None

    def panel_settings(self, panel_id: str) -> dict[str, Any]:
        """Return a panel's own settings."""
        subentry = self._subentry(panel_id)
        return dict(subentry.data) if subentry else {}

    def _ensure_subentry(self, panel_id: str) -> None:
        """Give a panel its own sub-entry, so it can be configured by itself."""
        if self._subentry(panel_id) is not None:
            return
        # Settings saved by an earlier version lived in the options.
        seed = self.entry.options.get(CONF_PANELS, {}).get(panel_id, {})
        self.hass.config_entries.async_add_subentry(
            self.entry,
            ConfigSubentry(
                data=MappingProxyType(dict(seed)),
                subentry_type=SUBENTRY_PANEL,
                title=f"Panel {panel_id}",
                unique_id=panel_id,
            ),
        )

    async def _publish_display(self, panel_id: str) -> None:
        """Publish a panel's brightness and timers."""
        if panel_id not in self.panels:
            return
        await self._publish_if_changed(
            self.topics.state(panel_id, PAGE_DISPLAY),
            self.display_state(panel_id),
        )

    def display_state(self, panel_id: str) -> dict[str, Any]:
        """Return the display behaviour in force for a panel."""
        panel = self.panels[panel_id]
        return display.build(
            self.hass, self.panel_settings(panel_id), panel.brightness, panel.saver
        )

    # ---- The screen, as set from Home Assistant ---------------------------

    async def async_set_screen(self, panel_id: str, on: bool) -> None:
        """Turn a panel's screen on or off. A touch turns it back on."""
        await mqtt.async_publish(
            self.hass,
            self.topics.screen_set(panel_id),
            json.dumps({"on": on}, separators=(",", ":")),
            qos=1,
            retain=False,
        )

    async def async_set_brightness(self, panel_id: str, percent: int | None) -> None:
        """Set a panel's brightness, or None to let it follow day and night."""
        panel = self.panels[panel_id]
        panel.brightness = None if percent is None else max(1, min(100, percent))
        await self._display_changed(panel_id)

    async def async_set_saver(self, panel_id: str, saver: str) -> None:
        """Choose which idle screen a panel shows."""
        self.panels[panel_id].saver = saver
        await self._display_changed(panel_id)

    async def _display_changed(self, panel_id: str) -> None:
        """Keep, send and show a change to a panel's display behaviour."""
        self._schedule_save()
        await self._publish_display(panel_id)
        async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))

    @callback
    def _handle_screen(self, msg: mqtt.ReceiveMessage) -> None:
        """Take in whether a panel's screen is on."""
        panel_id = self.topics.panel_id_from(msg.topic)
        panel = self.panels.get(panel_id) if panel_id else None
        if panel is None or not msg.payload:
            return
        try:
            on = json.loads(msg.payload)["on"]
        except (ValueError, TypeError, KeyError):
            return
        if isinstance(on, bool) and on != panel.screen_on:
            panel.screen_on = on
            async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))

    def _car_config(self) -> dict[str, str]:
        """Return the car's entities from the options."""
        return self.entry.options.get(CONF_CAR, {})

    @callback
    def _refresh_car(self) -> None:
        """Track the car's entities and publish the page."""
        if self._car_tracker is not None:
            self._car_tracker()
            self._car_tracker = None

        @callback
        def car_changed(event: Event[Any]) -> None:
            self._schedule("car", self._publish_car)

        if entities := car.tracked_entities(self._car_config()):
            self._car_tracker = async_track_state_change_event(
                self.hass, entities, car_changed
            )
        self._schedule("car", self._publish_car)

    async def _publish_car(self) -> None:
        """Publish the car for all panels."""
        if not any(PAGE_CAR in panel.pages for panel in self.panels.values()):
            return
        model = car.build(self.hass, self._car_config())
        events = notify.car_events(self._car_last, model)
        self._car_last = model
        await self._publish_if_changed(self.topics.shared_car, model)
        if self._car_config().get(CONF_CAR_NOTIFY, True):
            for code, level in events:
                await self.async_notify(level=level, code=code)

    async def async_notify(
        self,
        *,
        level: str = notify.LEVEL_INFO,
        message: str | None = None,
        title: str | None = None,
        code: str | None = None,
        panel_ids: list[str] | None = None,
    ) -> None:
        """Send a notification to some panels, or to all of them.

        Notifications are not retained: a panel that is offline misses them.
        At night only an alert wakes a sleeping screen.
        """
        self._notification_count += 1
        notification_id = f"n{self._notification_count}"
        for panel_id in self.panels if panel_ids is None else panel_ids:
            if panel_id not in self.panels:
                continue
            night = display.build(self.hass, self.panel_settings(panel_id))["night"]
            payload = notify.build(
                notification_id,
                level,
                level == notify.LEVEL_ALERT or not night,
                message=message,
                title=title,
                code=code,
            )
            await mqtt.async_publish(
                self.hass,
                self.topics.notify(panel_id),
                json.dumps(payload, separators=(",", ":")),
                qos=1,
                retain=False,
            )

    def _winder_config(self) -> dict[str, str]:
        """Return the watch winder's entities from the options."""
        return self.entry.options.get(CONF_WINDER, {})

    @callback
    def _refresh_winder(self) -> None:
        """Track the watch winder's entities and publish the page."""
        if self._winder_tracker is not None:
            self._winder_tracker()
            self._winder_tracker = None

        @callback
        def winder_changed(event: Event[Any]) -> None:
            self._schedule("winder", self._publish_winder)

        if entities := winder.tracked_entities(self._winder_config()):
            self._winder_tracker = async_track_state_change_event(
                self.hass, entities, winder_changed
            )
        self._schedule("winder", self._publish_winder)

    async def _publish_winder(self) -> None:
        """Publish the watch winder for all panels."""
        if not any(PAGE_WINDER in panel.pages for panel in self.panels.values()):
            return
        await self._publish_if_changed(
            self.topics.shared_winder, winder.build(self.hass, self._winder_config())
        )

    def _wants_energy(self) -> bool:
        """Return whether any panel shows the energy page."""
        return any(PAGE_ENERGY in panel.pages for panel in self.panels.values())

    async def _refresh_energy(self) -> None:
        """Re-read the Energy dashboard's sources and publish both topics."""
        if not self._wants_energy():
            return
        self._energy = energy.sources_from_settings(
            self.entry.options.get(CONF_ENERGY, {})
        ) or await energy.async_load_sources(self.hass)
        if self._energy_tracker is not None:
            self._energy_tracker()
            self._energy_tracker = None

        @callback
        def power_changed(event: Event[Any]) -> None:
            self._schedule(
                "energy-live", self._publish_energy_live, ENERGY_LIVE_SECONDS
            )

        if self._energy.power_entities:
            self._energy_tracker = async_track_state_change_event(
                self.hass, self._energy.power_entities, power_changed
            )
        await self._publish_energy_live()
        await self._publish_if_changed(
            self.topics.shared_energy_today,
            await energy.async_build_today(self.hass, self._energy),
        )

    async def _publish_energy_live(self) -> None:
        """Publish live power for all panels."""
        if not self._wants_energy():
            return
        await self._publish_if_changed(
            self.topics.shared_energy_live, energy.build_live(self.hass, self._energy)
        )

    async def _handle_energy_interval(self, _now: Any) -> None:
        """Refresh today's totals, and pick up Energy dashboard changes."""
        await self._refresh_energy()

    async def _handle_weather_interval(self, _now: Any) -> None:
        """Refresh the forecast periodically."""
        await self._publish_weather()

    async def _publish_weather(self) -> None:
        """Publish the weather for all panels."""
        if not self.panels:
            return
        await self._publish_if_changed(
            self.topics.shared_weather,
            await weather.async_build(
                self.hass, self._weather_entity, self._rain_entity
            ),
        )

    # ---- Registry and storage -------------------------------------------

    def _register_device(self, panel: Panel) -> None:
        """Create or update the panel's device registry entry."""
        subentry = self._subentry(panel.panel_id)
        subentry_id = subentry.subentry_id if subentry else None
        device_reg = dr.async_get(self.hass)
        device = device_reg.async_get_or_create(
            config_entry_id=self.entry.entry_id,
            config_subentry_id=subentry_id,
            identifiers={(DOMAIN, panel.panel_id)},
            manufacturer=MANUFACTURER,
            model=panel.hardware,
            sw_version=panel.firmware,
            name=f"Panel {panel.panel_id}",
        )
        # A device registered before panels had sub-entries is moved into its own.
        linked = device.config_entries_subentries.get(self.entry.entry_id, set())
        if subentry_id and None in linked:
            device_reg.async_update_device(
                device.id,
                remove_config_entry_id=self.entry.entry_id,
                remove_config_subentry_id=None,
            )

    def _schedule_save(self) -> None:
        """Persist the known panels."""
        self._store.async_delay_save(self._storage_data, STORAGE_SAVE_DELAY)

    def _storage_data(self) -> dict[str, Any]:
        """Return the data to persist."""
        return {"panels": [panel.as_dict() for panel in self.panels.values()]}

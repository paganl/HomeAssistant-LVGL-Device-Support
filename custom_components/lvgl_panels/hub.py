"""The panel hub: the only component that talks to panels over MQTT."""

from __future__ import annotations

from collections.abc import Callable
import hashlib
import json
import logging
from typing import Any

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.event import async_call_later, async_track_state_change_event
from homeassistant.helpers.storage import Store

from .const import (
    COALESCE_SECONDS,
    CONTRACT_VERSION,
    DOMAIN,
    MANUFACTURER,
    PAGE_CLIMATE,
    PANEL_ID_PATTERN,
    SIGNAL_PANEL_ADDED,
    SIGNAL_PANEL_UPDATED,
    STATUS_ONLINE,
    STORAGE_KEY,
    STORAGE_SAVE_DELAY,
    STORAGE_VERSION,
)
from .models import Panel
from .pages import climate
from .topics import Topics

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
        self._store: Store[dict[str, Any]] = Store(hass, STORAGE_VERSION, STORAGE_KEY)
        self._unsubscribers: list[Callable[[], None]] = []
        self._zones: dict[str, list[str]] = {}
        self._trackers: dict[str, CALLBACK_TYPE] = {}
        self._pending: dict[str, CALLBACK_TYPE] = {}
        self._published: dict[str, str] = {}

    async def async_start(self) -> None:
        """Load known panels and subscribe to panel topics."""
        stored = await self._store.async_load()
        for data in (stored or {}).get("panels", []):
            panel = Panel.from_dict(data)
            self.panels[panel.panel_id] = panel
        self._unsubscribers.append(
            await mqtt.async_subscribe(
                self.hass, self.topics.hello_filter, self._handle_hello
            )
        )
        self._unsubscribers.append(
            await mqtt.async_subscribe(
                self.hass, self.topics.status_filter, self._handle_status
            )
        )
        self._unsubscribers.append(
            await mqtt.async_subscribe(
                self.hass, self.topics.cmd_filter, self._handle_command
            )
        )
        for event_type in (
            dr.EVENT_DEVICE_REGISTRY_UPDATED,
            er.EVENT_ENTITY_REGISTRY_UPDATED,
        ):
            self._unsubscribers.append(
                self.hass.bus.async_listen(event_type, self._handle_registry_update)
            )
        for panel_id in self.panels:
            self._refresh_panel(panel_id)

    async def async_stop(self) -> None:
        """Unsubscribe from panel topics and persist the known panels."""
        while self._unsubscribers:
            self._unsubscribers.pop()()
        for panel_id in list(self._trackers):
            self._stop_panel(panel_id)
        await self._store.async_save(self._storage_data())

    async def async_forget_panel(self, panel_id: str) -> None:
        """Forget a panel and clear its retained config."""
        if self.panels.pop(panel_id, None) is None:
            return
        self._stop_panel(panel_id)
        self._published.pop(panel_id, None)
        for topic in (
            self.topics.config(panel_id),
            self.topics.state(panel_id, PAGE_CLIMATE),
        ):
            await mqtt.async_publish(self.hass, topic, "", qos=1, retain=True)
        self._schedule_save()

    def build_config(self, panel: Panel) -> dict[str, Any]:
        """Build the config payload for a panel, including its revision."""
        if panel.contract != CONTRACT_VERSION:
            return {"contract": CONTRACT_VERSION, "error": "unsupported_contract"}
        config: dict[str, Any] = {
            "contract": CONTRACT_VERSION,
            "language": self._pick_language(panel),
            "timezone": self.hass.config.time_zone,
            "pages": list(panel.pages),
            "shared": [],
        }
        digest = hashlib.sha256(
            json.dumps(config, sort_keys=True, separators=(",", ":")).encode()
        ).hexdigest()
        config["rev"] = digest[:8]
        return config

    def _pick_language(self, panel: Panel) -> str:
        """Use Home Assistant's language if the firmware ships it."""
        language = self.hass.config.language.split("-")[0]
        if not panel.languages:
            return "en"
        if language in panel.languages:
            return language
        return "en" if "en" in panel.languages else panel.languages[0]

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
        panel = Panel(
            panel_id=panel_id,
            contract=hello["contract"],
            hardware=hello["hw"],
            firmware=hello["fw"],
            screen=(hello["screen"][0], hello["screen"][1]),
            pages=hello["pages"],
            languages=hello["languages"],
            online=True,
        )
        self.panels[panel_id] = panel
        self._register_device(panel)
        self._schedule_save()

        if existing is None:
            async_dispatcher_send(self.hass, SIGNAL_PANEL_ADDED, panel_id)
        else:
            async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))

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
        try:
            if command.get("page") != PAGE_CLIMATE:
                raise climate.CommandError("unknown_page")
            await climate.async_handle_command(
                self.hass, self._zones.get(panel_id, []), command
            )
        except climate.CommandError as err:
            error = str(err)
        except (HomeAssistantError, vol.Invalid) as err:
            _LOGGER.warning("Command from panel %s failed: %s", panel_id, err)
            error = "failed"

        ack: dict[str, Any] = {"id": command.get("id"), "ok": error is None}
        if error:
            ack["error"] = error
        await mqtt.async_publish(
            self.hass,
            self.topics.ack(panel_id),
            json.dumps(ack, separators=(",", ":")),
            qos=1,
            retain=False,
        )

    @callback
    def _handle_registry_update(self, event: Event[Any]) -> None:
        """Re-resolve every panel when areas, labels or entities change."""
        for panel_id in self.panels:
            self._refresh_panel(panel_id)

    @callback
    def _refresh_panel(self, panel_id: str) -> None:
        """Resolve the panel's entities, track them and publish its pages."""
        panel = self.panels[panel_id]
        zones: list[str] = []
        if PAGE_CLIMATE in panel.pages and panel.contract == CONTRACT_VERSION:
            device = dr.async_get(self.hass).async_get_device(
                identifiers={(DOMAIN, panel_id)}
            )
            zones = climate.resolve(self.hass, device.area_id if device else None)
        if zones != self._zones.get(panel_id) or panel_id not in self._trackers:
            if tracker := self._trackers.pop(panel_id, None):
                tracker()
            self._zones[panel_id] = zones

            @callback
            def state_changed(event: Event[Any]) -> None:
                self._schedule_publish(panel_id)

            self._trackers[panel_id] = async_track_state_change_event(
                self.hass, zones, state_changed
            )
        self._schedule_publish(panel_id)

    @callback
    def _stop_panel(self, panel_id: str) -> None:
        """Stop tracking and pending publishes for a panel."""
        if tracker := self._trackers.pop(panel_id, None):
            tracker()
        if pending := self._pending.pop(panel_id, None):
            pending()
        self._zones.pop(panel_id, None)

    @callback
    def _schedule_publish(self, panel_id: str) -> None:
        """Merge changes within a short window into one publish."""
        if panel_id in self._pending:
            return

        async def publish(_now: Any) -> None:
            self._pending.pop(panel_id, None)
            await self._publish_climate(panel_id)

        self._pending[panel_id] = async_call_later(self.hass, COALESCE_SECONDS, publish)

    async def _publish_climate(self, panel_id: str) -> None:
        """Publish the climate view model if it changed."""
        panel = self.panels.get(panel_id)
        if panel is None or PAGE_CLIMATE not in panel.pages:
            return
        payload = json.dumps(
            climate.build(self.hass, self._zones.get(panel_id, [])),
            separators=(",", ":"),
            sort_keys=True,
        )
        if self._published.get(panel_id) == payload:
            return
        self._published[panel_id] = payload
        await mqtt.async_publish(
            self.hass,
            self.topics.state(panel_id, PAGE_CLIMATE),
            payload,
            qos=1,
            retain=True,
        )

    def _register_device(self, panel: Panel) -> None:
        """Create or update the panel's device registry entry."""
        dr.async_get(self.hass).async_get_or_create(
            config_entry_id=self.entry.entry_id,
            identifiers={(DOMAIN, panel.panel_id)},
            manufacturer=MANUFACTURER,
            model=panel.hardware,
            sw_version=panel.firmware,
            name=f"Panel {panel.panel_id}",
        )

    def _schedule_save(self) -> None:
        """Persist the known panels."""
        self._store.async_delay_save(self._storage_data, STORAGE_SAVE_DELAY)

    def _storage_data(self) -> dict[str, Any]:
        """Return the data to persist."""
        return {"panels": [panel.as_dict() for panel in self.panels.values()]}

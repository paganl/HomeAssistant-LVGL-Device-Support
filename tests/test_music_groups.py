"""Tests for groups, fixed player keys, the command record and the watchdog."""

from __future__ import annotations

from datetime import timedelta
import json
from types import SimpleNamespace

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
    mock_integration,
)

from custom_components.lvgl_panels.const import DOMAIN
from custom_components.lvgl_panels.diagnostics import (
    async_get_config_entry_diagnostics,
)
from custom_components.lvgl_panels.pages import watchdog
from custom_components.lvgl_panels.pages.common import opaque_key
from homeassistant.config_entries import ConfigEntryState
from homeassistant.core import Context, HomeAssistant, ServiceCall, SupportsResponse
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["music"],
    "languages": ["en"],
}
PANEL = "lvgl/panel/sim-0001"
MUSIC_TOPIC = f"{PANEL}/state/music"
NOTIFY_TOPIC = f"{PANEL}/notify"
GROUP = "media_player.group_living_room"
KITCHEN = "media_player.kitchen"
LIVING = "media_player.living_room"
OFFICE = "media_player.office"
NAMES = {
    "group_living_room": "Group Living Room",
    "kitchen": "Kitchen",
    "living_room": "Living Room",
    "office": "Office",
}
TRACK = {
    "media_title": "Sunny",
    "media_duration": 242,
    "media_position": 60,
    "media_position_updated_at": dt_util.utcnow(),
}


def _key(entity_id: str) -> str:
    return opaque_key(f"music_assistant:{entity_id.split('.')[1]}")


async def _tick(hass: HomeAssistant, seconds: float = 1) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=seconds))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1]) if call.args[1] else None
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic
    ]


def _attrs(name: str, **more) -> dict:
    return {"friendly_name": NAMES[name], "mass_player_type": "player"} | more


def _add_players(hass: HomeAssistant, mass_names: dict[str, str] | None = None) -> None:
    """Add Music Assistant with a group of two speakers, and one more."""

    async def unload(hass: HomeAssistant, entry: MockConfigEntry) -> bool:
        return True

    mock_integration(hass, MockModule("music_assistant", async_unload_entry=unload))
    ma_entry = MockConfigEntry(
        domain="music_assistant", entry_id="ma1", state=ConfigEntryState.LOADED
    )
    ma_entry.add_to_hass(hass)
    players = SimpleNamespace(
        get=lambda player_id: (
            SimpleNamespace(name=mass_names[player_id])
            if mass_names and player_id in mass_names
            else None
        )
    )
    ma_entry.runtime_data = SimpleNamespace(mass=SimpleNamespace(players=players))
    entity_reg = er.async_get(hass)
    for name in NAMES:
        entity_reg.async_get_or_create(
            "media_player",
            "music_assistant",
            name,
            suggested_object_id=name,
            config_entry=ma_entry,
        )
    hass.states.async_set(
        GROUP,
        "idle",
        _attrs("group_living_room", group_members=[KITCHEN, LIVING])
        | {"mass_player_type": "group"},
    )
    for name in ("kitchen", "living_room", "office"):
        hass.states.async_set(f"media_player.{name}", "idle", _attrs(name))


async def _setup(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)


def _queue(hass: HomeAssistant, more: bool = True) -> list[ServiceCall]:
    """Add Music Assistant's queue action, with or without a next item."""
    calls: list[ServiceCall] = []

    async def get_queue(call: ServiceCall) -> dict:
        calls.append(call)
        entity_ids = call.data["entity_id"]
        return {
            entity_id: {
                "queue_id": "q1",
                "next_item": {"name": "Next up"} if more else None,
            }
            for entity_id in (
                [entity_ids] if isinstance(entity_ids, str) else entity_ids
            )
        }

    hass.services.async_register(
        "music_assistant",
        "get_queue",
        get_queue,
        supports_response=SupportsResponse.ONLY,
    )
    return calls


async def _stops(hass: HomeAssistant, entity_id: str, **kwargs) -> None:
    """Have a player that is playing stop, and let the watchdog look."""
    name = entity_id.split(".")[1]
    group = {"group_members": [KITCHEN, LIVING]} if entity_id == GROUP else {}
    kind = {"mass_player_type": "group"} if entity_id == GROUP else {}
    hass.states.async_set(entity_id, "playing", _attrs(name) | TRACK | group | kind)
    await hass.async_block_till_done()
    hass.states.async_set(entity_id, "idle", _attrs(name) | group | kind, **kwargs)
    await hass.async_block_till_done()
    await _tick(hass, 4)


async def test_group_stands_for_its_speakers(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A group comes first, and its speakers are left off the list."""
    _add_players(hass)
    await _setup(hass, config_entry)

    assert _published(mqtt_mock, MUSIC_TOPIC)[-1] == {
        "players": [
            {"key": _key(GROUP), "name": "Group Living Room"},
            {"key": _key(OFFICE), "name": "Office"},
        ]
    }


async def test_group_speakers_are_listed_when_asked(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel set to show a group's speakers lists them after the group."""
    _add_players(hass)
    await _setup(hass, config_entry)
    subentry = next(iter(config_entry.subentries.values()))
    result = await hass.config_entries.subentries.async_init(
        (config_entry.entry_id, "panel"),
        context={"source": "reconfigure", "subentry_id": subentry.subentry_id},
    )
    result = await hass.config_entries.subentries.async_configure(
        result["flow_id"],
        {
            "show_group_members": True,
            "idle_seconds": 120,
            "sleep_seconds": 0,
            "brightness_day": 80,
            "brightness_night": 20,
        },
    )
    assert result["type"] is FlowResultType.ABORT
    await hass.async_block_till_done()
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)

    names = [p["name"] for p in _published(mqtt_mock, MUSIC_TOPIC)[-1]["players"]]
    assert names == ["Group Living Room", "Kitchen", "Living Room", "Office"]


async def test_key_survives_a_rename(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player keeps its key when its entity ID and its name change."""
    _add_players(hass, {"office": "Study speaker"})
    await _setup(hass, config_entry)
    players = _published(mqtt_mock, MUSIC_TOPIC)[-1]["players"]
    # Music Assistant's own name for the player wins.
    assert {"key": _key(OFFICE), "name": "Study speaker"} in players

    er.async_get(hass).async_update_entity(OFFICE, new_entity_id="media_player.den")
    hass.states.async_remove(OFFICE)
    hass.states.async_set("media_player.den", "playing", _attrs("office") | TRACK)
    await hass.async_block_till_done()
    await _tick(hass)
    await _tick(hass)

    players = _published(mqtt_mock, MUSIC_TOPIC)[-1]["players"]
    assert {"key": _key(OFFICE), "name": "Study speaker"} in players
    state = _published(mqtt_mock, f"lvgl/shared/media/{_key(OFFICE)}/state")[-1]
    assert state["state"] == "playing"


async def test_renamed_entity_stays_in_panel_settings(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player chosen for a panel is followed to its new entity ID."""
    _add_players(hass)
    await _setup(hass, config_entry)
    subentry = next(iter(config_entry.subentries.values()))
    hass.config_entries.async_update_subentry(
        config_entry, subentry, data={"players": [OFFICE, KITCHEN]}
    )
    await hass.async_block_till_done()

    er.async_get(hass).async_update_entity(OFFICE, new_entity_id="media_player.den")
    await hass.async_block_till_done()

    subentry = next(iter(config_entry.subentries.values()))
    assert subentry.data["players"] == ["media_player.den", KITCHEN]


async def test_old_key_topic_is_cleared(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """State kept on the broker under a player's entity ID is cleared."""
    _add_players(hass)
    await _setup(hass, config_entry)

    legacy = f"lvgl/shared/media/{opaque_key(OFFICE)}/state"
    assert _published(mqtt_mock, legacy) == [None]


async def test_playing_on_a_grouped_speaker_warns(
    hass: HomeAssistant, mqtt_mock
) -> None:
    """Music started on a speaker of a playing group says it left the group."""
    entry = MockConfigEntry(domain=DOMAIN, data={"base_topic": "lvgl"})
    _add_players(hass)
    hass.states.async_set(
        GROUP,
        "playing",
        _attrs("group_living_room", group_members=[KITCHEN, LIVING])
        | {"mass_player_type": "group"},
    )
    await _setup(hass, entry)
    subentry = next(iter(entry.subentries.values()))
    hass.config_entries.async_update_subentry(
        entry, subentry, data={"show_group_members": True}
    )
    await hass.async_block_till_done()
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)

    hub = entry.runtime_data
    hub.library._uris["item1"] = ("library://playlist/1", "playlist", "Dinner")
    played = async_mock_service(hass, "music_assistant", "play_media")
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass,
        f"{PANEL}/cmd",
        json.dumps(
            {
                "id": "c1",
                "page": "music",
                "key": _key(KITCHEN),
                "action": "play_item",
                "value": "item1",
            }
        ),
    )
    await hass.async_block_till_done()

    assert played[0].data["entity_id"] == KITCHEN
    notes = _published(mqtt_mock, NOTIFY_TOPIC)
    assert [(note["code"], note["title"]) for note in notes] == [
        ("music_left_group", "Kitchen")
    ]


async def test_commands_are_recorded(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The hub records which panel sent which command, and offers the record."""
    _add_players(hass)
    await _setup(hass, config_entry)
    paused = async_mock_service(hass, "media_player", "media_pause")
    for payload in (
        {"id": "c1", "page": "music", "key": _key(GROUP), "action": "pause"},
        {"id": "c2", "page": "music", "key": "nope", "action": "pause"},
        {"id": "c3", "page": "music", "action": "search", "value": "x"},
    ):
        async_fire_mqtt_message(hass, f"{PANEL}/cmd", json.dumps(payload))
        await hass.async_block_till_done()
    assert len(paused) == 1

    diagnostics = await async_get_config_entry_diagnostics(hass, config_entry)
    commands = diagnostics["commands"]
    assert [(c["panel"], c["action"], c["target"], c["ok"]) for c in commands] == [
        ("sim-0001", "pause", "Group Living Room", True),
        ("sim-0001", "pause", "nope", False),
        ("sim-0001", "search", None, False),
    ]
    assert commands[1]["error"] == "unknown_key"
    # What was typed into a search is not kept.
    assert "value" not in commands[2]
    assert diagnostics["panels"][0]["panel_id"] == "sim-0001"


async def test_watchdog_skips_a_failed_track(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player that stops with more to play is moved on, and panels are told."""
    _add_players(hass)
    await _setup(hass, config_entry)
    _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    mqtt_mock.async_publish.reset_mock()

    await _stops(hass, GROUP)

    assert [call.data["entity_id"] for call in skipped] == [GROUP]
    notes = _published(mqtt_mock, NOTIFY_TOPIC)
    assert [(n["code"], n["title"], n["level"]) for n in notes] == [
        ("music_track_skipped", "Sunny", "info")
    ]


async def test_watchdog_leaves_deliberate_stops_alone(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A stop from a panel or from Home Assistant, or a pause, is not a failure."""
    _add_players(hass)
    await _setup(hass, config_entry)
    queue = _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    async_mock_service(hass, "media_player", "media_pause")

    # A dashboard, automation or voice command: Home Assistant marks the state.
    await _stops(hass, GROUP, context=Context(user_id="someone"))
    await _stops(hass, GROUP, context=Context(parent_id="automation"))

    # A panel just worked the player.
    async_fire_mqtt_message(
        hass,
        f"{PANEL}/cmd",
        json.dumps(
            {"id": "c1", "page": "music", "key": _key(GROUP), "action": "pause"}
        ),
    )
    await hass.async_block_till_done()
    await _stops(hass, GROUP)

    # Paused, then stopped: as when Music Assistant gives up on a paused player.
    hass.states.async_set(GROUP, "playing", _attrs("group_living_room") | TRACK)
    hass.states.async_set(GROUP, "paused", _attrs("group_living_room") | TRACK)
    hass.states.async_set(GROUP, "idle", _attrs("group_living_room"))
    await hass.async_block_till_done()
    await _tick(hass, 4)

    # Playing again before the watchdog looked.
    hass.states.async_set(OFFICE, "playing", _attrs("office") | TRACK)
    hass.states.async_set(OFFICE, "idle", _attrs("office"))
    hass.states.async_set(OFFICE, "playing", _attrs("office") | TRACK)
    await hass.async_block_till_done()
    await _tick(hass, 4)

    assert not skipped
    assert not queue


async def test_watchdog_leaves_an_empty_queue_alone(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A queue that has played out is simply finished."""
    _add_players(hass)
    await _setup(hass, config_entry)
    queue = _queue(hass, more=False)
    skipped = async_mock_service(hass, "media_player", "media_next_track")

    await _stops(hass, OFFICE)

    assert len(queue) == 1
    assert not skipped


async def test_watchdog_gives_up_after_three(
    hass: HomeAssistant, mqtt_mock, config_entry, freezer
) -> None:
    """After three skips in a row the player is left stopped, with a warning."""
    _add_players(hass)
    await _setup(hass, config_entry)
    _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    mqtt_mock.async_publish.reset_mock()

    for _ in range(4):
        freezer.tick(5)
        await _stops(hass, OFFICE)

    assert len(skipped) == 3
    notes = _published(mqtt_mock, NOTIFY_TOPIC)
    assert [note["code"] for note in notes] == ["music_track_skipped"] * 3 + [
        "music_stopped"
    ]
    assert notes[-1]["level"] == "warning"
    assert notes[-1]["title"] == "Office"


async def test_watchdog_moves_a_shared_queue_on_once(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A group and a speaker that share a queue cause one skip, not two."""
    _add_players(hass)
    await _setup(hass, config_entry)
    _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")

    for entity_id in (GROUP, OFFICE):
        hass.states.async_set(
            entity_id, "playing", _attrs(entity_id.split(".")[1]) | TRACK
        )
    await hass.async_block_till_done()
    for entity_id in (GROUP, OFFICE):
        hass.states.async_set(entity_id, "idle", _attrs(entity_id.split(".")[1]))
    await hass.async_block_till_done()
    await _tick(hass, 4)

    assert len(skipped) == 1


async def test_watchdog_reports_a_lost_speaker(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A speaker that drops out while playing is reported, not skipped."""
    _add_players(hass)
    await _setup(hass, config_entry)
    _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(OFFICE, "playing", _attrs("office") | TRACK)
    hass.states.async_set(OFFICE, "unavailable", {"friendly_name": "Office"})
    await hass.async_block_till_done()
    await _tick(hass, 5)
    assert not _published(mqtt_mock, NOTIFY_TOPIC)
    await _tick(hass, 25)

    assert not skipped
    notes = _published(mqtt_mock, NOTIFY_TOPIC)
    assert [(n["code"], n["title"]) for n in notes] == [
        ("music_player_unavailable", "Office")
    ]


async def test_watchdog_handles_a_failing_queue_and_skip(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Without a queue nothing is skipped; a skip that fails is reported."""
    _add_players(hass)
    await _setup(hass, config_entry)

    async def no_queue(call: ServiceCall) -> dict:
        raise HomeAssistantError("No active queue found")

    hass.services.async_register(
        "music_assistant",
        "get_queue",
        no_queue,
        supports_response=SupportsResponse.ONLY,
    )
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    await _stops(hass, OFFICE)
    assert not skipped

    hass.services.async_remove("music_assistant", "get_queue")
    hass.services.async_remove("media_player", "media_next_track")
    _queue(hass)

    async def fail(call: ServiceCall) -> None:
        raise HomeAssistantError("boom")

    hass.services.async_register("media_player", "media_next_track", fail)
    mqtt_mock.async_publish.reset_mock()
    await _stops(hass, OFFICE)

    assert [n["code"] for n in _published(mqtt_mock, NOTIFY_TOPIC)] == ["music_stopped"]


async def test_watchdog_can_be_turned_off(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The watchdog is a setting of the hub; turned off, nothing is skipped."""
    _add_players(hass)
    await _setup(hass, config_entry)
    result = await hass.config_entries.options.async_init(config_entry.entry_id)
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"next_step_id": "music"}
    )
    assert result["step_id"] == "music"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"music_watchdog": False}
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    assert config_entry.options["music_watchdog"] is False
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)

    _queue(hass)
    skipped = async_mock_service(hass, "media_player", "media_next_track")
    await _stops(hass, OFFICE)

    assert not skipped


def test_failed_title_is_only_named_mid_track(hass: HomeAssistant) -> None:
    """A track that ran to its end is not the one that failed."""
    now = dt_util.utcnow()
    state = SimpleNamespace(
        attributes={
            "media_title": "Sunny",
            "media_duration": 242,
            "media_position": 240,
            "media_position_updated_at": now,
        }
    )
    assert watchdog._failed_title(state) is None
    state.attributes["media_position"] = 30
    assert watchdog._failed_title(state) == "Sunny"
    state.attributes["media_duration"] = None
    assert watchdog._failed_title(state) == "Sunny"
    state.attributes["media_title"] = None
    assert watchdog._failed_title(state) is None


async def test_group_speakers_come_from_music_assistant(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Where Home Assistant lists no speakers for a group, Music Assistant does."""
    _add_players(hass)
    ma_entry = hass.config_entries.async_get_entry("ma1")
    ma_entry.runtime_data.mass.players.get = lambda player_id: (
        SimpleNamespace(name="Group Living Room", group_members=["kitchen", "gone"])
        if player_id == "group_living_room"
        else None
    )
    hass.states.async_set(
        GROUP, "idle", _attrs("group_living_room") | {"mass_player_type": "group"}
    )
    await _setup(hass, config_entry)

    names = [p["name"] for p in _published(mqtt_mock, MUSIC_TOPIC)[-1]["players"]]
    assert names == ["Group Living Room", "Living Room", "Office"]

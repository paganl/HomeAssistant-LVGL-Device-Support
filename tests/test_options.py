"""Tests for the settings: global entries, panel entries and the watch winder."""

from __future__ import annotations

from datetime import timedelta
import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
)

from custom_components.lvgl_panels.pages.common import opaque_key
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers import area_registry as ar, entity_registry as er
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate", "music", "lights", "winder"],
    "languages": ["en"],
}
PANEL = "lvgl/panel/sim-0001"
WINDER = {
    "status": "sensor.winder_status",
    "turns_today": "sensor.winder_turns",
    "turns_target": "number.winder_turns_per_day",
    "turns_cw": "sensor.winder_cw",
    "turns_ccw": "sensor.winder_ccw",
    "cycle_turns": "sensor.winder_cycle_turns",
    "cycle_target": "number.winder_turns_per_cycle",
    "next_cycle": "sensor.winder_next_cycle",
    "interval": "number.winder_interval",
    "schedule_start": "time.winder_start",
    "schedule_end": "time.winder_end",
    "start": "button.winder_start",
    "stop": "switch.winder_stop",
}
STATES = {
    "sensor.winder_status": "Winding",
    "sensor.winder_turns": "122",
    "number.winder_turns_per_day": "650",
    "sensor.winder_cw": "72",
    "sensor.winder_ccw": "50",
    "sensor.winder_cycle_turns": "22",
    "number.winder_turns_per_cycle": "25",
    "sensor.winder_next_cycle": "0.0",
    "number.winder_interval": "14.0",
    "time.winder_start": "06:00:00",
    "time.winder_end": "23:00:00",
    "button.winder_start": "unknown",
    "switch.winder_stop": "off",
}


async def _tick(hass: HomeAssistant) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=1))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1]) if call.args[1] else None
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic
    ]


async def _setup(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    for entity_id, state in STATES.items():
        hass.states.async_set(entity_id, state)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await _hello(hass)


async def _hello(hass: HomeAssistant) -> None:
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)


async def _options(hass: HomeAssistant, entry: MockConfigEntry, step: str) -> dict:
    result = await hass.config_entries.options.async_init(entry.entry_id)
    assert result["type"] is FlowResultType.MENU
    assert result["menu_options"] == ["global", "winder", "panel"]
    return await hass.config_entries.options.async_configure(
        result["flow_id"], {"next_step_id": step}
    )


async def test_global_weather_entity(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The weather entity chosen in the settings is the one panels show."""
    entity_reg = er.async_get(hass)
    for name in ("aaa", "chosen"):
        entity_reg.async_get_or_create(
            "weather", "test", name, suggested_object_id=name
        )
    hass.states.async_set("weather.aaa", "sunny", {"temperature": 30})
    hass.states.async_set("weather.chosen", "fog", {"temperature": 5})
    await _setup(hass, config_entry)
    assert _published(mqtt_mock, "lvgl/shared/weather")[-1]["condition"] == "sunny"

    result = await _options(hass, config_entry, "global")
    assert result["type"] is FlowResultType.FORM
    assert result["step_id"] == "global"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"weather_entity": "weather.chosen"}
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    assert config_entry.options["weather_entity"] == "weather.chosen"
    await _tick(hass)
    assert _published(mqtt_mock, "lvgl/shared/weather")[-1]["condition"] == "fog"

    result = await _options(hass, config_entry, "global")
    result = await hass.config_entries.options.async_configure(result["flow_id"], {})
    await hass.async_block_till_done()
    assert config_entry.options["weather_entity"] is None


async def test_panel_settings(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Entities chosen for a panel replace what the hub would pick."""
    areas = ar.async_get(hass)
    hall, study = areas.async_create("Hall"), areas.async_create("Study")
    entity_reg = er.async_get(hass)
    for domain, name, area in (
        ("light", "hall", hall),
        ("light", "study", study),
        ("light", "desk", study),
    ):
        created = entity_reg.async_get_or_create(
            domain, "test", name, suggested_object_id=name
        )
        entity_reg.async_update_entity(created.entity_id, area_id=area.id)
        hass.states.async_set(created.entity_id, "on")
    hass.states.async_set("climate.b", "heat", {"friendly_name": "B"})
    hass.states.async_set("climate.a", "heat", {"friendly_name": "A"})
    hass.states.async_set("media_player.den", "idle", {"friendly_name": "Den"})
    await _setup(hass, config_entry)
    assert _published(mqtt_mock, f"{PANEL}/state/climate")[-1]["zones"] == []
    assert len(_published(mqtt_mock, f"{PANEL}/state/lights")[-1]["rooms"]) == 2

    result = await _options(hass, config_entry, "panel")
    assert result["step_id"] == "panel"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"panel": "sim-0001"}
    )
    assert result["step_id"] == "panel_settings"
    assert result["description_placeholders"] == {"panel": "sim-0001"}
    result = await hass.config_entries.options.async_configure(
        result["flow_id"],
        {
            "climate": ["climate.b", "climate.a"],
            "players": ["media_player.den"],
            "light_areas": [study.id],
            "favourite_lights": ["light.hall", "light.desk"],
        },
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    await _hello(hass)

    zones = _published(mqtt_mock, f"{PANEL}/state/climate")[-1]["zones"]
    assert [zone["name"] for zone in zones] == ["B", "A"]
    assert _published(mqtt_mock, f"{PANEL}/state/music")[-1]["players"] == [
        {"key": opaque_key("media_player.den"), "name": "Den"}
    ]
    rooms = _published(mqtt_mock, f"{PANEL}/state/lights")[-1]["rooms"]
    assert [(room["name"], room["kind"]) for room in rooms] == [
        ("", "favourites"),
        ("Study", "room"),
    ]
    favourites = _published(
        mqtt_mock, f"lvgl/shared/lights/{opaque_key('area:__favourites__')}/state"
    )[-1]
    assert len(favourites["lights"]) == 2

    result = await _options(hass, config_entry, "panel")
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], {"panel": "sim-0001"}
    )
    result = await hass.config_entries.options.async_configure(result["flow_id"], {})
    await hass.async_block_till_done()
    assert config_entry.options["panels"] == {"sim-0001": {}}


async def test_panel_step_without_panels(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The panel step explains itself when no panel is known."""
    config_entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(config_entry.entry_id)
    result = await _options(hass, config_entry, "panel")
    assert result["type"] is FlowResultType.ABORT
    assert result["reason"] == "no_panels"


async def test_winder(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The watch winder page is built from the entities chosen in the settings."""
    await _setup(hass, config_entry)
    assert _published(mqtt_mock, "lvgl/shared/winder/state")[-1] == {"available": False}

    result = await _options(hass, config_entry, "winder")
    assert result["step_id"] == "winder"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"], WINDER
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    await _hello(hass)

    assert _published(mqtt_mock, "lvgl/shared/winder/state")[-1] == {
        "available": True,
        "status": "Winding",
        "running": True,
        "can_start": True,
        "can_stop": True,
        "schedule_start": "06:00",
        "schedule_end": "23:00",
        "turns_today": 122.0,
        "turns_target": 650.0,
        "turns_cw": 72.0,
        "turns_ccw": 50.0,
        "cycle_turns": 22.0,
        "cycle_target": 25.0,
        "next_cycle": 0.0,
        "interval": 14.0,
    }

    hass.states.async_set("sensor.winder_status", "Idle")
    hass.states.async_set("sensor.winder_turns", "unavailable")
    hass.states.async_set("sensor.winder_cw", "lots")
    hass.states.async_set("time.winder_start", "soon")
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, "lvgl/shared/winder/state")[-1]
    assert state["running"] is False
    assert state["turns_today"] is None
    assert state["turns_cw"] is None
    assert state["schedule_start"] == "soon"

    press = async_mock_service(hass, "button", "press")
    turn_on = async_mock_service(hass, "homeassistant", "turn_on")

    async def command(**data) -> dict:
        mqtt_mock.async_publish.reset_mock()
        async_fire_mqtt_message(
            hass, f"{PANEL}/cmd", json.dumps({"id": "c1", "page": "winder"} | data)
        )
        await hass.async_block_till_done()
        return _published(mqtt_mock, f"{PANEL}/ack")[0]

    assert await command(action="start") == {"id": "c1", "ok": True}
    assert press[0].data == {"entity_id": "button.winder_start"}
    assert (await command(action="stop"))["ok"]
    assert turn_on[0].data == {"entity_id": "switch.winder_stop"}
    assert (await command(action="spin"))["error"] == "unknown_action"

    hass.states.async_remove("button.winder_start")
    assert (await command(action="start"))["error"] == "unavailable"


async def test_winder_action_not_configured(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Start and stop are refused when no entity was chosen for them."""
    await _setup(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass,
        f"{PANEL}/cmd",
        json.dumps({"id": "c1", "page": "winder", "action": "start"}),
    )
    await hass.async_block_till_done()
    assert _published(mqtt_mock, f"{PANEL}/ack")[0]["error"] == "not_configured"

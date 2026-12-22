"""Tests for the settings: global entries, panel entries and the watch winder."""

from __future__ import annotations

from datetime import timedelta
import json
from unittest.mock import AsyncMock, patch

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
)

from custom_components.lvgl_panels.pages import energy
from custom_components.lvgl_panels.pages.common import opaque_key
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers import (
    area_registry as ar,
    entity_registry as er,
    label_registry as lr,
)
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
    assert result["menu_options"] == ["global", "music", "energy", "car", "winder"]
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
    assert config_entry.options["rain_entity"] is None
    await _tick(hass)
    assert _published(mqtt_mock, "lvgl/shared/weather")[-1]["condition"] == "fog"

    result = await _options(hass, config_entry, "global")
    result = await hass.config_entries.options.async_configure(result["flow_id"], {})
    await hass.async_block_till_done()
    assert config_entry.options["weather_entity"] is None


def _subentry(entry: MockConfigEntry, panel_id: str = "sim-0001"):
    return next(s for s in entry.subentries.values() if s.unique_id == panel_id)


async def _configure_panel(
    hass: HomeAssistant, entry: MockConfigEntry, user_input: dict
) -> dict:
    result = await hass.config_entries.subentries.async_init(
        (entry.entry_id, "panel"),
        context={"source": "reconfigure", "subentry_id": _subentry(entry).subentry_id},
    )
    assert result["type"] is FlowResultType.FORM
    assert result["step_id"] == "reconfigure"
    assert result["description_placeholders"] == {"panel": "sim-0001"}
    result = await hass.config_entries.subentries.async_configure(
        result["flow_id"], user_input
    )
    await hass.async_block_till_done()
    return result


DISPLAY = {
    "idle_seconds": 120,
    "sleep_seconds": 0,
    "brightness_day": 80,
    "brightness_night": 20,
}


async def test_panel_settings(
    hass: HomeAssistant, mqtt_mock, config_entry, device_registry
) -> None:
    """Each panel has its own settings, which replace what the hub would pick."""
    areas = ar.async_get(hass)
    hall, study = areas.async_create("Hall"), areas.async_create("Study")
    entity_reg = er.async_get(hass)
    label = lr.async_get(hass).async_create("sim-0001").label_id
    for domain, name, area in (
        ("light", "hall", hall),
        ("light", "study", study),
        ("light", "desk", study),
    ):
        created = entity_reg.async_get_or_create(
            domain, "test", name, suggested_object_id=name
        )
        entity_reg.async_update_entity(
            created.entity_id, area_id=area.id, labels={label}
        )
        hass.states.async_set(created.entity_id, "on")
    hass.states.async_set("climate.b", "heat", {"friendly_name": "B"})
    hass.states.async_set("climate.a", "heat", {"friendly_name": "A"})
    hass.states.async_set("media_player.den", "idle", {"friendly_name": "Den"})
    await _setup(hass, config_entry)
    assert _published(mqtt_mock, f"{PANEL}/state/climate")[-1]["zones"] == []
    assert len(_published(mqtt_mock, f"{PANEL}/state/lights")[-1]["rooms"]) == 2

    subentry = _subentry(config_entry)
    assert subentry.title == "Panel sim-0001"
    device = device_registry.async_get_device(identifiers={("lvgl_panels", "sim-0001")})
    assert device.config_entries_subentries[config_entry.entry_id] == {
        subentry.subentry_id
    }
    entities = er.async_entries_for_device(entity_reg, device.id)
    assert {e.config_subentry_id for e in entities} == {subentry.subentry_id}

    result = await _configure_panel(
        hass,
        config_entry,
        DISPLAY
        | {
            "climate": ["climate.b", "climate.a"],
            "players": ["media_player.den"],
            "light_areas": [study.id],
            "favourite_lights": ["light.hall", "light.desk"],
        },
    )
    assert result["type"] is FlowResultType.ABORT
    assert result["reason"] == "reconfigure_successful"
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
        mqtt_mock,
        f"lvgl/shared/lights/{opaque_key('area:__favourites__:sim-0001')}/state",
    )[-1]
    assert len(favourites["lights"]) == 2

    await _configure_panel(hass, config_entry, DISPLAY)
    assert dict(_subentry(config_entry).data) == DISPLAY


async def test_shared_state_is_resent_when_a_list_grows(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player newly offered to a panel has its state sent again."""
    entity_reg = er.async_get(hass)
    entity_reg.async_get_or_create(
        "media_player", "music_assistant", "den", suggested_object_id="den"
    )
    hass.states.async_set("media_player.den", "idle", {"friendly_name": "Den"})
    await _setup(hass, config_entry)
    topic = f"lvgl/shared/media/{opaque_key('music_assistant:den')}/state"
    assert len(_published(mqtt_mock, topic)) == 1

    entity_reg.async_get_or_create(
        "media_player", "music_assistant", "attic", suggested_object_id="attic"
    )
    hass.states.async_set("media_player.attic", "idle", {"friendly_name": "Attic"})
    await hass.async_block_till_done()
    await _tick(hass)
    await _tick(hass)
    attic = f"lvgl/shared/media/{opaque_key('music_assistant:attic')}/state"
    assert _published(mqtt_mock, attic)
    assert len(_published(mqtt_mock, topic)) == 1


async def test_display_settings(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Brightness follows day and night; timers come from the panel's settings."""
    hass.states.async_set("sun.sun", "above_horizon")
    await _setup(hass, config_entry)
    topic = f"{PANEL}/state/display"
    assert _published(mqtt_mock, topic)[-1] == {
        "night": False,
        "brightness": 80,
        "auto": True,
        "saver": "auto",
        "idle_after_s": 120,
        "sleep_after_s": 0,
    }

    await _configure_panel(
        hass,
        config_entry,
        {
            "idle_seconds": 30,
            "sleep_seconds": 600,
            "brightness_day": 90,
            "brightness_night": 5,
        },
    )
    await _hello(hass)
    assert _published(mqtt_mock, topic)[-1] == {
        "night": False,
        "brightness": 90,
        "auto": True,
        "saver": "auto",
        "idle_after_s": 30,
        "sleep_after_s": 600,
    }

    hass.states.async_set("sun.sun", "below_horizon")
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, topic)[-1]["night"] is True
    assert _published(mqtt_mock, topic)[-1]["brightness"] == 5


async def test_panels_cannot_be_added_by_hand(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Adding a panel explains that panels appear when they connect."""
    await _setup(hass, config_entry)
    result = await hass.config_entries.subentries.async_init(
        (config_entry.entry_id, "panel"), context={"source": "user"}
    )
    assert result["type"] is FlowResultType.ABORT
    assert result["reason"] == "added_automatically"


async def test_removing_a_panel_entry_forgets_the_panel(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Deleting a panel's entry clears its topics; it comes back as new."""
    await _setup(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    hass.config_entries.async_remove_subentry(
        config_entry, _subentry(config_entry).subentry_id
    )
    await hass.async_block_till_done()
    assert "sim-0001" not in config_entry.runtime_data.panels
    assert _published(mqtt_mock, f"{PANEL}/config") == [None]

    await _hello(hass)
    assert "sim-0001" in config_entry.runtime_data.panels
    assert _subentry(config_entry).unique_id == "sim-0001"


async def test_settings_from_earlier_version_are_kept(
    hass: HomeAssistant, mqtt_mock
) -> None:
    """Panel settings stored in the options move into the panel's own entry."""
    entry = MockConfigEntry(
        domain="lvgl_panels",
        data={"base_topic": "lvgl"},
        options={"panels": {"sim-0001": {"climate": ["climate.a"]}}},
    )
    hass.states.async_set("climate.a", "heat", {"friendly_name": "A"})
    await _setup(hass, entry)
    assert dict(_subentry(entry).data) == {"climate": ["climate.a"]}
    zones = _published(mqtt_mock, f"{PANEL}/state/climate")[-1]["zones"]
    assert [zone["name"] for zone in zones] == ["A"]


async def _car_command(hass: HomeAssistant, mqtt_mock, action: str) -> dict:
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass, f"{PANEL}/cmd", json.dumps({"id": "c1", "page": "ev", "action": action})
    )
    await hass.async_block_till_done()
    return _published(mqtt_mock, f"{PANEL}/ack")[0]


async def test_car(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The car page is built from the entities chosen in the settings."""
    hass.states.async_set("sensor.car_soc", "64")
    hass.states.async_set("sensor.car_range", "212.4", {"unit_of_measurement": "km"})
    hass.states.async_set("sensor.car_status", "Charging")
    hass.states.async_set("binary_sensor.car_plug", "on")
    hass.states.async_set("binary_sensor.car_charging", "off")
    hass.states.async_set("sensor.car_power", "7.2", {"unit_of_measurement": "kW"})
    hass.states.async_set("number.car_limit", "80")
    hass.states.async_set("sensor.car_finish", "2026-12-05T07:30:00+00:00")
    hass.states.async_set("switch.car_charge", "off")
    await _setup(hass, config_entry)
    topic = "lvgl/shared/ev/state"
    assert not _published(mqtt_mock, topic)
    hello = json.dumps(HELLO | {"pages": ["ev"]})

    async_fire_mqtt_message(hass, f"{PANEL}/hello", hello)
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, topic)[-1] == {"available": False}

    result = await _options(hass, config_entry, "car")
    assert result["step_id"] == "car"
    result = await hass.config_entries.options.async_configure(
        result["flow_id"],
        {
            "soc": "sensor.car_soc",
            "range": "sensor.car_range",
            "status": "sensor.car_status",
            "plugged": "binary_sensor.car_plug",
            "charging": "binary_sensor.car_charging",
            "power": "sensor.car_power",
            "limit": "number.car_limit",
            "finish": "sensor.car_finish",
            "start": "switch.car_charge",
            "notify": False,
        },
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert config_entry.options["car"]["notify"] is False
    await hass.async_block_till_done()
    async_fire_mqtt_message(hass, f"{PANEL}/hello", hello)
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, topic)[-1] == {
        "available": True,
        "soc_pct": 64.0,
        "range": 212.4,
        "range_unit": "km",
        "status": "Charging",
        "plugged": True,
        "charging": False,
        "power_w": 7200,
        "limit_pct": 80.0,
        "finish_at": 1796455800,
        "finish_min": None,
        "can_start": True,
        "can_stop": True,
    }

    hass.states.async_set("sensor.car_finish", "45")
    hass.states.async_set("sensor.car_soc", "unavailable")
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, topic)[-1]
    assert state["finish_min"] == 45.0
    assert state["finish_at"] is None
    assert state["soc_pct"] is None

    turn_on = async_mock_service(hass, "homeassistant", "turn_on")
    turn_off = async_mock_service(hass, "homeassistant", "turn_off")
    assert (await _car_command(hass, mqtt_mock, "start"))["ok"]
    assert turn_on[0].data == {"entity_id": "switch.car_charge"}
    assert (await _car_command(hass, mqtt_mock, "stop"))["ok"]
    assert turn_off[0].data == {"entity_id": "switch.car_charge"}
    assert (await _car_command(hass, mqtt_mock, "fly"))["error"] == "unknown_action"


async def test_car_without_actions(hass: HomeAssistant, mqtt_mock) -> None:
    """Start and stop are refused when nothing was chosen for them."""
    hass.states.async_set("sensor.car_soc", "64")
    hass.states.async_set("button.car_stop", "unknown")
    hass.states.async_set("button.car_start", "unknown")
    entry = MockConfigEntry(
        domain="lvgl_panels",
        data={"base_topic": "lvgl"},
        options={"car": {"soc": "sensor.car_soc"}},
    )
    await _setup(hass, entry)
    assert (await _car_command(hass, mqtt_mock, "start"))["error"] == "not_configured"
    assert (await _car_command(hass, mqtt_mock, "stop"))["error"] == "not_configured"

    result = await _options(hass, entry, "car")
    await hass.config_entries.options.async_configure(
        result["flow_id"],
        {
            "soc": "sensor.car_soc",
            "start": "button.car_start",
            "stop": "button.car_stop",
        },
    )
    await hass.async_block_till_done()
    await _hello(hass)
    press = async_mock_service(hass, "button", "press")
    assert (await _car_command(hass, mqtt_mock, "stop"))["ok"]
    assert press[0].data == {"entity_id": "button.car_stop"}


async def test_energy_settings(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Sensors chosen for energy are used instead of the Energy dashboard."""
    hass.states.async_set("sensor.grid_w", "420", {"unit_of_measurement": "W"})
    hass.states.async_set("sensor.returned_w", "0.1", {"unit_of_measurement": "kW"})
    seen: list[list[str]] = []

    async def change(hass: HomeAssistant, statistic_ids: list[str]) -> float:
        seen.append(statistic_ids)
        return 3.0 if statistic_ids else 0.0

    with (
        patch.object(energy, "async_load_sources", AsyncMock()) as dashboard,
        patch.object(energy, "_async_change_today", change),
    ):
        await _setup(hass, config_entry)
        result = await _options(hass, config_entry, "energy")
        assert result["step_id"] == "energy"
        result = await hass.config_entries.options.async_configure(
            result["flow_id"],
            {
                # A meter with two tariffs, and returned power reported apart.
                "grid_import": ["sensor.tariff_1", "sensor.tariff_2"],
                "grid_power": ["sensor.grid_w"],
                "grid_power_export": ["sensor.returned_w"],
            },
        )
        assert result["type"] is FlowResultType.CREATE_ENTRY
        await hass.async_block_till_done()
        async_fire_mqtt_message(
            hass, f"{PANEL}/hello", json.dumps(HELLO | {"pages": ["energy"]})
        )
        await hass.async_block_till_done()
        await _tick(hass)

    dashboard.assert_not_called()
    assert ["sensor.tariff_1", "sensor.tariff_2"] in seen
    today = _published(mqtt_mock, "lvgl/shared/energy/today")[-1]
    assert today["import_kwh"] == 3.0
    assert today["has_solar"] is False
    assert _published(mqtt_mock, "lvgl/shared/energy/live")[-1]["grid_w"] == 320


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

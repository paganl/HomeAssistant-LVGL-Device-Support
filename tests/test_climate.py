"""Tests for the climate page: resolution, view model and commands."""

from __future__ import annotations

from datetime import timedelta
import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
)

from custom_components.lvgl_panels.const import DOMAIN, PANEL_LABEL
from custom_components.lvgl_panels.pages.climate import zone_key
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import (
    area_registry as ar,
    device_registry as dr,
    entity_registry as er,
)
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate"],
    "languages": ["en"],
}
STATE_TOPIC = "lvgl/panel/sim-0001/state/climate"
LIVING = "climate.living_room"
BEDROOM = "climate.bedroom"
ATTRS = {
    "friendly_name": "Living room",
    "current_temperature": 20.5,
    "temperature": 21.0,
    "min_temp": 7,
    "max_temp": 30,
    "target_temp_step": 0.5,
    "hvac_modes": ["off", "heat"],
    "hvac_action": "heating",
    "preset_mode": "home",
    "preset_modes": ["home", "away"],
    "current_humidity": 48,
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


async def _setup_panel(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    """Set up the hub with a panel in the living room and two thermostats."""
    area = ar.async_get(hass).async_create("Living room")
    entity_reg = er.async_get(hass)
    entity_reg.async_get_or_create(
        "climate", "test", "living", suggested_object_id="living_room"
    )
    entity_reg.async_update_entity(LIVING, area_id=area.id)
    entity_reg.async_get_or_create(
        "climate", "test", "bed", suggested_object_id="bedroom"
    )
    hass.states.async_set(LIVING, "heat", ATTRS)
    hass.states.async_set(BEDROOM, "off", {"friendly_name": "Bedroom"})

    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    device_reg = dr.async_get(hass)
    device = device_reg.async_get_device(identifiers={(DOMAIN, "sim-0001")})
    device_reg.async_update_device(device.id, area_id=area.id)
    await hass.async_block_till_done()
    await _tick(hass)


async def test_view_model_for_panel_area(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The panel gets the thermostat in its own area, without entity IDs."""
    await _setup_panel(hass, config_entry)

    payload = _published(mqtt_mock, STATE_TOPIC)[-1]
    assert payload["unit"] == hass.config.units.temperature_unit
    assert payload["zones"] == [
        {
            "key": zone_key(LIVING),
            "name": "Living room",
            "available": True,
            "current": 20.5,
            "target": 21.0,
            "min": 7,
            "max": 30,
            "step": 0.5,
            "mode": "heat",
            "modes": ["off", "heat"],
            "action": "heating",
            "preset": "home",
            "presets": ["home", "away"],
            "humidity": 48,
        }
    ]
    assert "climate." not in json.dumps(payload)
    retained = [
        call.args[3]
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == STATE_TOPIC
    ]
    assert all(retained)


async def test_labelled_zone_is_added(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A labelled thermostat from another room follows the panel's own room."""
    await _setup_panel(hass, config_entry)
    er.async_get(hass).async_update_entity(BEDROOM, labels={PANEL_LABEL})
    await hass.async_block_till_done()
    await _tick(hass)

    zones = _published(mqtt_mock, STATE_TOPIC)[-1]["zones"]
    assert [zone["key"] for zone in zones] == [zone_key(LIVING), zone_key(BEDROOM)]


async def test_changes_are_coalesced_and_deduplicated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Several changes give one publish; an unchanged model gives none."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(LIVING, "heat", ATTRS | {"temperature": 22.0})
    hass.states.async_set(LIVING, "heat", ATTRS | {"temperature": 22.5})
    await hass.async_block_till_done()
    await _tick(hass)
    published = _published(mqtt_mock, STATE_TOPIC)
    assert len(published) == 1
    assert published[0]["zones"][0]["target"] == 22.5

    mqtt_mock.async_publish.reset_mock()
    hass.states.async_set(LIVING, "heat", ATTRS | {"temperature": 22.5, "noise": 1})
    await hass.async_block_till_done()
    await _tick(hass)
    assert not _published(mqtt_mock, STATE_TOPIC)


async def test_unavailable_zone(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """An unavailable thermostat is flagged instead of dropped."""
    await _setup_panel(hass, config_entry)
    hass.states.async_set(LIVING, "unavailable", {"friendly_name": "Living room"})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, STATE_TOPIC)[-1]["zones"] == [
        {"key": zone_key(LIVING), "name": "Living room", "available": False}
    ]


async def _command(hass: HomeAssistant, mqtt_mock, **command) -> dict:
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass,
        "lvgl/panel/sim-0001/cmd",
        json.dumps({"id": "c1", "page": "climate", "key": zone_key(LIVING)} | command),
    )
    await hass.async_block_till_done()
    acks = _published(mqtt_mock, "lvgl/panel/sim-0001/ack")
    assert len(acks) == 1
    return acks[0]


async def test_commands_call_services(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Valid intents become service calls and are acknowledged."""
    await _setup_panel(hass, config_entry)
    set_temp = async_mock_service(hass, "climate", "set_temperature")
    set_mode = async_mock_service(hass, "climate", "set_hvac_mode")
    set_preset = async_mock_service(hass, "climate", "set_preset_mode")

    ack = await _command(hass, mqtt_mock, action="set_target", value=21.5)
    assert ack == {"id": "c1", "ok": True}
    assert set_temp[0].data == {"entity_id": LIVING, "temperature": 21.5}

    assert (await _command(hass, mqtt_mock, action="set_mode", value="off"))["ok"]
    assert set_mode[0].data == {"entity_id": LIVING, "hvac_mode": "off"}

    assert (await _command(hass, mqtt_mock, action="set_preset", value="away"))["ok"]
    assert set_preset[0].data == {"entity_id": LIVING, "preset_mode": "away"}


async def test_commands_are_validated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Intents outside the panel's zones or the entity's limits are refused."""
    await _setup_panel(hass, config_entry)
    calls = async_mock_service(hass, "climate", "set_temperature")

    cases = [
        (
            {"action": "set_target", "value": 21, "key": zone_key(BEDROOM)},
            "unknown_key",
        ),
        ({"action": "set_target", "value": 99}, "out_of_range"),
        ({"action": "set_target", "value": "warm"}, "invalid_value"),
        ({"action": "set_mode", "value": "cool"}, "invalid_value"),
        ({"action": "set_preset", "value": "party"}, "invalid_value"),
        ({"action": "explode"}, "unknown_action"),
        ({"action": "set_target", "value": 21, "page": "energy"}, "unknown_page"),
    ]
    for command, error in cases:
        ack = await _command(hass, mqtt_mock, **command)
        assert ack == {"id": "c1", "ok": False, "error": error}
    assert not calls

    hass.states.async_set(LIVING, "unavailable")
    ack = await _command(hass, mqtt_mock, action="set_target", value=21)
    assert ack["error"] == "unavailable"


async def test_failed_service_call_is_reported(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A service error reaches the panel as a failed ack."""
    await _setup_panel(hass, config_entry)

    async def fail(call) -> None:
        raise HomeAssistantError("boom")

    hass.services.async_register("climate", "set_temperature", fail)
    ack = await _command(hass, mqtt_mock, action="set_target", value=21)
    assert ack == {"id": "c1", "ok": False, "error": "failed", "message": "boom"}


async def test_malformed_and_unknown_commands_are_ignored(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Bad JSON and unknown panels get no ack."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/cmd", "not json")
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/cmd", "[1]")
    async_fire_mqtt_message(hass, "lvgl/panel/other/cmd", "{}")
    await hass.async_block_till_done()
    mqtt_mock.async_publish.assert_not_called()


async def test_panel_without_climate_page(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel that does not list the climate page gets no climate state."""
    config_entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(config_entry.entry_id)
    async_fire_mqtt_message(
        hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO | {"pages": ["music"]})
    )
    await hass.async_block_till_done()
    await _tick(hass)
    assert not _published(mqtt_mock, STATE_TOPIC)


async def test_remove_clears_climate_state(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Forgetting a panel clears its retained climate state."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    await config_entry.runtime_data.async_forget_panel("sim-0001")
    assert _published(mqtt_mock, STATE_TOPIC) == [None]
    await _tick(hass)

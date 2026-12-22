"""Tests for hub setup, panel registration and removal."""

from __future__ import annotations

import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)

from custom_components.lvgl_panels import async_remove_config_entry_device
from custom_components.lvgl_panels.const import DOMAIN
from homeassistant.config_entries import ConfigEntryState
from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr, entity_registry as er

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate", "music"],
    "languages": ["en", "nl"],
    "config_rev": None,
}


async def _setup(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()


async def _hello(hass: HomeAssistant, panel_id: str = "sim-0001", **changes) -> None:
    async_fire_mqtt_message(
        hass, f"lvgl/panel/{panel_id}/hello", json.dumps(HELLO | changes)
    )
    await hass.async_block_till_done()


async def test_setup_retries_without_mqtt(hass: HomeAssistant, config_entry) -> None:
    """Setup is retried while MQTT is not available."""
    config_entry.add_to_hass(hass)
    assert not await hass.config_entries.async_setup(config_entry.entry_id)
    assert config_entry.state is ConfigEntryState.SETUP_RETRY


async def test_setup_and_unload(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The entry loads and unloads cleanly."""
    await _setup(hass, config_entry)
    assert config_entry.state is ConfigEntryState.LOADED
    assert await hass.config_entries.async_unload(config_entry.entry_id)
    assert config_entry.state is ConfigEntryState.NOT_LOADED


async def test_hello_registers_panel(
    hass: HomeAssistant,
    mqtt_mock,
    config_entry,
    device_registry: dr.DeviceRegistry,
    entity_registry: er.EntityRegistry,
) -> None:
    """A hello creates a device, entities and a retained config."""
    await _setup(hass, config_entry)
    await _hello(hass)

    device = device_registry.async_get_device(identifiers={(DOMAIN, "sim-0001")})
    assert device is not None
    assert device.model == "simulator"
    assert device.sw_version == "0.0.1"

    entities = er.async_entries_for_device(entity_registry, device.id)
    assert {e.unique_id for e in entities} == {
        "sim-0001_online",
        "sim-0001_firmware",
        "sim-0001_notify",
        "sim-0001_screen",
        "sim-0001_automatic_brightness",
        "sim-0001_screen_saver",
    }

    topic, payload, qos, retain = mqtt_mock.async_publish.call_args.args
    config = json.loads(payload)
    assert topic == "lvgl/panel/sim-0001/config"
    assert retain is True
    assert qos == 1
    assert config["contract"] == 1
    assert config["language"] == "en"
    assert config["pages"] == ["climate", "music"]
    assert len(config["rev"]) == 8


async def test_hello_with_current_config_is_not_republished(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel that already holds the current config gets nothing."""
    await _setup(hass, config_entry)
    await _hello(hass)
    rev = json.loads(mqtt_mock.async_publish.call_args.args[1])["rev"]
    mqtt_mock.async_publish.reset_mock()

    await _hello(hass, config_rev=rev)
    mqtt_mock.async_publish.assert_not_called()


async def test_language_follows_home_assistant(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The panel gets Home Assistant's language when its firmware ships it."""
    hass.config.language = "nl"
    await _setup(hass, config_entry)
    await _hello(hass)
    assert json.loads(mqtt_mock.async_publish.call_args.args[1])["language"] == "nl"

    await _hello(hass, panel_id="sim-0002", languages=["de"])
    assert json.loads(mqtt_mock.async_publish.call_args.args[1])["language"] == "de"

    await _hello(hass, panel_id="sim-0003", languages=[])
    assert json.loads(mqtt_mock.async_publish.call_args.args[1])["language"] == "en"


async def test_unsupported_contract(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel with an unknown contract version is told so."""
    await _setup(hass, config_entry)
    await _hello(hass, contract=99)
    config = json.loads(mqtt_mock.async_publish.call_args.args[1])
    assert config == {"contract": 1, "error": "unsupported_contract"}


async def test_malformed_hello_is_ignored(
    hass: HomeAssistant, mqtt_mock, config_entry, device_registry: dr.DeviceRegistry
) -> None:
    """Bad JSON, missing fields and bad panel IDs create nothing."""
    await _setup(hass, config_entry)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", "not json")
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", '{"contract": 1}')
    async_fire_mqtt_message(hass, "lvgl/panel/bad id!/hello", json.dumps(HELLO))
    await hass.async_block_till_done()

    assert not dr.async_entries_for_config_entry(device_registry, config_entry.entry_id)
    mqtt_mock.async_publish.assert_not_called()


async def test_status_drives_online_sensor(
    hass: HomeAssistant, mqtt_mock, config_entry, entity_registry: er.EntityRegistry
) -> None:
    """The connectivity sensor follows the status topic."""
    await _setup(hass, config_entry)
    async_fire_mqtt_message(hass, "lvgl/panel/unknown/status", "online")
    await _hello(hass)

    entity_id = entity_registry.async_get_entity_id(
        "binary_sensor", DOMAIN, "sim-0001_online"
    )
    assert hass.states.get(entity_id).state == "on"

    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/status", "offline")
    await hass.async_block_till_done()
    assert hass.states.get(entity_id).state == "off"

    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/status", "online")
    await hass.async_block_till_done()
    assert hass.states.get(entity_id).state == "on"


async def test_second_hello_updates_firmware(
    hass: HomeAssistant, mqtt_mock, config_entry, entity_registry: er.EntityRegistry
) -> None:
    """A new hello from a known panel updates its entities."""
    await _setup(hass, config_entry)
    await _hello(hass)
    entity_id = entity_registry.async_get_entity_id(
        "sensor", DOMAIN, "sim-0001_firmware"
    )
    assert hass.states.get(entity_id).state == "0.0.1"

    await _hello(hass, fw="0.0.2")
    assert hass.states.get(entity_id).state == "0.0.2"


async def test_panels_are_restored(
    hass: HomeAssistant, mqtt_mock, config_entry, entity_registry: er.EntityRegistry
) -> None:
    """Known panels come back after a reload, offline until they report."""
    await _setup(hass, config_entry)
    await _hello(hass)
    await hass.config_entries.async_reload(config_entry.entry_id)
    await hass.async_block_till_done()

    assert "sim-0001" in config_entry.runtime_data.panels
    entity_id = entity_registry.async_get_entity_id(
        "binary_sensor", DOMAIN, "sim-0001_online"
    )
    assert hass.states.get(entity_id).state == "off"


async def test_remove_panel(
    hass: HomeAssistant,
    mqtt_mock,
    config_entry,
    device_registry: dr.DeviceRegistry,
) -> None:
    """Removing the device forgets the panel and clears its retained config."""
    await _setup(hass, config_entry)
    await _hello(hass)
    device = device_registry.async_get_device(identifiers={(DOMAIN, "sim-0001")})
    mqtt_mock.async_publish.reset_mock()

    device_registry.async_update_device(
        device.id, remove_config_entry_id=config_entry.entry_id
    )
    await hass.async_block_till_done()
    hub = config_entry.runtime_data

    assert await async_remove_config_entry_device(hass, config_entry, device)
    assert "sim-0001" not in hub.panels
    mqtt_mock.async_publish.assert_any_call("lvgl/panel/sim-0001/config", "", 1, True)
    calls = mqtt_mock.async_publish.call_count
    await hub.async_forget_panel("sim-0001")
    assert mqtt_mock.async_publish.call_count == calls

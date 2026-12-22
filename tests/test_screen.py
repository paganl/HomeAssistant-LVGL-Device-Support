"""Tests for the screen as set from Home Assistant."""

from __future__ import annotations

from datetime import timedelta
import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
)

from custom_components.lvgl_panels.const import DOMAIN
from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.util import dt as dt_util

PANEL_ID = "sim-0001"
PANEL = f"lvgl/panel/{PANEL_ID}"
DISPLAY = f"{PANEL}/state/display"
HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate"],
    "languages": ["en"],
}


async def _setup(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    hass.states.async_set("sun.sun", "above_horizon")
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    await _hello(hass)
    async_fire_mqtt_message(hass, f"{PANEL}/status", "online")
    await hass.async_block_till_done()


async def _hello(hass: HomeAssistant) -> None:
    async_fire_mqtt_message(hass, f"{PANEL}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1])
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic and call.args[1]
    ]


def _entity(hass: HomeAssistant, platform: str, key: str) -> str:
    entity_id = er.async_get(hass).async_get_entity_id(
        platform, DOMAIN, f"{PANEL_ID}_{key}"
    )
    assert entity_id is not None
    return entity_id


async def _call(hass: HomeAssistant, domain: str, service: str, **data) -> None:
    await hass.services.async_call(domain, service, data, blocking=True)
    await hass.async_block_till_done()


async def test_screen_turns_off_and_a_touch_turns_it_on(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Off is sent to the panel; the state is what the panel says."""
    await _setup(hass, config_entry)
    screen = _entity(hass, "light", "screen")
    assert hass.states.get(screen).state == "on"

    await _call(hass, "light", "turn_off", entity_id=screen)
    assert _published(mqtt_mock, f"{PANEL}/screen/set")[-1] == {"on": False}
    # Not off until the panel says so.
    assert hass.states.get(screen).state == "on"
    async_fire_mqtt_message(hass, f"{PANEL}/screen", '{"on":false}')
    await hass.async_block_till_done()
    assert hass.states.get(screen).state == "off"

    # Someone touches the panel.
    async_fire_mqtt_message(hass, f"{PANEL}/screen", '{"on":true}')
    await hass.async_block_till_done()
    assert hass.states.get(screen).state == "on"

    await _call(hass, "light", "turn_off", entity_id=screen)
    await _call(hass, "light", "turn_on", entity_id=screen)
    assert _published(mqtt_mock, f"{PANEL}/screen/set")[-1] == {"on": True}
    # Turning it on leaves the brightness automatic.
    assert config_entry.runtime_data.display_state(PANEL_ID)["auto"] is True

    for payload in ("", "nonsense", '{"on":"yes"}'):
        async_fire_mqtt_message(hass, f"{PANEL}/screen", payload)
    await hass.async_block_till_done()
    assert hass.states.get(screen).state == "on"


async def test_brightness_is_automatic_or_set_from_home_assistant(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A brightness set here holds through day and night until handed back."""
    await _setup(hass, config_entry)
    screen = _entity(hass, "light", "screen")
    automatic = _entity(hass, "switch", "automatic_brightness")
    assert hass.states.get(automatic).state == "on"
    assert hass.states.get(screen).attributes["brightness"] == 204  # 80 %

    await _call(hass, "light", "turn_on", entity_id=screen, brightness_pct=40)
    state = _published(mqtt_mock, DISPLAY)[-1]
    assert state["brightness"] == 40
    assert state["auto"] is False
    assert hass.states.get(automatic).state == "off"
    assert hass.states.get(screen).attributes["brightness"] == 102

    # Night falls: the level set here stays.
    hass.states.async_set("sun.sun", "below_horizon")
    await hass.async_block_till_done()
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=1))
    await hass.async_block_till_done()
    state = _published(mqtt_mock, DISPLAY)[-1]
    assert state["night"] is True
    assert state["brightness"] == 40

    # Handed back: the night level applies.
    await _call(hass, "switch", "turn_on", entity_id=automatic)
    state = _published(mqtt_mock, DISPLAY)[-1]
    assert state["brightness"] == 20
    assert state["auto"] is True

    # Switched off again: the level in force is held.
    await _call(hass, "switch", "turn_off", entity_id=automatic)
    state = _published(mqtt_mock, DISPLAY)[-1]
    assert state["brightness"] == 20
    assert state["auto"] is False


async def test_screen_saver_choice(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The idle screen chosen is sent to the panel."""
    await _setup(hass, config_entry)
    saver = _entity(hass, "select", "screen_saver")
    assert hass.states.get(saver).state == "auto"
    assert hass.states.get(saver).attributes["options"] == [
        "auto",
        "clock",
        "ring",
        "none",
    ]
    await _call(hass, "select", "select_option", entity_id=saver, option="ring")
    assert _published(mqtt_mock, DISPLAY)[-1]["saver"] == "ring"
    assert hass.states.get(saver).state == "ring"


async def test_choices_are_kept(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """What was set outlives the panel restarting and the integration reloading."""
    await _setup(hass, config_entry)
    hub = config_entry.runtime_data
    await hub.async_set_brightness(PANEL_ID, 35)
    await hub.async_set_saver(PANEL_ID, "clock")

    await _hello(hass)
    assert hub.panels[PANEL_ID].brightness == 35

    await hub.async_stop()
    await hass.config_entries.async_reload(config_entry.entry_id)
    await hass.async_block_till_done()
    panel = config_entry.runtime_data.panels[PANEL_ID]
    assert panel.brightness == 35
    assert panel.saver == "clock"


async def test_controls_need_the_panel_online(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel that is offline cannot be set."""
    await _setup(hass, config_entry)
    async_fire_mqtt_message(hass, f"{PANEL}/status", "offline")
    await hass.async_block_till_done()
    for platform, key in (
        ("light", "screen"),
        ("switch", "automatic_brightness"),
        ("select", "screen_saver"),
    ):
        assert hass.states.get(_entity(hass, platform, key)).state == "unavailable"


async def test_panel_is_told_its_name_and_the_hub_version(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The config carries the panel's name and the integration's version."""
    await _setup(hass, config_entry)
    registry = dr.async_get(hass)
    device = registry.async_get_device(identifiers={(DOMAIN, PANEL_ID)})
    registry.async_update_device(device.id, name_by_user="Living room")
    await hass.async_block_till_done()
    hub = config_entry.runtime_data
    config = hub.build_config(hub.panels[PANEL_ID])
    assert config["name"] == "Living room"
    # And the integration's version, to show beside its own.
    assert config["hub_version"] == hub.updater.version

"""Tests for notifications: notify entities, the action and the car's alerts."""

from __future__ import annotations

from datetime import timedelta
import json

import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
)

from custom_components.lvgl_panels.const import DOMAIN
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ServiceValidationError
from homeassistant.helpers import device_registry as dr
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["ev"],
    "languages": ["en"],
}
NOTIFY = "lvgl/panel/sim-0001/notify"
OTHER = "lvgl/panel/sim-0002/notify"
CAR = {
    "soc": "sensor.car_soc",
    "limit": "number.car_limit",
    "plugged": "binary_sensor.car_plug",
    "charging": "binary_sensor.car_charging",
}


async def _tick(hass: HomeAssistant) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=1))
    await hass.async_block_till_done()


def _sent(mqtt_mock, topic: str) -> list[dict]:
    """Return the notifications sent on a topic; none may be retained."""
    calls = [
        call for call in mqtt_mock.async_publish.call_args_list if call.args[0] == topic
    ]
    assert all(call.args[3] is False for call in calls)
    return [json.loads(call.args[1]) for call in calls]


async def _setup(
    hass: HomeAssistant, entry: MockConfigEntry, panels: tuple[str, ...] = ("sim-0001",)
) -> None:
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    for panel_id in panels:
        async_fire_mqtt_message(hass, f"lvgl/panel/{panel_id}/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)


async def test_notify_entities(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Each panel has a notify entity, and one entity reaches every panel."""
    await _setup(hass, config_entry, ("sim-0001", "sim-0002"))

    await hass.services.async_call(
        "notify",
        "send_message",
        {
            "entity_id": "notify.panel_sim_0001",
            "message": "Dinner is ready",
            "title": "Kitchen",
        },
        blocking=True,
    )
    assert _sent(mqtt_mock, NOTIFY) == [
        {
            "id": "n1",
            "level": "info",
            "wake": True,
            "message": "Dinner is ready",
            "title": "Kitchen",
        }
    ]
    assert not _sent(mqtt_mock, OTHER)

    await hass.services.async_call(
        "notify",
        "send_message",
        {"entity_id": "notify.all_panels", "message": "Bins out tonight"},
        blocking=True,
    )
    expected = {
        "id": "n2",
        "level": "info",
        "wake": True,
        "message": "Bins out tonight",
    }
    assert _sent(mqtt_mock, NOTIFY)[-1] == expected
    assert _sent(mqtt_mock, OTHER) == [expected]


async def test_action(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The action sets a level and can target panels by device."""
    await _setup(hass, config_entry, ("sim-0001", "sim-0002"))
    device = dr.async_get(hass).async_get_device(identifiers={(DOMAIN, "sim-0002")})

    await hass.services.async_call(
        DOMAIN,
        "send_notification",
        {"message": "Water leak", "level": "alert", "device_id": device.id},
        blocking=True,
    )
    assert _sent(mqtt_mock, OTHER) == [
        {"id": "n1", "level": "alert", "wake": True, "message": "Water leak"}
    ]
    assert not _sent(mqtt_mock, NOTIFY)

    await hass.services.async_call(
        DOMAIN, "send_notification", {"message": "Hello"}, blocking=True
    )
    assert len(_sent(mqtt_mock, NOTIFY)) == 1
    assert len(_sent(mqtt_mock, OTHER)) == 2

    with pytest.raises(ServiceValidationError):
        await hass.services.async_call(
            DOMAIN,
            "send_notification",
            {"message": "Hello", "device_id": "not-a-device"},
            blocking=True,
        )


async def test_action_needs_the_hub(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The action fails clearly while the integration is not loaded."""
    await _setup(hass, config_entry)
    assert await hass.config_entries.async_unload(config_entry.entry_id)
    with pytest.raises(ServiceValidationError):
        await hass.services.async_call(
            DOMAIN, "send_notification", {"message": "Hello"}, blocking=True
        )


async def test_only_alerts_wake_at_night(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """At night an alert wakes a sleeping screen; other levels do not."""
    hass.states.async_set("sun.sun", "below_horizon")
    await _setup(hass, config_entry)
    for level in ("info", "warning", "alert"):
        await hass.services.async_call(
            DOMAIN,
            "send_notification",
            {"message": "Hello", "level": level},
            blocking=True,
        )
    assert [n["wake"] for n in _sent(mqtt_mock, NOTIFY)] == [False, False, True]


async def _car(hass: HomeAssistant, **states: str) -> None:
    for role, state in states.items():
        hass.states.async_set(CAR[role], state)
    await hass.async_block_till_done()
    await _tick(hass)


async def test_car_alerts(hass: HomeAssistant, mqtt_mock) -> None:
    """Plugging in and charging starting, finishing and stopping are reported."""
    entry = MockConfigEntry(
        domain=DOMAIN, data={"base_topic": "lvgl"}, options={"car": CAR}
    )
    await _car(hass, soc="50", limit="80", plugged="off", charging="off")
    await _setup(hass, entry)
    assert not _sent(mqtt_mock, NOTIFY)

    await _car(hass, plugged="on")
    await _car(hass, charging="on")
    await _car(hass, soc="60")
    await _car(hass, charging="off")
    await _car(hass, charging="on")
    await _car(hass, soc="unavailable")
    await _car(hass, soc="80")
    await _car(hass, charging="off")
    assert [(n["code"], n["level"]) for n in _sent(mqtt_mock, NOTIFY)] == [
        ("car_plugged_in", "info"),
        ("car_charging_started", "info"),
        ("car_charging_stopped", "warning"),
        ("car_charging_started", "info"),
        ("car_charging_finished", "info"),
    ]
    assert "message" not in _sent(mqtt_mock, NOTIFY)[0]


async def test_car_alerts_follow_the_status(hass: HomeAssistant, mqtt_mock) -> None:
    """Without a charging sensor the status text is used; a full battery is finished."""
    entry = MockConfigEntry(
        domain=DOMAIN,
        data={"base_topic": "lvgl"},
        options={"car": {"status": "sensor.car_status", "soc": "sensor.car_soc"}},
    )
    hass.states.async_set("sensor.car_status", "Idle")
    hass.states.async_set("sensor.car_soc", "99")
    await _setup(hass, entry)
    for status in ("Charging", "Idle"):
        hass.states.async_set("sensor.car_status", status)
        await hass.async_block_till_done()
        await _tick(hass)
    assert [n["code"] for n in _sent(mqtt_mock, NOTIFY)] == [
        "car_charging_started",
        "car_charging_finished",
    ]


async def test_car_alerts_can_be_turned_off(hass: HomeAssistant, mqtt_mock) -> None:
    """The car's alerts are a setting."""
    entry = MockConfigEntry(
        domain=DOMAIN,
        data={"base_topic": "lvgl"},
        options={"car": CAR | {"notify": False}},
    )
    await _car(hass, soc="50", limit="80", plugged="off", charging="off")
    await _setup(hass, entry)
    await _car(hass, plugged="on", charging="on")
    assert not _sent(mqtt_mock, NOTIFY)

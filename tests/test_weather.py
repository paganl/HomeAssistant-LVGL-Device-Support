"""Tests for the shared weather: resolution, view model and refresh."""

from __future__ import annotations

from datetime import timedelta
import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
)

from custom_components.lvgl_panels.const import PANEL_LABEL
from homeassistant.core import HomeAssistant, ServiceCall, SupportsResponse
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate"],
    "languages": ["en"],
}
TOPIC = "lvgl/shared/weather"
HOME = "weather.home"
OTHER = "weather.other"
ATTRS = {
    "friendly_name": "Home",
    "temperature": 11.5,
    "temperature_unit": "°C",
    "supported_features": 3,
}


async def _tick(hass: HomeAssistant, seconds: int = 1) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=seconds))
    await hass.async_block_till_done()


def _published(mqtt_mock) -> list:
    return [
        json.loads(call.args[1])
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == TOPIC
    ]


def _add_forecasts(hass: HomeAssistant, fail: bool = False) -> list[ServiceCall]:
    """Register a weather.get_forecasts action with hourly and daily data."""
    calls: list[ServiceCall] = []
    hour = dt_util.utcnow().replace(minute=0, second=0, microsecond=0)

    async def get_forecasts(call: ServiceCall) -> dict:
        calls.append(call)
        if fail:
            raise HomeAssistantError("boom")
        entity_id = call.data["entity_id"]
        if call.data["type"] == "daily":
            return {entity_id: {"forecast": [{"temperature": 14, "templow": 6}]}}
        hours = [
            {
                "datetime": (hour + timedelta(hours=offset)).isoformat(),
                "precipitation": amount,
                "precipitation_probability": chance,
                "temperature": 10 + offset,
            }
            for offset, amount, chance in (
                (-1, 9.0, 90),
                (0, 0.0, 10),
                (1, 0.4, 40),
                (2, 2.5, 80),
                (3, None, None),
                (4, 1.0, 50),
            )
        ]
        return {entity_id: {"forecast": [*hours, "junk", {"datetime": "nonsense"}]}}

    hass.services.async_register(
        "weather",
        "get_forecasts",
        get_forecasts,
        supports_response=SupportsResponse.ONLY,
    )
    return calls


async def _setup(
    hass: HomeAssistant, entry: MockConfigEntry, options: dict | None = None
) -> None:
    entity_reg = er.async_get(hass)
    for name in ("home", "other"):
        entity_reg.async_get_or_create(
            "weather", "test", name, suggested_object_id=name
        )
    hass.states.async_set(HOME, "rainy", ATTRS)
    hass.states.async_set(OTHER, "sunny", ATTRS | {"temperature": 30})
    hass.states.async_set("sun.sun", "above_horizon")
    entry.add_to_hass(hass)
    if options:
        hass.config_entries.async_update_entry(entry, options=options)
    assert await hass.config_entries.async_setup(entry.entry_id)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)


async def test_weather_view_model(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Conditions, today's range and the next four hours of rain are published."""
    _add_forecasts(hass)
    await _setup(hass, config_entry)

    weather = _published(mqtt_mock)[-1]
    rain = weather.pop("rain_next_hours")
    assert weather == {
        "available": True,
        "condition": "rainy",
        "is_day": True,
        "temp": 11.5,
        "unit": "°C",
        "high": 14,
        "low": 6,
    }
    assert [(hour["mm"], hour["probability"]) for hour in rain] == [
        (0.0, 10),
        (0.4, 40),
        (2.5, 80),
        (0, None),
    ]
    assert rain[1]["at"] - rain[0]["at"] == 3600
    assert [hour["temp"] for hour in rain] == [10, 11, 12, 13]
    assert "weather." not in json.dumps(weather)


async def test_changes_and_night(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A new condition or sunset is published; unchanged weather is not."""
    _add_forecasts(hass)
    await _setup(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(HOME, "cloudy", ATTRS)
    hass.states.async_set("sun.sun", "below_horizon")
    await hass.async_block_till_done()
    await _tick(hass)
    published = _published(mqtt_mock)
    assert len(published) == 1
    assert published[0]["condition"] == "cloudy"
    assert published[0]["is_day"] is False

    mqtt_mock.async_publish.reset_mock()
    hass.states.async_set(HOME, "cloudy", ATTRS | {"wind_speed": 3})
    await hass.async_block_till_done()
    await _tick(hass)
    assert not _published(mqtt_mock)


async def test_labelled_entity_wins(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A weather entity with the panel label replaces the default choice."""
    _add_forecasts(hass)
    await _setup(hass, config_entry)
    assert _published(mqtt_mock)[-1]["condition"] == "rainy"

    er.async_get(hass).async_update_entity(OTHER, labels={PANEL_LABEL})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock)[-1]["condition"] == "sunny"

    hass.states.async_set(OTHER, "fog", ATTRS)
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock)[-1]["condition"] == "fog"


async def test_forecast_is_refreshed(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The forecast is fetched again on a timer."""
    calls = _add_forecasts(hass)
    await _setup(hass, config_entry)
    count = len(calls)
    await _tick(hass, seconds=11 * 60)
    assert len(calls) > count


async def test_without_forecast_support(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Entities without forecasts, or failing ones, still give conditions."""
    calls = _add_forecasts(hass, fail=True)
    await _setup(hass, config_entry)
    weather = _published(mqtt_mock)[-1]
    assert weather["condition"] == "rainy"
    assert weather["rain_next_hours"] == []
    assert weather["high"] is None
    assert calls

    calls.clear()
    hass.states.async_set(HOME, "sunny", ATTRS | {"supported_features": 0})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock)[-1]["condition"] == "sunny"
    assert not calls


async def test_unavailable_and_missing(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """No weather entity, or an unavailable one, is reported as such."""
    hass.states.async_set("sun.sun", "above_horizon")
    config_entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(config_entry.entry_id)
    await _tick(hass)
    assert not _published(mqtt_mock)

    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock)[-1] == {"available": False}

    er.async_get(hass).async_get_or_create(
        "weather", "test", "home", suggested_object_id="home"
    )
    hass.states.async_set(HOME, "unavailable")
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock)[-1] == {"available": False}


RAIN = "sensor.rain"


def _rain_text(codes: list[int]) -> str:
    """Buienradar's rain text: a code and a time for every five minutes."""
    start = dt_util.now().replace(second=0, microsecond=0)
    start -= timedelta(minutes=start.minute % 5)
    return " ".join(
        f"{code:03d}|{(start + timedelta(minutes=5 * step)).strftime('%H:%M')}"
        for step, code in enumerate(codes)
    )


async def test_rain_sensor(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A rain sensor in Buienradar's format takes the place of the hourly forecast."""
    calls = _add_forecasts(hass)
    codes = [0, 0, 77, 0, 0, 0] + [0] * 6 + [109, 0, 0, 0, 0, 0] + [0] * 5 + [141]
    hass.states.async_set(RAIN, "ok", {"data": _rain_text(codes)})
    await _setup(hass, config_entry, {"rain_entity": RAIN})

    rain = _published(mqtt_mock)[-1]["rain_next_hours"]
    assert [period["mm"] for period in rain] == [0.1, 0, 1.0, 10.0]
    assert all(
        period["probability"] is None and period["temp"] is None for period in rain
    )
    assert [
        later["at"] - earlier["at"]
        for earlier, later in zip(rain, rain[1:], strict=False)
    ] == [
        1800,
        1800,
        1800,
    ]
    assert abs(rain[0]["at"] - dt_util.utcnow().timestamp()) < 600
    assert not [call for call in calls if call.data["type"] == "hourly"]

    # The sensor is watched: new data is published.
    hass.states.async_set(RAIN, "ok", {"data": _rain_text([141] * 24)})
    await hass.async_block_till_done()
    await _tick(hass)
    rain = _published(mqtt_mock)[-1]["rain_next_hours"]
    assert [period["mm"] for period in rain] == [10.0] * 4

    # Without usable data the weather entity's hourly forecast is used.
    hass.states.async_set(RAIN, "ok", {"data": "nonsense 12|ab:cd 000|99:00"})
    await hass.async_block_till_done()
    await _tick(hass)
    rain = _published(mqtt_mock)[-1]["rain_next_hours"]
    assert [period["probability"] for period in rain] == [10, 40, 80, None]

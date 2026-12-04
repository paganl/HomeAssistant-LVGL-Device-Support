"""Weather for the status bar and idle screen: conditions and rain forecast."""

from __future__ import annotations

from datetime import datetime, timedelta
import logging
from typing import Any

import voluptuous as vol

from homeassistant.components.weather import (
    ATTR_WEATHER_TEMPERATURE,
    ATTR_WEATHER_TEMPERATURE_UNIT,
    DOMAIN as WEATHER_DOMAIN,
    SERVICE_GET_FORECASTS,
    WeatherEntityFeature,
)
from homeassistant.const import (
    ATTR_ENTITY_ID,
    ATTR_SUPPORTED_FEATURES,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.util import dt as dt_util

from ..const import PANEL_LABEL, WEATHER_RAIN_HOURS

_LOGGER = logging.getLogger(__name__)

SUN_ENTITY = "sun.sun"
STATE_BELOW_HORIZON = "below_horizon"


def resolve(hass: HomeAssistant, configured: str | None = None) -> str | None:
    """Return the weather entity panels show.

    The entity chosen in the integration's settings wins, then a weather
    entity carrying the panel label; otherwise the first enabled weather
    entity is used.
    """
    if configured:
        return configured
    entity_reg = er.async_get(hass)
    labelled = sorted(
        entry.entity_id
        for entry in er.async_entries_for_label(entity_reg, PANEL_LABEL)
        if entry.domain == WEATHER_DOMAIN and entry.disabled_by is None
    )
    if labelled:
        return labelled[0]
    candidates = sorted(
        entry.entity_id
        for entry in entity_reg.entities.values()
        if entry.domain == WEATHER_DOMAIN and entry.disabled_by is None
    )
    return candidates[0] if candidates else None


async def _async_forecast(
    hass: HomeAssistant, entity_id: str, kind: str
) -> list[dict[str, Any]]:
    """Fetch one forecast type; an empty list if it cannot be read."""
    try:
        response = await hass.services.async_call(
            WEATHER_DOMAIN,
            SERVICE_GET_FORECASTS,
            {ATTR_ENTITY_ID: entity_id, "type": kind},
            blocking=True,
            return_response=True,
        )
    except (HomeAssistantError, vol.Invalid) as err:
        _LOGGER.debug("No %s forecast from %s: %s", kind, entity_id, err)
        return []
    forecast = ((response or {}).get(entity_id) or {}).get("forecast")
    return [item for item in forecast or [] if isinstance(item, dict)]


def _rain_hours(forecast: list[dict[str, Any]], now: datetime) -> list[dict[str, Any]]:
    """Return the next hours of rain, starting with the current hour."""
    start = now.replace(minute=0, second=0, microsecond=0)
    hours: list[dict[str, Any]] = []
    for item in forecast:
        when = dt_util.parse_datetime(str(item.get("datetime")))
        if when is None or dt_util.as_utc(when) < start:
            continue
        hours.append(
            {
                "at": int(when.timestamp()),
                "mm": item.get("precipitation") or 0,
                "probability": item.get("precipitation_probability"),
                "temp": item.get("temperature"),
            }
        )
        if len(hours) == WEATHER_RAIN_HOURS:
            break
    return hours


async def async_build(hass: HomeAssistant, entity_id: str | None) -> dict[str, Any]:
    """Build the shared weather view model."""
    state = hass.states.get(entity_id) if entity_id else None
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return {"available": False}
    assert entity_id is not None
    features = state.attributes.get(ATTR_SUPPORTED_FEATURES) or 0
    now = dt_util.utcnow()

    high = low = None
    if features & WeatherEntityFeature.FORECAST_DAILY:
        daily = await _async_forecast(hass, entity_id, "daily")
        if daily:
            high, low = daily[0].get("temperature"), daily[0].get("templow")
    rain: list[dict[str, Any]] = []
    if features & WeatherEntityFeature.FORECAST_HOURLY:
        rain = _rain_hours(await _async_forecast(hass, entity_id, "hourly"), now)

    sun = hass.states.get(SUN_ENTITY)
    return {
        "available": True,
        "condition": state.state,
        "is_day": sun is None or sun.state != STATE_BELOW_HORIZON,
        "temp": state.attributes.get(ATTR_WEATHER_TEMPERATURE),
        "unit": state.attributes.get(ATTR_WEATHER_TEMPERATURE_UNIT),
        "high": high,
        "low": low,
        "rain_next_hours": rain,
    }


REFRESH_INTERVAL = timedelta(minutes=10)

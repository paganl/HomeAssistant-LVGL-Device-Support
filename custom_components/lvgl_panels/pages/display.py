"""Display behaviour for one panel: brightness and timers, by day and night."""

from __future__ import annotations

from typing import Any

from homeassistant.core import HomeAssistant

from ..const import (
    CONF_BRIGHTNESS_DAY,
    CONF_BRIGHTNESS_NIGHT,
    CONF_IDLE_SECONDS,
    CONF_SLEEP_SECONDS,
    DEFAULT_BRIGHTNESS_DAY,
    DEFAULT_BRIGHTNESS_NIGHT,
    DEFAULT_IDLE_SECONDS,
    DEFAULT_SLEEP_SECONDS,
)

SUN_ENTITY = "sun.sun"
STATE_BELOW_HORIZON = "below_horizon"


def build(hass: HomeAssistant, settings: dict[str, Any]) -> dict[str, Any]:
    """Build the display view model from the panel's settings and the sun."""
    sun = hass.states.get(SUN_ENTITY)
    night = sun is not None and sun.state == STATE_BELOW_HORIZON
    brightness = (
        settings.get(CONF_BRIGHTNESS_NIGHT, DEFAULT_BRIGHTNESS_NIGHT)
        if night
        else settings.get(CONF_BRIGHTNESS_DAY, DEFAULT_BRIGHTNESS_DAY)
    )
    return {
        "night": night,
        "brightness": int(brightness),
        # Seconds without touch before the idle screen; 0 keeps the pages up.
        "idle_after_s": int(settings.get(CONF_IDLE_SECONDS, DEFAULT_IDLE_SECONDS)),
        # Seconds on the idle screen before the screen turns off; 0 never.
        "sleep_after_s": int(settings.get(CONF_SLEEP_SECONDS, DEFAULT_SLEEP_SECONDS)),
    }

"""The car page: charge level, range, charging status, and start and stop.

The car's entities are chosen in the integration's settings, one per value.
"""

from __future__ import annotations

from typing import Any

from homeassistant.const import ATTR_UNIT_OF_MEASUREMENT, UnitOfPower
from homeassistant.core import HomeAssistant, split_entity_id
from homeassistant.util import dt as dt_util
from homeassistant.util.unit_conversion import PowerConverter

from ..const import CAR_ACTION_ROLES, CAR_SENSOR_ROLES
from .common import (
    TOGGLE_DOMAINS,
    CommandError,
    async_trigger,
    number_value,
    state_value,
)

TRUE_STATES = {"on", "true", "yes", "connected", "plugged", "plugged_in", "charging"}


def tracked_entities(config: dict[str, str]) -> list[str]:
    """Return the entities whose changes should republish the page."""
    return sorted({config[role] for role in CAR_SENSOR_ROLES if config.get(role)})


def _flag(value: str | None) -> bool | None:
    return value.casefold() in TRUE_STATES if value is not None else None


def _stop_entity(config: dict[str, str]) -> tuple[str | None, bool]:
    """Return the entity that stops charging, and whether to turn it on.

    Without a stop entity, a start entity that is a switch is turned off.
    """
    if config.get("stop"):
        return config["stop"], True
    start = config.get("start")
    if start and split_entity_id(start)[0] in TOGGLE_DOMAINS:
        return start, False
    return None, True


def build(hass: HomeAssistant, config: dict[str, str]) -> dict[str, Any]:
    """Build the car view model."""
    if not tracked_entities(config):
        return {"available": False}

    power = None
    if (power_state := hass.states.get(config.get("power", ""))) is not None:
        power = number_value(state_value(hass, config["power"]))
        unit = power_state.attributes.get(ATTR_UNIT_OF_MEASUREMENT)
        if power is not None and unit in PowerConverter.VALID_UNITS:
            power = round(PowerConverter.convert(power, unit, UnitOfPower.WATT))

    range_state = hass.states.get(config.get("range", ""))
    finish = state_value(hass, config.get("finish"))
    finish_at = dt_util.parse_datetime(finish) if finish else None
    return {
        "available": True,
        "soc_pct": number_value(state_value(hass, config.get("soc"))),
        "range": number_value(state_value(hass, config.get("range"))),
        "range_unit": (
            range_state.attributes.get(ATTR_UNIT_OF_MEASUREMENT)
            if range_state
            else None
        ),
        "status": state_value(hass, config.get("status")),
        "plugged": _flag(state_value(hass, config.get("plugged"))),
        "charging": _flag(state_value(hass, config.get("charging"))),
        "power_w": power,
        "limit_pct": number_value(state_value(hass, config.get("limit"))),
        # A timestamp becomes the time charging ends; a number is minutes left.
        "finish_at": int(finish_at.timestamp()) if finish_at else None,
        "finish_min": number_value(finish) if finish_at is None else None,
        "can_start": bool(config.get("start")),
        "can_stop": _stop_entity(config)[0] is not None,
    }


async def async_handle_command(
    hass: HomeAssistant, config: dict[str, str], command: dict[str, Any]
) -> None:
    """Start or stop charging."""
    action = command.get("action")
    if action not in CAR_ACTION_ROLES:
        raise CommandError("unknown_action")
    if action == "start":
        entity_id, on = config.get("start"), True
    else:
        entity_id, on = _stop_entity(config)
    if not entity_id:
        raise CommandError("not_configured")
    await async_trigger(hass, entity_id, on)

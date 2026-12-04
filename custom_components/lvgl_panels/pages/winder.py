"""The watch winder page: status, turn counts and start and stop.

The winder's entities are chosen in the integration's settings, one per
value, because nothing about a winder can be discovered automatically.
"""

from __future__ import annotations

from typing import Any

from homeassistant.const import (
    ATTR_ENTITY_ID,
    SERVICE_TURN_ON,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import (
    DOMAIN as HOMEASSISTANT_DOMAIN,
    HomeAssistant,
    split_entity_id,
)

from ..const import WINDER_ACTION_ROLES, WINDER_SENSOR_ROLES
from .common import CommandError

NUMBER_ROLES = (
    "turns_today",
    "turns_target",
    "turns_cw",
    "turns_ccw",
    "cycle_turns",
    "cycle_target",
    "next_cycle",
    "interval",
)
RUNNING_STATES = {"winding", "running", "active", "on"}
PRESS_DOMAINS = {"button", "input_button"}


def tracked_entities(config: dict[str, str]) -> list[str]:
    """Return the entities whose changes should republish the page."""
    return sorted({config[role] for role in WINDER_SENSOR_ROLES if config.get(role)})


def _value(hass: HomeAssistant, entity_id: str | None) -> str | None:
    state = hass.states.get(entity_id) if entity_id else None
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return None
    return state.state


def _number(value: str | None) -> float | None:
    try:
        return round(float(value), 1) if value is not None else None
    except ValueError:
        return None


def _clock(value: str | None) -> str | None:
    """Shorten a time such as 06:00:00 to 06:00."""
    if value is None:
        return None
    parts = value.split(":")
    return f"{parts[0]}:{parts[1]}" if len(parts) >= 2 else value


def build(hass: HomeAssistant, config: dict[str, str]) -> dict[str, Any]:
    """Build the watch winder view model."""
    if not tracked_entities(config):
        return {"available": False}
    status = _value(hass, config.get("status"))
    model: dict[str, Any] = {
        "available": True,
        "status": status,
        "running": status is not None and status.casefold() in RUNNING_STATES,
        "can_start": bool(config.get("start")),
        "can_stop": bool(config.get("stop")),
        "schedule_start": _clock(_value(hass, config.get("schedule_start"))),
        "schedule_end": _clock(_value(hass, config.get("schedule_end"))),
    }
    for role in NUMBER_ROLES:
        model[role] = _number(_value(hass, config.get(role)))
    return model


async def async_handle_command(
    hass: HomeAssistant, config: dict[str, str], command: dict[str, Any]
) -> None:
    """Start or stop a winding cycle."""
    action = command.get("action")
    if action not in WINDER_ACTION_ROLES:
        raise CommandError("unknown_action")
    entity_id = config.get(action)
    if not entity_id:
        raise CommandError("not_configured")
    if _value(hass, entity_id) is None and hass.states.get(entity_id) is None:
        raise CommandError("unavailable")
    domain = split_entity_id(entity_id)[0]
    if domain in PRESS_DOMAINS:
        await hass.services.async_call(
            domain, "press", {ATTR_ENTITY_ID: entity_id}, blocking=True
        )
    else:
        await hass.services.async_call(
            HOMEASSISTANT_DOMAIN,
            SERVICE_TURN_ON,
            {ATTR_ENTITY_ID: entity_id},
            blocking=True,
        )

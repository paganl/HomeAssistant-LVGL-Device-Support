"""The watch winder page: status, turn counts and start and stop.

The winder's entities are chosen in the integration's settings, one per
value, because nothing about a winder can be discovered automatically.
"""

from __future__ import annotations

from typing import Any

from homeassistant.core import HomeAssistant

from ..const import WINDER_ACTION_ROLES, WINDER_SENSOR_ROLES
from .common import CommandError, async_trigger, number_value, state_value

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


def tracked_entities(config: dict[str, str]) -> list[str]:
    """Return the entities whose changes should republish the page."""
    return sorted({config[role] for role in WINDER_SENSOR_ROLES if config.get(role)})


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
    status = state_value(hass, config.get("status"))
    model: dict[str, Any] = {
        "available": True,
        "status": status,
        "running": status is not None and status.casefold() in RUNNING_STATES,
        "can_start": bool(config.get("start")),
        "can_stop": bool(config.get("stop")),
        "schedule_start": _clock(state_value(hass, config.get("schedule_start"))),
        "schedule_end": _clock(state_value(hass, config.get("schedule_end"))),
    }
    for role in NUMBER_ROLES:
        model[role] = number_value(state_value(hass, config.get(role)))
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
    await async_trigger(hass, entity_id)

"""Notifications: short messages shown on panels, and the car's own alerts."""

from __future__ import annotations

from typing import Any

LEVEL_INFO = "info"
LEVEL_WARNING = "warning"
LEVEL_ALERT = "alert"
LEVELS = (LEVEL_INFO, LEVEL_WARNING, LEVEL_ALERT)

MAX_TITLE = 60
MAX_MESSAGE = 240

# Codes the panel translates itself, so each panel shows its own language.
CAR_PLUGGED_IN = "car_plugged_in"
CAR_CHARGING_STARTED = "car_charging_started"
CAR_CHARGING_FINISHED = "car_charging_finished"
CAR_CHARGING_STOPPED = "car_charging_stopped"


def build(
    notification_id: str,
    level: str,
    wake: bool,
    *,
    message: str | None = None,
    title: str | None = None,
    code: str | None = None,
) -> dict[str, Any]:
    """Build one notification for a panel.

    A notification carries either text, or a code the panel translates.
    """
    payload: dict[str, Any] = {"id": notification_id, "level": level, "wake": wake}
    if code is not None:
        payload["code"] = code
    if message:
        payload["message"] = message[:MAX_MESSAGE]
    if title:
        payload["title"] = title[:MAX_TITLE]
    return payload


def _charging(model: dict[str, Any]) -> bool | None:
    """Return whether the car is charging, from its flag or else its status."""
    if model.get("charging") is not None:
        return model["charging"]
    if status := model.get("status"):
        return status.casefold() == "charging"
    return None


def car_events(
    before: dict[str, Any] | None, after: dict[str, Any]
) -> list[tuple[str, str]]:
    """Return the (code, level) alerts for a change in the car's state.

    Nothing is reported for the first state seen, or while a value is
    unknown, so a restart or a sensor dropping out raises no alerts.
    """
    if not before or not before.get("available") or not after.get("available"):
        return []
    events: list[tuple[str, str]] = []
    if before.get("plugged") is False and after.get("plugged") is True:
        events.append((CAR_PLUGGED_IN, LEVEL_INFO))
    was, now = _charging(before), _charging(after)
    if was is False and now is True:
        events.append((CAR_CHARGING_STARTED, LEVEL_INFO))
    elif was is True and now is False:
        level, limit = after.get("soc_pct"), after.get("limit_pct")
        # Within a point of the limit counts as reaching it.
        full = level is not None and level >= (limit if limit else 100) - 1
        events.append(
            (CAR_CHARGING_FINISHED, LEVEL_INFO)
            if full
            else (CAR_CHARGING_STOPPED, LEVEL_WARNING)
        )
    return events

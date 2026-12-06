"""Helpers shared by page modules."""

from __future__ import annotations

import hashlib

from homeassistant.const import (
    ATTR_ENTITY_ID,
    SERVICE_TURN_OFF,
    SERVICE_TURN_ON,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import (
    DOMAIN as HOMEASSISTANT_DOMAIN,
    HomeAssistant,
    split_entity_id,
)
from homeassistant.helpers import device_registry as dr, entity_registry as er


class CommandError(Exception):
    """A command was rejected; the message is the error code sent to the panel."""


class CommandDone(str):
    """What a command did, in words the panel can show, for example an item's name."""

    __slots__ = ()


def opaque_key(value: str) -> str:
    """Return the short key a panel sees instead of an entity ID or URI."""
    return hashlib.sha1(value.encode(), usedforsecurity=False).hexdigest()[:8]


def entity_area(hass: HomeAssistant, entry: er.RegistryEntry) -> str | None:
    """Return the area of an entity, falling back to its device's area."""
    if entry.area_id:
        return entry.area_id
    if entry.device_id and (device := dr.async_get(hass).async_get(entry.device_id)):
        return device.area_id
    return None


PRESS_DOMAINS = {"button", "input_button"}
TOGGLE_DOMAINS = {"switch", "input_boolean"}


def state_value(hass: HomeAssistant, entity_id: str | None) -> str | None:
    """Return an entity's state, or None if it is missing or unavailable."""
    state = hass.states.get(entity_id) if entity_id else None
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return None
    return state.state


def number_value(value: str | None) -> float | None:
    """Return a state as a number rounded to one decimal, or None."""
    try:
        return round(float(value), 1) if value is not None else None
    except ValueError:
        return None


async def async_trigger(hass: HomeAssistant, entity_id: str, on: bool = True) -> None:
    """Press a button, or turn any other entity on or off."""
    if hass.states.get(entity_id) is None:
        raise CommandError("unavailable")
    domain = split_entity_id(entity_id)[0]
    if domain in PRESS_DOMAINS:
        await hass.services.async_call(
            domain, "press", {ATTR_ENTITY_ID: entity_id}, blocking=True
        )
        return
    await hass.services.async_call(
        HOMEASSISTANT_DOMAIN,
        SERVICE_TURN_ON if on else SERVICE_TURN_OFF,
        {ATTR_ENTITY_ID: entity_id},
        blocking=True,
    )

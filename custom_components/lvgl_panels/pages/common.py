"""Helpers shared by page modules."""

from __future__ import annotations

import hashlib

from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr, entity_registry as er


class CommandError(Exception):
    """A command was rejected; the message is the error code sent to the panel."""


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

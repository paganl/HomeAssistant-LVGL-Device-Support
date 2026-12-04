"""The climate page: zone resolution, view model and commands."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.components.climate import (
    ATTR_CURRENT_HUMIDITY,
    ATTR_CURRENT_TEMPERATURE,
    ATTR_HVAC_ACTION,
    ATTR_HVAC_MODE,
    ATTR_HVAC_MODES,
    ATTR_MAX_TEMP,
    ATTR_MIN_TEMP,
    ATTR_PRESET_MODE,
    ATTR_PRESET_MODES,
    ATTR_TARGET_TEMP_STEP,
    DOMAIN as CLIMATE_DOMAIN,
    SERVICE_SET_HVAC_MODE,
    SERVICE_SET_PRESET_MODE,
    SERVICE_SET_TEMPERATURE,
)
from homeassistant.const import (
    ATTR_ENTITY_ID,
    ATTR_TEMPERATURE,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr, entity_registry as er

from ..const import MAX_CLIMATE_ZONES, PANEL_LABEL
from .common import CommandError, opaque_key

ACTION_SET_TARGET = "set_target"
ACTION_SET_MODE = "set_mode"
ACTION_SET_PRESET = "set_preset"


def zone_key(entity_id: str) -> str:
    """Return the opaque key a panel uses for a zone instead of an entity ID."""
    return opaque_key(entity_id)


def _climate_entities(entries: list[er.RegistryEntry]) -> list[str]:
    return sorted(
        entry.entity_id
        for entry in entries
        if entry.domain == CLIMATE_DOMAIN and entry.disabled_by is None
    )


def resolve(
    hass: HomeAssistant, area_id: str | None, configured: list[str] | None = None
) -> list[str]:
    """Return the climate entities for a panel.

    Zones chosen in the panel's settings are used as they are. Otherwise zones
    are the climate entities in the panel's area, followed by any climate
    entity carrying the panel label, up to the page's limit.
    """
    if configured:
        return list(configured)[:MAX_CLIMATE_ZONES]
    entity_reg = er.async_get(hass)
    zones: list[str] = []
    if area_id:
        entries = list(er.async_entries_for_area(entity_reg, area_id))
        for device in dr.async_entries_for_area(dr.async_get(hass), area_id):
            entries.extend(
                entry
                for entry in er.async_entries_for_device(entity_reg, device.id)
                if entry.area_id is None
            )
        zones.extend(_climate_entities(entries))
    for entity_id in _climate_entities(
        er.async_entries_for_label(entity_reg, PANEL_LABEL)
    ):
        if entity_id not in zones:
            zones.append(entity_id)
    return zones[:MAX_CLIMATE_ZONES]


def build(hass: HomeAssistant, entity_ids: list[str]) -> dict[str, Any]:
    """Build the climate view model."""
    zones: list[dict[str, Any]] = []
    for entity_id in entity_ids:
        state = hass.states.get(entity_id)
        if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            zones.append(
                {
                    "key": zone_key(entity_id),
                    "name": state.name if state else entity_id,
                    "available": False,
                }
            )
            continue
        attrs = state.attributes
        zones.append(
            {
                "key": zone_key(entity_id),
                "name": state.name,
                "available": True,
                "current": attrs.get(ATTR_CURRENT_TEMPERATURE),
                "target": attrs.get(ATTR_TEMPERATURE),
                "min": attrs.get(ATTR_MIN_TEMP),
                "max": attrs.get(ATTR_MAX_TEMP),
                "step": attrs.get(ATTR_TARGET_TEMP_STEP),
                "mode": state.state,
                "modes": list(attrs.get(ATTR_HVAC_MODES) or []),
                "action": attrs.get(ATTR_HVAC_ACTION),
                "preset": attrs.get(ATTR_PRESET_MODE),
                "presets": list(attrs.get(ATTR_PRESET_MODES) or []),
                "humidity": attrs.get(ATTR_CURRENT_HUMIDITY),
            }
        )
    return {"unit": hass.config.units.temperature_unit, "zones": zones}


async def async_handle_command(
    hass: HomeAssistant, entity_ids: list[str], command: dict[str, Any]
) -> None:
    """Validate a climate intent against the panel's zones and carry it out."""
    entity_id = next(
        (eid for eid in entity_ids if zone_key(eid) == command.get("key")), None
    )
    if entity_id is None:
        raise CommandError("unknown_key")
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        raise CommandError("unavailable")

    action = command.get("action")
    value = command.get("value")
    attrs = state.attributes
    data: dict[str, Any] = {ATTR_ENTITY_ID: entity_id}

    if action == ACTION_SET_TARGET:
        try:
            target = vol.Coerce(float)(value)
        except vol.Invalid as err:
            raise CommandError("invalid_value") from err
        low, high = attrs.get(ATTR_MIN_TEMP), attrs.get(ATTR_MAX_TEMP)
        if (low is not None and target < low) or (high is not None and target > high):
            raise CommandError("out_of_range")
        service, data[ATTR_TEMPERATURE] = SERVICE_SET_TEMPERATURE, target
    elif action == ACTION_SET_MODE:
        if value not in (attrs.get(ATTR_HVAC_MODES) or []):
            raise CommandError("invalid_value")
        service, data[ATTR_HVAC_MODE] = SERVICE_SET_HVAC_MODE, value
    elif action == ACTION_SET_PRESET:
        if value not in (attrs.get(ATTR_PRESET_MODES) or []):
            raise CommandError("invalid_value")
        service, data[ATTR_PRESET_MODE] = SERVICE_SET_PRESET_MODE, value
    else:
        raise CommandError("unknown_action")

    await hass.services.async_call(CLIMATE_DOMAIN, service, data, blocking=True)

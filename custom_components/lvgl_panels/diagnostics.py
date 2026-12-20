"""Diagnostics for the LVGL Panels integration."""

from __future__ import annotations

from typing import Any

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant

from .hub import PanelHub


async def async_get_config_entry_diagnostics(
    hass: HomeAssistant, entry: ConfigEntry[PanelHub]
) -> dict[str, Any]:
    """Return the panels, their settings and what they last asked for.

    The command list is the one record of which panel sent a command: to
    Home Assistant and to Music Assistant, every panel is the hub.
    """
    hub = entry.runtime_data
    return {
        "base_topic": hub.topics.base,
        "panels": [panel.as_dict() for panel in hub.panels.values()],
        "settings": hub.settings(),
        "commands": list(hub.commands),
    }

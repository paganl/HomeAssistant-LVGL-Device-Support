"""Base entity for LVGL Panels."""

from __future__ import annotations

from homeassistant.core import callback
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity import Entity

from .const import DOMAIN, SIGNAL_PANEL_UPDATED
from .hub import PanelHub
from .models import Panel


class PanelEntity(Entity):
    """An entity that belongs to one panel and updates by push."""

    _attr_has_entity_name = True
    _attr_should_poll = False

    def __init__(self, hub: PanelHub, panel_id: str, key: str) -> None:
        """Initialise the entity."""
        self._hub = hub
        self._panel_id = panel_id
        self._attr_unique_id = f"{panel_id}_{key}"
        self._attr_device_info = DeviceInfo(identifiers={(DOMAIN, panel_id)})

    @property
    def panel(self) -> Panel | None:
        """Return the panel, or None once it has been forgotten."""
        return self._hub.panels.get(self._panel_id)

    @property
    def available(self) -> bool:
        """Return whether the panel is still known to the hub."""
        return self.panel is not None

    async def async_added_to_hass(self) -> None:
        """Subscribe to panel updates."""
        self.async_on_remove(
            async_dispatcher_connect(
                self.hass,
                SIGNAL_PANEL_UPDATED.format(self._panel_id),
                self._handle_panel_update,
            )
        )

    @callback
    def _handle_panel_update(self) -> None:
        """Write state when the panel changes."""
        self.async_write_ha_state()


class PanelControlEntity(PanelEntity):
    """An entity that changes something on the panel, so needs it online."""

    @property
    def available(self) -> bool:
        """Return whether the panel is known and connected."""
        return self.panel is not None and self.panel.online

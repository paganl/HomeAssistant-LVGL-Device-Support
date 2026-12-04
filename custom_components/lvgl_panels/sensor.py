"""Sensors for LVGL Panels."""

from __future__ import annotations

from homeassistant.components.sensor import SensorEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from . import LvglPanelsConfigEntry
from .const import SIGNAL_PANEL_ADDED
from .entity import PanelEntity
from .hub import PanelHub


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LvglPanelsConfigEntry,
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Set up the firmware sensor for each panel."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelFirmwareSensor(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelFirmwareSensor(PanelEntity, SensorEntity):
    """The firmware version the panel reported in its hello."""

    _attr_translation_key = "firmware"
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the sensor."""
        super().__init__(hub, panel_id, "firmware")

    @property
    def native_value(self) -> str | None:
        """Return the firmware version."""
        return self.panel.firmware if self.panel else None

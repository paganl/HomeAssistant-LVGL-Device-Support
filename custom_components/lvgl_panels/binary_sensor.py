"""Binary sensors for LVGL Panels."""

from __future__ import annotations

from homeassistant.components.binary_sensor import (
    BinarySensorDeviceClass,
    BinarySensorEntity,
)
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
    """Set up the connectivity sensor for each panel."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelOnlineSensor(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelOnlineSensor(PanelEntity, BinarySensorEntity):
    """Whether the panel is connected to the broker."""

    _attr_device_class = BinarySensorDeviceClass.CONNECTIVITY
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the sensor."""
        super().__init__(hub, panel_id, "online")

    @property
    def is_on(self) -> bool | None:
        """Return whether the panel is online."""
        return self.panel.online if self.panel else None

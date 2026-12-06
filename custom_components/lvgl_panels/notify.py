"""Notify entities for LVGL Panels: one per panel, and one for all panels."""

from __future__ import annotations

from homeassistant.components.notify import NotifyEntity, NotifyEntityFeature
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from . import LvglPanelsConfigEntry
from .const import SIGNAL_PANEL_ADDED
from .entity import PanelEntity
from .hub import PanelHub

# Sending is a write to the broker; nothing limits how many run at once.
PARALLEL_UPDATES = 0


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LvglPanelsConfigEntry,
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Set up a notify entity for each panel, and one for all of them."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelNotifyEntity(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    async_add_entities([AllPanelsNotifyEntity(hub, entry.entry_id)])
    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelNotifyEntity(PanelEntity, NotifyEntity):
    """Shows a message on one panel."""

    _attr_name = None
    _attr_supported_features = NotifyEntityFeature.TITLE

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the entity."""
        super().__init__(hub, panel_id, "notify")

    async def async_send_message(self, message: str, title: str | None = None) -> None:
        """Show the message on the panel."""
        await self._hub.async_notify(
            message=message, title=title, panel_ids=[self._panel_id]
        )


class AllPanelsNotifyEntity(NotifyEntity):
    """Shows a message on every panel."""

    _attr_has_entity_name = True
    _attr_should_poll = False
    _attr_translation_key = "all_panels"
    _attr_supported_features = NotifyEntityFeature.TITLE

    def __init__(self, hub: PanelHub, entry_id: str) -> None:
        """Initialise the entity."""
        self._hub = hub
        self._attr_unique_id = f"{entry_id}_all_panels"

    async def async_send_message(self, message: str, title: str | None = None) -> None:
        """Show the message on every panel."""
        await self._hub.async_notify(message=message, title=title)

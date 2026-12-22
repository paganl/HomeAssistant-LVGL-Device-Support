"""Which idle screen each panel shows."""

from __future__ import annotations

from homeassistant.components.select import SelectEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from . import LvglPanelsConfigEntry
from .const import SAVERS, SIGNAL_PANEL_ADDED
from .entity import PanelControlEntity
from .hub import PanelHub


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LvglPanelsConfigEntry,
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Set up the screen saver choice of each panel."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelScreenSaver(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelScreenSaver(PanelControlEntity, SelectEntity):
    """The idle screen: by the time of day, one of the two, or none."""

    _attr_translation_key = "screen_saver"
    _attr_entity_category = EntityCategory.CONFIG
    _attr_options = list(SAVERS)

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the entity."""
        super().__init__(hub, panel_id, "screen_saver")

    @property
    def current_option(self) -> str | None:
        """Return the idle screen chosen."""
        return self.panel.saver if self.panel else None

    async def async_select_option(self, option: str) -> None:
        """Choose the idle screen."""
        await self._hub.async_set_saver(self._panel_id, option)

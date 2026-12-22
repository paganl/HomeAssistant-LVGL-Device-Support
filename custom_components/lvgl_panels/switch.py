"""Whether each panel's brightness is automatic or set from Home Assistant."""

from __future__ import annotations

from typing import Any

from homeassistant.components.switch import SwitchEntity
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from . import LvglPanelsConfigEntry
from .const import SIGNAL_PANEL_ADDED
from .entity import PanelControlEntity
from .hub import PanelHub


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LvglPanelsConfigEntry,
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Set up the automatic brightness switch of each panel."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelAutomaticBrightness(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelAutomaticBrightness(PanelControlEntity, SwitchEntity):
    """On: the brightness follows day and night. Off: Home Assistant sets it.

    Setting the screen's brightness turns this off; turning it on hands the
    brightness back to the panel's levels for day and night.
    """

    _attr_translation_key = "automatic_brightness"
    _attr_entity_category = EntityCategory.CONFIG

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the entity."""
        super().__init__(hub, panel_id, "automatic_brightness")

    @property
    def is_on(self) -> bool | None:
        """Return whether the brightness follows day and night."""
        return self.panel.brightness is None if self.panel else None

    async def async_turn_on(self, **kwargs: Any) -> None:
        """Let the brightness follow day and night again."""
        await self._hub.async_set_brightness(self._panel_id, None)

    async def async_turn_off(self, **kwargs: Any) -> None:
        """Hold the brightness where it is now."""
        await self._hub.async_set_brightness(
            self._panel_id, self._hub.display_state(self._panel_id)["brightness"]
        )

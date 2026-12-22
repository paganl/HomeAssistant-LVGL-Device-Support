"""The screen of each panel, as a light.

On and off turn the screen on and off; a touch on the panel turns it back
on. Setting the brightness takes it over from the panel's levels for day and
night, until the Automatic brightness switch hands it back.
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.light import ATTR_BRIGHTNESS, ColorMode, LightEntity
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
    """Set up the screen of each panel."""
    hub = entry.runtime_data

    @callback
    def add_panel(panel_id: str) -> None:
        async_add_entities(
            [PanelScreen(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id in hub.panels:
        add_panel(panel_id)
    entry.async_on_unload(async_dispatcher_connect(hass, SIGNAL_PANEL_ADDED, add_panel))


class PanelScreen(PanelControlEntity, LightEntity):
    """A panel's screen: on or off, and how bright."""

    _attr_translation_key = "screen"
    _attr_color_mode = ColorMode.BRIGHTNESS
    _attr_supported_color_modes = {ColorMode.BRIGHTNESS}

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the entity."""
        super().__init__(hub, panel_id, "screen")

    @property
    def is_on(self) -> bool | None:
        """Return whether the screen is on, as the panel last said."""
        return self.panel.screen_on if self.panel else None

    @property
    def brightness(self) -> int | None:
        """Return the brightness in force, on the scale of 1 to 255."""
        if self.panel is None:
            return None
        percent = self._hub.display_state(self._panel_id)["brightness"]
        return max(1, round(percent * 255 / 100))

    async def async_turn_on(self, **kwargs: Any) -> None:
        """Turn the screen on, at a brightness if one is given."""
        if (brightness := kwargs.get(ATTR_BRIGHTNESS)) is not None:
            await self._hub.async_set_brightness(
                self._panel_id, round(brightness * 100 / 255)
            )
        await self._hub.async_set_screen(self._panel_id, True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        """Turn the screen off."""
        await self._hub.async_set_screen(self._panel_id, False)

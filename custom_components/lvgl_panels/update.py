"""Update entities for LVGL Panels.

A panel that can replace its own program (a Raspberry Pi) has one. The
version on offer is the integration's own: panels are brought to it without
being asked, and Install does the same by hand, after a failure for example.
"""

from __future__ import annotations

from typing import Any

from homeassistant.components.update import (
    UpdateDeviceClass,
    UpdateEntity,
    UpdateEntityFeature,
)
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from . import LvglPanelsConfigEntry
from .const import SIGNAL_PANEL_UPDATABLE
from .entity import PanelEntity
from .hub import PanelHub


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LvglPanelsConfigEntry,
    async_add_entities: AddConfigEntryEntitiesCallback,
) -> None:
    """Set up the update entity of each panel that can update itself."""
    hub = entry.runtime_data
    added: set[str] = set()

    @callback
    def add_panel(panel_id: str) -> None:
        if panel_id in added:
            return
        added.add(panel_id)
        async_add_entities(
            [PanelUpdate(hub, panel_id)],
            config_subentry_id=hub.subentry_id(panel_id),
        )

    for panel_id, panel in hub.panels.items():
        if panel.ota is not None:
            add_panel(panel_id)
    entry.async_on_unload(
        async_dispatcher_connect(hass, SIGNAL_PANEL_UPDATABLE, add_panel)
    )


class PanelUpdate(PanelEntity, UpdateEntity):
    """The panel app on a panel, against the integration's version."""

    _attr_device_class = UpdateDeviceClass.FIRMWARE
    _attr_supported_features = (
        UpdateEntityFeature.INSTALL | UpdateEntityFeature.PROGRESS
    )

    def __init__(self, hub: PanelHub, panel_id: str) -> None:
        """Initialise the entity."""
        super().__init__(hub, panel_id, "update")

    @property
    def installed_version(self) -> str | None:
        """Return the version the panel reported."""
        return self.panel.firmware if self.panel else None

    @property
    def latest_version(self) -> str | None:
        """Return the integration's version, which panels are brought to."""
        return self._hub.updater.version

    @property
    def release_url(self) -> str | None:
        """Return the page of the release."""
        return self._hub.updater.release_url

    @property
    def in_progress(self) -> bool:
        """Return whether the panel is being updated."""
        return self._hub.updater.in_progress(self._panel_id)

    async def async_install(
        self, version: str | None, backup: bool, **kwargs: Any
    ) -> None:
        """Update the panel and wait until it is back."""
        await self._hub.updater.async_install(self._panel_id)

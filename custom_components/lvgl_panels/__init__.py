"""The LVGL Panels integration: a hub for LVGL touch panels over MQTT."""

from __future__ import annotations

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import Platform
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryNotReady
from homeassistant.helpers import device_registry as dr

from .const import CONF_BASE_TOPIC, DOMAIN
from .hub import PanelHub

PLATFORMS: list[Platform] = [Platform.BINARY_SENSOR, Platform.SENSOR]

type LvglPanelsConfigEntry = ConfigEntry[PanelHub]


async def async_setup_entry(hass: HomeAssistant, entry: LvglPanelsConfigEntry) -> bool:
    """Set up LVGL Panels from a config entry."""
    if not await mqtt.async_wait_for_mqtt_client(hass):
        raise ConfigEntryNotReady(
            translation_domain=DOMAIN, translation_key="mqtt_unavailable"
        )
    hub = PanelHub(hass, entry, entry.data[CONF_BASE_TOPIC])
    await hub.async_start()
    entry.runtime_data = hub
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    entry.async_on_unload(entry.add_update_listener(_async_options_updated))
    return True


async def _async_options_updated(
    hass: HomeAssistant, entry: LvglPanelsConfigEntry
) -> None:
    """Apply changed settings.

    A sub-entry the hub added for a new panel changes nothing that is already
    running. A removed sub-entry forgets its panel. Anything else restarts the
    hub so every page is rebuilt from the new settings.
    """
    hub = entry.runtime_data
    before, after = hub.settings_snapshot, hub.settings()
    hub.settings_snapshot = after
    removed = before["panels"].keys() - after["panels"].keys()
    for panel_id in removed:
        await hub.async_forget_panel(panel_id)
    changed = before["options"] != after["options"] or any(
        before["panels"][panel_id] != after["panels"][panel_id]
        for panel_id in before["panels"].keys() & after["panels"].keys()
    )
    if changed:
        await hass.config_entries.async_reload(entry.entry_id)


async def async_unload_entry(hass: HomeAssistant, entry: LvglPanelsConfigEntry) -> bool:
    """Unload a config entry."""
    if unloaded := await hass.config_entries.async_unload_platforms(entry, PLATFORMS):
        await entry.runtime_data.async_stop()
    return unloaded


async def async_remove_config_entry_device(
    hass: HomeAssistant, entry: LvglPanelsConfigEntry, device: dr.DeviceEntry
) -> bool:
    """Remove a panel: forget it and clear its retained config."""
    hub = entry.runtime_data
    for domain, panel_id in device.identifiers:
        if domain != DOMAIN:
            continue
        await hub.async_forget_panel(panel_id)
        for subentry in list(entry.subentries.values()):
            if subentry.unique_id == panel_id:
                hass.config_entries.async_remove_subentry(entry, subentry.subentry_id)
    return True

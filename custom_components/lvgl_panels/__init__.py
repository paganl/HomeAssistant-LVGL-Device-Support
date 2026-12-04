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
    """Apply changed settings by restarting the hub."""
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
    for domain, panel_id in device.identifiers:
        if domain == DOMAIN:
            await entry.runtime_data.async_forget_panel(panel_id)
    return True

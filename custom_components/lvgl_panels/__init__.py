"""The LVGL Panels integration: a hub for LVGL touch panels over MQTT."""

from __future__ import annotations

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import ATTR_DEVICE_ID, Platform
from homeassistant.core import HomeAssistant, ServiceCall
from homeassistant.exceptions import ConfigEntryNotReady, ServiceValidationError
from homeassistant.helpers import config_validation as cv, device_registry as dr
from homeassistant.helpers.typing import ConfigType

from .const import ATTR_LEVEL, CONF_BASE_TOPIC, DOMAIN, SERVICE_SEND_NOTIFICATION
from .hub import PanelHub
from .pages.notify import LEVEL_INFO, LEVELS, MAX_MESSAGE, MAX_TITLE

PLATFORMS: list[Platform] = [
    Platform.BINARY_SENSOR,
    Platform.LIGHT,
    Platform.NOTIFY,
    Platform.SELECT,
    Platform.SENSOR,
    Platform.SWITCH,
    Platform.UPDATE,
]

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)

ATTR_MESSAGE = "message"
ATTR_TITLE = "title"
SEND_NOTIFICATION_SCHEMA = vol.Schema(
    {
        vol.Required(ATTR_MESSAGE): vol.All(cv.string, vol.Length(1, MAX_MESSAGE)),
        vol.Optional(ATTR_TITLE): vol.All(cv.string, vol.Length(max=MAX_TITLE)),
        vol.Optional(ATTR_LEVEL, default=LEVEL_INFO): vol.In(LEVELS),
        vol.Optional(ATTR_DEVICE_ID): vol.All(cv.ensure_list, [cv.string]),
    }
)

type LvglPanelsConfigEntry = ConfigEntry[PanelHub]


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    """Register the integration's action."""

    async def send_notification(call: ServiceCall) -> None:
        """Show a notification on the chosen panels, or on all of them."""
        entries = hass.config_entries.async_loaded_entries(DOMAIN)
        if not entries:
            raise ServiceValidationError(
                translation_domain=DOMAIN, translation_key="not_loaded"
            )
        hub: PanelHub = entries[0].runtime_data
        panel_ids: list[str] | None = None
        if device_ids := call.data.get(ATTR_DEVICE_ID):
            device_reg = dr.async_get(hass)
            panel_ids = []
            for device_id in device_ids:
                device = device_reg.async_get(device_id)
                panel_id = next(
                    (
                        identifier
                        for domain, identifier in (device.identifiers if device else ())
                        if domain == DOMAIN and identifier in hub.panels
                    ),
                    None,
                )
                if panel_id is None:
                    raise ServiceValidationError(
                        translation_domain=DOMAIN,
                        translation_key="not_a_panel",
                        translation_placeholders={"device": device_id},
                    )
                panel_ids.append(panel_id)
        await hub.async_notify(
            level=call.data[ATTR_LEVEL],
            message=call.data[ATTR_MESSAGE],
            title=call.data.get(ATTR_TITLE),
            panel_ids=panel_ids,
        )

    hass.services.async_register(
        DOMAIN, SERVICE_SEND_NOTIFICATION, send_notification, SEND_NOTIFICATION_SCHEMA
    )
    return True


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

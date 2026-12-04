"""Config and options flows for the LVGL Panels integration."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import (
    ConfigEntry,
    ConfigFlow,
    ConfigFlowResult,
    OptionsFlow,
)
from homeassistant.core import callback
from homeassistant.helpers import selector

from .const import (
    CONF_BASE_TOPIC,
    CONF_CLIMATE,
    CONF_FAVOURITE_LIGHTS,
    CONF_LIGHT_AREAS,
    CONF_PANEL,
    CONF_PANELS,
    CONF_PLAYERS,
    CONF_WEATHER_ENTITY,
    CONF_WINDER,
    DEFAULT_BASE_TOPIC,
    DOMAIN,
    WINDER_ACTION_ROLES,
    WINDER_SENSOR_ROLES,
)


class LvglPanelsConfigFlow(ConfigFlow, domain=DOMAIN):
    """Handle the config flow for the panel hub."""

    VERSION = 1

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: ConfigEntry) -> OptionsFlow:
        """Return the options flow."""
        return LvglPanelsOptionsFlow()

    async def async_step_user(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Ask for the base topic and check that MQTT is usable."""
        errors: dict[str, str] = {}
        if user_input is not None:
            base_topic = user_input[CONF_BASE_TOPIC].strip().strip("/")
            try:
                mqtt.valid_publish_topic(base_topic)
            except vol.Invalid:
                errors[CONF_BASE_TOPIC] = "invalid_topic"
            else:
                if not await mqtt.async_wait_for_mqtt_client(self.hass):
                    errors["base"] = "mqtt_unavailable"
                else:
                    return self.async_create_entry(
                        title="LVGL Panels", data={CONF_BASE_TOPIC: base_topic}
                    )

        return self.async_show_form(
            step_id="user",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema({vol.Required(CONF_BASE_TOPIC): str}),
                user_input or {CONF_BASE_TOPIC: DEFAULT_BASE_TOPIC},
            ),
            errors=errors,
        )


def _entities(
    domain: str | list[str], multiple: bool = False
) -> selector.EntitySelector:
    return selector.EntitySelector(
        selector.EntitySelectorConfig(domain=domain, multiple=multiple)
    )


class LvglPanelsOptionsFlow(OptionsFlow):
    """Settings: global entries for every panel, and entries for one panel."""

    def __init__(self) -> None:
        """Initialise the flow."""
        self._panel_id: str | None = None

    async def async_step_init(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Choose what to configure."""
        return self.async_show_menu(
            step_id="init", menu_options=["global", "winder", "panel"]
        )

    def _save(self, changes: dict[str, Any]) -> ConfigFlowResult:
        return self.async_create_entry(data={**self.config_entry.options, **changes})

    async def async_step_global(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the entries shared by every panel."""
        if user_input is not None:
            return self._save(
                {CONF_WEATHER_ENTITY: user_input.get(CONF_WEATHER_ENTITY)}
            )
        return self.async_show_form(
            step_id="global",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema({vol.Optional(CONF_WEATHER_ENTITY): _entities("weather")}),
                self.config_entry.options,
            ),
        )

    async def async_step_winder(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the watch winder's entities, one per value shown on the page."""
        if user_input is not None:
            return self._save({CONF_WINDER: {k: v for k, v in user_input.items() if v}})
        schema: dict[Any, Any] = {
            vol.Optional(role): _entities(
                [
                    "sensor",
                    "binary_sensor",
                    "number",
                    "input_number",
                    "select",
                    "input_select",
                    "time",
                    "input_datetime",
                    "text",
                    "input_text",
                ]
            )
            for role in WINDER_SENSOR_ROLES
        }
        schema.update(
            {
                vol.Optional(role): _entities(
                    ["button", "input_button", "switch", "script", "input_boolean"]
                )
                for role in WINDER_ACTION_ROLES
            }
        )
        return self.async_show_form(
            step_id="winder",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(schema), self.config_entry.options.get(CONF_WINDER, {})
            ),
        )

    async def async_step_panel(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Choose which panel to configure."""
        panels = self.config_entry.runtime_data.panels
        if not panels:
            return self.async_abort(reason="no_panels")
        if user_input is not None:
            self._panel_id = user_input[CONF_PANEL]
            return await self.async_step_panel_settings()
        return self.async_show_form(
            step_id="panel",
            data_schema=vol.Schema(
                {
                    vol.Required(CONF_PANEL): selector.SelectSelector(
                        selector.SelectSelectorConfig(
                            options=[
                                selector.SelectOptionDict(
                                    value=panel_id, label=f"Panel {panel_id}"
                                )
                                for panel_id in sorted(panels)
                            ]
                        )
                    )
                }
            ),
        )

    async def async_step_panel_settings(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the entries for one panel."""
        assert self._panel_id is not None
        panels = dict(self.config_entry.options.get(CONF_PANELS, {}))
        if user_input is not None:
            panels[self._panel_id] = {k: v for k, v in user_input.items() if v}
            return self._save({CONF_PANELS: panels})
        return self.async_show_form(
            step_id="panel_settings",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(
                    {
                        vol.Optional(CONF_CLIMATE): _entities("climate", True),
                        vol.Optional(CONF_PLAYERS): _entities("media_player", True),
                        vol.Optional(CONF_LIGHT_AREAS): selector.AreaSelector(
                            selector.AreaSelectorConfig(multiple=True)
                        ),
                        vol.Optional(CONF_FAVOURITE_LIGHTS): _entities(
                            ["light", "scene"], True
                        ),
                    }
                ),
                panels.get(self._panel_id, {}),
            ),
            description_placeholders={"panel": self._panel_id},
        )

"""Config flow for the LVGL Panels integration."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import ConfigFlow, ConfigFlowResult

from .const import CONF_BASE_TOPIC, DEFAULT_BASE_TOPIC, DOMAIN


class LvglPanelsConfigFlow(ConfigFlow, domain=DOMAIN):
    """Handle the config flow for the panel hub."""

    VERSION = 1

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

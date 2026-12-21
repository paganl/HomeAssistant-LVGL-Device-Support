"""Config, options and panel flows for the LVGL Panels integration.

- The config flow sets up the hub.
- The options flow (Configure on the integration) holds entries that apply to
  every panel: weather, energy, the car and the watch winder.
- Each panel is a sub-entry with its own Configure button, for the entries
  and display behaviour of that panel alone.
"""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.components import mqtt
from homeassistant.config_entries import (
    ConfigEntry,
    ConfigFlow,
    ConfigFlowResult,
    ConfigSubentryFlow,
    OptionsFlow,
    SubentryFlowResult,
)
from homeassistant.core import callback
from homeassistant.helpers import selector

from .const import (
    CAR_ACTION_ROLES,
    CAR_SENSOR_ROLES,
    CONF_BASE_TOPIC,
    CONF_BRIGHTNESS_DAY,
    CONF_BRIGHTNESS_NIGHT,
    CONF_CAR,
    CONF_CAR_NOTIFY,
    CONF_CLIMATE,
    CONF_ENERGY,
    CONF_FAVOURITE_LIGHTS,
    CONF_IDLE_SECONDS,
    CONF_LIGHT_AREAS,
    CONF_MUSIC_WATCHDOG,
    CONF_PLAYERS,
    CONF_RAIN_ENTITY,
    CONF_SHOW_GROUP_MEMBERS,
    CONF_SLEEP_SECONDS,
    CONF_WEATHER_ENTITY,
    CONF_WINDER,
    DEFAULT_BASE_TOPIC,
    DEFAULT_BRIGHTNESS_DAY,
    DEFAULT_BRIGHTNESS_NIGHT,
    DEFAULT_IDLE_SECONDS,
    DEFAULT_SLEEP_SECONDS,
    DOMAIN,
    ENERGY_METER_ROLES,
    ENERGY_POWER_ROLES,
    ENERGY_ROLES,
    SUBENTRY_PANEL,
    WINDER_ACTION_ROLES,
    WINDER_SENSOR_ROLES,
)

VALUE_DOMAINS = [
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
    "switch",
    "input_boolean",
]
ACTION_DOMAINS = ["button", "input_button", "switch", "script", "input_boolean"]


def _entities(
    domain: str | list[str], multiple: bool = False, device_class: str | None = None
) -> selector.EntitySelector:
    config = selector.EntitySelectorConfig(domain=domain, multiple=multiple)
    if device_class:
        config["device_class"] = device_class
    return selector.EntitySelector(config)


def _number(low: int, high: int, unit: str) -> selector.NumberSelector:
    return selector.NumberSelector(
        selector.NumberSelectorConfig(
            min=low,
            max=high,
            step=1,
            unit_of_measurement=unit,
            mode=selector.NumberSelectorMode.BOX,
        )
    )


class LvglPanelsConfigFlow(ConfigFlow, domain=DOMAIN):
    """Handle the config flow for the panel hub."""

    VERSION = 1

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: ConfigEntry) -> OptionsFlow:
        """Return the options flow."""
        return LvglPanelsOptionsFlow()

    @classmethod
    @callback
    def async_get_supported_subentry_types(
        cls, config_entry: ConfigEntry
    ) -> dict[str, type[ConfigSubentryFlow]]:
        """Return the sub-entry types: one per panel."""
        return {SUBENTRY_PANEL: PanelSubentryFlow}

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


class LvglPanelsOptionsFlow(OptionsFlow):
    """Entries that apply to every panel."""

    async def async_step_init(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Choose what to configure."""
        return self.async_show_menu(
            step_id="init", menu_options=["global", "music", "energy", "car", "winder"]
        )

    def _save(self, key: str, value: Any) -> ConfigFlowResult:
        return self.async_create_entry(data={**self.config_entry.options, key: value})

    def _roles_form(
        self, step_id: str, key: str, schema: dict[Any, Any]
    ) -> ConfigFlowResult:
        return self.async_show_form(
            step_id=step_id,
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(schema), self.config_entry.options.get(key, {})
            ),
        )

    async def async_step_global(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the weather entity and the rain sensor."""
        if user_input is not None:
            return self.async_create_entry(
                data={
                    **self.config_entry.options,
                    CONF_WEATHER_ENTITY: user_input.get(CONF_WEATHER_ENTITY),
                    CONF_RAIN_ENTITY: user_input.get(CONF_RAIN_ENTITY),
                }
            )
        return self.async_show_form(
            step_id="global",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(
                    {
                        vol.Optional(CONF_WEATHER_ENTITY): _entities("weather"),
                        vol.Optional(CONF_RAIN_ENTITY): _entities("sensor"),
                    }
                ),
                self.config_entry.options,
            ),
        )

    async def async_step_music(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set how the hub looks after playback."""
        if user_input is not None:
            return self._save(
                CONF_MUSIC_WATCHDOG, bool(user_input[CONF_MUSIC_WATCHDOG])
            )
        return self.async_show_form(
            step_id="music",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema({vol.Required(CONF_MUSIC_WATCHDOG): bool}),
                {
                    CONF_MUSIC_WATCHDOG: self.config_entry.options.get(
                        CONF_MUSIC_WATCHDOG, True
                    )
                },
            ),
        )

    async def async_step_energy(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the energy sensors, in place of the Energy dashboard's."""
        if user_input is not None:
            return self._save(CONF_ENERGY, {k: v for k, v in user_input.items() if v})
        schema: dict[Any, Any] = {
            vol.Optional(role): _entities(
                "sensor", multiple=True, device_class="energy"
            )
            for role in ENERGY_ROLES
        }
        schema.update(
            {
                vol.Optional(role): _entities(
                    "sensor", multiple=True, device_class="power"
                )
                for role in ENERGY_POWER_ROLES
            }
        )
        schema.update(
            {
                vol.Optional(role): _entities("sensor", multiple=True)
                for role in ENERGY_METER_ROLES
            }
        )
        # Settings saved before roles took several sensors hold one entity ID.
        saved = {
            role: [value] if isinstance(value, str) else value
            for role, value in self.config_entry.options.get(CONF_ENERGY, {}).items()
        }
        return self.async_show_form(
            step_id="energy",
            data_schema=self.add_suggested_values_to_schema(vol.Schema(schema), saved),
        )

    async def async_step_car(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the car's entities, one per value shown on the page."""
        if user_input is not None:
            return self._save(
                CONF_CAR,
                {k: v for k, v in user_input.items() if v or k == CONF_CAR_NOTIFY},
            )
        schema: dict[Any, Any] = {
            vol.Optional(role): _entities(VALUE_DOMAINS) for role in CAR_SENSOR_ROLES
        }
        schema.update(
            {vol.Optional(role): _entities(ACTION_DOMAINS) for role in CAR_ACTION_ROLES}
        )
        schema[vol.Optional(CONF_CAR_NOTIFY, default=True)] = bool
        return self._roles_form("car", CONF_CAR, schema)

    async def async_step_winder(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        """Set the watch winder's entities, one per value shown on the page."""
        if user_input is not None:
            return self._save(CONF_WINDER, {k: v for k, v in user_input.items() if v})
        schema: dict[Any, Any] = {
            vol.Optional(role): _entities(VALUE_DOMAINS) for role in WINDER_SENSOR_ROLES
        }
        schema.update(
            {
                vol.Optional(role): _entities(ACTION_DOMAINS)
                for role in WINDER_ACTION_ROLES
            }
        )
        return self._roles_form("winder", CONF_WINDER, schema)


class PanelSubentryFlow(ConfigSubentryFlow):
    """Settings for one panel."""

    async def async_step_user(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Explain that panels are added when they connect."""
        return self.async_abort(reason="added_automatically")

    async def async_step_reconfigure(
        self, user_input: dict[str, Any] | None = None
    ) -> SubentryFlowResult:
        """Set the entries and display behaviour for this panel."""
        subentry = self._get_reconfigure_subentry()
        if user_input is not None:
            data = {
                key: value
                for key, value in user_input.items()
                if value not in (None, [], "")
            }
            for key in (
                CONF_IDLE_SECONDS,
                CONF_SLEEP_SECONDS,
                CONF_BRIGHTNESS_DAY,
                CONF_BRIGHTNESS_NIGHT,
            ):
                if key in data:
                    data[key] = int(data[key])
            return self.async_update_and_abort(self._get_entry(), subentry, data=data)

        defaults = {
            CONF_IDLE_SECONDS: DEFAULT_IDLE_SECONDS,
            CONF_SLEEP_SECONDS: DEFAULT_SLEEP_SECONDS,
            CONF_BRIGHTNESS_DAY: DEFAULT_BRIGHTNESS_DAY,
            CONF_BRIGHTNESS_NIGHT: DEFAULT_BRIGHTNESS_NIGHT,
        }
        return self.async_show_form(
            step_id="reconfigure",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(
                    {
                        vol.Optional(CONF_CLIMATE): _entities("climate", True),
                        vol.Optional(CONF_PLAYERS): _entities("media_player", True),
                        vol.Optional(CONF_SHOW_GROUP_MEMBERS): bool,
                        vol.Optional(CONF_LIGHT_AREAS): selector.AreaSelector(
                            selector.AreaSelectorConfig(multiple=True)
                        ),
                        vol.Optional(CONF_FAVOURITE_LIGHTS): _entities(
                            ["light", "scene"], True
                        ),
                        vol.Required(CONF_IDLE_SECONDS): _number(0, 3600, "s"),
                        vol.Required(CONF_SLEEP_SECONDS): _number(0, 86400, "s"),
                        vol.Required(CONF_BRIGHTNESS_DAY): _number(1, 100, "%"),
                        vol.Required(CONF_BRIGHTNESS_NIGHT): _number(1, 100, "%"),
                    }
                ),
                defaults | dict(subentry.data),
            ),
            description_placeholders={"panel": subentry.unique_id or ""},
        )

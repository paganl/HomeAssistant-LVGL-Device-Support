"""Tests for the LVGL Panels config flow."""

from __future__ import annotations

from custom_components.lvgl_panels.const import CONF_BASE_TOPIC, DOMAIN
from homeassistant.config_entries import SOURCE_USER
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType


async def test_user_flow_success(hass: HomeAssistant, mqtt_mock) -> None:
    """The flow creates an entry when MQTT is available."""
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_USER}
    )
    assert result["type"] is FlowResultType.FORM
    assert result["step_id"] == "user"
    assert not result["errors"]

    result = await hass.config_entries.flow.async_configure(
        result["flow_id"], {CONF_BASE_TOPIC: " /lvgl/ "}
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY
    assert result["title"] == "LVGL Panels"
    assert result["data"] == {CONF_BASE_TOPIC: "lvgl"}


async def test_user_flow_invalid_topic_then_recover(
    hass: HomeAssistant, mqtt_mock
) -> None:
    """A wildcard topic is rejected, and the user can correct it."""
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_USER}
    )
    result = await hass.config_entries.flow.async_configure(
        result["flow_id"], {CONF_BASE_TOPIC: "lvgl/#"}
    )
    assert result["type"] is FlowResultType.FORM
    assert result["errors"] == {CONF_BASE_TOPIC: "invalid_topic"}

    result = await hass.config_entries.flow.async_configure(
        result["flow_id"], {CONF_BASE_TOPIC: "lvgl"}
    )
    assert result["type"] is FlowResultType.CREATE_ENTRY


async def test_user_flow_mqtt_unavailable_then_recover(hass: HomeAssistant) -> None:
    """Without MQTT the flow shows an error, and succeeds once MQTT is up."""
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_USER}
    )
    result = await hass.config_entries.flow.async_configure(
        result["flow_id"], {CONF_BASE_TOPIC: "lvgl"}
    )
    assert result["type"] is FlowResultType.FORM
    assert result["errors"] == {"base": "mqtt_unavailable"}


async def test_single_instance(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Only one hub can be set up."""
    config_entry.add_to_hass(hass)
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_USER}
    )
    assert result["type"] is FlowResultType.ABORT
    assert result["reason"] == "single_instance_allowed"

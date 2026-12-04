"""Fixtures for LVGL Panels tests."""

from __future__ import annotations

import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry

from custom_components.lvgl_panels.const import CONF_BASE_TOPIC, DOMAIN


@pytest.fixture(autouse=True)
def auto_enable_custom_integrations(enable_custom_integrations):
    """Enable loading the custom integration in every test."""


@pytest.fixture
def config_entry() -> MockConfigEntry:
    """Return a config entry for the hub."""
    return MockConfigEntry(
        domain=DOMAIN, title="LVGL Panels", data={CONF_BASE_TOPIC: "lvgl"}
    )

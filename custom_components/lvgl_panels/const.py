"""Constants for the LVGL Panels integration."""

from __future__ import annotations

import re
from typing import Final

DOMAIN: Final = "lvgl_panels"

CONF_BASE_TOPIC: Final = "base_topic"
DEFAULT_BASE_TOPIC: Final = "lvgl"

# Version of the MQTT contract between the hub and panels (docs/architecture.md).
CONTRACT_VERSION: Final = 1

STATUS_ONLINE: Final = "online"
STATUS_OFFLINE: Final = "offline"

PANEL_ID_PATTERN: Final = re.compile(r"^[A-Za-z0-9_-]{1,64}$")

STORAGE_VERSION: Final = 1
STORAGE_KEY: Final = f"{DOMAIN}.panels"
STORAGE_SAVE_DELAY: Final = 5

SIGNAL_PANEL_ADDED: Final = f"{DOMAIN}_panel_added"
SIGNAL_PANEL_UPDATED: Final = f"{DOMAIN}_panel_updated_{{}}"

MANUFACTURER: Final = "LVGL Panels"

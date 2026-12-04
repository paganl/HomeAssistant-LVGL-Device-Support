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

# Label that marks entities to show on panels outside their own area.
PANEL_LABEL: Final = "lvgl_panel"

# Changes within this window are merged into one publish.
COALESCE_SECONDS: Final = 0.2

PAGE_CLIMATE: Final = "climate"
MAX_CLIMATE_ZONES: Final = 4

PAGE_MUSIC: Final = "music"
MAX_MUSIC_PLAYERS: Final = 8
MUSIC_LIBRARY_LIMIT: Final = 50
MUSIC_LIBRARY_REFRESH_MINUTES: Final = 30
MUSIC_ASSISTANT_DOMAIN: Final = "music_assistant"

WEATHER_RAIN_HOURS: Final = 4

PAGE_LIGHTS: Final = "lights"
MAX_LIGHT_ROOMS: Final = 8
MAX_LIGHTS_PER_ROOM: Final = 12
MAX_SCENES_PER_ROOM: Final = 4

PAGE_ENERGY: Final = "energy"
# Live power changes constantly; it is published at most this often.
ENERGY_LIVE_SECONDS: Final = 5
ENERGY_TODAY_MINUTES: Final = 5

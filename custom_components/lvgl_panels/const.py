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
# A panel said for the first time that it can update itself.
SIGNAL_PANEL_UPDATABLE: Final = f"{DOMAIN}_panel_updatable"

# Where the builds of the panel app are published: one release per version,
# tagged v<version>, holding a build per system and their checksums.
RELEASE_DOWNLOAD_URL: Final = (
    "https://github.com/paganl/HomeAssistant-LVGL-Device-Support/releases/download/"
)
# A panel is updated this long after it was seen to be behind, so that a
# restart of Home Assistant is not also a storm of downloads.
UPDATE_AUTO_DELAY_SECONDS: Final = 30
# How long a panel gets to download, switch and come back. Its own limits
# (ten minutes for the download, one for the new version to connect) are
# inside this.
UPDATE_TIMEOUT_SECONDS: Final = 15 * 60
# How often panels that are behind are looked at again.
UPDATE_CHECK_MINUTES: Final = 30

MANUFACTURER: Final = "LVGL Panels"

# Label that marks entities to show on panels outside their own area.
PANEL_LABEL: Final = "lvgl_panel"

# Changes within this window are merged into one publish.
COALESCE_SECONDS: Final = 0.2

PAGE_CLIMATE: Final = "climate"
MAX_CLIMATE_ZONES: Final = 4

PAGE_MUSIC: Final = "music"
MAX_MUSIC_PLAYERS: Final = 8
# The cover a panel is pointed to, in pixels along each side. Music Assistant's
# picture service accepts only 80, 160, 256, 512 and 1024 (and 0 for the
# original), and answers an error for any other size. 512 is the smallest that
# is at least as large as a panel shows it.
MUSIC_ART_SIZE: Final = 512
# How many items each tab of the browse view holds. A panel builds a row for
# each, so this is a ceiling a small device can still handle.
MUSIC_LIBRARY_LIMIT: Final = 200
MUSIC_LIBRARY_REFRESH_MINUTES: Final = 30
MUSIC_ASSISTANT_DOMAIN: Final = "music_assistant"

# The playback watchdog. When a player stops by itself with items left in its
# queue, the hub moves it on to the next one. It waits a moment first, so
# that a change of track or of group is not taken for a failure.
WATCHDOG_SETTLE_SECONDS: Final = 3
# A stop this soon after a panel's own command is that command's doing.
WATCHDOG_COMMAND_GRACE_SECONDS: Final = 15
# Skips this close together count as failures in a row.
WATCHDOG_WINDOW_SECONDS: Final = 120
WATCHDOG_MAX_SKIPS: Final = 3
# A speaker that stays unreachable this long while playing is reported.
WATCHDOG_UNAVAILABLE_SECONDS: Final = 20

# How many panel commands the hub remembers, for its diagnostics.
COMMAND_LOG_SIZE: Final = 100

WEATHER_RAIN_HOURS: Final = 4
# A rain sensor in Buienradar's format gives a value every five minutes;
# this many are taken together as one bar.
WEATHER_RAIN_STEPS: Final = 6

PAGE_LIGHTS: Final = "lights"
MAX_LIGHT_ROOMS: Final = 8
MAX_LIGHTS_PER_ROOM: Final = 12
MAX_SCENES_PER_ROOM: Final = 4
MAX_COVERS_PER_ROOM: Final = 8

PAGE_ENERGY: Final = "energy"
# Live power changes constantly; it is published at most this often.
ENERGY_LIVE_SECONDS: Final = 5
ENERGY_TODAY_MINUTES: Final = 5

# Options. Global settings apply to every panel; panel settings are stored
# per panel ID. Anything left empty falls back to automatic discovery from
# areas and the panel label.
CONF_WEATHER_ENTITY: Final = "weather_entity"
CONF_RAIN_ENTITY: Final = "rain_entity"
CONF_WINDER: Final = "winder"
CONF_PANELS: Final = "panels"
CONF_PANEL: Final = "panel"
CONF_CLIMATE: Final = "climate"
CONF_PLAYERS: Final = "players"
# Whether a panel also lists the speakers that belong to a Music Assistant
# group it offers. Left off, the group stands for them.
CONF_SHOW_GROUP_MEMBERS: Final = "show_group_members"
# Whether the hub moves a player on when a track fails (global).
CONF_MUSIC_WATCHDOG: Final = "music_watchdog"
CONF_LIGHT_AREAS: Final = "light_areas"
CONF_FAVOURITE_LIGHTS: Final = "favourite_lights"

PAGE_WINDER: Final = "winder"
# The watch winder's values, each mapped to an entity in the options.
WINDER_SENSOR_ROLES: Final = (
    "status",
    "turns_today",
    "turns_target",
    "turns_cw",
    "turns_ccw",
    "cycle_turns",
    "cycle_target",
    "next_cycle",
    "interval",
    "schedule_start",
    "schedule_end",
)
WINDER_ACTION_ROLES: Final = ("start", "stop")

# Sub-entries: each panel is a sub-entry of the hub, so it has its own
# settings and its own Configure button.
SUBENTRY_PANEL: Final = "panel"

CONF_ENERGY: Final = "energy"
CONF_CAR: Final = "car"
CONF_IDLE_SECONDS: Final = "idle_seconds"
CONF_SLEEP_SECONDS: Final = "sleep_seconds"
CONF_BRIGHTNESS_DAY: Final = "brightness_day"
CONF_BRIGHTNESS_NIGHT: Final = "brightness_night"
DEFAULT_IDLE_SECONDS: Final = 120
DEFAULT_SLEEP_SECONDS: Final = 0
DEFAULT_BRIGHTNESS_DAY: Final = 80
DEFAULT_BRIGHTNESS_NIGHT: Final = 20

PAGE_DISPLAY: Final = "display"

# Which idle screen a panel shows: by the time of day, always the clock over
# the weather, always the ring clock, or none (the pages stay up).
SAVER_AUTO: Final = "auto"
SAVERS: Final = (SAVER_AUTO, "clock", "ring", "none")
PAGE_CAR: Final = "ev"

ENERGY_ROLES: Final = (
    "grid_import",
    "grid_export",
    "solar",
    "battery_in",
    "battery_out",
)
ENERGY_POWER_ROLES: Final = (
    "grid_power",
    "grid_power_export",
    "solar_power",
    "battery_power",
)
# Gas is metered as energy or as volume, so these take any sensor.
ENERGY_METER_ROLES: Final = ("gas", "water")
CAR_SENSOR_ROLES: Final = (
    "soc",
    "range",
    "status",
    "plugged",
    "charging",
    "power",
    "limit",
    "finish",
)
CAR_ACTION_ROLES: Final = ("start", "stop")
# Whether panels are told when the car is plugged in and when charging
# starts, finishes or stops early.
CONF_CAR_NOTIFY: Final = "notify"

SERVICE_SEND_NOTIFICATION: Final = "send_notification"
ATTR_LEVEL: Final = "level"

# Shared state is sent again this long after a panel's list changed, so it
# arrives after the new list.
RESEND_SECONDS: Final = 1.0

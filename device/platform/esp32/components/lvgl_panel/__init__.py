"""ESPHome component that turns an ESP32 touchscreen board into an LVGL panel.

ESPHome supplies Wi-Fi, the clock and updates over the air. Everything the
panel shows comes from the shared core in device/core, which this component
builds in as an ESP-IDF component. The panel talks to the hub in Home
Assistant over MQTT and holds no entity IDs.
"""

from pathlib import Path

import esphome.codegen as cg
from esphome.components.esp32 import (
    add_idf_component,
    add_idf_sdkconfig_option,
    include_builtin_idf_component,
)
import esphome.config_validation as cv
from esphome.const import (
    CONF_BROKER,
    CONF_ID,
    CONF_PASSWORD,
    CONF_PORT,
    CONF_USERNAME,
)

CODEOWNERS = ["@paganl"]
DEPENDENCIES = ["esp32", "network", "psram"]
# The core brings its own LVGL, a newer release than ESPHome's.
CONFLICTS_WITH = ["lvgl"]

CONF_BASE_TOPIC = "base_topic"
CONF_BOARD = "board"
CONF_IDLE_TIMEOUT = "idle_timeout"

BOARDS = ("jc3248w535",)

# The firmware library next to this component, in the same checkout.
FIRMWARE_DIR = Path(__file__).resolve().parents[2] / "lvgl_panel_fw"

lvgl_panel_ns = cg.esphome_ns.namespace("lvgl_panel")
LvglPanel = lvgl_panel_ns.class_("LvglPanel", cg.Component)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(LvglPanel),
            cv.Optional(CONF_BOARD, default="jc3248w535"): cv.one_of(
                *BOARDS, lower=True
            ),
            cv.Required(CONF_BROKER): cv.string_strict,
            cv.Optional(CONF_PORT, default=1883): cv.port,
            cv.Optional(CONF_USERNAME, default=""): cv.string,
            cv.Optional(CONF_PASSWORD, default=""): cv.string,
            cv.Optional(CONF_BASE_TOPIC, default="lvgl"): cv.string_strict,
            cv.Optional(
                CONF_IDLE_TIMEOUT, default="120s"
            ): cv.positive_time_period_seconds,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    cv.only_with_framework("esp-idf"),
)

# LVGL, set up as device/lv_conf.h does it for the other platforms, except
# for 16-bit colour and memory from PSRAM (lv_mem_psram.c).
LVGL_OPTIONS = {
    "CONFIG_LV_CONF_SKIP": True,
    "CONFIG_LV_COLOR_DEPTH_16": True,
    "CONFIG_LV_USE_CUSTOM_MALLOC": True,
    "CONFIG_LV_USE_CLIB_STRING": True,
    "CONFIG_LV_USE_CLIB_SPRINTF": True,
    "CONFIG_LV_DEF_REFR_PERIOD": 16,
    "CONFIG_LV_DPI_DEF": 130,
    "CONFIG_LV_GRADIENT_MAX_STOPS": 8,
    "CONFIG_LV_USE_LOG": True,
    "CONFIG_LV_LOG_LEVEL_WARN": True,
    "CONFIG_LV_FONT_MONTSERRAT_14": True,
    "CONFIG_LV_FONT_MONTSERRAT_16": True,
    "CONFIG_LV_FONT_MONTSERRAT_20": True,
    "CONFIG_LV_FONT_MONTSERRAT_28": True,
    "CONFIG_LV_FONT_MONTSERRAT_48": True,
    "CONFIG_LV_FONT_DEFAULT_MONTSERRAT_16": True,
    "CONFIG_LV_THEME_DEFAULT_DARK": True,
    "CONFIG_LV_BUILD_EXAMPLES": False,
}


async def to_code(config):
    """Generate the code that starts the panel, and add what the build needs."""
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_mqtt_uri(f"mqtt://{config[CONF_BROKER]}:{config[CONF_PORT]}"))
    cg.add(var.set_mqtt_user(config[CONF_USERNAME]))
    cg.add(var.set_mqtt_password(config[CONF_PASSWORD]))
    cg.add(var.set_base_topic(config[CONF_BASE_TOPIC]))
    cg.add(var.set_idle_seconds(config[CONF_IDLE_TIMEOUT].total_seconds))

    add_idf_component(name="lvgl_panel_fw", path=str(FIRMWARE_DIR))
    # Parts of ESP-IDF that ESPHome leaves out unless a component asks.
    for builtin in ("esp_lcd", "esp_driver_i2c", "esp_driver_ledc", "mqtt", "json"):
        include_builtin_idf_component(builtin)

    for name, value in LVGL_OPTIONS.items():
        add_idf_sdkconfig_option(name, value)
    # The core's large static arrays live in PSRAM (lvgl_panel_fw/linker.lf).
    add_idf_sdkconfig_option("CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY", True)

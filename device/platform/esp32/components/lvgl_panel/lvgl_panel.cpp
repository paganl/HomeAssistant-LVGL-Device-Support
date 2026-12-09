#include "lvgl_panel.h"

#include "esphome/components/network/util.h"
#include "esphome/core/log.h"

namespace esphome::lvgl_panel {

static const char *const TAG = "lvgl_panel";

void LvglPanel::setup() { panel_app_start(&this->config_); }

void LvglPanel::loop() {
  if (!this->network_up_ && network::is_connected()) {
    this->network_up_ = true;
    panel_app_network_up();
    // Nothing more to do here: the panel reconnects to the broker by itself.
    this->disable_loop();
  }
}

void LvglPanel::dump_config() {
  ESP_LOGCONFIG(TAG,
                "LVGL panel:\n"
                "  Broker: %s\n"
                "  Base topic: %s\n"
                "  Idle after: %d s",
                this->config_.mqtt_uri, this->config_.base_topic, this->config_.idle_seconds);
}

}  // namespace esphome::lvgl_panel

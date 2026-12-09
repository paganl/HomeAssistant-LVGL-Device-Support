#pragma once

#include "esphome/core/component.h"

#include "panel_app.h"

namespace esphome::lvgl_panel {

/// Hosts the LVGL panel. The panel runs in a task of its own; this
/// component starts it and tells it when the network is up.
class LvglPanel : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::PROCESSOR; }

  void set_mqtt_uri(const char *uri) { this->config_.mqtt_uri = uri; }
  void set_mqtt_user(const char *user) { this->config_.mqtt_user = user; }
  void set_mqtt_password(const char *password) { this->config_.mqtt_password = password; }
  void set_base_topic(const char *base_topic) { this->config_.base_topic = base_topic; }
  void set_idle_seconds(int seconds) { this->config_.idle_seconds = seconds; }

 protected:
  panel_app_config_t config_{};
  bool network_up_{false};
};

}  // namespace esphome::lvgl_panel

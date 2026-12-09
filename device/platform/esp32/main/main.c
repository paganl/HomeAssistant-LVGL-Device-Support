/* The panel on an ESP32: the shared core on a Guition JC3248W535.
 *
 * This file only joins the pieces. The display, touch and network each have
 * their own file, and everything the panel shows comes from the core.
 */
#include <stdio.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "board.h"
#include "panel.h"
#include "ui.h"

#define FIRMWARE_VERSION "0.1.0"

static uint32_t tick(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void app_main(void)
{
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs);

    /* The panel's ID never changes: it comes from the chip's own address. */
    static char id[24];
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(id, sizeof(id), "esp32-%02x%02x%02x", mac[3], mac[4], mac[5]);

    static panel_info_t info = {
        .panel_id = id,
        .base_topic = CONFIG_PANEL_BASE_TOPIC,
        .hardware = BOARD_NAME,
        .firmware = FIRMWARE_VERSION,
        .width = BOARD_WIDTH,
        .height = BOARD_HEIGHT,
    };
    static const panel_transport_t transport = {net_publish, net_subscribe};

    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *display = display_init();
    touch_init(display);

    panel_init(&info, &transport);
    panel_set_backlight_handler(display_set_backlight);
    ui_set_idle_timeout(CONFIG_PANEL_IDLE_SECONDS);

    if (CONFIG_PANEL_WIFI_SSID[0] == '\0') {
        ESP_LOGE("panel", "no Wi-Fi network set: copy sdkconfig.secrets.example to sdkconfig.secrets");
        ui_show_message("No Wi-Fi set.\nSee sdkconfig.secrets.example");
    } else {
        net_start(id);
    }

    for (;;) {
        net_poll();
        uint32_t wait_ms = lv_timer_handler();
        if (wait_ms < 1) {
            wait_ms = 1;
        } else if (wait_ms > 10) {
            wait_ms = 10;
        }
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

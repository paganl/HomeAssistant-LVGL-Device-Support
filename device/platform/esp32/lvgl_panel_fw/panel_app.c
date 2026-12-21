/* The panel on an ESP32: the shared core on a Guition JC3248W535.
 *
 * This file only joins the pieces. The display, touch and MQTT each have
 * their own file, and everything the panel shows comes from the core. All of
 * it runs in one task, because LVGL may only be used from one.
 */
#include <stdio.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "panel.h"
#include "panel_app.h"
#include "ui.h"
#include "version.h"

#define FIRMWARE_VERSION PANEL_VERSION
#define UI_STACK_BYTES 32768

static uint32_t tick(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Messages from the hub are parsed with cJSON, and some are large: keep them
 * out of the scarce internal RAM. */
static void *json_malloc(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT);
}

static void ui_task(void *argument)
{
    const panel_app_config_t *config = argument;

    /* The panel's ID never changes: it comes from the chip's own address. */
    static char id[24];
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(id, sizeof(id), "esp32-%02x%02x%02x", mac[3], mac[4], mac[5]);

    static panel_info_t info = {
        .hardware = BOARD_NAME,
        .firmware = FIRMWARE_VERSION,
        .width = BOARD_WIDTH,
        .height = BOARD_HEIGHT,
    };
    info.panel_id = id;
    info.base_topic = config->base_topic;
    static const panel_transport_t transport = {net_publish, net_subscribe};

    cJSON_Hooks hooks = {json_malloc, heap_caps_free};
    cJSON_InitHooks(&hooks);

    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *display = display_init();
    touch_init(display);

    panel_init(&info, &transport);
    panel_set_backlight_handler(display_set_backlight);
    ui_set_idle_timeout(config->idle_seconds);
    net_start(id, config->mqtt_uri, config->mqtt_user, config->mqtt_password);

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

void panel_app_start(const panel_app_config_t *config)
{
    /* On the first core, at the lowest priority that still runs. ESPHome's own
     * loop, which serves updates over the air, the dashboard and the logs,
     * runs on the second core: the UI redraws for long stretches and must
     * never take that core from it. */
    xTaskCreatePinnedToCore(ui_task, "panel_ui", UI_STACK_BYTES, (void *)config, 1, NULL, 0);
}

void panel_app_network_up(void)
{
    net_network_up();
}

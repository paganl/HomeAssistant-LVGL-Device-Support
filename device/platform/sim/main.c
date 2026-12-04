/* Desktop simulator: the panel in an SDL window, talking to a real broker.
 *
 *   panel_sim --host homeassistant.local --user panel --password secret
 *   panel_sim --demo            (sample data, no broker)
 */
#include <mosquitto.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "panel.h"
#include "ui.h"

#define RECONNECT_MS 3000

static struct mosquitto *client;
static bool connected;

static uint32_t tick(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

static void publish(const char *topic, const char *payload, int qos, bool retain)
{
    if (client != NULL) {
        mosquitto_publish(client, NULL, topic, (int)strlen(payload), payload, qos, retain);
    } else {
        printf("publish %s %s\n", topic, payload);
    }
}

static void subscribe(const char *filter, int qos)
{
    if (client != NULL) {
        mosquitto_subscribe(client, NULL, filter, qos);
    }
}

static void on_connect(struct mosquitto *mosq, void *user, int result)
{
    LV_UNUSED(mosq);
    LV_UNUSED(user);
    if (result == 0) {
        connected = true;
        panel_on_connected();
    } else {
        fprintf(stderr, "broker refused the connection: %s\n", mosquitto_connack_string(result));
    }
}

static void on_disconnect(struct mosquitto *mosq, void *user, int result)
{
    LV_UNUSED(mosq);
    LV_UNUSED(user);
    LV_UNUSED(result);
    connected = false;
    panel_on_disconnected();
}

static void on_message(struct mosquitto *mosq, void *user, const struct mosquitto_message *msg)
{
    LV_UNUSED(mosq);
    LV_UNUSED(user);
    panel_on_message(msg->topic, msg->payload, (size_t)msg->payloadlen);
}

static const char *option(int argc, char **argv, const char *name, const char *fallback)
{
    for (int i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], name) == 0) {
            return argv[i + 1];
        }
    }
    return fallback;
}

static bool flag(int argc, char **argv, const char *name)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], name) == 0) {
            return true;
        }
    }
    return false;
}

int main(int argc, char **argv)
{
    const char *host = option(argc, argv, "--host", "localhost");
    int port = atoi(option(argc, argv, "--port", "1883"));
    const char *user = option(argc, argv, "--user", NULL);
    const char *password = option(argc, argv, "--password", NULL);
    bool demo = flag(argc, argv, "--demo");

    static panel_info_t info = {NULL, NULL, "simulator", "0.1.0", 800, 480};
    info.panel_id = option(argc, argv, "--panel-id", "sim-0001");
    info.base_topic = option(argc, argv, "--base-topic", "lvgl");
    static const panel_transport_t transport = {publish, subscribe};

    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *display = lv_sdl_window_create(info.width, info.height);
    if (display == NULL) {
        fprintf(stderr, "cannot open the simulator window\n");
        return 1;
    }
    lv_sdl_window_set_title(display, "LVGL panel simulator");
    lv_sdl_mouse_create();
    panel_init(&info, &transport);
    ui_set_idle_timeout(atoi(option(argc, argv, "--idle-seconds", "120")));

    if (demo) {
        panel_on_connected();
        panel_demo_load(option(argc, argv, "--lang", "en"));
    } else {
        mosquitto_lib_init();
        client = mosquitto_new(info.panel_id, true, NULL);
        if (user != NULL) {
            mosquitto_username_pw_set(client, user, password);
        }
        mosquitto_will_set(client, panel_status_topic(), (int)strlen(PANEL_STATUS_OFFLINE),
                           PANEL_STATUS_OFFLINE, 1, true);
        mosquitto_connect_callback_set(client, on_connect);
        mosquitto_disconnect_callback_set(client, on_disconnect);
        mosquitto_message_callback_set(client, on_message);
        if (mosquitto_connect(client, host, port, 30) != MOSQ_ERR_SUCCESS) {
            fprintf(stderr, "cannot reach broker %s:%d, retrying\n", host, port);
        }
    }

    uint32_t last_attempt = tick();
    for (;;) {
        lv_timer_handler();
        if (client != NULL) {
            int result = mosquitto_loop(client, 0, 1);
            if (result != MOSQ_ERR_SUCCESS && tick() - last_attempt > RECONNECT_MS) {
                last_attempt = tick();
                if (connected) {
                    on_disconnect(client, NULL, result);
                }
                mosquitto_reconnect(client);
            }
        }
        usleep(5000);
    }
}

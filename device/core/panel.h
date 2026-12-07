/* Public interface of the shared panel core.
 *
 * A platform (simulator, Raspberry Pi, ESP32) creates the LVGL display and
 * input devices, supplies a transport, and forwards connection events and
 * messages. Everything else lives in the core. */
#ifndef PANEL_H
#define PANEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PANEL_CONTRACT_VERSION 1

typedef struct {
    void (*publish)(const char *topic, const char *payload, int qos, bool retain);
    void (*subscribe)(const char *filter, int qos);
} panel_transport_t;

typedef struct {
    const char *panel_id;   /* stable hardware-derived ID */
    const char *base_topic; /* e.g. "lvgl" */
    const char *hardware;   /* e.g. "simulator", "rpi-7in" */
    const char *firmware;   /* e.g. "0.1.0" */
    int width;
    int height;
} panel_info_t;

/* Album art. The core cannot fetch pictures itself: a platform that can
 * registers a function that fetches the picture at an address, decodes it and
 * scales it to a square of the given size. When it is done the platform
 * calls panel_art_ready on the UI thread with size x size pixels of red,
 * green and blue, or with NULL if the picture could not be had. Without a
 * fetcher the music page keeps its drawn disc. */
#define PANEL_ART_SIZE 408
typedef void (*panel_art_fetch_t)(const char *url, int size);
void panel_set_art_fetcher(panel_art_fetch_t fetch);
void panel_art_ready(const char *url, const uint8_t *rgb, int size);

/* Build the UI on the default display. Call once, after lv_init() and after
 * the display exists. The structs must outlive the panel. */
void panel_init(const panel_info_t *info, const panel_transport_t *transport);

/* Transport events. */
void panel_on_connected(void);
void panel_on_disconnected(void);
void panel_on_message(const char *topic, const char *payload, size_t len);

/* Topic of the last-will message a platform must register before connecting,
 * and its payload. The buffer is owned by the core. */
const char *panel_status_topic(void);

/* The panel's ID, as shown in Home Assistant. */
const char *panel_id(void);
#define PANEL_STATUS_ONLINE "online"
#define PANEL_STATUS_OFFLINE "offline"

/* Give the core a way to set the real backlight, 0 to 100. Without one the
 * core dims the picture instead, which is what the simulator shows. */
void panel_set_backlight_handler(void (*handler)(int percent));

/* Send an intent to the hub. value_json is a JSON fragment such as "21.5" or
 * "\"heat\"". */
void panel_send_command(const char *page, const char *action, const char *key,
                        const char *value_json);

/* Feed built-in sample data through the normal message path, so the UI can be
 * seen without a broker. */
void panel_demo_load(const char *language);

#endif /* PANEL_H */

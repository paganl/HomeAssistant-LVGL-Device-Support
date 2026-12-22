/* The panel on SDL: a window on a desktop (the simulator), or the whole screen
 * of a Raspberry Pi, talking to a real broker.
 *
 *   panel_sim --host homeassistant.local --user panel --password secret
 *   panel_sim --demo            (sample data, no broker)
 *   panel_sim --fullscreen --backlight auto      (on a Raspberry Pi)
 *
 * Every option can also be given in the environment, as PANEL_ plus the
 * option's name in capitals: --panel-id is PANEL_PANEL_ID. That keeps the
 * broker password off the command line.
 */
#include <SDL2/SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <mosquitto.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "panel.h"
#include "art.h"
#include "art.h"
#include "touch.h"
#include "ui.h"
#include "netinfo.h"
#include "update.h"
#include "version.h"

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

/* The value of an option in the environment: --panel-id is PANEL_PANEL_ID. */
static const char *from_environment(const char *name)
{
    char variable[48] = "PANEL_";
    size_t length = strlen(variable);
    for (const char *c = name + 2; *c != '\0' && length < sizeof(variable) - 1; c++) {
        variable[length++] = *c == '-' ? '_' : (char)toupper((unsigned char)*c);
    }
    variable[length] = '\0';
    const char *value = getenv(variable);
    return value != NULL && value[0] != '\0' ? value : NULL;
}

static const char *option(int argc, char **argv, const char *name, const char *fallback)
{
    for (int i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], name) == 0) {
            return argv[i + 1];
        }
    }
    const char *value = from_environment(name);
    return value != NULL ? value : fallback;
}

static bool flag(int argc, char **argv, const char *name)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], name) == 0) {
            return true;
        }
    }
    const char *value = from_environment(name);
    return value != NULL && strcmp(value, "0") != 0 && strcmp(value, "false") != 0;
}

/* ---- Backlight, through the kernel's /sys/class/backlight ---- */

static char backlight_dir[300];
static int backlight_max;

static int read_number(const char *dir, const char *name)
{
    char path[340];
    int value = -1;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *file = fopen(path, "r");
    if (file != NULL) {
        if (fscanf(file, "%d", &value) != 1) {
            value = -1;
        }
        fclose(file);
    }
    return value;
}

static void write_number(const char *name, int value)
{
    char path[340];
    snprintf(path, sizeof(path), "%s/%s", backlight_dir, name);
    FILE *file = fopen(path, "w");
    if (file != NULL) {
        fprintf(file, "%d\n", value);
        fclose(file);
    }
}

/* 0 turns the backlight off; 1 to 100 is the brightness. */
static void set_backlight(int percent)
{
    static int last = -1;
    if (percent == last) {
        return;
    }
    last = percent;
    if (percent <= 0) {
        write_number("bl_power", 4);
        return;
    }
    int level = backlight_max * percent / 100;
    write_number("brightness", level < 1 ? 1 : level);
    write_number("bl_power", 0);
}

/* Use the named backlight, or with "auto" the first one the kernel lists. */
static void backlight_init(const char *choice)
{
    if (strcmp(choice, "auto") != 0) {
        snprintf(backlight_dir, sizeof(backlight_dir), "%s", choice);
    } else {
        DIR *dir = opendir("/sys/class/backlight");
        struct dirent *entry;
        while (dir != NULL && (entry = readdir(dir)) != NULL) {
            if (entry->d_name[0] != '.') {
                snprintf(backlight_dir, sizeof(backlight_dir), "/sys/class/backlight/%s",
                         entry->d_name);
                break;
            }
        }
        if (dir != NULL) {
            closedir(dir);
        }
    }
    backlight_max = backlight_dir[0] != '\0' ? read_number(backlight_dir, "max_brightness") : -1;
    if (backlight_max <= 0) {
        fprintf(stderr, "no usable backlight (%s); the picture is darkened instead\n",
                backlight_dir[0] != '\0' ? backlight_dir : "none found");
        return;
    }
    printf("backlight: %s\n", backlight_dir);
    panel_set_backlight_handler(set_backlight);
}

int main(int argc, char **argv)
{
    const char *host = option(argc, argv, "--host", "localhost");
    int port = atoi(option(argc, argv, "--port", "1883"));
    const char *user = option(argc, argv, "--user", NULL);
    const char *password = option(argc, argv, "--password", NULL);
    bool demo = flag(argc, argv, "--demo");

    bool fullscreen = flag(argc, argv, "--fullscreen");
    const char *backlight = option(argc, argv, "--backlight", NULL);
    int rotate = atoi(option(argc, argv, "--rotate", "0"));
    const char *snapshot = option(argc, argv, "--snapshot", NULL);
    const char *touch = option(argc, argv, "--touch", NULL);

    static panel_info_t info = {NULL, NULL, NULL, PANEL_VERSION, 800, 480, NULL};
    info.hardware = option(argc, argv, "--hardware", "simulator");
    info.width = atoi(option(argc, argv, "--width", "800"));
    info.height = atoi(option(argc, argv, "--height", "480"));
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
    /* Touch comes from the input device when one is named, and otherwise from
     * SDL, which is also what makes the mouse work in a window. Never both:
     * every tap would count twice. */
    if (touch == NULL || !touch_init(display, touch)) {
        lv_sdl_mouse_create();
    }
    if (rotate == 180) {
        /* For a screen mounted upside down. LVGL turns touches to match. */
        lv_display_set_rotation(display, LV_DISPLAY_ROTATION_180);
    } else if (rotate != 0) {
        fprintf(stderr, "--rotate must be 0 or 180\n");
        return 1;
    }
    if (fullscreen) {
        SDL_Window *window = lv_sdl_window_get_window(display);
        if (window != NULL) {
            SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
        }
        SDL_ShowCursor(SDL_DISABLE);
    }
    /* On a Raspberry Pi the installer names the build this system takes and
     * the updater's folder; with both, the panel can be updated from Home
     * Assistant. */
    const char *update_dir = option(argc, argv, "--update-dir", NULL);
    info.ota = option(argc, argv, "--ota", NULL);
    if (info.ota != NULL && update_dir != NULL && !demo) {
        update_init(update_dir, info.firmware);
    } else {
        info.ota = NULL;
    }
    panel_init(&info, &transport);
    netinfo_init(host, port, update_dir);
    if (backlight != NULL) {
        backlight_init(backlight);
    }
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
    uint32_t started = tick();
    art_init();
    art_init();
    for (;;) {
        lv_timer_handler();
        update_poll();
        art_poll();
        art_poll();
        if (snapshot != NULL && tick() - started > 2000) {
            /* Save what is on screen to a BMP file and stop: a way to check
             * the picture on a machine with no display. */
            SDL_Renderer *renderer = SDL_GetRenderer(lv_sdl_window_get_window(display));
            SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormat(0, info.width, info.height, 32,
                                                               SDL_PIXELFORMAT_ARGB8888);
            if (renderer == NULL || shot == NULL ||
                SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888, shot->pixels,
                                     shot->pitch) != 0 ||
                SDL_SaveBMP(shot, snapshot) != 0) {
                fprintf(stderr, "cannot save %s: %s\n", snapshot, SDL_GetError());
                return 1;
            }
            return 0;
        }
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

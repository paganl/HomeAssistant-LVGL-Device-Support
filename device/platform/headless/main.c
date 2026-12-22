/* Headless renderer: draws the panel into memory with sample data and writes
 * a BMP. Needs no display, SDL or broker, so it runs in CI.
 *
 *   panel_headless --lang nl --page 0 --out climate.bmp
 *   panel_headless --page 1 --music-view 1 --out browse.bmp
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "i18n.h"
#include "lvgl.h"
#include "panel.h"
#include "version.h"
#include "ui.h"

static uint32_t now_ms;

static uint32_t tick(void)
{
    return now_ms;
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    LV_UNUSED(area);
    LV_UNUSED(pixels);
    lv_display_flush_ready(display);
}

static void publish(const char *topic, const char *payload, int qos, bool retain)
{
    LV_UNUSED(qos);
    LV_UNUSED(retain);
    printf("publish %s %s\n", topic, payload);
}

static void subscribe(const char *filter, int qos)
{
    LV_UNUSED(qos);
    printf("subscribe %s\n", filter);
}

/* --cover: a file of PANEL_ART_SIZE squared pixels of red, green and blue,
 * handed over as the cover of what is playing. */
static const char *cover_path;

static void fetch_cover(const char *url, int size)
{
    static uint8_t pixels[PANEL_ART_SIZE * PANEL_ART_SIZE * 3];
    FILE *file = fopen(cover_path, "rb");
    bool read = file != NULL && fread(pixels, 1, sizeof(pixels), file) == sizeof(pixels);
    if (file != NULL) {
        fclose(file);
    }
    panel_art_ready(url, read ? pixels : NULL, size);
}

static int write_bmp(const char *path, const uint8_t *pixels, int width, int height)
{
    int row = (width * 3 + 3) & ~3;
    uint32_t size = 54 + (uint32_t)row * height;
    uint8_t header[54] = {'B', 'M'};
    memcpy(header + 2, &size, 4);
    header[10] = 54;
    header[14] = 40;
    memcpy(header + 18, &width, 4);
    int32_t top_down = -height;
    memcpy(header + 22, &top_down, 4);
    header[26] = 1;
    header[28] = 24;
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return -1;
    }
    fwrite(header, 1, sizeof(header), file);
    uint8_t *line = calloc(1, row);
    for (int y = 0; y < height; y++) {
        const uint8_t *src = pixels + (size_t)y * width * 4;
        for (int x = 0; x < width; x++) {
            memcpy(line + x * 3, src + x * 4, 3);
        }
        fwrite(line, 1, row, file);
    }
    free(line);
    return fclose(file);
}

static void sample_network(panel_network_t *out)
{
    snprintf(out->connection, sizeof(out->connection), "wifi");
    snprintf(out->ssid, sizeof(out->ssid), "Home-IoT");
    out->rssi = -58;
    snprintf(out->ip, sizeof(out->ip), "192.168.1.42");
    snprintf(out->mac, sizeof(out->mac), "dc:a6:32:3f:a9:1c");
    snprintf(out->host, sizeof(out->host), "panel-living");
    snprintf(out->broker, sizeof(out->broker), "192.168.1.10:1883");
    snprintf(out->update, sizeof(out->update), "OK, " PANEL_VERSION);
}

int main(int argc, char **argv)
{
    const char *language = "en", *out = "panel.bmp", *condition = NULL;
    int width = 800, height = 480, page = 0, music_view = 0, idle = 0, lights_view = 0, light = 1, brightness = 0, toast = 0, notify = 0, seconds = 1, follow = 0, night = 0, hide = 0, modes = 0, group = 0, amounts = 0, paused = 0, show_info = 0;
    const char *saver = NULL;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--lang") == 0) {
            language = argv[i + 1];
        } else if (strcmp(argv[i], "--out") == 0) {
            out = argv[i + 1];
        } else if (strcmp(argv[i], "--page") == 0) {
            page = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--lights-view") == 0) {
            lights_view = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--light") == 0) {
            light = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--climate-modes") == 0) {
            modes = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--night") == 0) {
            night = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--hide") == 0) {
            hide = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--rain-amounts") == 0) {
            amounts = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--music-group") == 0) {
            group = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--music-paused") == 0) {
            paused = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--cover") == 0) {
            cover_path = argv[i + 1];
        } else if (strcmp(argv[i], "--music-follow") == 0) {
            follow = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--info") == 0) {
            show_info = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--saver") == 0) {
            saver = argv[i + 1];
        } else if (strcmp(argv[i], "--notify") == 0) {
            notify = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--seconds") == 0) {
            seconds = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--toast") == 0) {
            toast = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--brightness") == 0) {
            brightness = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--idle") == 0) {
            idle = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--condition") == 0) {
            condition = argv[i + 1];
        } else if (strcmp(argv[i], "--music-view") == 0) {
            music_view = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--width") == 0) {
            width = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--height") == 0) {
            height = atoi(argv[i + 1]);
        }
    }

    lv_init();
    lv_tick_set_cb(tick);
    size_t bytes = (size_t)width * height * 4;
    uint8_t *framebuffer = calloc(1, bytes);
    lv_display_t *display = lv_display_create(width, height);
    lv_display_set_buffers(display, framebuffer, NULL, bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);

    static panel_info_t info = {"headless", "lvgl", "headless", PANEL_VERSION, 0, 0, NULL};
    static const panel_transport_t transport = {publish, subscribe};
    info.width = width;
    info.height = height;
    panel_init(&info, &transport);
    panel_on_connected();
    panel_demo_load(language);
    ui_show_page(page);
    if (condition != NULL) {
        char sample[160];
        snprintf(sample, sizeof(sample),
                 "{\"available\":true,\"condition\":\"%s\",\"is_day\":%s,\"temp\":8}",
                 condition, idle == 2 ? "false" : "true");
        cJSON *model = cJSON_Parse(sample);
        weather_set(model);
        cJSON_Delete(model);
    }
    if (toast == 1) {
        ui_toast(LV_SYMBOL_PLAY "  NPO Radio 2", false);
    } else if (toast == 2) {
        ui_toast("No response from Home Assistant", true);
    }
    if (modes != 0) {
        extern void page_climate_show_modes(void);
        page_climate_show_modes();
    }
    if (hide != 0) {
        /* Energy, the car and the winder are not set up: their pages go. */
        extern void panel_inject_shared(const char *suffix, const char *payload);
        panel_inject_shared("energy/today", "{\"available\":false}");
        panel_inject_shared("ev/state", "{\"available\":false}");
        panel_inject_shared("winder/state", "{\"available\":false}");
    }
    ui_set_night(night != 0);
    if (amounts != 0) {
        /* Rain as amounts for half hours, as a rain sensor gives it. */
        extern void panel_inject_shared(const char *suffix, const char *payload);
        char weather[512];
        long at = (long)time(NULL) / 1800 * 1800;
        snprintf(weather, sizeof(weather),
                 "{\"available\":true,\"condition\":\"rainy\",\"is_day\":true,\"temp\":11.5,"
                 "\"unit\":\"\xC2\xB0\x43\",\"rain_next_hours\":["
                 "{\"at\":%ld,\"mm\":0.1},{\"at\":%ld,\"mm\":0},"
                 "{\"at\":%ld,\"mm\":1.2},{\"at\":%ld,\"mm\":3.4}]}",
                 at, at + 1800, at + 3600, at + 5400);
        panel_inject_shared("weather", weather);
    }
    if (group != 0) {
        /* The kitchen plays in step with the living room. */
        extern void panel_inject_shared(const char *suffix, const char *payload);
        panel_inject_shared("media/p2/state",
                            "{\"available\":true,\"state\":\"playing\",\"title\":\"Blue in Green\","
                            "\"volume\":25,\"can_group\":true,\"group\":[\"p1\"]}");
    }
    if (cover_path != NULL) {
        extern void panel_inject_shared(const char *suffix, const char *payload);
        panel_set_art_fetcher(fetch_cover);
        panel_inject_shared("media/p1/state",
                            "{\"available\":true,\"state\":\"playing\",\"title\":\"Blue in Green\","
                            "\"artist\":\"Miles Davis\",\"album\":\"Kind of Blue\",\"duration\":337,"
                            "\"position\":94,\"volume\":40,\"image\":\"http://cover\"}");
    }
    if (paused != 0) {
        /* The player on show is paused: it must not look like playing. */
        extern void panel_inject_shared(const char *suffix, const char *payload);
        panel_inject_shared("media/p1/state",
                            "{\"available\":true,\"state\":\"paused\",\"title\":\"Blue in Green\","
                            "\"artist\":\"Miles Davis\",\"album\":\"Kind of Blue\",\"duration\":337,"
                            "\"position\":94,\"volume\":40,\"can_group\":true}");
    }
    if (follow != 0) {
        /* The player on show stops and another starts, as when music is
         * started from another device: the page should follow it. */
        extern void panel_inject_shared(const char *suffix, const char *payload);
        panel_inject_shared("media/p1/state", "{\"available\":true,\"state\":\"idle\",\"volume\":40}");
        panel_inject_shared("media/p2/state",
                            "{\"available\":true,\"state\":\"playing\",\"title\":\"NPO Radio 2\","
                            "\"volume\":25}");
    }
    if (saver != NULL) {
        /* The idle screen chosen in Home Assistant, whatever the time of day. */
        extern void panel_inject(const char *suffix, const char *payload);
        char display[160];
        snprintf(display, sizeof(display),
                 "{\"night\":%s,\"brightness\":80,\"idle_after_s\":120,\"sleep_after_s\":0,"
                 "\"saver\":\"%s\",\"auto\":true}",
                 night != 0 ? "true" : "false", saver);
        panel_inject("state/display", display);
    }
    /* The idle screen comes first, so that a notification arrives while it
     * is showing, as it mostly does. */
    if (idle != 0) {
        ui_show_idle(true);
    }
    if (notify != 0) {
        /* 1 a car notification, 2 an alert, 3 the list of recent ones,
         * 4 the list after the middle one was removed. */
        extern void panel_inject(const char *suffix, const char *payload);
        panel_inject("notify", "{\"id\":\"n1\",\"level\":\"info\",\"wake\":true,"
                               "\"title\":\"Laundry\",\"message\":\"The washing machine has finished\"}");
        panel_inject("notify", "{\"id\":\"n2\",\"level\":\"warning\",\"wake\":true,"
                               "\"message\":\"The back door has been open for ten minutes\"}");
        if (notify == 2) {
            panel_inject("notify", "{\"id\":\"n3\",\"level\":\"alert\",\"wake\":true,"
                                   "\"title\":\"Water leak\",\"message\":\"Moisture detected under the kitchen sink\"}");
        } else {
            panel_inject("notify", "{\"id\":\"n3\",\"level\":\"info\",\"wake\":true,"
                                   "\"code\":\"car_charging_finished\"}");
        }
        if (notify >= 3) {
            notify_open_list();
        }
        if (notify == 4) {
            notify_dismiss(1);
        }
    }
    if (brightness != 0) {
        ui_set_brightness(brightness);
    }
    if (show_info != 0) {
        /* The hidden information screen, with a network to show. */
        extern void panel_inject(const char *suffix, const char *payload);
        panel_inject("config", "{\"contract\":1,\"language\":\"en\",\"name\":\"Living room\",\"hub_version\":\"" PANEL_VERSION "\","
                               "\"pages\":[\"climate\"],\"shared\":[],\"rev\":\"info\"}");
        i18n_set_language(language);
        panel_set_network_handler(sample_network);
        info_show(true);
    }
    if (lights_view == 9) {
        extern void panel_inject(const char *suffix, const char *payload);
        panel_inject("state/lights", "{\"rooms\":[]}");
    } else if (lights_view != 0) {
        page_lights_show_view(lights_view, light);
    }
    if (music_view == 3) {
        /* The search view, as after typing "miles d" and getting an answer. */
        extern void panel_inject(const char *suffix, const char *payload);
        extern void page_music_demo_search(const char *text);
        page_music_demo_search("miles d");
        panel_inject("search",
                     "{\"query\":\"miles d\",\"results\":["
                     "{\"key\":\"s1\",\"name\":\"Miles Davis\",\"sub\":\"\",\"kind\":\"artist\"},"
                     "{\"key\":\"s2\",\"name\":\"Kind of Blue\",\"sub\":\"Miles Davis\",\"kind\":\"album\"},"
                     "{\"key\":\"s3\",\"name\":\"Blue in Green\",\"sub\":\"Miles Davis\",\"kind\":\"track\"},"
                     "{\"key\":\"s4\",\"name\":\"So What\",\"sub\":\"Miles Davis\",\"kind\":\"track\"},"
                     "{\"key\":\"s5\",\"name\":\"Miles Davis Radio\",\"sub\":\"\",\"kind\":\"radio\"}]}");
    }
    if (music_view != 0) {
        page_music_show_view(music_view);
    }

    for (int i = 0; i < 60 * seconds; i++) {
        now_ms += 16;
        lv_timer_handler();
    }
    if (write_bmp(out, framebuffer, width, height) != 0) {
        fprintf(stderr, "cannot write %s\n", out);
        return 1;
    }
    printf("wrote %s (%dx%d)\n", out, width, height);
    return 0;
}

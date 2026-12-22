/* The information screen: what the panel is, how it is connected and how
 * fresh its data is. It is for whoever looks after the panel, so it is
 * hidden: three taps in the top right corner of the screen open it. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "panel.h"
#include "ui.h"
#include "widgets.h"

#define TAPS 3
#define TAP_WINDOW_MS 2000
#define CLOSE_AFTER_S 60
#define COLOR_GOOD lv_color_hex(0x6fd08c)
#define COLOR_WARN lv_color_hex(0xffb454)
#define COLOR_LABEL lv_color_hex(0xa3afbd)
#define COLOR_OFF lv_color_hex(0x3a4756)

/* Where data comes from, in the order it is listed. */
typedef struct {
    const char *key;
    str_id_t name;
    uint32_t at; /* seconds since the panel started; 0 is never */
} source_t;

static source_t sources[] = {
    {"climate", STR_PAGE_CLIMATE, 0}, {"music", STR_PAGE_MUSIC, 0},
    {"lights", STR_PAGE_LIGHTS, 0},   {"energy", STR_PAGE_ENERGY, 0},
    {"ev", STR_PAGE_EV, 0},           {"winder", STR_PAGE_WINDER, 0},
    {"weather", STR_INFO_WEATHER, 0},
};
#define SOURCE_COUNT ((int)(sizeof(sources) / sizeof(sources[0])))

/* The values that change while the screen is open. */
enum {
    VALUE_UPTIME,
    VALUE_MEMORY,
    VALUE_CONNECTION,
    VALUE_SSID,
    VALUE_SIGNAL,
    VALUE_IP,
    VALUE_LINK,
    VALUE_SINCE,
    VALUE_RECONNECTS,
    VALUE_LAST_DATA,
    VALUE_BRIGHTNESS,
    VALUE_SAVER,
    VALUE_IDLE,
    VALUE_SLEEP,
    VALUE_CLOCK,
    VALUE_COUNT
};

static int screen_width, screen_height;
static bool small;
static lv_obj_t *overlay;
static lv_obj_t *values[VALUE_COUNT];
static lv_obj_t *source_values[SOURCE_COUNT];
static lv_obj_t *signal_bars[4];
static lv_obj_t *link_dot;
static lv_timer_t *ticker;
static int seconds_open;
/* Seconds since the panel started, counted here: the clock on the wall can
 * jump, as it does on an ESP32 when the time first arrives. Starts at 1 so
 * that 0 can mean never. */
static uint32_t uptime = 1;
static panel_network_cb_t network_handler;

static uint32_t tap_times[TAPS];
static lv_indev_t *watched[4];

void panel_set_network_handler(panel_network_cb_t handler)
{
    network_handler = handler;
}

void info_note(const char *key)
{
    for (int i = 0; i < SOURCE_COUNT; i++) {
        if (strcmp(sources[i].key, key) == 0) {
            sources[i].at = uptime;
            return;
        }
    }
}

/* ---- Text ------------------------------------------------------------- */

/* A length of time in its largest whole unit: 45 s, 12 min, 3 h, 2 d. */
static void format_span(char *dest, size_t size, long seconds)
{
    if (seconds < 0) {
        seconds = 0;
    }
    if (seconds < 60) {
        snprintf(dest, size, "%ld s", seconds);
    } else if (seconds < 3600) {
        snprintf(dest, size, "%ld min", seconds / 60);
    } else if (seconds < 86400) {
        snprintf(dest, size, "%ld %s %ld min", seconds / 3600, tr(STR_INFO_HOURS),
                 seconds % 3600 / 60);
    } else {
        snprintf(dest, size, "%ld d %ld %s", seconds / 86400, seconds % 86400 / 3600,
                 tr(STR_INFO_HOURS));
    }
}

static void format_ago(char *dest, size_t size, uint32_t at)
{
    char span[32];
    if (at == 0) {
        snprintf(dest, size, "-");
        return;
    }
    format_span(span, sizeof(span), (long)(uptime - at));
    snprintf(dest, size, tr(STR_INFO_AGO), span);
}

/* A wait set in seconds, 0 meaning never. */
static void format_wait(char *dest, size_t size, int seconds)
{
    if (seconds <= 0) {
        snprintf(dest, size, "%s", tr(STR_INFO_NEVER));
    } else {
        format_span(dest, size, seconds);
    }
}

static void set_value(int index, const char *text)
{
    if (values[index] != NULL) {
        lv_label_set_text(values[index], text[0] != '\0' ? text : "-");
    }
}

/* ---- Filling in -------------------------------------------------------- */

static void fill(void)
{
    char text[96];
    time_t now = time(NULL);
    const panel_link_t *link = panel_link();
    ui_display_t display;
    ui_display_get(&display);
    panel_network_t network;
    memset(&network, 0, sizeof(network));
    if (network_handler != NULL) {
        network_handler(&network);
    }

    format_span(text, sizeof(text), (long)uptime);
    set_value(VALUE_UPTIME, text);
    if (network.free_memory > 0) {
        snprintf(text, sizeof(text), "%ld kB", network.free_memory / 1024);
        set_value(VALUE_MEMORY, text);
    }

    set_value(VALUE_CONNECTION, strcmp(network.connection, "wifi") == 0       ? "Wi-Fi"
                                : strcmp(network.connection, "ethernet") == 0 ? tr(STR_INFO_CABLE)
                                                                              : "");
    set_value(VALUE_SSID, network.ssid);
    set_value(VALUE_IP, network.ip);
    /* Four bars from the signal strength: -55 dBm and better is full. */
    int bars = network.rssi == 0    ? 0
               : network.rssi >= -55 ? 4
               : network.rssi >= -67 ? 3
               : network.rssi >= -78 ? 2
                                     : 1;
    for (int i = 0; i < 4; i++) {
        if (signal_bars[i] != NULL) {
            lv_obj_set_style_bg_color(
                signal_bars[i], i < bars ? (bars >= 3 ? COLOR_GOOD : COLOR_WARN) : COLOR_OFF, 0);
        }
    }
    if (network.rssi != 0) {
        snprintf(text, sizeof(text), "%d dBm", network.rssi);
        set_value(VALUE_SIGNAL, text);
    } else {
        set_value(VALUE_SIGNAL, "");
    }

    set_value(VALUE_LINK, tr(link->connected ? STR_INFO_CONNECTED : STR_INFO_DISCONNECTED));
    if (link_dot != NULL) {
        lv_obj_set_style_bg_color(link_dot, link->connected ? COLOR_GOOD : COLOR_WARN, 0);
    }
    if (link->connected && link->since != 0) {
        format_span(text, sizeof(text), (long)(uptime - link->since));
        set_value(VALUE_SINCE, text);
    } else {
        set_value(VALUE_SINCE, "");
    }
    snprintf(text, sizeof(text), "%d", link->reconnects);
    set_value(VALUE_RECONNECTS, text);
    format_ago(text, sizeof(text), link->last_message);
    set_value(VALUE_LAST_DATA, text);

    snprintf(text, sizeof(text), "%d %% (%s)", display.brightness,
             !display.automatic ? "HA" : tr(display.night ? STR_INFO_NIGHT : STR_INFO_DAY));
    set_value(VALUE_BRIGHTNESS, text);
    set_value(VALUE_SAVER, tr(display.saver == UI_SAVER_CLOCK  ? STR_SAVER_CLOCK
                              : display.saver == UI_SAVER_RING ? STR_SAVER_RING
                              : display.saver == UI_SAVER_NONE ? STR_SAVER_NONE
                                                               : STR_SAVER_AUTO));
    format_wait(text, sizeof(text), display.saver == UI_SAVER_NONE ? 0 : display.idle_seconds);
    set_value(VALUE_IDLE, text);
    format_wait(text, sizeof(text), display.sleep_seconds);
    set_value(VALUE_SLEEP, text);

    for (int i = 0; i < SOURCE_COUNT; i++) {
        if (source_values[i] != NULL) {
            format_ago(text, sizeof(text), sources[i].at);
            lv_label_set_text(source_values[i], text);
            /* Most data only arrives when it changes, so age alone says
             * little. Without a link, though, none of it is being kept up. */
            lv_obj_set_style_text_color(source_values[i],
                                        link->connected ? UI_COLOR_TEXT : COLOR_WARN, 0);
        }
    }
    struct tm clock;
    localtime_r(&now, &clock);
    strftime(text, sizeof(text), "%H:%M:%S", &clock);
    set_value(VALUE_CLOCK, text);
}

/* ---- Building ---------------------------------------------------------- */

static lv_obj_t *card(lv_obj_t *parent, int width, str_id_t heading)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, width, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(box, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_hor(box, 14, 0);
    lv_obj_set_style_pad_ver(box, 10, 0);
    lv_obj_set_style_pad_row(box, small ? 4 : 5, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_clickable(box, false);
    lv_obj_set_scrollable(box, false);
    lv_obj_t *title = ui_label(box, tr(heading), &lv_font_montserrat_14, UI_COLOR_ACCENT);
    lv_obj_set_style_text_letter_space(title, 1, 0);
    return box;
}

/* A line with a name on the left and a value on the right; returns the value. */
static lv_obj_t *row(lv_obj_t *box, const char *name, const char *value)
{
    lv_obj_t *line = lv_obj_create(box);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_clickable(line, false);
    lv_obj_set_scrollable(line, false);
    lv_obj_align(ui_label(line, name, &lv_font_montserrat_14, COLOR_LABEL), LV_ALIGN_LEFT_MID, 0,
                 0);
    lv_obj_t *label = ui_label(line, value != NULL && value[0] != '\0' ? value : "-",
                               &lv_font_montserrat_14, UI_COLOR_TEXT);
    lv_obj_align(label, LV_ALIGN_RIGHT_MID, 0, 0);
    return label;
}

static void close_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    info_show(false);
}

static void tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (++seconds_open >= CLOSE_AFTER_S) {
        info_show(false);
        return;
    }
    fill();
}

static void build(void)
{
    const panel_info_t *panel = panel_info();
    const panel_link_t *link = panel_link();
    panel_network_t network;
    memset(&network, 0, sizeof(network));
    if (network_handler != NULL) {
        network_handler(&network);
    }
    memset(values, 0, sizeof(values));
    memset(source_values, 0, sizeof(source_values));
    memset(signal_bars, 0, sizeof(signal_bars));

    int margin = small ? 10 : 16;
    int gap = small ? 8 : 10;
    overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(overlay);
    lv_obj_set_size(overlay, screen_width, screen_height);
    lv_obj_set_style_bg_color(overlay, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(overlay, false);

    lv_obj_align(ui_label(overlay, tr(STR_INFO_TITLE), &lv_font_montserrat_20, UI_COLOR_TEXT),
                 LV_ALIGN_TOP_LEFT, margin, 22);
    lv_obj_align(ui_button(overlay, LV_SYMBOL_CLOSE, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                           close_clicked, 0),
                 LV_ALIGN_TOP_RIGHT, -margin, 8);

    lv_obj_t *body = lv_obj_create(overlay);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, margin, 64);
    lv_obj_set_size(body, screen_width - 2 * margin, screen_height - 64);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(body, gap, 0);
    lv_obj_set_style_pad_column(body, gap, 0);
    lv_obj_set_style_pad_bottom(body, margin, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);

    int full = screen_width - 2 * margin;
    int third = small ? full : (full - 2 * gap) / 3;

    lv_obj_t *box = card(body, third, STR_INFO_PANEL);
    if (link->name[0] != '\0') {
        row(box, tr(STR_INFO_NAME), link->name);
    }
    row(box, "ID", panel->panel_id);
    row(box, tr(STR_INFO_HARDWARE), panel->hardware);
    row(box, tr(STR_INFO_VERSION), panel->firmware);
    if (link->hub_version[0] != '\0') {
        /* The integration and the panel app are released together, so the
         * two versions should be the same. */
        bool same = strcmp(link->hub_version, panel->firmware) == 0;
        row(box, tr(STR_INFO_HUB_VERSION), link->hub_version);
        lv_obj_set_style_text_color(
            row(box, tr(STR_INFO_VERSIONS), tr(same ? STR_INFO_IN_SYNC : STR_INFO_OUT_OF_SYNC)),
            same ? COLOR_GOOD : COLOR_WARN, 0);
    }
    if (network.update[0] != '\0') {
        row(box, tr(STR_INFO_LAST_UPDATE), network.update);
    }
    values[VALUE_UPTIME] = row(box, tr(STR_INFO_UPTIME), "");
    if (network.free_memory > 0) {
        values[VALUE_MEMORY] = row(box, tr(STR_INFO_MEMORY), "");
    }

    box = card(body, third, STR_INFO_NETWORK);
    values[VALUE_CONNECTION] = row(box, tr(STR_INFO_CONNECTION), "");
    if (strcmp(network.connection, "ethernet") != 0) {
        values[VALUE_SSID] = row(box, tr(STR_INFO_SSID), "");
        values[VALUE_SIGNAL] = row(box, tr(STR_INFO_SIGNAL), "");
        /* Four rising bars, left of the number. */
        lv_obj_t *line = lv_obj_get_parent(values[VALUE_SIGNAL]);
        for (int i = 0; i < 4; i++) {
            signal_bars[i] = lv_obj_create(line);
            lv_obj_remove_style_all(signal_bars[i]);
            lv_obj_set_size(signal_bars[i], 4, 4 + 4 * i);
            lv_obj_set_style_radius(signal_bars[i], 1, 0);
            lv_obj_set_style_bg_opa(signal_bars[i], LV_OPA_COVER, 0);
            lv_obj_align(signal_bars[i], LV_ALIGN_BOTTOM_RIGHT, -(78 + (3 - i) * 6), -1);
        }
    }
    values[VALUE_IP] = row(box, tr(STR_INFO_IP), "");
    row(box, "MAC", network.mac);
    if (network.host[0] != '\0') {
        row(box, tr(STR_INFO_HOST), network.host);
    }

    box = card(body, third, STR_INFO_HUB);
    values[VALUE_LINK] = row(box, tr(STR_INFO_LINK), "");
    link_dot = lv_obj_create(lv_obj_get_parent(values[VALUE_LINK]));
    lv_obj_remove_style_all(link_dot);
    lv_obj_set_size(link_dot, 8, 8);
    lv_obj_set_style_radius(link_dot, 4, 0);
    lv_obj_set_style_bg_opa(link_dot, LV_OPA_COVER, 0);
    lv_obj_align(link_dot, LV_ALIGN_LEFT_MID, 0, 0);
    row(box, tr(STR_INFO_BROKER), network.broker);
    values[VALUE_SINCE] = row(box, tr(STR_INFO_SINCE), "");
    values[VALUE_RECONNECTS] = row(box, tr(STR_INFO_RECONNECTS), "");
    values[VALUE_LAST_DATA] = row(box, tr(STR_INFO_LAST_DATA), "");

    box = card(body, third, STR_INFO_SCREEN);
    values[VALUE_BRIGHTNESS] = row(box, tr(STR_INFO_BRIGHTNESS), "");
    values[VALUE_SAVER] = row(box, tr(STR_INFO_SAVER), "");
    values[VALUE_IDLE] = row(box, tr(STR_INFO_IDLE_AFTER), "");
    values[VALUE_SLEEP] = row(box, tr(STR_INFO_SLEEP_AFTER), "");

    /* When each kind of data last arrived, for those this panel has had. */
    box = card(body, small ? full : full - third - gap, STR_INFO_DATA);
    lv_obj_t *grid = lv_obj_create(box);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 6, 0);
    lv_obj_set_style_pad_column(grid, 6, 0);
    lv_obj_set_clickable(grid, false);
    int inner = (small ? full : full - third - gap) - 28;
    int columns = small ? 2 : 4;
    int cell = (inner - (columns - 1) * 6) / columns;
    for (int i = 0; i <= SOURCE_COUNT; i++) {
        bool is_clock = i == SOURCE_COUNT;
        if (!is_clock && sources[i].at == 0) {
            continue;
        }
        lv_obj_t *chip = lv_obj_create(grid);
        lv_obj_remove_style_all(chip);
        lv_obj_set_size(chip, cell, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(chip, UI_COLOR_BG, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(chip, 10, 0);
        lv_obj_set_style_pad_hor(chip, 10, 0);
        lv_obj_set_style_pad_ver(chip, 6, 0);
        lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_clickable(chip, false);
        lv_obj_t *name = ui_label(chip, tr(is_clock ? STR_INFO_CLOCK : sources[i].name),
                                  &lv_font_montserrat_14, COLOR_LABEL);
        /* A long name is cut short and keeps to its own chip. */
        lv_obj_set_width(name, cell - 20);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_14));
        lv_obj_t *value = ui_label(chip, "", &lv_font_montserrat_14, UI_COLOR_TEXT);
        if (is_clock) {
            values[VALUE_CLOCK] = value;
        } else {
            source_values[i] = value;
        }
    }
    fill();
    /* The dot sits left of the word it belongs to. */
    lv_obj_update_layout(overlay);
    if (link_dot != NULL) {
        lv_obj_align_to(link_dot, values[VALUE_LINK], LV_ALIGN_OUT_LEFT_MID, -8, 0);
    }
}

void info_show(bool show)
{
    if (show == (overlay != NULL)) {
        return;
    }
    if (show) {
        seconds_open = 0;
        build();
        ticker = lv_timer_create(tick, 1000, NULL);
    } else {
        lv_timer_delete(ticker);
        ticker = NULL;
        lv_obj_delete(overlay);
        overlay = NULL;
        link_dot = NULL;
        lv_display_trigger_activity(lv_display_get_default());
    }
}

bool info_is_shown(void)
{
    return overlay != NULL;
}

/* ---- The hidden way in -------------------------------------------------- */

static void pressed(lv_event_t *event)
{
    lv_indev_t *indev = lv_event_get_target(event);
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    int reach = small ? 70 : 96;
    if (overlay != NULL || point.x < screen_width - reach || point.y > reach) {
        tap_times[0] = 0;
        return;
    }
    /* Keep the last three taps; open when they fall within the window. */
    uint32_t now = lv_tick_get();
    for (int i = TAPS - 1; i > 0; i--) {
        tap_times[i] = tap_times[i - 1];
    }
    tap_times[0] = now != 0 ? now : 1;
    if (tap_times[TAPS - 1] != 0 && now - tap_times[TAPS - 1] <= TAP_WINDOW_MS) {
        memset(tap_times, 0, sizeof(tap_times));
        ui_wake();
        info_show(true);
    }
}

/* Touch screens can be added after the UI is built, so look for new ones. */
static void watch_inputs(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev != NULL;
         indev = lv_indev_get_next(indev)) {
        bool known = false;
        int free_slot = -1;
        for (int i = 0; i < 4; i++) {
            known = known || watched[i] == indev;
            if (watched[i] == NULL && free_slot < 0) {
                free_slot = i;
            }
        }
        if (!known && free_slot >= 0 && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            watched[free_slot] = indev;
            lv_indev_add_event_cb(indev, pressed, LV_EVENT_PRESSED, NULL);
        }
    }
}

static void count_second(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    uptime++;
}

uint32_t info_uptime(void)
{
    return uptime;
}

void info_create(int width, int height)
{
    screen_width = width;
    screen_height = height;
    small = width < 480;
    watch_inputs(NULL);
    lv_timer_create(watch_inputs, 2000, NULL);
    lv_timer_create(count_second, 1000, NULL);
}

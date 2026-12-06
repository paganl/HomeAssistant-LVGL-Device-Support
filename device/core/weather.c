/* Weather in the status bar, and the idle screen (clock plus weather). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "panel.h"
#include "ui.h"

#define RAIN_HOURS 4
#define RAIN_FULL_MM 4.0 /* without a probability, a bar is full at this much rain */
#define RAIN_BAR_HEIGHT 64
#define DEFAULT_IDLE_SECONDS 120

LV_FONT_DECLARE(font_clock);

typedef struct {
    double at;
    double mm;
    double probability;
    double temp;
} rain_hour_t;

static struct {
    bool available;
    bool is_day;
    char condition[24];
    double temp, high, low;
    rain_hour_t rain[RAIN_HOURS];
    int rain_count;
} weather;

static lv_obj_t *status_box;
static lv_obj_t *idle_screen;
static lv_obj_t *idle_content;
static lv_obj_t *idle_clock;
static lv_obj_t *idle_date;
static lv_obj_t *idle_weather;
static lv_obj_t *idle_left;
static int idle_margin, idle_card_width;
static bool idle_swapped;
static int seconds_shown;

/* The idle screen never stands still, so nothing burns in: the clock drifts
 * all the time, and the clock and the weather swap sides every few minutes. */
#define DRIFT_MS 100
#define DRIFT_X 44
#define DRIFT_Y 70
#define SWAP_SECONDS 300
static int idle_seconds = DEFAULT_IDLE_SECONDS;
static int sleep_seconds;
static lv_obj_t *sleep_screen;
static lv_obj_t *dimmer;
static void (*backlight_handler)(int percent);
static int brightness = 100;
static int screen_width, screen_height;

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       lv_color_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, color, 0);
    return obj;
}

static lv_obj_t *plain(lv_obj_t *parent, int width, int height)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_size(obj, width, height);
    return obj;
}

/* Current conditions show one decimal; the hourly forecast, which has less
 * room, shows whole degrees. */
static void format_temp(char *dest, size_t size, double value, int decimals)
{
    if (isnan(value)) {
        snprintf(dest, size, "--");
    } else {
        snprintf(dest, size, "%.*f\xC2\xB0", decimals, value);
    }
}

/* ---- Status bar -------------------------------------------------------- */

static void status_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    ui_show_idle(true);
}

static void rebuild_status(void)
{
    lv_obj_clean(status_box);
    if (!weather.available) {
        return;
    }
    lv_obj_t *icon = weather_icon_create(status_box, 30, weather.condition, weather.is_day, UI_COLOR_BG);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 0, 0);
    char text[16];
    format_temp(text, sizeof(text), weather.temp, 1);
    lv_obj_align(label(status_box, text, &lv_font_montserrat_20, UI_COLOR_TEXT), LV_ALIGN_LEFT_MID,
                 38, 0);
}

void weather_status_create(lv_obj_t *status_bar)
{
    status_box = plain(status_bar, 110, UI_STATUS_BAR_HEIGHT);
    lv_obj_align(status_box, LV_ALIGN_LEFT_MID, 84, 0);
    lv_obj_set_clickable(status_box, true);
    lv_obj_add_event_cb(status_box, status_clicked, LV_EVENT_CLICKED, NULL);
}

/* ---- Idle screen ------------------------------------------------------- */

static void update_idle_clock(void)
{
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char text[48];
    strftime(text, sizeof(text), "%H:%M", &local);
    lv_label_set_text(idle_clock, text);
    snprintf(text, sizeof(text), "%s %d %s", i18n_weekday(local.tm_wday), local.tm_mday,
             i18n_month(local.tm_mon));
    lv_label_set_text(idle_date, text);
}

static void build_rain(lv_obj_t *parent, int width)
{
    lv_obj_t *box = plain(parent, width, RAIN_BAR_HEIGHT + 62);
    lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, 0);
    int slot = width / RAIN_HOURS;
    for (int i = 0; i < weather.rain_count; i++) {
        const rain_hour_t *hour = &weather.rain[i];
        int x = i * slot + slot / 2;
        /* Height is the chance of rain; forecasts without one fall back to the amount. */
        bool has_chance = !isnan(hour->probability);
        double fraction = has_chance ? hour->probability / 100.0 : hour->mm / RAIN_FULL_MM;
        int height = (int)(RAIN_BAR_HEIGHT * (fraction > 1 ? 1 : fraction));
        if (height < 4) {
            height = 4;
        }
        lv_obj_t *track = plain(box, 30, RAIN_BAR_HEIGHT);
        lv_obj_set_style_radius(track, 8, 0);
        lv_obj_set_style_bg_color(track, UI_COLOR_BG, 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
        lv_obj_set_pos(track, x - 15, 20);
        lv_obj_t *bar = plain(box, 30, height);
        lv_obj_set_style_radius(bar, 8, 0);
        lv_obj_set_style_bg_color(bar, UI_COLOR_COOL, 0);
        lv_obj_set_style_bg_opa(bar, fraction > 0.02 ? LV_OPA_COVER : LV_OPA_30, 0);
        lv_obj_set_pos(bar, x - 15, 20 + RAIN_BAR_HEIGHT - height);

        char text[16];
        if (has_chance) {
            snprintf(text, sizeof(text), "%.0f%%", hour->probability);
        } else {
            snprintf(text, sizeof(text), "%.1f", hour->mm);
        }
        lv_obj_t *amount = label(box, text, &lv_font_montserrat_14, UI_COLOR_MUTED);
        lv_obj_update_layout(amount);
        lv_obj_set_pos(amount, x - lv_obj_get_width(amount) / 2, 0);

        time_t at = (time_t)hour->at;
        struct tm local;
        localtime_r(&at, &local);
        strftime(text, sizeof(text), "%H:00", &local);
        lv_obj_t *when = label(box, text, &lv_font_montserrat_14, UI_COLOR_MUTED);
        lv_obj_update_layout(when);
        lv_obj_set_pos(when, x - lv_obj_get_width(when) / 2, 24 + RAIN_BAR_HEIGHT);

        if (!isnan(hour->temp)) {
            format_temp(text, sizeof(text), hour->temp, 0);
            lv_obj_t *temp = label(box, text, &lv_font_montserrat_16, UI_COLOR_TEXT);
            lv_obj_update_layout(temp);
            lv_obj_set_pos(temp, x - lv_obj_get_width(temp) / 2, 42 + RAIN_BAR_HEIGHT);
        }
    }
}

static void rebuild_idle_weather(void)
{
    lv_obj_clean(idle_weather);
    if (!weather.available) {
        return;
    }
    lv_obj_update_layout(idle_weather);
    int width = lv_obj_get_content_width(idle_weather);
    lv_obj_align(weather_icon_create(idle_weather, 130, weather.condition, weather.is_day,
                                     UI_COLOR_CARD),
                 LV_ALIGN_TOP_LEFT, -8, -14);

    char text[48];
    format_temp(text, sizeof(text), weather.temp, 1);
    lv_obj_align(label(idle_weather, text, &lv_font_montserrat_48, UI_COLOR_TEXT),
                 LV_ALIGN_TOP_RIGHT, 0, 4);
    lv_obj_align(label(idle_weather, tr_key(weather.condition), &lv_font_montserrat_20,
                       UI_COLOR_TEXT),
                 LV_ALIGN_TOP_RIGHT, 0, 64);
    if (!isnan(weather.high) && !isnan(weather.low)) {
        char high[12], low[12];
        format_temp(high, sizeof(high), weather.high, 1);
        format_temp(low, sizeof(low), weather.low, 1);
        snprintf(text, sizeof(text), LV_SYMBOL_UP " %s   " LV_SYMBOL_DOWN " %s", high, low);
        lv_obj_align(label(idle_weather, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                     LV_ALIGN_TOP_RIGHT, 0, 94);
    }
    if (weather.rain_count > 0) {
        lv_obj_align(label(idle_weather, tr(STR_RAIN_NEXT_HOURS), &lv_font_montserrat_14,
                           UI_COLOR_MUTED),
                     LV_ALIGN_BOTTOM_LEFT, 0, -(RAIN_BAR_HEIGHT + 68));
        build_rain(idle_weather, width);
    }
}

static void idle_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    ui_show_idle(false);
}

static void apply_brightness(void)
{
    bool asleep = sleep_screen != NULL && !lv_obj_is_hidden(sleep_screen);
    if (backlight_handler != NULL) {
        backlight_handler(asleep ? 0 : brightness);
    } else if (dimmer != NULL) {
        /* No real backlight: darken the picture instead. */
        lv_obj_set_style_bg_opa(dimmer, (lv_opa_t)((100 - brightness) * 220 / 100), 0);
    }
}

static void set_asleep(bool asleep)
{
    lv_obj_set_hidden(sleep_screen, !asleep);
    apply_brightness();
}

static void sleep_clicked(lv_event_t *event)
{
    /* The first touch only wakes the screen. */
    LV_UNUSED(event);
    set_asleep(false);
    ui_show_idle(false);
}

bool ui_is_asleep(void)
{
    return sleep_screen != NULL && !lv_obj_is_hidden(sleep_screen);
}

void ui_wake(void)
{
    seconds_shown = 0;
    set_asleep(false);
}

static void slide(void *obj, int32_t x)
{
    lv_obj_set_x(obj, x);
}

static void slide_to(lv_obj_t *obj, int x)
{
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_exec_cb(&anim, slide);
    lv_anim_set_values(&anim, lv_obj_get_x(obj), x);
    lv_anim_set_duration(&anim, 1500);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_start(&anim);
}

static void swap_sides(void)
{
    idle_swapped = !idle_swapped;
    slide_to(idle_left, idle_swapped ? idle_card_width + 2 * idle_margin : idle_margin);
    slide_to(idle_weather,
             idle_swapped ? idle_margin : screen_width - idle_card_width - idle_margin);
}

static void drift_tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    static double phase;
    if (lv_obj_is_hidden(idle_screen) || !lv_obj_is_hidden(sleep_screen)) {
        return;
    }
    phase += DRIFT_MS / 1000.0;
    /* Two unrelated periods, so the path does not repeat for a long time. */
    lv_obj_set_style_translate_x(idle_left, (int)lround(DRIFT_X * sin(phase * 0.11)), 0);
    lv_obj_set_style_translate_y(idle_left, (int)lround(DRIFT_Y * sin(phase * 0.073 + 1.0)), 0);
}

static void idle_tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (!lv_obj_is_hidden(sleep_screen)) {
        return;
    }
    if (lv_obj_is_hidden(idle_screen)) {
        seconds_shown = 0;
        if (idle_seconds > 0 && inactive > (uint32_t)idle_seconds * 1000) {
            ui_show_idle(true);
        } else if (idle_seconds == 0 && sleep_seconds > 0 &&
                   inactive > (uint32_t)sleep_seconds * 1000) {
            set_asleep(true);
        }
        return;
    }
    if (sleep_seconds > 0 && seconds_shown >= sleep_seconds) {
        set_asleep(true);
        return;
    }
    update_idle_clock();
    if (++seconds_shown % SWAP_SECONDS == 0) {
        swap_sides();
    }
}

void weather_idle_create(int width, int height)
{
    screen_width = width;
    screen_height = height;
    idle_screen = plain(lv_layer_top(), width, height);
    lv_obj_set_style_bg_color(idle_screen, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(idle_screen, LV_OPA_COVER, 0);
    lv_obj_set_clickable(idle_screen, true);
    lv_obj_add_event_cb(idle_screen, idle_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_set_hidden(idle_screen, true);

    idle_content = plain(idle_screen, width, height);
    lv_obj_set_clickable(idle_content, false);

    int card_width = width * 42 / 100, margin = 32;
    idle_margin = margin;
    idle_card_width = card_width;
    lv_obj_t *left = plain(idle_content, width - card_width - 3 * margin, height - 2 * margin);
    idle_left = left;
    lv_obj_set_clickable(left, false);
    lv_obj_set_pos(left, margin, margin);
    idle_clock = label(left, "00:00", &font_clock, UI_COLOR_TEXT);
    lv_obj_align(idle_clock, LV_ALIGN_CENTER, 0, -30);
    idle_date = label(left, "", &lv_font_montserrat_20, UI_COLOR_MUTED);
    lv_obj_align(idle_date, LV_ALIGN_CENTER, 0, 50);

    idle_weather = plain(idle_content, card_width, height - 2 * margin);
    lv_obj_set_clickable(idle_weather, false);
    lv_obj_set_pos(idle_weather, width - card_width - margin, margin);
    lv_obj_set_style_radius(idle_weather, 20, 0);
    lv_obj_set_style_bg_color(idle_weather, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(idle_weather, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(idle_weather, 24, 0);

    /* Above everything: the dimmer, then the black screen used for sleep. */
    dimmer = plain(lv_layer_sys(), width, height);
    lv_obj_set_clickable(dimmer, false);
    lv_obj_set_style_bg_color(dimmer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dimmer, LV_OPA_TRANSP, 0);
    sleep_screen = plain(lv_layer_sys(), width, height);
    lv_obj_set_style_bg_color(sleep_screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sleep_screen, LV_OPA_COVER, 0);
    lv_obj_set_clickable(sleep_screen, true);
    lv_obj_add_event_cb(sleep_screen, sleep_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_set_hidden(sleep_screen, true);
    apply_brightness();

    lv_timer_create(idle_tick, 1000, NULL);
    lv_timer_create(drift_tick, DRIFT_MS, NULL);
}

void ui_set_sleep_timeout(int seconds)
{
    sleep_seconds = seconds;
}

void ui_set_brightness(int percent)
{
    brightness = percent < 1 ? 1 : percent > 100 ? 100 : percent;
    apply_brightness();
}

void panel_set_backlight_handler(void (*handler)(int percent))
{
    backlight_handler = handler;
    apply_brightness();
}

void ui_show_idle(bool show)
{
    if (show) {
        update_idle_clock();
        lv_obj_set_pos(idle_content, 0, 0);
    } else {
        lv_display_trigger_activity(NULL);
    }
    lv_obj_set_hidden(idle_screen, !show);
}

void ui_set_idle_timeout(int seconds)
{
    idle_seconds = seconds;
}

/* ---- Data -------------------------------------------------------------- */

static double number_or_nan(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valuedouble : NAN;
}

void weather_set(const cJSON *model)
{
    const cJSON *condition = cJSON_GetObjectItemCaseSensitive(model, "condition");
    weather.available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available")) &&
                        cJSON_IsString(condition);
    snprintf(weather.condition, sizeof(weather.condition), "%s",
             cJSON_IsString(condition) ? condition->valuestring : "");
    weather.is_day = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(model, "is_day"));
    weather.temp = number_or_nan(model, "temp");
    weather.high = number_or_nan(model, "high");
    weather.low = number_or_nan(model, "low");
    weather.rain_count = 0;
    const cJSON *hour;
    cJSON_ArrayForEach(hour, cJSON_GetObjectItemCaseSensitive(model, "rain_next_hours"))
    {
        if (weather.rain_count >= RAIN_HOURS) {
            break;
        }
        rain_hour_t *slot = &weather.rain[weather.rain_count++];
        slot->at = number_or_nan(hour, "at");
        slot->mm = number_or_nan(hour, "mm");
        if (isnan(slot->mm)) {
            slot->mm = 0;
        }
        slot->probability = number_or_nan(hour, "probability");
        slot->temp = number_or_nan(hour, "temp");
    }
    weather_refresh();
}

/* Redraw with the current data, for example after a language change. */
void weather_refresh(void)
{
    if (status_box != NULL) {
        rebuild_status();
        rebuild_idle_weather();
    }
}

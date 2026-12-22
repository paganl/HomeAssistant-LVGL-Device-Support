/* Weather in the status bar, and the idle screen (clock plus weather). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "panel.h"
#include "ui.h"

#define DEFAULT_IDLE_SECONDS 120

static weather_view_t weather;
static bool night;

static lv_obj_t *status_box;
static lv_obj_t *idle_screen;
static int seconds_shown;
#define DRIFT_MS 100
static int idle_wait = DEFAULT_IDLE_SECONDS;
static ui_saver_t saver = UI_SAVER_AUTO;
static bool brightness_automatic = true;
static void (*screen_handler)(bool on);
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

/* ---- Idle screen and sleep ---------------------------------------------- */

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
    bool was_asleep = !lv_obj_is_hidden(sleep_screen);
    lv_obj_set_hidden(sleep_screen, !asleep);
    apply_brightness();
    if (asleep != was_asleep && screen_handler != NULL) {
        screen_handler(!asleep);
    }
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
    if (sleep_screen != NULL) {
        set_asleep(false);
        /* The waits before the idle screen and the dark start afresh. */
        lv_display_trigger_activity(lv_display_get_default());
    }
}

void ui_sleep(void)
{
    if (sleep_screen != NULL) {
        set_asleep(true);
    }
}

void ui_set_screen_handler(void (*handler)(bool on))
{
    screen_handler = handler;
}

void ui_set_saver(ui_saver_t mode)
{
    if (saver != mode) {
        saver = mode;
        ui_refresh_idle();
    }
}

ui_saver_t ui_saver(void)
{
    return saver;
}

void ui_set_brightness_automatic(bool automatic)
{
    brightness_automatic = automatic;
}

void ui_display_get(ui_display_t *display)
{
    display->brightness = brightness;
    display->automatic = brightness_automatic;
    display->night = night;
    display->saver = saver;
    display->idle_seconds = idle_wait;
    display->sleep_seconds = sleep_seconds;
}

static void drift_tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (!lv_obj_is_hidden(idle_screen) && lv_obj_is_hidden(sleep_screen)) {
        idle_drift(DRIFT_MS);
    }
}

static void idle_tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    uint32_t inactive = lv_display_get_inactive_time(NULL);
    if (!lv_obj_is_hidden(sleep_screen)) {
        return;
    }
    if (info_is_shown()) {
        /* The information screen closes by itself; nothing covers it. */
        lv_display_trigger_activity(lv_display_get_default());
        return;
    }
    /* With no idle screen chosen the pages stay up, as with a wait of 0. */
    int idle_seconds = saver == UI_SAVER_NONE ? 0 : idle_wait;
    if (lv_obj_is_hidden(idle_screen)) {
        seconds_shown = 0;
        /* While this panel is playing music the idle screen stays away, so
         * that what is playing and its controls stay in view. A screen that
         * is set to go dark still does, after both waits. */
        bool playing = page_music_playing_here();
        static bool was_playing;
        if (was_playing && !playing) {
            /* The music kept the pages on screen well past the usual wait.
             * Now that it has stopped, that wait starts afresh: the idle
             * screen must not jump in the moment the music ends. */
            lv_display_trigger_activity(NULL);
            inactive = 0;
        }
        was_playing = playing;
        if (idle_seconds > 0 && playing) {
            if (sleep_seconds > 0 &&
                inactive > (uint32_t)(idle_seconds + sleep_seconds) * 1000) {
                set_asleep(true);
            }
        } else if (idle_seconds > 0 && inactive > (uint32_t)idle_seconds * 1000) {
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
    idle_second(++seconds_shown);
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

    idle_create(idle_screen, width, height);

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
        idle_rebuild();
    } else {
        lv_display_trigger_activity(NULL);
    }
    lv_obj_set_hidden(idle_screen, !show);
}

/* Redraw the idle screen, if it is showing, after what it shows changed. */
void ui_refresh_idle(void)
{
    if (idle_screen != NULL && !lv_obj_is_hidden(idle_screen)) {
        idle_rebuild();
    }
}

void ui_set_idle_timeout(int seconds)
{
    idle_wait = seconds;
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
        if (weather.rain_count >= WEATHER_HOURS) {
            break;
        }
        weather_hour_t *slot = &weather.rain[weather.rain_count++];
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
        if (!lv_obj_is_hidden(idle_screen)) {
            idle_rebuild();
        }
    }
}

const weather_view_t *weather_view(void)
{
    return &weather;
}

/* Night, as the hub sees it: the sun is below the horizon. */
void ui_set_night(bool is_night)
{
    if (night != is_night) {
        night = is_night;
        if (idle_screen != NULL && !lv_obj_is_hidden(idle_screen)) {
            idle_rebuild();
        }
    }
}

bool ui_is_night(void)
{
    return night;
}

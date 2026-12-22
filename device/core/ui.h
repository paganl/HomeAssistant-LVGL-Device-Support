/* The common frame: status bar, swipeable pages and the waiting screen. */
#ifndef PANEL_UI_H
#define PANEL_UI_H

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "lvgl.h"

#define UI_STATUS_BAR_HEIGHT 40
#define UI_COLOR_BG lv_color_hex(0x10151c)
#define UI_COLOR_CARD lv_color_hex(0x1c2530)
#define UI_COLOR_ACCENT lv_color_hex(0x03a9f4)
#define UI_COLOR_HEAT lv_color_hex(0xff8a3d)
#define UI_COLOR_COOL lv_color_hex(0x4fc3f7)
#define UI_COLOR_TEXT lv_color_hex(0xf2f5f8)
#define UI_COLOR_MUTED lv_color_hex(0x8a97a6)

void ui_init(int width, int height);
void ui_set_connected(bool connected);

/* Show a full-screen message instead of the pages (NULL returns to pages). */
void ui_show_message(const char *text);

/* Rebuild the pages from the "pages" array of the hub's config. */
void ui_set_pages(const cJSON *pages);

/* Deliver a view model to the page that owns it. */
void ui_set_state(const char *page, const cJSON *model);

/* Show a short message at the bottom of the screen for a few seconds: what a
 * tap did, or why it did not work. */
void ui_toast(const char *text, bool error);

/* Jump to a page by position (used by the headless renderer). */
void ui_show_page(int index);

/* Idle screen: a clock plus the weather, shown after a period without touch
 * and when the weather in the status bar is tapped. 0 seconds disables it. */
void ui_show_idle(bool show);
void ui_refresh_idle(void);
void ui_set_idle_timeout(int seconds);

/* Display behaviour sent by the hub for this panel. The screen turns off
 * after sleep_seconds on the idle screen (0 never); a touch wakes it.
 * Brightness is 1 to 100. */
void ui_set_sleep_timeout(int seconds);
void ui_set_brightness(int percent);

/* Whether the screen is off, and turning it back on (it goes off again after
 * the usual time). ui_sleep turns it off now; a touch wakes it. The handler
 * is told each time the screen goes on or off. */
bool ui_is_asleep(void);
void ui_wake(void);
void ui_sleep(void);
void ui_set_screen_handler(void (*handler)(bool on));

/* Which idle screen shows: by the time of day, always one of the two, or
 * none, in which case the pages stay up. */
typedef enum { UI_SAVER_AUTO, UI_SAVER_CLOCK, UI_SAVER_RING, UI_SAVER_NONE } ui_saver_t;
void ui_set_saver(ui_saver_t saver);
ui_saver_t ui_saver(void);

/* Whether the brightness follows day and night, or was set from Home
 * Assistant. Only shown, on the information screen. */
void ui_set_brightness_automatic(bool automatic);

/* The display behaviour in force, for the information screen. */
typedef struct {
    int brightness;
    bool automatic;
    bool night;
    ui_saver_t saver;
    int idle_seconds;
    int sleep_seconds;
} ui_display_t;
void ui_display_get(ui_display_t *display);

/* The hidden information screen, opened by three taps in the top right
 * corner. info_note records that data of a kind arrived. */
void info_create(int width, int height);
void info_show(bool show);
bool info_is_shown(void);
void info_note(const char *key);
uint32_t info_uptime(void);

/* Notifications: a banner, a bell in the status bar and a list of recent ones. */
void notify_init(lv_obj_t *status_bar, int width, int height);
void notify_show(const cJSON *model);
void notify_open_list(void);
/* Remove one from the list, by position (0 is the newest). */
void notify_dismiss(int index);

/* Weather: status bar widget, idle screen and the icons. */
void weather_status_create(lv_obj_t *status_bar);
void weather_idle_create(int width, int height);

#define WEATHER_HOURS 4
/* Without a chance of rain, a bar is full at this much rain. */
#define WEATHER_RAIN_FULL_MM 4.0

typedef struct {
    double at, mm, probability, temp;
} weather_hour_t;

typedef struct {
    bool available, is_day;
    char condition[24];
    double temp, high, low;
    weather_hour_t rain[WEATHER_HOURS];
    int rain_count;
} weather_view_t;

const weather_view_t *weather_view(void);
void ui_set_night(bool is_night);
bool ui_is_night(void);

/* The idle screen's content: by day a large clock over the weather, at night
 * (when there is energy data to show) a clock in a ring beside a card. */
void idle_create(lv_obj_t *screen, int width, int height);
void idle_rebuild(void);
void idle_second(int seconds_shown);
void idle_drift(int elapsed_ms);
/* A notification came in: at night, turn to the card that shows it. */
void idle_notified(void);

/* What other parts of the panel know, for the idle screen. Each returns
 * false when there is nothing to show. */
bool page_music_now_playing(const char **title, const char **artist, const char **player);
bool page_music_playing_here(void);
bool page_car_summary(double *level, bool *charging, double *finish_at);
bool page_energy_summary(double *used, double *solar, double *grid, double *battery);
/* Today's water, with its unit ("312 L"), if the hub sends a water meter. */
bool page_energy_water(char *dest, size_t size);
const char *notify_latest_unread(void);
int notify_unread_count(void);
bool notify_unread_item(int index, const char **title, const char **message, lv_color_t *color);

/* Leave a page out of the swipe order while it has nothing to show. */
void ui_set_page_empty(const char *page, bool empty);
void weather_set(const cJSON *model);
void weather_refresh(void);
lv_obj_t *weather_icon_create(lv_obj_t *parent, int size, const char *condition, bool is_day,
                              lv_color_t background);

/* Pages. Each builds itself into a tile and redraws from a view model. */
void page_climate_create(lv_obj_t *tile);
void page_climate_update(const cJSON *model);
void page_climate_destroy(void);

void page_energy_create(lv_obj_t *tile);
void page_energy_destroy(void);
void page_energy_set_today(const cJSON *model);
void page_energy_set_live(const cJSON *model);

void page_car_create(lv_obj_t *tile);
void page_car_destroy(void);
void page_car_set(const cJSON *model);

void page_winder_create(lv_obj_t *tile);
void page_winder_destroy(void);
void page_winder_set(const cJSON *model);

void page_lights_create(lv_obj_t *tile);
void page_lights_destroy(void);
void page_lights_set_rooms(const cJSON *model);
void page_lights_set_room(const char *key, const cJSON *model);
/* Open a view of the lights page: 0 grid, 1 rooms, 2 one light (by position). */
void page_lights_show_view(int view, int light_index);

void page_music_create(lv_obj_t *tile);
void page_music_destroy(void);
void page_music_set_players(const cJSON *model);
void page_music_set_player(const char *key, const cJSON *model);
void page_music_set_library(const cJSON *model);
void page_music_set_search(const cJSON *model);
void page_music_refresh(void);
/* Open a view of the music page: 0 now playing, 1 browse, 2 players. */
void page_music_show_view(int view);

#endif /* PANEL_UI_H */

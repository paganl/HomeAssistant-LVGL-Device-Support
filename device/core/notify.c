/* Notifications: a banner over whatever is on screen, a bell in the status
 * bar, and a list of the most recent ones. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "widgets.h"

#define MAX_HISTORY 10
#define BANNER_MS 8000
#define DISMISS_SIZE 36

enum { LEVEL_INFO, LEVEL_WARNING, LEVEL_ALERT };

typedef struct {
    char title[64];
    char message[244];
    int level;
    time_t at;
} notification_t;

static notification_t history[MAX_HISTORY]; /* newest first */
static int history_count;
static int unread;
static int screen_width, screen_height;
static lv_obj_t *bell;
static lv_obj_t *bell_count;
static lv_obj_t *banner;
static lv_timer_t *banner_timer;
static lv_obj_t *list;
static lv_obj_t *rows;

static lv_color_t level_color(int level)
{
    return level == LEVEL_ALERT     ? lv_color_hex(0xff6b6e)
           : level == LEVEL_WARNING ? lv_color_hex(0xf5b82e)
                                    : UI_COLOR_ACCENT;
}

static void update_bell(void)
{
    lv_obj_set_hidden(bell, history_count == 0);
    lv_obj_set_hidden(bell_count, unread == 0);
    lv_label_set_text_fmt(lv_obj_get_child(bell_count, 0), "%d", unread);
}

static void close_banner(void)
{
    if (banner != NULL) {
        lv_obj_delete(banner);
        banner = NULL;
    }
    if (banner_timer != NULL) {
        lv_timer_delete(banner_timer);
        banner_timer = NULL;
    }
}

static void banner_expired(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    close_banner();
}

static void banner_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    close_banner();
}

static void show_banner(const notification_t *item)
{
    close_banner();
    int width = screen_width - 120 > 560 ? 560 : screen_width - 120;
    bool alert = item->level == LEVEL_ALERT;
    lv_color_t color = level_color(item->level);

    banner = ui_box(lv_layer_top(), (screen_width - width) / 2, 10, width, LV_SIZE_CONTENT);
    lv_obj_set_clickable(banner, true);
    lv_obj_add_event_cb(banner, banner_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_radius(banner, 16, 0);
    lv_obj_set_style_bg_color(banner, alert ? lv_color_hex(0xb3373b) : lv_color_hex(0x26384d), 0);
    lv_obj_set_style_bg_opa(banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(banner, 2, 0);
    lv_obj_set_style_border_color(banner, alert ? lv_color_hex(0xff8a8d) : color, 0);
    lv_obj_set_style_pad_all(banner, 14, 0);
    lv_obj_set_style_pad_left(banner, 54, 0);
    lv_obj_set_style_pad_row(banner, 4, 0);
    lv_obj_set_flex_flow(banner, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *icon = ui_label(banner, LV_SYMBOL_BELL, &lv_font_montserrat_20,
                              alert ? UI_COLOR_TEXT : color);
    lv_obj_set_ignore_layout(icon, true);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, -36, 0);

    if (item->title[0] != '\0') {
        lv_obj_t *title = ui_label(banner, item->title, &lv_font_montserrat_16, UI_COLOR_TEXT);
        lv_obj_set_width(title, width - 72);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(title, lv_font_get_line_height(&lv_font_montserrat_16));
    }
    if (item->message[0] != '\0') {
        bool only = item->title[0] == '\0';
        lv_obj_t *message =
            ui_label(banner, item->message, only ? &lv_font_montserrat_16 : &lv_font_montserrat_14,
                     only || alert ? UI_COLOR_TEXT : lv_color_hex(0xc3ccd6));
        lv_obj_set_width(message, width - 72);
        lv_label_set_long_mode(message, LV_LABEL_LONG_MODE_WRAP);
    }
    /* An alert stays until it is tapped. */
    if (!alert) {
        banner_timer = lv_timer_create(banner_expired, BANNER_MS, NULL);
    }
}

static void close_list(void)
{
    if (list != NULL) {
        lv_obj_delete(list);
        list = NULL;
        rows = NULL;
    }
}

static void list_closed(lv_event_t *event)
{
    LV_UNUSED(event);
    close_list();
}

static void list_cleared(lv_event_t *event)
{
    LV_UNUSED(event);
    history_count = 0;
    unread = 0;
    update_bell();
    close_list();
    ui_refresh_idle();
}

void notify_open_list(void);

/* Remove one notification, and leave the list where it was scrolled to. */
void notify_dismiss(int index)
{
    if (index < 0 || index >= history_count) {
        return;
    }
    bool open = list != NULL;
    int scrolled = rows != NULL ? lv_obj_get_scroll_y(rows) : 0;
    memmove(&history[index], &history[index + 1],
            (size_t)(history_count - index - 1) * sizeof(history[0]));
    history_count--;
    if (index < unread) {
        unread--;
    }
    update_bell();
    ui_refresh_idle();
    if (!open) {
        return;
    }
    notify_open_list();
    if (rows != NULL) {
        lv_obj_update_layout(rows);
        int furthest = lv_obj_get_scroll_bottom(rows);
        lv_obj_scroll_to_y(rows, scrolled < furthest ? scrolled : furthest, LV_ANIM_OFF);
    }
}

static void row_dismissed(lv_event_t *event)
{
    notify_dismiss((int)(intptr_t)lv_event_get_user_data(event));
}

void notify_open_list(void)
{
    close_list();
    close_banner();
    bool had_unread = unread > 0;
    unread = 0;
    update_bell();
    if (had_unread) {
        ui_refresh_idle();
    }

    /* A backdrop that closes the list when touched outside it. */
    list = ui_box(lv_layer_top(), 0, 0, screen_width, screen_height);
    lv_obj_set_clickable(list, true);
    lv_obj_add_event_cb(list, list_closed, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_bg_color(list, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_60, 0);

    /* A narrow screen gives the list nearly all of its width, and a symbol
     * instead of words on the button that clears it. */
    bool small = screen_width < 480;
    int width = small ? screen_width - 16 : screen_width - 160 > 600 ? 600 : screen_width - 160;
    int height = screen_height - 56;
    lv_obj_t *card = ui_box(list, (screen_width - width) / 2, 28, width, height);
    lv_obj_set_clickable(card, true);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);

    lv_obj_set_pos(ui_label(card, tr(STR_NOTIFICATIONS), &lv_font_montserrat_20, UI_COLOR_TEXT), 24,
                   22);
    lv_obj_t *close = ui_button(card, LV_SYMBOL_CLOSE, &lv_font_montserrat_16, 44, 44,
                                lv_color_hex(0x2d3b4d), list_closed, 0);
    lv_obj_set_pos(close, width - 60, 12);
    if (history_count > 0) {
        lv_obj_t *clear = ui_button(card, small ? LV_SYMBOL_TRASH : tr(STR_CLEAR),
                                    &lv_font_montserrat_14, LV_SIZE_CONTENT, 44,
                                    lv_color_hex(0x2d3b4d), list_cleared, 0);
        lv_obj_set_style_pad_hor(clear, small ? 15 : 18, 0);
        lv_obj_update_layout(clear);
        lv_obj_set_pos(clear, width - 72 - lv_obj_get_width(clear), 12);
    } else {
        lv_obj_align(ui_label(card, tr(STR_NO_NOTIFICATIONS), &lv_font_montserrat_16,
                              UI_COLOR_MUTED),
                     LV_ALIGN_CENTER, 0, 10);
        return;
    }

    rows = ui_box(card, 12, 68, width - 24, height - 80);
    lv_obj_set_scrollable(rows, true);
    lv_obj_set_scroll_dir(rows, LV_DIR_VER);
    lv_obj_set_flex_flow(rows, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rows, 8, 0);
    for (int i = 0; i < history_count; i++) {
        const notification_t *item = &history[i];
        lv_obj_t *row = ui_box(rows, 0, 0, width - 24, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(row, 56, 0);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_bg_color(row, UI_COLOR_BG, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(row, 12, 0);
        lv_obj_set_style_pad_left(row, 22, 0);
        lv_obj_set_style_pad_row(row, 4, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

        lv_obj_t *stripe = ui_box(row, 0, 0, 4, 24);
        lv_obj_set_ignore_layout(stripe, true);
        lv_obj_set_style_radius(stripe, 2, 0);
        lv_obj_set_style_bg_color(stripe, level_color(item->level), 0);
        lv_obj_set_style_bg_opa(stripe, LV_OPA_COVER, 0);
        lv_obj_align(stripe, LV_ALIGN_LEFT_MID, -12, 0);

        /* On the right: a button that removes this one, and when it came. */
        lv_obj_t *dismiss = ui_button(row, LV_SYMBOL_CLOSE, &lv_font_montserrat_14, DISMISS_SIZE,
                                      DISMISS_SIZE, lv_color_hex(0x2d3b4d), row_dismissed, i);
        lv_obj_set_ignore_layout(dismiss, true);
        lv_obj_set_ext_click_area(dismiss, 10);
        lv_obj_align(dismiss, LV_ALIGN_RIGHT_MID, 2, 0);

        char when[8];
        struct tm local;
        localtime_r(&item->at, &local);
        strftime(when, sizeof(when), "%H:%M", &local);
        lv_obj_t *time_label = ui_label(row, when, &lv_font_montserrat_14, UI_COLOR_MUTED);
        lv_obj_set_ignore_layout(time_label, true);
        lv_obj_align(time_label, LV_ALIGN_TOP_RIGHT, -(DISMISS_SIZE + 8), 0);

        int text_width = width - 24 - 34 - 56 - (DISMISS_SIZE + 8);
        if (item->title[0] != '\0') {
            lv_obj_t *title = ui_label(row, item->title, &lv_font_montserrat_16, UI_COLOR_TEXT);
            lv_obj_set_width(title, text_width);
            lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_height(title, lv_font_get_line_height(&lv_font_montserrat_16));
        }
        if (item->message[0] != '\0') {
            lv_obj_t *message =
                ui_label(row, item->message, &lv_font_montserrat_14,
                         item->title[0] != '\0' ? UI_COLOR_MUTED : UI_COLOR_TEXT);
            lv_obj_set_width(message, text_width);
            lv_label_set_long_mode(message, LV_LABEL_LONG_MODE_WRAP);
        }
    }
}

/* The newest notification not yet read, as one line; NULL when all are read. */
const char *notify_latest_unread(void)
{
    if (unread == 0 || history_count == 0) {
        return NULL;
    }
    return history[0].message[0] != '\0' ? history[0].message : history[0].title;
}

int notify_unread_count(void)
{
    return unread < history_count ? unread : history_count;
}

/* One of the notifications not yet read, newest first. */
bool notify_unread_item(int index, const char **title, const char **message, lv_color_t *color)
{
    if (index < 0 || index >= notify_unread_count()) {
        return false;
    }
    *title = history[index].title;
    *message = history[index].message;
    *color = level_color(history[index].level);
    return true;
}

static void bell_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    notify_open_list();
}

void notify_init(lv_obj_t *status_bar, int width, int height)
{
    screen_width = width;
    screen_height = height;
    bell = ui_box(status_bar, 0, 0, 64, UI_STATUS_BAR_HEIGHT);
    lv_obj_set_clickable(bell, true);
    lv_obj_set_ext_click_area(bell, 8);
    lv_obj_add_event_cb(bell, bell_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_align(bell, LV_ALIGN_RIGHT_MID, -72, 0);
    lv_obj_align(ui_label(bell, LV_SYMBOL_BELL, &lv_font_montserrat_20, UI_COLOR_TEXT),
                 LV_ALIGN_LEFT_MID, 6, 0);
    bell_count = ui_box(bell, 0, 0, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_min_width(bell_count, 22, 0);
    lv_obj_set_style_radius(bell_count, 11, 0);
    lv_obj_set_style_bg_color(bell_count, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_bg_opa(bell_count, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bell_count, 6, 0);
    lv_obj_align(bell_count, LV_ALIGN_LEFT_MID, 32, 0);
    lv_obj_center(ui_label(bell_count, "0", &lv_font_montserrat_14, UI_COLOR_BG));
    update_bell();
}

static void copy_text(char *dest, size_t size, const cJSON *model, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(model, name);
    snprintf(dest, size, "%s", cJSON_IsString(item) ? item->valuestring : "");
}

void notify_show(const cJSON *model)
{
    notification_t item = {0};
    copy_text(item.title, sizeof(item.title), model, "title");
    copy_text(item.message, sizeof(item.message), model, "message");
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(model, "code");
    if (cJSON_IsString(code)) {
        /* The hub's own notifications arrive as a code, shown in this
         * panel's language. */
        if (strncmp(code->valuestring, "car_", 4) == 0) {
            snprintf(item.title, sizeof(item.title), "%s", tr(STR_PAGE_EV));
        } else if (strncmp(code->valuestring, "music_", 6) == 0 && item.title[0] == '\0') {
            /* The hub names the track or the player; without one, the page. */
            snprintf(item.title, sizeof(item.title), "%s", tr(STR_PAGE_MUSIC));
        }
        snprintf(item.message, sizeof(item.message), "%s", tr_key(code->valuestring));
    }
    if (item.title[0] == '\0' && item.message[0] == '\0') {
        return;
    }
    const cJSON *level = cJSON_GetObjectItemCaseSensitive(model, "level");
    if (cJSON_IsString(level)) {
        item.level = strcmp(level->valuestring, "alert") == 0     ? LEVEL_ALERT
                     : strcmp(level->valuestring, "warning") == 0 ? LEVEL_WARNING
                                                                  : LEVEL_INFO;
    }
    item.at = time(NULL);

    int keep = history_count < MAX_HISTORY ? history_count : MAX_HISTORY - 1;
    memmove(&history[1], &history[0], (size_t)keep * sizeof(history[0]));
    history[0] = item;
    history_count = keep + 1;
    if (unread < MAX_HISTORY) {
        unread++;
    }
    update_bell();
    if (list != NULL) {
        notify_open_list();
        return;
    }
    /* The idle screen keeps showing it after the banner has gone. */
    idle_notified();
    ui_refresh_idle();
    /* A sleeping screen stays dark unless the hub says to wake it; the
     * notification waits in the list. */
    if (ui_is_asleep()) {
        if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(model, "wake"))) {
            return;
        }
        ui_wake();
    }
    show_banner(&history[0]);
}

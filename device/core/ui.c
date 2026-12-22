#include <stdio.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "ui.h"

#define MAX_PAGES 8

static lv_obj_t *status_bar;
static lv_obj_t *clock_label;
static lv_obj_t *link_label;
static lv_obj_t *tileview;
static lv_obj_t *dots;
static lv_obj_t *message_label;
static int page_count;
/* Each page in the hub's order: its tile, its dot, and whether it has
 * anything to show. A page is shown until it is known to be empty. */
static struct {
    char name[12];
    lv_obj_t *tile;
    lv_obj_t *dot;
    bool empty;
} slots[MAX_PAGES];
static bool has_climate;
static bool has_music;
static bool has_lights;
static bool has_energy;
static bool has_winder;
static bool has_car;
static int ui_width;
static int ui_height;
static lv_obj_t *toast;
static lv_obj_t *toast_label;
static lv_timer_t *toast_timer;

static str_id_t page_title(const char *page)
{
    static const struct {
        const char *name;
        str_id_t title;
    } titles[] = {
        {"climate", STR_PAGE_CLIMATE}, {"music", STR_PAGE_MUSIC},
        {"lights", STR_PAGE_LIGHTS},   {"energy", STR_PAGE_ENERGY},
        {"ev", STR_PAGE_EV},           {"winder", STR_PAGE_WINDER},
    };
    for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
        if (strcmp(page, titles[i].name) == 0) {
            return titles[i].title;
        }
    }
    return STR_COUNT;
}

static void update_clock(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char text[8];
    strftime(text, sizeof(text), "%H:%M", &local);
    lv_label_set_text(clock_label, text);
}

static void update_dots(void)
{
    if (dots == NULL || tileview == NULL) {
        return;
    }
    lv_obj_t *active = lv_tileview_get_tile_active(tileview);
    for (int i = 0; i < page_count; i++) {
        lv_obj_set_style_bg_opa(slots[i].dot, slots[i].tile == active ? LV_OPA_COVER : LV_OPA_30,
                                0);
    }
}

/* A page is left out while it is empty, unless every page is: then the first
 * stays, so there is something to look at. */
static bool page_shown(int index)
{
    if (!slots[index].empty) {
        return true;
    }
    for (int i = 0; i < page_count; i++) {
        if (!slots[i].empty) {
            return false;
        }
    }
    return index == 0;
}

/* Put the pages that have something to show side by side, in order, and
 * stay on the page that was showing if it is still there. */
static void arrange_pages(void)
{
    if (tileview == NULL) {
        return;
    }
    lv_obj_t *active = lv_tileview_get_tile_active(tileview);
    lv_obj_t *first = NULL;
    bool active_shown = false;
    int column = 0;
    for (int i = 0; i < page_count; i++) {
        bool shown = page_shown(i);
        lv_obj_set_hidden(slots[i].tile, !shown);
        lv_obj_set_hidden(slots[i].dot, !shown);
        if (shown) {
            lv_obj_set_pos(slots[i].tile, column++ * ui_width, 0);
            if (first == NULL) {
                first = slots[i].tile;
            }
            active_shown = active_shown || slots[i].tile == active;
        } else {
            /* Out of the way, so a swipe can never land on it. */
            lv_obj_set_pos(slots[i].tile, 0, 4 * ui_height);
        }
    }
    lv_obj_update_layout(tileview);
    lv_obj_t *target = active_shown ? active : first;
    if (target != NULL) {
        lv_tileview_set_tile(tileview, target, LV_ANIM_OFF);
    }
    update_dots();
}

/* What each page last said about itself. It is kept apart from the pages on
 * screen because a page can report before the hub has sent the page list,
 * and the list can be sent again. */
static struct {
    char name[12];
    bool empty;
} reported[MAX_PAGES];
static int reported_count;

static bool reported_empty(const char *page)
{
    for (int i = 0; i < reported_count; i++) {
        if (strcmp(reported[i].name, page) == 0) {
            return reported[i].empty;
        }
    }
    return false;
}

void ui_set_page_empty(const char *page, bool empty)
{
    int slot = 0;
    while (slot < reported_count && strcmp(reported[slot].name, page) != 0) {
        slot++;
    }
    if (slot == reported_count) {
        if (reported_count == MAX_PAGES) {
            return;
        }
        snprintf(reported[slot].name, sizeof(reported[slot].name), "%s", page);
        reported_count++;
    }
    reported[slot].empty = empty;
    for (int i = 0; i < page_count; i++) {
        if (strcmp(slots[i].name, page) == 0 && slots[i].empty != empty) {
            slots[i].empty = empty;
            arrange_pages();
        }
    }
}

static void tile_changed(lv_event_t *event)
{
    LV_UNUSED(event);
    update_dots();
}

static void plain(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
}

void ui_init(int width, int height)
{
    ui_width = width;
    ui_height = height;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, UI_COLOR_BG, 0);
    lv_obj_set_style_text_color(screen, UI_COLOR_TEXT, 0);
    lv_obj_set_scrollable(screen, false);

    status_bar = lv_obj_create(screen);
    plain(status_bar);
    lv_obj_set_size(status_bar, width, UI_STATUS_BAR_HEIGHT);
    lv_obj_set_style_pad_hor(status_bar, 16, 0);

    clock_label = lv_label_create(status_bar);
    lv_obj_set_style_text_font(clock_label, &lv_font_montserrat_20, 0);
    lv_obj_align(clock_label, LV_ALIGN_LEFT_MID, 0, 0);

    weather_status_create(status_bar);
    weather_idle_create(width, height);

    notify_init(status_bar, width, height);
    info_create(width, height);

    link_label = lv_label_create(status_bar);
    lv_obj_set_style_text_font(link_label, &lv_font_montserrat_14, 0);
    lv_obj_align(link_label, LV_ALIGN_RIGHT_MID, 0, 0);

    message_label = lv_label_create(screen);
    lv_obj_set_style_text_font(message_label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(message_label, UI_COLOR_MUTED, 0);
    lv_obj_center(message_label);

    update_clock(NULL);
    lv_timer_create(update_clock, 1000, NULL);
    ui_set_connected(false);
    ui_show_message(tr(STR_WAITING_FOR_HUB));
}

static void hide_toast(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    lv_obj_set_hidden(toast, true);
}

void ui_toast(const char *text, bool error)
{
    if (toast == NULL) {
        toast = lv_obj_create(lv_layer_top());
        plain(toast);
        lv_obj_set_clickable(toast, false);
        lv_obj_set_size(toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(toast, ui_width - 80, 0);
        lv_obj_set_style_radius(toast, 22, 0);
        lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(toast, 22, 0);
        lv_obj_set_style_pad_ver(toast, 12, 0);
        toast_label = lv_label_create(toast);
        lv_obj_set_style_text_font(toast_label, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(toast_label, UI_COLOR_TEXT, 0);
        lv_obj_set_style_max_width(toast_label, ui_width - 124, 0);
        lv_label_set_long_mode(toast_label, LV_LABEL_LONG_MODE_DOTS);
        toast_timer = lv_timer_create(hide_toast, 3500, NULL);
    }
    lv_label_set_text(toast_label, text);
    lv_obj_set_style_bg_color(toast, error ? lv_color_hex(0xb3373b) : lv_color_hex(0x2d3b4d), 0);
    lv_obj_align(toast, LV_ALIGN_BOTTOM_MID, 0, -28);
    lv_obj_set_hidden(toast, false);
    lv_timer_reset(toast_timer);
}

void ui_set_connected(bool connected)
{
    lv_label_set_text(link_label, tr(connected ? STR_ONLINE : STR_OFFLINE));
    lv_obj_set_style_text_color(link_label,
                                connected ? UI_COLOR_MUTED : UI_COLOR_HEAT, 0);
}

void ui_show_message(const char *text)
{
    if (text != NULL) {
        lv_label_set_text(message_label, text);
        lv_obj_set_hidden(message_label, false);
    } else {
        lv_obj_set_hidden(message_label, true);
    }
    if (tileview != NULL) {
        if (text != NULL) {
            lv_obj_set_hidden(tileview, true);
            lv_obj_set_hidden(dots, true);
        } else {
            lv_obj_set_hidden(tileview, false);
            lv_obj_set_hidden(dots, false);
        }
    }
}

static void placeholder_create(lv_obj_t *tile, str_id_t title)
{
    lv_obj_t *name = lv_label_create(tile);
    lv_label_set_text(name, title != STR_COUNT ? tr(title) : "?");
    lv_obj_set_style_text_font(name, &lv_font_montserrat_28, 0);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, -20);

    lv_obj_t *soon = lv_label_create(tile);
    lv_label_set_text(soon, tr(STR_COMING_SOON));
    lv_obj_set_style_text_color(soon, UI_COLOR_MUTED, 0);
    lv_obj_align(soon, LV_ALIGN_CENTER, 0, 20);
}

void ui_set_pages(const cJSON *pages)
{
    if (has_climate) {
        page_climate_destroy();
        has_climate = false;
    }
    if (has_music) {
        page_music_destroy();
        has_music = false;
    }
    if (has_lights) {
        page_lights_destroy();
        has_lights = false;
    }
    if (has_energy) {
        page_energy_destroy();
        has_energy = false;
    }
    if (has_winder) {
        page_winder_destroy();
        has_winder = false;
    }
    if (has_car) {
        page_car_destroy();
        has_car = false;
    }
    if (tileview != NULL) {
        lv_obj_delete(tileview);
        lv_obj_delete(dots);
        tileview = NULL;
        dots = NULL;
    }
    page_count = 0;

    lv_obj_t *screen = lv_screen_active();
    tileview = lv_tileview_create(screen);
    lv_obj_set_pos(tileview, 0, UI_STATUS_BAR_HEIGHT);
    lv_obj_set_size(tileview, ui_width, ui_height - UI_STATUS_BAR_HEIGHT);
    lv_obj_set_style_bg_opa(tileview, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(tileview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(tileview, tile_changed, LV_EVENT_VALUE_CHANGED, NULL);

    dots = lv_obj_create(screen);
    plain(dots);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, 8);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots, 8, 0);
    lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -8);

    const cJSON *page;
    cJSON_ArrayForEach(page, pages)
    {
        if (!cJSON_IsString(page) || page_count >= MAX_PAGES) {
            continue;
        }
        lv_obj_t *tile = lv_tileview_add_tile(tileview, page_count, 0, LV_DIR_HOR);
        lv_obj_set_scrollable(tile, false);
        if (strcmp(page->valuestring, "climate") == 0 && !has_climate) {
            page_climate_create(tile);
            has_climate = true;
        } else if (strcmp(page->valuestring, "music") == 0 && !has_music) {
            page_music_create(tile);
            has_music = true;
        } else if (strcmp(page->valuestring, "lights") == 0 && !has_lights) {
            page_lights_create(tile);
            has_lights = true;
        } else if (strcmp(page->valuestring, "energy") == 0 && !has_energy) {
            page_energy_create(tile);
            has_energy = true;
        } else if (strcmp(page->valuestring, "winder") == 0 && !has_winder) {
            page_winder_create(tile);
            has_winder = true;
        } else if (strcmp(page->valuestring, "ev") == 0 && !has_car) {
            page_car_create(tile);
            has_car = true;
        } else {
            placeholder_create(tile, page_title(page->valuestring));
        }
        lv_obj_t *dot = lv_obj_create(dots);
        plain(dot);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, UI_COLOR_TEXT, 0);
        snprintf(slots[page_count].name, sizeof(slots[page_count].name), "%s", page->valuestring);
        slots[page_count].tile = tile;
        slots[page_count].dot = dot;
        slots[page_count].empty = reported_empty(page->valuestring);
        page_count++;
    }
    arrange_pages();
    ui_show_message(page_count > 0 ? NULL : tr(STR_WAITING_FOR_HUB));
}

void ui_set_state(const char *page, const cJSON *model)
{
    if (has_climate && strcmp(page, "climate") == 0) {
        page_climate_update(model);
    }
}

void ui_show_page(int index)
{
    if (tileview != NULL && index >= 0 && index < page_count && page_shown(index)) {
        lv_tileview_set_tile(tileview, slots[index].tile, LV_ANIM_OFF);
        update_dots();
    }
}

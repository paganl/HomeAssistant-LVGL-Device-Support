/* The idle screen's content.
 *
 * By day: a large clock, the weather, the chance of rain for the next hours,
 * and a few lines on what matters now. At night, when there is energy data
 * to show: a clock in a ring of seconds beside a card that changes every few
 * seconds. Everything keeps moving a little so that nothing burns in.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "widgets.h"

LV_FONT_DECLARE(font_clock_xl);
LV_FONT_DECLARE(font_clock_ring);

#define COLOR_RAIN lv_color_hex(0x4fc3f7)
#define COLOR_SOFT lv_color_hex(0xb8c7d9)
#define COLOR_DIM lv_color_hex(0x9fb0c3)
#define COLOR_VIOLET lv_color_hex(0xa56bff)
#define COLOR_SOLAR lv_color_hex(0xffb300)
#define COLOR_GRID lv_color_hex(0x5c9dff)
#define COLOR_BATTERY lv_color_hex(0x4caf50)
#define COLOR_WATER lv_color_hex(0x26c6da)
#define COLOR_NIGHT lv_color_hex(0x05080c)
#define COLOR_NIGHT_CARD lv_color_hex(0x111922)

#define BAR_HEIGHT 100
#define BAR_WIDTH 24
#define CARD_SECONDS 8
#define SWAP_SECONDS 300
/* How long a notification that has just come in keeps the card to itself. */
#define NOTIFY_HOLD_SECONDS 20
#define NOTIFY_ROWS 3

typedef enum { CARD_NOTIFY, CARD_WEATHER, CARD_MUSIC, CARD_ENERGY, CARD_CAR, CARD_COUNT } card_t;

static lv_obj_t *screen;
static lv_obj_t *content;
static int width, height;
/* A screen too narrow for the clock beside the weather, such as a 320 x 480
 * ESP32 panel, gets everything in one column. */
static bool small;
static bool ring_mode;
static lv_obj_t *clock_label, *date_label;
/* Night layout */
static lv_obj_t *ring_box, *seconds_arc, *card_box, *card_tabs;
static card_t card;
static int card_hold;
static bool swapped;
static double phase;

static lv_obj_t *text(lv_obj_t *parent, const char *value, const lv_font_t *font, lv_color_t color)
{
    return ui_label(parent, value, font, color);
}

static void format_temp(char *dest, size_t size, double value, int decimals)
{
    if (isnan(value)) {
        snprintf(dest, size, "--");
    } else {
        snprintf(dest, size, "%.*f\xC2\xB0", decimals, value);
    }
}

static void centre_at(lv_obj_t *obj, int x, int y)
{
    lv_obj_update_layout(obj);
    lv_obj_set_pos(obj, x - lv_obj_get_width(obj) / 2, y);
}

/* The idle screen itself is what takes a touch, to go back to the pages.
 * Boxes are clickable by default and would keep the touches that land on
 * them, and at night the ring and the card cover most of the screen. */
static void pass_touches(lv_obj_t *obj)
{
    lv_obj_set_clickable(obj, false);
    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        pass_touches(lv_obj_get_child(obj, (int32_t)i));
    }
}

static void update_clock(void)
{
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char value[48];
    strftime(value, sizeof(value), "%H:%M", &local);
    lv_label_set_text(clock_label, value);
    snprintf(value, sizeof(value), "%s %d %s", i18n_weekday(local.tm_wday), local.tm_mday,
             i18n_month(local.tm_mon));
    lv_label_set_text(date_label, value);
    if (seconds_arc != NULL) {
        lv_arc_set_value(seconds_arc, local.tm_sec);
    }
}

/* ---- Day: clock, weather, rain, and what matters now ---- */

/* The chance of rain for each of the next hours. A bar's fill is in true
 * proportion, with a sliver for any chance above nothing so that a small
 * one still shows. */
static void build_rain(int x, int bottom)
{
    const weather_view_t *weather = weather_view();
    if (!weather->available || weather->rain_count == 0) {
        return;
    }
    const int slot = small ? 70 : 62, bar_height = small ? 64 : BAR_HEIGHT;
    const int top = bottom - (bar_height + 68);
    /* A forecast without a chance of rain shows the amount instead. */
    bool amounts = isnan(weather->rain[0].probability);
    lv_obj_set_pos(text(content, tr(amounts ? STR_RAIN_AMOUNT : STR_RAIN_NEXT_HOURS),
                        &lv_font_montserrat_14, COLOR_DIM),
                   x, top - 24);
    for (int i = 0; i < weather->rain_count; i++) {
        const weather_hour_t *hour = &weather->rain[i];
        int centre = x + i * slot + slot / 2;
        bool has_chance = !isnan(hour->probability);
        double fraction = has_chance ? hour->probability / 100.0 : hour->mm / WEATHER_RAIN_FULL_MM;
        fraction = fraction > 1 ? 1 : fraction < 0 ? 0 : fraction;
        int fill = (int)lround(bar_height * fraction);
        if (fraction > 0 && fill < 4) {
            fill = 4;
        }
        char value[16];
        if (has_chance) {
            snprintf(value, sizeof(value), "%.0f%%", hour->probability);
        } else {
            snprintf(value, sizeof(value), "%.1f", hour->mm);
        }
        centre_at(text(content, value, &lv_font_montserrat_16, COLOR_RAIN), centre, top);

        lv_obj_t *track = ui_box(content, centre - BAR_WIDTH / 2, top + 24, BAR_WIDTH, bar_height);
        lv_obj_set_style_radius(track, 8, 0);
        lv_obj_set_style_bg_color(track, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_10, 0);
        if (fill > 0) {
            lv_obj_t *bar = ui_box(content, centre - BAR_WIDTH / 2, top + 24 + bar_height - fill,
                                   BAR_WIDTH, fill);
            lv_obj_set_style_radius(bar, fill < 16 ? fill / 2 : 8, 0);
            lv_obj_set_style_bg_color(bar, COLOR_RAIN, 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        }
        if (!isnan(hour->temp)) {
            format_temp(value, sizeof(value), hour->temp, 0);
            centre_at(text(content, value, &lv_font_montserrat_16, UI_COLOR_TEXT), centre,
                      top + bar_height + 30);
        }
        time_t at = (time_t)hour->at;
        struct tm local;
        localtime_r(&at, &local);
        /* Bars may stand for hours or for half hours. */
        strftime(value, sizeof(value), "%H:%M", &local);
        centre_at(text(content, value, &lv_font_montserrat_14, COLOR_DIM), centre,
                  top + bar_height + 52);
    }
}

/* One line in a rounded strip: a symbol, the words, and a quieter remark. */
static int chip(const char *symbol, lv_color_t color, const char *words, const char *remark,
                int right, int bottom)
{
    lv_obj_t *box = ui_box(content, 0, 0, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_radius(box, 20, 0);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_10, 0);
    lv_obj_set_style_pad_hor(box, 16, 0);
    lv_obj_set_style_pad_column(box, 10, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(box, symbol, &lv_font_montserrat_14, color);
    lv_obj_t *main = text(box, words, &lv_font_montserrat_14, UI_COLOR_TEXT);
    lv_obj_set_style_max_width(main, small ? 150 : 250, 0);
    lv_label_set_long_mode(main, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(main, lv_font_get_line_height(&lv_font_montserrat_14));
    if (remark != NULL && remark[0] != '\0') {
        lv_obj_t *extra = text(box, remark, &lv_font_montserrat_14, COLOR_DIM);
        lv_obj_set_style_max_width(extra, small ? 70 : 120, 0);
        lv_label_set_long_mode(extra, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(extra, lv_font_get_line_height(&lv_font_montserrat_14));
    }
    lv_obj_update_layout(box);
    /* Against the right edge, or in the middle of a small screen. */
    int x = small ? (width - lv_obj_get_width(box)) / 2 : right - lv_obj_get_width(box);
    lv_obj_set_pos(box, x, bottom - 40);
    return bottom - 50;
}

/* "+2" when there are unread notifications besides the newest. */
static const char *more_unread(char *dest, size_t size)
{
    int others = notify_unread_count() - 1;
    if (others < 1) {
        return NULL;
    }
    snprintf(dest, size, "+%d", others);
    return dest;
}

static void build_chips(int right, int bottom)
{
    char value[48];
    double level, finish_at;
    bool charging;
    const char *title, *artist, *player;
    if (small) {
        /* Room for one line only: the newest notification, else the music. */
        const char *newest = notify_latest_unread();
        if (newest != NULL) {
            chip(LV_SYMBOL_BELL, lv_color_hex(0xff9e40), newest, more_unread(value, sizeof(value)),
                 right, bottom);
            return;
        }
        if (page_music_now_playing(&title, &artist, &player)) {
            chip(LV_SYMBOL_PLAY, COLOR_VIOLET, title, player, right, bottom);
            return;
        }
    }
    if (page_car_summary(&level, &charging, &finish_at)) {
        char remark[24] = "";
        if (charging && !isnan(finish_at)) {
            time_t at = (time_t)finish_at;
            struct tm local;
            localtime_r(&at, &local);
            strftime(remark, sizeof(remark), "%H:%M", &local);
        }
        snprintf(value, sizeof(value), "%s %.0f%%", tr(STR_PAGE_EV), level);
        bottom = chip(LV_SYMBOL_CHARGE, COLOR_BATTERY, value, remark, right, bottom);
    }
    const char *unread = notify_latest_unread();
    if (unread != NULL) {
        bottom = chip(LV_SYMBOL_BELL, lv_color_hex(0xff9e40), unread,
                      more_unread(value, sizeof(value)), right, bottom);
    }
    if (page_music_now_playing(&title, &artist, &player)) {
        chip(LV_SYMBOL_PLAY, COLOR_VIOLET, title, player, right, bottom);
    }
}

/* The sky: deep blue at night, blue on a clear day, slate under cloud.
 * Returns the colour at the top, which the weather icon is drawn against. */
static lv_color_t paint_sky(void)
{
    const weather_view_t *weather = weather_view();
    bool clear = strcmp(weather->condition, "sunny") == 0 ||
                 strcmp(weather->condition, "clear-night") == 0 ||
                 strcmp(weather->condition, "partlycloudy") == 0;
    lv_color_t top = lv_color_hex(0x0c1626), low = lv_color_hex(0x27456b);
    if (!ui_is_night() && weather->available) {
        top = clear ? lv_color_hex(0x143a66) : lv_color_hex(0x16222f);
        low = clear ? lv_color_hex(0x3b78b5) : lv_color_hex(0x3a5068);
    }
    lv_obj_set_style_bg_color(screen, top, 0);
    lv_obj_set_style_bg_grad_color(screen, low, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_VER, 0);
    return top;
}

static void build_day(void)
{
    const weather_view_t *weather = weather_view();
    const int margin = 44;
    lv_color_t top = paint_sky();

    date_label = text(content, "", &lv_font_montserrat_20, COLOR_SOFT);
    lv_obj_set_pos(date_label, margin, 30);
    clock_label = text(content, "00:00", &font_clock_xl, UI_COLOR_TEXT);
    lv_obj_set_pos(clock_label, margin - 4, 66);

    if (weather->available) {
        char value[48];
        lv_obj_align(weather_icon_create(content, 104, weather->condition, weather->is_day, top),
                     LV_ALIGN_TOP_RIGHT, -margin + 8, 22);
        format_temp(value, sizeof(value), weather->temp, 1);
        lv_obj_align(text(content, value, &lv_font_montserrat_48, UI_COLOR_TEXT), LV_ALIGN_TOP_RIGHT,
                     -margin, 122);
        lv_obj_align(text(content, tr_key(weather->condition), &lv_font_montserrat_16, COLOR_SOFT),
                     LV_ALIGN_TOP_RIGHT, -margin, 178);
        if (!isnan(weather->high) && !isnan(weather->low)) {
            char high[12], low_text[12];
            format_temp(high, sizeof(high), weather->high, 1);
            format_temp(low_text, sizeof(low_text), weather->low, 1);
            snprintf(value, sizeof(value), LV_SYMBOL_UP " %s   " LV_SYMBOL_DOWN " %s", high,
                     low_text);
            lv_obj_align(text(content, value, &lv_font_montserrat_14, COLOR_DIM),
                         LV_ALIGN_TOP_RIGHT, -margin, 202);
        }
    }
    build_rain(margin - 8, height - 26);
    build_chips(width - margin, height - 30);
}

/* The same content in one column, for a small portrait screen: the date and
 * the clock across the top, the weather under them, then the rain, and one
 * line for what matters now. */
static void build_small(void)
{
    const weather_view_t *weather = weather_view();
    const int margin = 24;
    lv_color_t top = paint_sky();

    date_label = text(content, "", &lv_font_montserrat_20, COLOR_SOFT);
    lv_obj_set_width(date_label, width);
    lv_obj_set_style_text_align(date_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(date_label, 0, 16);
    clock_label = text(content, "00:00", &font_clock_ring, UI_COLOR_TEXT);
    lv_obj_set_width(clock_label, width);
    lv_obj_set_style_text_align(clock_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(clock_label, 0, 50);

    if (weather->available) {
        char value[48];
        lv_obj_set_pos(weather_icon_create(content, 80, weather->condition, weather->is_day, top),
                       margin - 4, 150);
        format_temp(value, sizeof(value), weather->temp, 1);
        lv_obj_set_pos(text(content, value, &lv_font_montserrat_48, UI_COLOR_TEXT), margin + 88,
                       154);
        lv_obj_t *condition =
            text(content, tr_key(weather->condition), &lv_font_montserrat_16, COLOR_SOFT);
        lv_obj_set_width(condition, width - 2 * margin - 88);
        lv_label_set_long_mode(condition, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(condition, lv_font_get_line_height(&lv_font_montserrat_16));
        lv_obj_set_pos(condition, margin + 90, 210);
        if (!isnan(weather->high) && !isnan(weather->low)) {
            /* Whole degrees, one above the other, to stay clear of the
             * temperature. */
            char degrees[12];
            format_temp(degrees, sizeof(degrees), weather->high, 0);
            snprintf(value, sizeof(value), LV_SYMBOL_UP " %s", degrees);
            lv_obj_align(text(content, value, &lv_font_montserrat_14, COLOR_DIM),
                         LV_ALIGN_TOP_RIGHT, -margin, 164);
            format_temp(degrees, sizeof(degrees), weather->low, 0);
            snprintf(value, sizeof(value), LV_SYMBOL_DOWN " %s", degrees);
            lv_obj_align(text(content, value, &lv_font_montserrat_14, COLOR_DIM),
                         LV_ALIGN_TOP_RIGHT, -margin, 186);
        }
    }
    build_rain((width - 4 * 70) / 2, 408);
    build_chips(width - margin, height - 14);
}

/* ---- Night: a ring of seconds, and a card that changes ---- */

static bool card_available(card_t which)
{
    double a, b, c, d;
    bool flag;
    const char *x, *y, *z;
    switch (which) {
    case CARD_NOTIFY:
        return notify_unread_count() > 0;
    case CARD_WEATHER:
        return weather_view()->available;
    case CARD_MUSIC:
        return page_music_now_playing(&x, &y, &z);
    case CARD_ENERGY:
        return page_energy_summary(&a, &b, &c, &d);
    case CARD_CAR:
        return page_car_summary(&a, &flag, &b);
    default:
        return false;
    }
}

static str_id_t card_title(card_t which)
{
    static const str_id_t titles[CARD_COUNT] = {STR_NOTIFICATIONS, STR_WEATHER, STR_PAGE_MUSIC,
                                                STR_PAGE_ENERGY, STR_PAGE_EV};
    return titles[which];
}

static void caption(const char *value)
{
    lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_14, UI_COLOR_MUTED), 0, 0);
}

static void energy_row(int y, lv_color_t color, const char *name, double kwh, double most)
{
    if (isnan(kwh)) {
        return;
    }
    int length = most > 0 ? (int)lround(150 * kwh / most) : 0;
    lv_obj_t *bar = ui_box(card_box, 0, y + 6, length < 6 ? 6 : length, 8);
    lv_obj_set_style_radius(bar, 4, 0);
    lv_obj_set_style_bg_color(bar, color, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    char value[40];
    snprintf(value, sizeof(value), "%s %.1f", name, kwh);
    lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_16, UI_COLOR_TEXT), 164, y);
}

static void build_card(void)
{
    lv_obj_clean(card_box);
    lv_obj_clean(card_tabs);
    char value[64];
    int inner = lv_obj_get_content_width(card_box);
    switch (card) {
    case CARD_NOTIFY: {
        /* The newest unread ones, each beside a stripe in its level's colour. */
        const char *title, *message;
        lv_color_t color;
        int count = notify_unread_count(), y = 34;
        snprintf(value, sizeof(value), LV_SYMBOL_BELL "  %s", tr(STR_NOTIFICATIONS));
        lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_14, lv_color_hex(0xff9e40)), 0, 0);
        if (count > NOTIFY_ROWS) {
            snprintf(value, sizeof(value), "+%d", count - NOTIFY_ROWS);
            lv_obj_align(text(card_box, value, &lv_font_montserrat_14, UI_COLOR_MUTED),
                         LV_ALIGN_TOP_RIGHT, 0, 0);
        }
        for (int i = 0; i < NOTIFY_ROWS && notify_unread_item(i, &title, &message, &color); i++) {
            const int row_height = 66;
            lv_obj_t *stripe = ui_box(card_box, 0, y + 3, 4, row_height - 14);
            lv_obj_set_style_radius(stripe, 2, 0);
            lv_obj_set_style_bg_color(stripe, color, 0);
            lv_obj_set_style_bg_opa(stripe, LV_OPA_COVER, 0);
            bool both = title[0] != '\0' && message[0] != '\0';
            if (both) {
                lv_obj_t *head = text(card_box, title, &lv_font_montserrat_16, UI_COLOR_TEXT);
                lv_obj_set_width(head, inner - 16);
                lv_label_set_long_mode(head, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_height(head, lv_font_get_line_height(&lv_font_montserrat_16));
                lv_obj_set_pos(head, 16, y);
            }
            /* Text alone gets the room of both lines. */
            const lv_font_t *font = both ? &lv_font_montserrat_14 : &lv_font_montserrat_16;
            lv_obj_t *body = text(card_box, both || title[0] == '\0' ? message : title, font,
                                  both ? COLOR_DIM : UI_COLOR_TEXT);
            lv_obj_set_width(body, inner - 16);
            lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_height(body, (both ? 1 : 2) * lv_font_get_line_height(font));
            lv_obj_set_pos(body, 16, both ? y + 24 : y + 4);
            y += row_height + 8;
        }
        break;
    }
    case CARD_WEATHER: {
        const weather_view_t *weather = weather_view();
        caption(tr(STR_WEATHER));
        lv_obj_set_pos(weather_icon_create(card_box, 96, weather->condition, weather->is_day,
                                           COLOR_NIGHT_CARD),
                       -8, 26);
        format_temp(value, sizeof(value), weather->temp, 1);
        lv_obj_align(text(card_box, value, &lv_font_montserrat_48, UI_COLOR_TEXT), LV_ALIGN_TOP_RIGHT,
                     0, 44);
        lv_obj_set_pos(text(card_box, tr_key(weather->condition), &lv_font_montserrat_20,
                            UI_COLOR_TEXT),
                       0, 136);
        if (weather->rain_count > 0 && !isnan(weather->rain[0].probability)) {
            time_t at = (time_t)weather->rain[0].at;
            struct tm local;
            localtime_r(&at, &local);
            char when[8];
            strftime(when, sizeof(when), "%H:00", &local);
            snprintf(value, sizeof(value), "%s  %.0f%%  %s", tr(STR_RAIN_NEXT_HOURS),
                     weather->rain[0].probability, when);
            lv_obj_t *rain = text(card_box, value, &lv_font_montserrat_14, COLOR_RAIN);
            lv_obj_set_width(rain, inner);
            lv_label_set_long_mode(rain, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_pos(rain, 0, 172);
        }
        break;
    }
    case CARD_MUSIC: {
        const char *title, *artist, *player;
        caption(tr(STR_PLAYING));
        if (page_music_now_playing(&title, &artist, &player)) {
            lv_obj_t *name = text(card_box, title, &lv_font_montserrat_28, UI_COLOR_TEXT);
            lv_obj_set_width(name, inner);
            lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_max_height(name, 2 * lv_font_get_line_height(&lv_font_montserrat_28),
                                        0);
            lv_obj_set_pos(name, 0, 40);
            lv_obj_set_pos(text(card_box, artist, &lv_font_montserrat_20, COLOR_VIOLET), 0, 130);
            snprintf(value, sizeof(value), LV_SYMBOL_VOLUME_MID "  %s", player);
            lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_16, UI_COLOR_MUTED), 0, 176);
        }
        break;
    }
    case CARD_ENERGY: {
        double used, solar, grid, battery;
        snprintf(value, sizeof(value), "%s  \xE2\x80\xA2  %s", tr(STR_PAGE_ENERGY), tr(STR_TODAY));
        caption(value);
        if (page_energy_summary(&used, &solar, &grid, &battery)) {
            snprintf(value, sizeof(value), "%.1f", used);
            lv_obj_t *big = text(card_box, value, &lv_font_montserrat_48, UI_COLOR_TEXT);
            lv_obj_set_pos(big, 0, 34);
            lv_obj_update_layout(big);
            snprintf(value, sizeof(value), "kWh %s", tr(STR_USED));
            lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_16, UI_COLOR_MUTED),
                           lv_obj_get_width(big) + 10, 62);
            double most = fmax(isnan(solar) ? 0 : solar, fmax(grid, isnan(battery) ? 0 : battery));
            int y = 116;
            if (!isnan(solar)) {
                energy_row(y, COLOR_SOLAR, tr(STR_SOLAR), solar, most);
                y += 32;
            }
            energy_row(y, COLOR_GRID, tr(STR_GRID), grid, most);
            y += 32;
            if (!isnan(battery)) {
                energy_row(y, COLOR_BATTERY, tr(STR_BATTERY), battery, most);
                y += 32;
            }
            /* Water is not energy, so it has no bar to compare: a dot in its
             * colour, and today's amount. */
            char water[24];
            if (page_energy_water(water, sizeof(water))) {
                lv_obj_t *dot = ui_box(card_box, 0, y + 6, 8, 8);
                lv_obj_set_style_radius(dot, 4, 0);
                lv_obj_set_style_bg_color(dot, COLOR_WATER, 0);
                lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
                snprintf(value, sizeof(value), "%s %s", tr(STR_WATER), water);
                lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_16, UI_COLOR_TEXT), 164,
                               y);
            }
        }
        break;
    }
    default: {
        double level, finish_at;
        bool charging;
        caption(tr(STR_PAGE_EV));
        if (page_car_summary(&level, &charging, &finish_at)) {
            snprintf(value, sizeof(value), "%.0f%%", level);
            lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_48, UI_COLOR_TEXT), 0, 34);
            lv_obj_t *track = ui_box(card_box, 0, 110, inner, 12);
            lv_obj_set_style_radius(track, 6, 0);
            lv_obj_set_style_bg_color(track, COLOR_NIGHT, 0);
            lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
            lv_obj_t *fill = ui_box(card_box, 0, 110, (int)(inner * fmin(level, 100) / 100), 12);
            lv_obj_set_style_radius(fill, 6, 0);
            lv_obj_set_style_bg_color(fill, COLOR_BATTERY, 0);
            lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
            if (charging) {
                char when[8] = "";
                if (!isnan(finish_at)) {
                    time_t at = (time_t)finish_at;
                    struct tm local;
                    localtime_r(&at, &local);
                    strftime(when, sizeof(when), "%H:%M", &local);
                }
                snprintf(value, sizeof(value), LV_SYMBOL_CHARGE "  %s  %s", tr(STR_CHARGING), when);
                lv_obj_set_pos(text(card_box, value, &lv_font_montserrat_16, COLOR_BATTERY), 0, 144);
            }
        }
        break;
    }
    }
    /* Under the card: which cards there are, and which one is showing. */
    for (int i = 0; i < CARD_COUNT; i++) {
        if (card_available((card_t)i)) {
            /* A bell stands for the notifications, to leave room for the rest. */
            text(card_tabs, i == CARD_NOTIFY ? LV_SYMBOL_BELL : tr(card_title((card_t)i)),
                 &lv_font_montserrat_14, i == (int)card ? UI_COLOR_TEXT : lv_color_hex(0x5d6875));
        }
    }
    pass_touches(card_box);
    pass_touches(card_tabs);
}

static void next_card(void)
{
    for (int i = 1; i <= CARD_COUNT; i++) {
        card_t candidate = (card_t)(((int)card + i) % CARD_COUNT);
        if (card_available(candidate)) {
            card = candidate;
            break;
        }
    }
    build_card();
}

static void place_night(void)
{
    const int margin = 40, ring = 360, card_width = 320;
    int card_x = swapped ? margin + 4 : width - margin - 4 - card_width;
    lv_obj_set_x(ring_box, swapped ? width - margin - ring : margin);
    lv_obj_set_x(card_box, card_x);
    lv_obj_set_x(card_tabs, card_x);
}

static void build_night(void)
{
    const int ring = 360, card_width = 320;
    lv_obj_set_style_bg_color(screen, COLOR_NIGHT, 0);
    lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);

    ring_box = ui_box(content, 0, (height - ring) / 2, ring, ring);
    lv_obj_t *track = lv_arc_create(ring_box);
    lv_obj_set_size(track, ring, ring);
    lv_obj_remove_style(track, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(track, false);
    lv_arc_set_bg_angles(track, 0, 360);
    lv_arc_set_value(track, 0);
    lv_obj_set_style_arc_width(track, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(track, lv_color_hex(0x18212c), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(track, LV_OPA_TRANSP, LV_PART_INDICATOR);

    seconds_arc = lv_arc_create(ring_box);
    lv_obj_set_size(seconds_arc, ring, ring);
    lv_obj_set_clickable(seconds_arc, false);
    lv_arc_set_rotation(seconds_arc, 270);
    lv_arc_set_bg_angles(seconds_arc, 0, 360);
    lv_arc_set_range(seconds_arc, 0, 60);
    lv_obj_set_style_arc_opa(seconds_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(seconds_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(seconds_arc, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(seconds_arc, UI_COLOR_TEXT, LV_PART_KNOB);
    lv_obj_set_style_pad_all(seconds_arc, 4, LV_PART_KNOB);

    clock_label = text(ring_box, "00:00", &font_clock_ring, UI_COLOR_TEXT);
    lv_obj_align(clock_label, LV_ALIGN_CENTER, 0, -18);
    date_label = text(ring_box, "", &lv_font_montserrat_16, UI_COLOR_MUTED);
    lv_obj_align(date_label, LV_ALIGN_CENTER, 0, 52);

    card_box = ui_box(content, 0, (height - 300) / 2 - 14, card_width, 300);
    lv_obj_set_style_radius(card_box, 22, 0);
    lv_obj_set_style_bg_color(card_box, COLOR_NIGHT_CARD, 0);
    lv_obj_set_style_bg_opa(card_box, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(card_box, 26, 0);
    card_tabs = ui_box(content, 0, (height - 300) / 2 + 300, card_width, 24);
    lv_obj_set_flex_flow(card_tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card_tabs, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(card_tabs, 18, 0);
    place_night();
    lv_obj_update_layout(card_box);
    if (!card_available(card)) {
        card = CARD_ENERGY;
        card_hold = 0;
    }
    build_card();
}

/* ---- Shared ---- */

/* Whether the ring clock is the idle screen to show: at night when the
 * choice is left to the time of day, always or never when one was chosen. */
static bool wants_ring(void)
{
    ui_saver_t saver = ui_saver();
    return !small && (saver == UI_SAVER_RING || (saver != UI_SAVER_CLOCK && ui_is_night()));
}

void idle_rebuild(void)
{
    double a, b, c, d;
    lv_obj_clean(content);
    clock_label = date_label = NULL;
    ring_box = seconds_arc = card_box = card_tabs = NULL;
    /* The night layout is built round the energy card, so it is used only
     * when there is energy data. */
    /* The night layout is two things side by side, which a small screen has
     * no room for: it keeps the one-column layout, under the night sky. */
    ring_mode = wants_ring() && page_energy_summary(&a, &b, &c, &d);
    if (ring_mode) {
        build_night();
    } else if (small) {
        build_small();
    } else {
        build_day();
    }
    pass_touches(content);
    update_clock();
}

void idle_create(lv_obj_t *parent, int screen_width, int screen_height)
{
    screen = parent;
    width = screen_width;
    height = screen_height;
    small = width < 480;
    content = ui_box(parent, 0, 0, width, height);
    lv_obj_set_clickable(content, false);
    card = CARD_ENERGY;
}

void idle_second(int seconds_shown)
{
    double a, b, c, d;
    bool want_ring = wants_ring() && page_energy_summary(&a, &b, &c, &d);
    time_t now = time(NULL);
    if (want_ring != ring_mode || clock_label == NULL || (!ring_mode && now % 60 == 0)) {
        /* The layout changed, or a minute passed: bring everything up to date. */
        idle_rebuild();
        return;
    }
    update_clock();
    if (!ring_mode) {
        return;
    }
    if (card_hold > 0) {
        card_hold--;
    } else if (seconds_shown % CARD_SECONDS == 0) {
        next_card();
    }
    if (seconds_shown % SWAP_SECONDS == 0) {
        swapped = !swapped;
        place_night();
    }
}

void idle_notified(void)
{
    card = CARD_NOTIFY;
    card_hold = NOTIFY_HOLD_SECONDS;
}

/* Move the content a little, all the time. */
void idle_drift(int elapsed_ms)
{
    phase += elapsed_ms / 1000.0;
    int reach_x = ring_mode ? 22 : 12, reach_y = ring_mode ? 28 : 10;
    if (small) {
        reach_x = reach_y = 8;
    }
    lv_obj_set_style_translate_x(content, (int)lround(reach_x * sin(phase * 0.11)), 0);
    lv_obj_set_style_translate_y(content, (int)lround(reach_y * sin(phase * 0.073 + 1.0)), 0);
}

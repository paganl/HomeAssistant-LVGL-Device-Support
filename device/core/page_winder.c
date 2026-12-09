/* The watch winder page: today's turns, the current cycle, timing, and start
 * and stop. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "panel.h"
#include "widgets.h"

#define COLOR_GOOD lv_color_hex(0x35d08a)
#define COLOR_STOP lv_color_hex(0xe5484d)
#define COLOR_CW lv_color_hex(0x2ec4d6)
#define COLOR_CCW lv_color_hex(0xe040c8)
#define COLOR_TOTAL lv_color_hex(0xf5b82e)

static struct {
    bool available, running, can_start, can_stop;
    char status[24];
    char schedule_start[8], schedule_end[8];
    double turns_today, turns_target, turns_cw, turns_ccw;
    double cycle_turns, cycle_target, next_cycle, interval;
} winder;

static lv_obj_t *root;

static void format_count(char *dest, size_t size, double value)
{
    if (isnan(value)) {
        snprintf(dest, size, "--");
    } else {
        snprintf(dest, size, "%.0f", value);
    }
}

static int percent(double value, double total)
{
    if (isnan(value) || isnan(total) || total <= 0) {
        return 0;
    }
    double share = value * 100 / total;
    return (int)lround(share > 100 ? 100 : share < 0 ? 0 : share);
}

static lv_obj_t *card(int x, int y, int width, int height)
{
    lv_obj_t *obj = ui_box(root, x, y, width, height);
    lv_obj_set_style_radius(obj, 16, 0);
    lv_obj_set_style_bg_color(obj, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(obj, 18, 0);
    return obj;
}

static void progress(lv_obj_t *parent, int y, int height, int value, lv_color_t color)
{
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_size(bar, lv_pct(100), height);
    lv_obj_set_pos(bar, 0, y);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
}

static void turn_row(lv_obj_t *parent, int y, const char *name, double value, lv_color_t color)
{
    char text[16];
    format_count(text, sizeof(text), value);
    lv_obj_set_pos(ui_label(parent, name, &lv_font_montserrat_14, UI_COLOR_MUTED), 0, y);
    lv_obj_align(ui_label(parent, text, &lv_font_montserrat_16, UI_COLOR_TEXT), LV_ALIGN_TOP_RIGHT,
                 0, y - 2);
    progress(parent, y + 24, 6, percent(value, winder.turns_target), color);
}

static void action_clicked(lv_event_t *event)
{
    bool start = (intptr_t)lv_event_get_user_data(event) == 1;
    panel_send_command("winder", start ? "start" : "stop", "", "null");
}

static void status_text(char *dest, size_t size)
{
    char key[24];
    size_t i = 0;
    for (; winder.status[i] != '\0' && i < sizeof(key) - 1; i++) {
        key[i] = (char)tolower((unsigned char)winder.status[i]);
    }
    key[i] = '\0';
    const char *translated = tr_key(key);
    /* An unknown state is shown as Home Assistant reports it. */
    snprintf(dest, size, "%s", strcmp(translated, key) == 0 ? winder.status : translated);
}

/* One column, for a narrow screen such as a 320 x 480 ESP32 panel: today's
 * turns across the top, the cycle and its timing side by side under them,
 * and the buttons at the bottom. The schedule is left out for room. */
static void rebuild_small(int width, int height)
{
    const int margin = 16, gap = 10, pad = 14;
    const int full = width - 2 * margin, half = (full - gap) / 2;
    int buttons_h = (winder.can_start || winder.can_stop) ? 52 + gap : 0;
    int today_h = 216, lower_y = 8 + today_h + gap;
    int lower_h = height - lower_y - buttons_h;
    char text[48], count[16];

    lv_obj_t *today = card(margin, 8, full, today_h);
    lv_obj_set_style_pad_all(today, pad, 0);
    lv_obj_t *heading = ui_label(today, tr(STR_TURNS_TODAY), &lv_font_montserrat_16, UI_COLOR_MUTED);
    lv_obj_set_width(heading, full - 2 * pad);
    lv_label_set_long_mode(heading, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(heading, lv_font_get_line_height(&lv_font_montserrat_16));
    lv_obj_set_pos(heading, 0, 2);
    if (winder.status[0] != '\0') {
        status_text(text, sizeof(text));
        lv_obj_t *chip = ui_box(today, 0, 0, LV_SIZE_CONTENT, 26);
        lv_obj_set_style_radius(chip, 13, 0);
        lv_obj_set_style_bg_color(chip, winder.running ? COLOR_GOOD : UI_COLOR_MUTED, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_20, 0);
        lv_obj_set_style_pad_hor(chip, 12, 0);
        lv_obj_align(chip, LV_ALIGN_TOP_RIGHT, 0, -2);
        lv_obj_center(ui_label(chip, text, &lv_font_montserrat_14,
                               winder.running ? COLOR_GOOD : UI_COLOR_MUTED));
        /* The heading gets what the status leaves. */
        lv_obj_update_layout(today);
        lv_obj_set_width(heading, lv_obj_get_x(chip) - 8);
    }
    format_count(count, sizeof(count), winder.turns_today);
    lv_obj_t *big = ui_label(today, count, &lv_font_montserrat_48, UI_COLOR_TEXT);
    lv_obj_set_pos(big, 0, 28);
    lv_obj_update_layout(big);
    format_count(count, sizeof(count), winder.turns_target);
    snprintf(text, sizeof(text), "/ %s", count);
    lv_obj_set_pos(ui_label(today, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                   lv_obj_get_width(big) + 8, 56);
    int share = percent(winder.turns_today, winder.turns_target);
    snprintf(text, sizeof(text), "%d%%", share);
    lv_obj_align(ui_label(today, text, &lv_font_montserrat_20, COLOR_TOTAL), LV_ALIGN_TOP_RIGHT, 0,
                 52);
    progress(today, 90, 10, share, COLOR_TOTAL);
    turn_row(today, 114, tr(STR_CLOCKWISE), winder.turns_cw, COLOR_CW);
    turn_row(today, 152, tr(STR_COUNTER_CLOCKWISE), winder.turns_ccw, COLOR_CCW);

    lv_obj_t *cycle = card(margin, lower_y, half, lower_h);
    lv_obj_set_style_pad_all(cycle, pad, 0);
    lv_obj_t *title = ui_label(cycle, tr(STR_CURRENT_CYCLE), &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_set_width(title, half - 2 * pad);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title, lv_font_get_line_height(&lv_font_montserrat_14));
    format_count(count, sizeof(count), winder.cycle_turns);
    lv_obj_t *done = ui_label(cycle, count, &lv_font_montserrat_28, COLOR_GOOD);
    lv_obj_set_pos(done, 0, 24);
    lv_obj_update_layout(done);
    format_count(count, sizeof(count), winder.cycle_target);
    snprintf(text, sizeof(text), "/ %s", count);
    lv_obj_set_pos(ui_label(cycle, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                   lv_obj_get_width(done) + 6, 34);
    progress(cycle, lower_h - 2 * pad - 8, 8,
             percent(winder.cycle_turns, winder.cycle_target), UI_COLOR_ACCENT);

    lv_obj_t *timing = card(margin + half + gap, lower_y, half, lower_h);
    lv_obj_set_style_pad_all(timing, pad, 0);
    int line = (lower_h - 2 * pad) / 2;
    lv_obj_t *next = ui_label(timing, tr(STR_NEXT_CYCLE), &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_set_width(next, half - 2 * pad);
    lv_label_set_long_mode(next, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(next, lv_font_get_line_height(&lv_font_montserrat_14));
    if (isnan(winder.next_cycle)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.1f min", winder.next_cycle);
    }
    lv_obj_set_pos(ui_label(timing, text, &lv_font_montserrat_16, UI_COLOR_TEXT), 0, 18);
    lv_obj_set_pos(ui_label(timing, tr(STR_INTERVAL), &lv_font_montserrat_14, UI_COLOR_MUTED), 0,
                   line + 2);
    if (isnan(winder.interval)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.1f min", winder.interval);
    }
    lv_obj_set_pos(ui_label(timing, text, &lv_font_montserrat_16, UI_COLOR_TEXT), 0, line + 20);

    int button_w = winder.can_start && winder.can_stop ? half : full;
    if (winder.can_start) {
        snprintf(text, sizeof(text), LV_SYMBOL_PLAY "  %s", tr(STR_START));
        lv_obj_t *start = ui_button(root, text, &lv_font_montserrat_16, button_w, 52, COLOR_GOOD,
                                    action_clicked, 1);
        lv_obj_set_style_radius(start, 16, 0);
        lv_obj_set_pos(start, margin, height - 52);
    }
    if (winder.can_stop) {
        snprintf(text, sizeof(text), LV_SYMBOL_STOP "  %s", tr(STR_STOP));
        lv_obj_t *stop = ui_button(root, text, &lv_font_montserrat_16, button_w, 52, COLOR_STOP,
                                   action_clicked, 0);
        lv_obj_set_style_radius(stop, 16, 0);
        lv_obj_set_pos(stop, winder.can_start ? margin + half + gap : margin, height - 52);
    }
}

static void rebuild(void)
{
    lv_obj_clean(root);
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    if (!winder.available) {
        lv_obj_t *hint = ui_label(root, tr(STR_NO_WINDER), &lv_font_montserrat_20, UI_COLOR_MUTED);
        lv_obj_set_width(hint, width - 120);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(hint);
        return;
    }
    if (width < 480) {
        rebuild_small(width, height);
        return;
    }
    const int margin = 16, gap = 12;
    int left_w = (width - 2 * margin - gap) * 58 / 100;
    int right_x = margin + left_w + gap, right_w = width - right_x - margin;
    char text[48], count[16];

    /* Today's turns */
    lv_obj_t *today = card(margin, 8, left_w, height - 8);
    lv_obj_set_pos(ui_label(today, tr(STR_TURNS_TODAY), &lv_font_montserrat_20, UI_COLOR_MUTED), 0,
                   0);
    if (winder.status[0] != '\0') {
        status_text(text, sizeof(text));
        lv_obj_t *chip = ui_box(today, 0, 0, LV_SIZE_CONTENT, 30);
        lv_obj_set_style_radius(chip, 15, 0);
        lv_obj_set_style_bg_color(chip, winder.running ? COLOR_GOOD : UI_COLOR_MUTED, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_20, 0);
        lv_obj_set_style_pad_hor(chip, 14, 0);
        lv_obj_align(chip, LV_ALIGN_TOP_RIGHT, 0, -2);
        lv_obj_center(ui_label(chip, text, &lv_font_montserrat_14,
                               winder.running ? COLOR_GOOD : UI_COLOR_MUTED));
    }
    format_count(count, sizeof(count), winder.turns_today);
    lv_obj_t *big = ui_label(today, count, &lv_font_montserrat_48, UI_COLOR_TEXT);
    lv_obj_set_pos(big, 0, 44);
    lv_obj_update_layout(big);
    format_count(count, sizeof(count), winder.turns_target);
    snprintf(text, sizeof(text), "/ %s %s", count, tr(STR_TURNS));
    lv_obj_set_pos(ui_label(today, text, &lv_font_montserrat_20, UI_COLOR_MUTED),
                   lv_obj_get_width(big) + 12, 68);
    int share = percent(winder.turns_today, winder.turns_target);
    snprintf(text, sizeof(text), "%d%%", share);
    lv_obj_align(ui_label(today, text, &lv_font_montserrat_20, COLOR_TOTAL), LV_ALIGN_TOP_RIGHT, 0,
                 68);
    progress(today, 112, 12, share, COLOR_TOTAL);
    turn_row(today, 156, tr(STR_CLOCKWISE), winder.turns_cw, COLOR_CW);
    turn_row(today, 208, tr(STR_COUNTER_CLOCKWISE), winder.turns_ccw, COLOR_CCW);
    if (winder.schedule_start[0] != '\0' && winder.schedule_end[0] != '\0') {
        lv_obj_align(ui_label(today, tr(STR_SCHEDULE), &lv_font_montserrat_14, UI_COLOR_MUTED),
                     LV_ALIGN_BOTTOM_LEFT, 0, 0);
        snprintf(text, sizeof(text), "%s  " LV_SYMBOL_RIGHT "  %s", winder.schedule_start,
                 winder.schedule_end);
        lv_obj_align(ui_label(today, text, &lv_font_montserrat_20, UI_COLOR_TEXT),
                     LV_ALIGN_BOTTOM_RIGHT, 0, 2);
    }

    /* Current cycle */
    int buttons_h = (winder.can_start || winder.can_stop) ? 64 + gap : 0;
    int cards_h = height - 8 - buttons_h - gap;
    int cycle_h = cards_h * 52 / 100, timing_h = cards_h - cycle_h;
    lv_obj_t *cycle = card(right_x, 8, right_w, cycle_h);
    lv_obj_set_pos(ui_label(cycle, tr(STR_CURRENT_CYCLE), &lv_font_montserrat_16, UI_COLOR_MUTED),
                   0, 0);
    int cycle_share = percent(winder.cycle_turns, winder.cycle_target);
    snprintf(text, sizeof(text), "%d%%", cycle_share);
    lv_obj_align(ui_label(cycle, text, &lv_font_montserrat_16, UI_COLOR_ACCENT), LV_ALIGN_TOP_RIGHT,
                 0, 0);
    format_count(count, sizeof(count), winder.cycle_turns);
    lv_obj_t *done = ui_label(cycle, count, &lv_font_montserrat_28, COLOR_GOOD);
    lv_obj_set_pos(done, 0, 34);
    lv_obj_update_layout(done);
    format_count(count, sizeof(count), winder.cycle_target);
    snprintf(text, sizeof(text), "/ %s", count);
    lv_obj_set_pos(ui_label(cycle, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                   lv_obj_get_width(done) + 8, 44);
    progress(cycle, cycle_h - 36 - 10, 10, cycle_share, UI_COLOR_ACCENT);

    /* Timing */
    lv_obj_t *timing = card(right_x, 8 + cycle_h + gap, right_w, timing_h);
    lv_obj_set_pos(ui_label(timing, tr(STR_NEXT_CYCLE), &lv_font_montserrat_14, UI_COLOR_MUTED), 0,
                   0);
    lv_obj_align(ui_label(timing, tr(STR_INTERVAL), &lv_font_montserrat_14, UI_COLOR_MUTED),
                 LV_ALIGN_TOP_RIGHT, 0, 0);
    if (isnan(winder.next_cycle)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.1f min", winder.next_cycle);
    }
    lv_obj_set_pos(ui_label(timing, text, &lv_font_montserrat_20, UI_COLOR_TEXT), 0, 26);
    if (isnan(winder.interval)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.1f min", winder.interval);
    }
    lv_obj_align(ui_label(timing, text, &lv_font_montserrat_20, UI_COLOR_TEXT), LV_ALIGN_TOP_RIGHT,
                 0, 26);

    /* Start and stop */
    int button_w = winder.can_start && winder.can_stop ? (right_w - gap) / 2 : right_w;
    int button_y = height - 64;
    if (winder.can_start) {
        snprintf(text, sizeof(text), LV_SYMBOL_PLAY "  %s", tr(STR_START));
        lv_obj_t *start = ui_button(root, text, &lv_font_montserrat_16, button_w, 64, COLOR_GOOD,
                                    action_clicked, 1);
        lv_obj_set_style_radius(start, 16, 0);
        lv_obj_set_pos(start, right_x, button_y);
    }
    if (winder.can_stop) {
        snprintf(text, sizeof(text), LV_SYMBOL_STOP "  %s", tr(STR_STOP));
        lv_obj_t *stop = ui_button(root, text, &lv_font_montserrat_16, button_w, 64, COLOR_STOP,
                                   action_clicked, 0);
        lv_obj_set_style_radius(stop, 16, 0);
        lv_obj_set_pos(stop, winder.can_start ? right_x + button_w + gap : right_x, button_y);
    }
}

void page_winder_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    rebuild();
}

void page_winder_destroy(void)
{
    root = NULL;
}

static double number_or_nan(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valuedouble : NAN;
}

static void copy_string(char *dest, size_t size, const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    snprintf(dest, size, "%s", cJSON_IsString(item) ? item->valuestring : "");
}

void page_winder_set(const cJSON *model)
{
    winder.available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available"));
    winder.running = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "running"));
    winder.can_start = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "can_start"));
    winder.can_stop = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "can_stop"));
    copy_string(winder.status, sizeof(winder.status), model, "status");
    copy_string(winder.schedule_start, sizeof(winder.schedule_start), model, "schedule_start");
    copy_string(winder.schedule_end, sizeof(winder.schedule_end), model, "schedule_end");
    winder.turns_today = number_or_nan(model, "turns_today");
    winder.turns_target = number_or_nan(model, "turns_target");
    winder.turns_cw = number_or_nan(model, "turns_cw");
    winder.turns_ccw = number_or_nan(model, "turns_ccw");
    winder.cycle_turns = number_or_nan(model, "cycle_turns");
    winder.cycle_target = number_or_nan(model, "cycle_target");
    winder.next_cycle = number_or_nan(model, "next_cycle");
    winder.interval = number_or_nan(model, "interval");
    ui_set_page_empty("winder", !winder.available);
    if (root != NULL) {
        rebuild();
    }
}

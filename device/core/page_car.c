/* The car page: charge level, range, charging status, and start and stop. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "panel.h"
#include "widgets.h"

#define COLOR_GOOD lv_color_hex(0x35d08a)
#define COLOR_WARN lv_color_hex(0xf5b82e)
#define COLOR_LOW lv_color_hex(0xe5484d)

static struct {
    bool available, can_start, can_stop;
    int plugged, charging; /* 1 yes, 0 no, -1 unknown */
    char status[24];
    char range_unit[8];
    double soc, range, power_w, limit, finish_at, finish_min;
} car;

static lv_obj_t *root;

static lv_obj_t *card(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *obj = ui_box(parent, x, y, width, height);
    lv_obj_set_style_radius(obj, 16, 0);
    lv_obj_set_style_bg_color(obj, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
}

static lv_color_t level_color(void)
{
    if (isnan(car.soc)) {
        return UI_COLOR_MUTED;
    }
    return car.soc < 20 ? COLOR_LOW : car.soc < 50 ? COLOR_WARN : COLOR_GOOD;
}

/* What the car is doing, from its status entity or else its plug and
 * charging sensors. */
static void status_text(char *dest, size_t size, lv_color_t *color)
{
    *color = UI_COLOR_MUTED;
    if (car.charging == 1) {
        *color = COLOR_GOOD;
    } else if (car.plugged == 1) {
        *color = UI_COLOR_ACCENT;
    }
    if (car.status[0] != '\0') {
        char key[24];
        size_t i = 0;
        for (; car.status[i] != '\0' && i < sizeof(key) - 1; i++) {
            key[i] = (char)tolower((unsigned char)car.status[i]);
        }
        key[i] = '\0';
        const char *translated = tr_key(key);
        snprintf(dest, size, "%s", strcmp(translated, key) == 0 ? car.status : translated);
        if (strcmp(key, "charging") == 0) {
            *color = COLOR_GOOD;
        }
    } else if (car.charging == 1) {
        snprintf(dest, size, "%s", tr(STR_CHARGING));
    } else if (car.plugged == 1) {
        snprintf(dest, size, "%s", tr(STR_PLUGGED_IN));
    } else if (car.plugged == 0) {
        snprintf(dest, size, "%s", tr(STR_UNPLUGGED));
    } else {
        dest[0] = '\0';
    }
}

static void action_clicked(lv_event_t *event)
{
    bool start = (intptr_t)lv_event_get_user_data(event) == 1;
    panel_send_command("ev", start ? "start" : "stop", "", "null");
}

/* ---- The drawing: a car in outline with its battery in the floor ---- */

#define CAR_W 484
#define CAR_H 128
#define ARC_START 135
#define ARC_SWEEP 270

static const lv_point_precise_t BODY[] = {{6, 104},  {6, 84},   {14, 70},  {96, 58},
                                          {152, 22}, {250, 18}, {318, 50}, {384, 60},
                                          {394, 80}, {392, 104}, {6, 104}};
static const lv_point_precise_t GLASS[] = {{112, 58}, {158, 30}, {246, 27}, {300, 54}, {112, 58}};
static const lv_point_precise_t PILLAR[] = {{205, 28}, {205, 56}};
/* From the charger to the car's charge port. */
static const lv_point_precise_t CABLE[] = {{452, 92}, {420, 92}, {404, 68}, {380, 68}};

static lv_obj_t *outline(lv_obj_t *parent, const lv_point_precise_t *points, uint32_t count,
                         int width, lv_color_t color)
{
    lv_obj_t *line = lv_line_create(parent);
    lv_line_set_points(line, points, count);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_color(line, color, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    return line;
}

static lv_obj_t *disc(lv_obj_t *parent, int cx, int cy, int radius, lv_color_t fill)
{
    lv_obj_t *obj = ui_box(parent, cx - radius, cy - radius, 2 * radius, 2 * radius);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, fill, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
}

static void wheel(lv_obj_t *parent, int cx, int cy)
{
    lv_obj_t *tyre = disc(parent, cx, cy, 25, UI_COLOR_CARD);
    lv_obj_set_style_border_width(tyre, 3, 0);
    lv_obj_set_style_border_color(tyre, UI_COLOR_TEXT, 0);
    lv_obj_t *hub = disc(parent, cx, cy, 9, UI_COLOR_CARD);
    lv_obj_set_style_border_width(hub, 2, 0);
    lv_obj_set_style_border_color(hub, UI_COLOR_MUTED, 0);
}

/* Move a dot along the cable; value runs from 0 at the charger to 1000 at
 * the car. */
static void pulse_move(void *dot, int32_t value)
{
    const int segments = (int)(sizeof(CABLE) / sizeof(CABLE[0])) - 1;
    int scaled = value * segments;
    int index = scaled / 1000;
    if (index >= segments) {
        index = segments - 1;
    }
    double part = (scaled - index * 1000) / 1000.0;
    double x = CABLE[index].x + (CABLE[index + 1].x - CABLE[index].x) * part;
    double y = CABLE[index].y + (CABLE[index + 1].y - CABLE[index].y) * part;
    lv_obj_set_pos(dot, (int)x - 4, (int)y - 4);
}

static void fade(void *obj, int32_t value)
{
    lv_obj_set_style_opa(obj, (lv_opa_t)value, 0);
}

static void draw_car(lv_obj_t *parent, int x, int y, double level, lv_color_t color)
{
    lv_obj_t *box = ui_box(parent, x, y, CAR_W, CAR_H);
    outline(box, BODY, sizeof(BODY) / sizeof(BODY[0]), 3, UI_COLOR_TEXT);
    outline(box, GLASS, sizeof(GLASS) / sizeof(GLASS[0]), 2, UI_COLOR_MUTED);
    outline(box, PILLAR, 2, 2, UI_COLOR_MUTED);
    wheel(box, 82, 102);
    wheel(box, 318, 102);

    /* The battery sits in the floor between the wheels. */
    const int pack_x = 122, pack_y = 76, pack_w = 156, pack_h = 20;
    lv_obj_t *pack = ui_box(box, pack_x, pack_y, pack_w, pack_h);
    lv_obj_set_style_radius(pack, 6, 0);
    lv_obj_set_style_bg_color(pack, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(pack, LV_OPA_COVER, 0);
    int fill_w = (int)((pack_w - 6) * level / 100);
    if (fill_w >= 6) {
        lv_obj_t *fill = ui_box(pack, 3, 3, fill_w, pack_h - 6);
        lv_obj_set_style_radius(fill, 4, 0);
        lv_obj_set_style_bg_color(fill, color, 0);
        lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
        if (car.charging == 1) {
            lv_anim_t pulse;
            lv_anim_init(&pulse);
            lv_anim_set_var(&pulse, fill);
            lv_anim_set_exec_cb(&pulse, fade);
            lv_anim_set_values(&pulse, LV_OPA_COVER, LV_OPA_40);
            lv_anim_set_duration(&pulse, 900);
            lv_anim_set_reverse_duration(&pulse, 900);
            lv_anim_set_repeat_count(&pulse, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&pulse);
        }
    }

    if (car.plugged != 1 && car.charging != 1) {
        return;
    }
    /* Plugged in: the charger, the cable, and energy moving while charging. */
    lv_color_t live = car.charging == 1 ? COLOR_GOOD : UI_COLOR_ACCENT;
    outline(box, CABLE, sizeof(CABLE) / sizeof(CABLE[0]), 3, live);
    disc(box, 380, 68, 5, live);
    lv_obj_t *post = ui_box(box, 452, 40, 30, 74);
    lv_obj_set_style_radius(post, 8, 0);
    lv_obj_set_style_border_width(post, 3, 0);
    lv_obj_set_style_border_color(post, live, 0);
    lv_obj_center(ui_label(post, LV_SYMBOL_CHARGE, &lv_font_montserrat_14, live));
    if (car.charging != 1) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        lv_obj_t *dot = disc(box, 0, 0, 4, UI_COLOR_TEXT);
        pulse_move(dot, 0);
        lv_anim_t flow;
        lv_anim_init(&flow);
        lv_anim_set_var(&flow, dot);
        lv_anim_set_exec_cb(&flow, pulse_move);
        lv_anim_set_values(&flow, 0, 1000);
        lv_anim_set_duration(&flow, 1500);
        lv_anim_set_delay(&flow, (uint32_t)i * 500);
        lv_anim_set_repeat_count(&flow, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&flow);
    }
}

/* The charge gauge: a ring that fills with the charge level, with a mark at
 * the charge limit. */
static void draw_gauge(lv_obj_t *parent, int x, int y, int size, double level, lv_color_t color)
{
    char text[48];
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_arc_set_bg_angles(arc, ARC_START, ARC_START + ARC_SWEEP);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, (int)(level + 0.5));
    lv_obj_set_style_arc_width(arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, UI_COLOR_BG, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, level < 1 ? LV_OPA_TRANSP : LV_OPA_COVER, LV_PART_INDICATOR);

    if (!isnan(car.limit) && car.limit > 0 && car.limit < 100) {
        double angle = (ARC_START + ARC_SWEEP * car.limit / 100) * 3.14159265358979 / 180;
        double radius = size / 2.0 - 8;
        lv_obj_t *mark = disc(parent, x + size / 2 + (int)lround(radius * cos(angle)),
                              y + size / 2 + (int)lround(radius * sin(angle)), 7, UI_COLOR_TEXT);
        lv_obj_set_style_border_width(mark, 3, 0);
        lv_obj_set_style_border_color(mark, UI_COLOR_CARD, 0);
    }

    if (isnan(car.soc)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.0f%%", car.soc);
    }
    lv_obj_align_to(ui_label(parent, text, &lv_font_montserrat_48, UI_COLOR_TEXT), arc,
                    LV_ALIGN_CENTER, 0, -10);
    if (!isnan(car.range)) {
        snprintf(text, sizeof(text), "%.0f %s", car.range, car.range_unit);
        lv_obj_align_to(ui_label(parent, text, &lv_font_montserrat_20, UI_COLOR_MUTED), arc,
                        LV_ALIGN_CENTER, 0, 36);
    }
    if (car.charging == 1) {
        lv_obj_align_to(ui_label(parent, LV_SYMBOL_CHARGE, &lv_font_montserrat_20, color), arc,
                        LV_ALIGN_BOTTOM_MID, 0, -4);
    }
}

static void tile(int x, int y, int width, int height, const char *name, const char *value,
                 lv_color_t color)
{
    lv_obj_t *obj = card(root, x, y, width, height);
    if (width < 120) {
        /* A narrow tile on a small screen: smaller figures, and a name that
         * is cut short if it must be. */
        lv_obj_t *title = ui_label(obj, name, &lv_font_montserrat_14, UI_COLOR_MUTED);
        lv_obj_set_width(title, width - 20);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(title, lv_font_get_line_height(&lv_font_montserrat_14));
        lv_obj_set_pos(title, 10, 12);
        lv_obj_align(ui_label(obj, value, &lv_font_montserrat_20, color), LV_ALIGN_BOTTOM_LEFT, 10,
                     -12);
        return;
    }
    lv_obj_set_pos(ui_label(obj, name, &lv_font_montserrat_14, UI_COLOR_MUTED), 16, 14);
    lv_obj_align(ui_label(obj, value, &lv_font_montserrat_28, color), LV_ALIGN_BOTTOM_LEFT, 16,
                 -12);
}

static void rebuild(void)
{
    lv_obj_clean(root);
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    if (!car.available) {
        lv_obj_t *hint = ui_label(root, tr(STR_NO_CAR), &lv_font_montserrat_20, UI_COLOR_MUTED);
        lv_obj_set_width(hint, width - 120);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(hint);
        return;
    }
    /* A narrow screen, such as a 320 x 480 ESP32 panel, has the gauge alone
     * in the middle, the figures in a row under it and the buttons in a row
     * of their own. There is no room for the drawing of the car. */
    const bool small = width < 480;
    const int margin = 16, gap = 12, row_h = small ? 72 : 92, button_h = 52;
    int inner = width - 2 * margin;
    int buttons = (car.can_start ? 1 : 0) + (car.can_stop ? 1 : 0);
    int hero_h = height - 8 - gap - row_h;
    if (small && buttons > 0) {
        hero_h -= gap + button_h;
    }
    char text[48];
    double level = isnan(car.soc) ? 0 : car.soc > 100 ? 100 : car.soc < 0 ? 0 : car.soc;
    lv_color_t color = level_color();

    /* The car and its charge */
    lv_obj_t *hero = card(root, margin, 8, inner, hero_h);
    int gauge = hero_h - 36;
    if (gauge > 220) {
        gauge = 220;
    }
    if (small) {
        /* Smaller, and lower, to leave the top of the card for the status. */
        if (gauge > hero_h - 72) {
            gauge = hero_h - 72;
        }
        draw_gauge(hero, (inner - gauge) / 2, (hero_h - gauge) / 2 + 20, gauge, level, color);
    } else {
        draw_gauge(hero, 24, (hero_h - gauge) / 2 + 6, gauge, level, color);
        int car_x = 24 + gauge + (inner - 24 - gauge - CAR_W) / 2;
        draw_car(hero, car_x, hero_h - CAR_H - 40, level, color);
    }

    lv_color_t status_color;
    status_text(text, sizeof(text), &status_color);
    if (text[0] != '\0') {
        lv_obj_t *chip = ui_box(hero, 0, 0, LV_SIZE_CONTENT, 30);
        lv_obj_set_style_radius(chip, 15, 0);
        lv_obj_set_style_bg_color(chip, status_color, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_20, 0);
        lv_obj_set_style_pad_hor(chip, 14, 0);
        if (small) {
            lv_obj_align(chip, LV_ALIGN_TOP_MID, 0, 12);
        } else {
            lv_obj_align(chip, LV_ALIGN_TOP_RIGHT, -18, 16);
        }
        lv_obj_center(ui_label(chip, text, &lv_font_montserrat_14, status_color));
    }

    /* Charging figures and the buttons share one row. */
    struct {
        const char *name;
        char value[24];
        lv_color_t color;
    } figures[3];
    int count = 0;
    if (!isnan(car.power_w)) {
        figures[count].name = tr(STR_POWER);
        figures[count].color = car.charging == 1 ? COLOR_GOOD : UI_COLOR_TEXT;
        if (car.power_w >= 1000) {
            snprintf(figures[count].value, sizeof(figures[count].value), "%.1f kW",
                     car.power_w / 1000);
        } else {
            snprintf(figures[count].value, sizeof(figures[count].value), "%.0f W", car.power_w);
        }
        count++;
    }
    if (!isnan(car.limit)) {
        figures[count].name = tr(STR_LIMIT);
        figures[count].color = UI_COLOR_TEXT;
        snprintf(figures[count].value, sizeof(figures[count].value), "%.0f%%", car.limit);
        count++;
    }
    if (!isnan(car.finish_at)) {
        time_t at = (time_t)car.finish_at;
        struct tm local;
        localtime_r(&at, &local);
        figures[count].name = tr(STR_READY_AT);
        figures[count].color = UI_COLOR_TEXT;
        strftime(figures[count].value, sizeof(figures[count].value), "%H:%M", &local);
        count++;
    } else if (!isnan(car.finish_min)) {
        figures[count].name = tr(STR_TIME_LEFT);
        figures[count].color = UI_COLOR_TEXT;
        snprintf(figures[count].value, sizeof(figures[count].value), "%.0f min", car.finish_min);
        count++;
    }
    int cells = small ? count : count + buttons;
    int x = margin, y = 8 + hero_h + gap;
    if (cells > 0) {
        int tile_w = (inner - (cells - 1) * gap) / cells;
        for (int i = 0; i < count; i++) {
            tile(x, y, tile_w, row_h, figures[i].name, figures[i].value, figures[i].color);
            x += tile_w + gap;
        }
    }
    if (buttons == 0) {
        return;
    }
    int cell_w = cells > 0 ? (inner - (cells - 1) * gap) / cells : inner;
    int button_height = row_h;
    if (small) {
        cell_w = (inner - (buttons - 1) * gap) / buttons;
        button_height = button_h;
        x = margin;
        y += row_h + gap;
    }
    if (car.can_start) {
        snprintf(text, sizeof(text), LV_SYMBOL_PLAY "  %s", tr(STR_START));
        lv_obj_t *start = ui_button(root, text, &lv_font_montserrat_16, cell_w, button_height,
                                    COLOR_GOOD, action_clicked, 1);
        lv_obj_set_style_radius(start, 16, 0);
        lv_obj_set_pos(start, x, y);
        x += cell_w + gap;
    }
    if (car.can_stop) {
        snprintf(text, sizeof(text), LV_SYMBOL_STOP "  %s", tr(STR_STOP));
        lv_obj_t *stop = ui_button(root, text, &lv_font_montserrat_16, cell_w, button_height,
                                   COLOR_LOW, action_clicked, 0);
        lv_obj_set_style_radius(stop, 16, 0);
        lv_obj_set_pos(stop, x, y);
    }
}

void page_car_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    rebuild();
}

void page_car_destroy(void)
{
    root = NULL;
}

static double number_or_nan(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valuedouble : NAN;
}

static int flag(const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsTrue(item) ? 1 : cJSON_IsFalse(item) ? 0 : -1;
}

static void copy_string(char *dest, size_t size, const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    snprintf(dest, size, "%s", cJSON_IsString(item) ? item->valuestring : "");
}

void page_car_set(const cJSON *model)
{
    car.available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available"));
    car.can_start = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "can_start"));
    car.can_stop = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "can_stop"));
    car.plugged = flag(model, "plugged");
    car.charging = flag(model, "charging");
    copy_string(car.status, sizeof(car.status), model, "status");
    copy_string(car.range_unit, sizeof(car.range_unit), model, "range_unit");
    car.soc = number_or_nan(model, "soc_pct");
    car.range = number_or_nan(model, "range");
    car.power_w = number_or_nan(model, "power_w");
    car.limit = number_or_nan(model, "limit_pct");
    car.finish_at = number_or_nan(model, "finish_at");
    car.finish_min = number_or_nan(model, "finish_min");
    ui_set_page_empty("ev", !car.available);
    if (root != NULL) {
        rebuild();
    }
}

bool page_car_summary(double *level, bool *charging, double *finish_at)
{
    if (!car.available || isnan(car.soc)) {
        return false;
    }
    *level = car.soc;
    *charging = car.charging == 1;
    *finish_at = car.finish_at;
    return true;
}

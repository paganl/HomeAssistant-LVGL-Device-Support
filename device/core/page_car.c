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

static lv_obj_t *card(int x, int y, int width, int height)
{
    lv_obj_t *obj = ui_box(root, x, y, width, height);
    lv_obj_set_style_radius(obj, 16, 0);
    lv_obj_set_style_bg_color(obj, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(obj, 18, 0);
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

static void detail_row(lv_obj_t *parent, int y, const char *name, const char *value)
{
    lv_obj_set_pos(ui_label(parent, name, &lv_font_montserrat_14, UI_COLOR_MUTED), 0, y);
    lv_obj_align(ui_label(parent, value, &lv_font_montserrat_20, UI_COLOR_TEXT),
                 LV_ALIGN_TOP_RIGHT, 0, y - 4);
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
    const int margin = 16, gap = 12;
    int left_w = (width - 2 * margin - gap) * 58 / 100;
    int right_x = margin + left_w + gap, right_w = width - right_x - margin;
    char text[48];

    /* Battery */
    lv_obj_t *battery = card(margin, 8, left_w, height - 8);
    lv_obj_set_pos(ui_label(battery, tr(STR_PAGE_EV), &lv_font_montserrat_20, UI_COLOR_MUTED), 0,
                   0);
    lv_color_t status_color;
    status_text(text, sizeof(text), &status_color);
    if (text[0] != '\0') {
        lv_obj_t *chip = ui_box(battery, 0, 0, LV_SIZE_CONTENT, 30);
        lv_obj_set_style_radius(chip, 15, 0);
        lv_obj_set_style_bg_color(chip, status_color, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_20, 0);
        lv_obj_set_style_pad_hor(chip, 14, 0);
        lv_obj_align(chip, LV_ALIGN_TOP_RIGHT, 0, -2);
        lv_obj_center(ui_label(chip, text, &lv_font_montserrat_14, status_color));
    }

    int inner = left_w - 36;
    int cell_w = inner - 80, cell_h = 120, cell_x = 34, cell_y = 64;
    lv_obj_t *shell = ui_box(battery, cell_x, cell_y, cell_w, cell_h);
    lv_obj_set_style_radius(shell, 18, 0);
    lv_obj_set_style_border_width(shell, 4, 0);
    lv_obj_set_style_border_color(shell, UI_COLOR_MUTED, 0);
    lv_obj_set_style_pad_all(shell, 8, 0);
    lv_obj_t *nub = ui_box(battery, cell_x + cell_w + 2, cell_y + cell_h / 2 - 20, 10, 40);
    lv_obj_set_style_radius(nub, 4, 0);
    lv_obj_set_style_bg_color(nub, UI_COLOR_MUTED, 0);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
    int usable = cell_w - 24;
    double level = isnan(car.soc) ? 0 : car.soc > 100 ? 100 : car.soc < 0 ? 0 : car.soc;
    int fill_w = (int)(usable * level / 100);
    if (fill_w >= 12) {
        lv_obj_t *fill = ui_box(shell, 0, 0, fill_w, cell_h - 24);
        lv_obj_set_style_radius(fill, 10, 0);
        lv_obj_set_style_bg_color(fill, level_color(), 0);
        lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    }
    if (!isnan(car.limit) && car.limit > 0 && car.limit < 100) {
        lv_obj_t *mark = ui_box(shell, (int)(usable * car.limit / 100) - 1, 0, 3, cell_h - 24);
        lv_obj_set_style_bg_color(mark, UI_COLOR_TEXT, 0);
        lv_obj_set_style_bg_opa(mark, LV_OPA_70, 0);
    }
    if (isnan(car.soc)) {
        snprintf(text, sizeof(text), "--");
    } else {
        snprintf(text, sizeof(text), "%.0f%%", car.soc);
    }
    lv_obj_center(ui_label(shell, text, &lv_font_montserrat_48, UI_COLOR_TEXT));

    if (!isnan(car.range)) {
        snprintf(text, sizeof(text), "%.0f %s", car.range, car.range_unit);
        lv_obj_align(ui_label(battery, tr(STR_RANGE), &lv_font_montserrat_14, UI_COLOR_MUTED),
                     LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_align(ui_label(battery, text, &lv_font_montserrat_28, UI_COLOR_TEXT),
                     LV_ALIGN_BOTTOM_RIGHT, 0, 4);
    }

    /* Charging */
    int buttons_h = (car.can_start || car.can_stop) ? 64 + gap : 0;
    lv_obj_t *charging = card(right_x, 8, right_w, height - 8 - buttons_h);
    lv_obj_set_pos(ui_label(charging, tr(STR_CHARGING), &lv_font_montserrat_20, UI_COLOR_MUTED), 0,
                   0);
    int y = 48;
    if (!isnan(car.power_w)) {
        if (car.power_w >= 1000) {
            snprintf(text, sizeof(text), "%.1f kW", car.power_w / 1000);
        } else {
            snprintf(text, sizeof(text), "%.0f W", car.power_w);
        }
        detail_row(charging, y, tr(STR_POWER), text);
        y += 46;
    }
    if (!isnan(car.limit)) {
        snprintf(text, sizeof(text), "%.0f%%", car.limit);
        detail_row(charging, y, tr(STR_LIMIT), text);
        y += 46;
    }
    if (!isnan(car.finish_at)) {
        time_t at = (time_t)car.finish_at;
        struct tm local;
        localtime_r(&at, &local);
        strftime(text, sizeof(text), "%H:%M", &local);
        detail_row(charging, y, tr(STR_READY_AT), text);
    } else if (!isnan(car.finish_min)) {
        snprintf(text, sizeof(text), "%.0f min", car.finish_min);
        detail_row(charging, y, tr(STR_TIME_LEFT), text);
    }

    int button_w = car.can_start && car.can_stop ? (right_w - gap) / 2 : right_w;
    int button_y = height - 64;
    if (car.can_start) {
        snprintf(text, sizeof(text), LV_SYMBOL_PLAY "  %s", tr(STR_START));
        lv_obj_t *start = ui_button(root, text, &lv_font_montserrat_16, button_w, 64, COLOR_GOOD,
                                    action_clicked, 1);
        lv_obj_set_style_radius(start, 16, 0);
        lv_obj_set_pos(start, right_x, button_y);
    }
    if (car.can_stop) {
        snprintf(text, sizeof(text), LV_SYMBOL_STOP "  %s", tr(STR_STOP));
        lv_obj_t *stop = ui_button(root, text, &lv_font_montserrat_16, button_w, 64, COLOR_LOW,
                                   action_clicked, 0);
        lv_obj_set_style_radius(stop, 16, 0);
        lv_obj_set_pos(stop, car.can_start ? right_x + button_w + gap : right_x, button_y);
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
    if (root != NULL) {
        rebuild();
    }
}

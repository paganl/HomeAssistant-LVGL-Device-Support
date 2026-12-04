/* The climate page: the panel's own room large, other zones as tiles. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "panel.h"
#include "ui.h"

#define MAX_ZONES 4
#define DEFAULT_STEP 0.5

typedef struct {
    char key[16];
    char name[48];
    bool available;
    double current;
    double target;
    double min;
    double max;
    double step;
    double humidity;
    char mode[16];
    char action[16];
} zone_t;

static lv_obj_t *root;
static lv_obj_t *target_label;
static zone_t zones[MAX_ZONES];
static int zone_count;
static char unit[8] = "\xC2\xB0"
                      "C";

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

static void format_temp(char *dest, size_t size, double value)
{
    if (isnan(value)) {
        snprintf(dest, size, "--");
    } else {
        snprintf(dest, size, "%.1f\xC2\xB0", value);
    }
}

static lv_color_t action_color(const zone_t *zone)
{
    if (strcmp(zone->action, "heating") == 0) {
        return UI_COLOR_HEAT;
    }
    if (strcmp(zone->action, "cooling") == 0) {
        return UI_COLOR_COOL;
    }
    return UI_COLOR_MUTED;
}

static void mode_text(char *dest, size_t size, const zone_t *zone)
{
    if (zone->action[0] != '\0' && strcmp(zone->action, zone->mode) != 0) {
        snprintf(dest, size, "%s \xE2\x80\xA2 %s", tr_key(zone->mode), tr_key(zone->action));
    } else {
        snprintf(dest, size, "%s", tr_key(zone->mode));
    }
}

static lv_obj_t *card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, 16, 0);
    lv_obj_set_style_bg_color(obj, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(obj, 20, 0);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       lv_color_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, color, 0);
    return obj;
}

static void step_target(lv_event_t *event)
{
    int direction = (int)(intptr_t)lv_event_get_user_data(event);
    zone_t *zone = &zones[0];
    if (zone_count == 0 || !zone->available || isnan(zone->target)) {
        return;
    }
    double step = isnan(zone->step) || zone->step <= 0 ? DEFAULT_STEP : zone->step;
    double target = zone->target + direction * step;
    if ((!isnan(zone->min) && target < zone->min) ||
        (!isnan(zone->max) && target > zone->max)) {
        return;
    }
    /* Show the new value at once; the hub's next state message confirms it. */
    zone->target = target;
    char text[16];
    format_temp(text, sizeof(text), target);
    lv_label_set_text(target_label, text);

    char value[16];
    snprintf(value, sizeof(value), "%.1f", target);
    panel_send_command("climate", "set_target", zone->key, value);
}

static void step_button(lv_obj_t *parent, const char *symbol, int direction, lv_align_t align)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 72, 72);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_align(button, align, 0, 0);
    lv_obj_add_event_cb(button, step_target, LV_EVENT_CLICKED, (void *)(intptr_t)direction);
    lv_obj_t *text = lv_label_create(button);
    lv_label_set_text(text, symbol);
    lv_obj_set_style_text_font(text, &lv_font_montserrat_28, 0);
    lv_obj_center(text);
}

static void build_primary(const zone_t *zone, int x, int y, int w, int h)
{
    lv_obj_t *box = card(root, x, y, w, h);
    char text[64];

    lv_obj_align(label(box, zone->name, &lv_font_montserrat_20, UI_COLOR_MUTED),
                 LV_ALIGN_TOP_LEFT, 0, 0);
    if (!zone->available) {
        lv_obj_center(label(box, tr(STR_UNAVAILABLE), &lv_font_montserrat_28, UI_COLOR_MUTED));
        target_label = NULL;
        return;
    }

    mode_text(text, sizeof(text), zone);
    lv_obj_align(label(box, text, &lv_font_montserrat_16, action_color(zone)),
                 LV_ALIGN_TOP_RIGHT, 0, 2);

    format_temp(text, sizeof(text), zone->current);
    lv_obj_align(label(box, text, &lv_font_montserrat_48, UI_COLOR_TEXT), LV_ALIGN_TOP_LEFT,
                 0, 44);
    if (!isnan(zone->humidity)) {
        snprintf(text, sizeof(text), "%s %.0f%%", tr(STR_HUMIDITY), zone->humidity);
        lv_obj_align(label(box, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                     LV_ALIGN_TOP_LEFT, 0, 108);
    }

    lv_obj_t *row = lv_obj_create(box);
    lv_obj_remove_style_all(row);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, lv_pct(100), 96);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, 0);

    step_button(row, LV_SYMBOL_MINUS, -1, LV_ALIGN_LEFT_MID);
    step_button(row, LV_SYMBOL_PLUS, 1, LV_ALIGN_RIGHT_MID);

    lv_obj_align(label(row, tr(STR_TARGET), &lv_font_montserrat_14, UI_COLOR_MUTED),
                 LV_ALIGN_TOP_MID, 0, 4);
    format_temp(text, sizeof(text), zone->target);
    target_label = label(row, text, &lv_font_montserrat_48, UI_COLOR_TEXT);
    lv_obj_align(target_label, LV_ALIGN_BOTTOM_MID, 0, 0);
}

static void build_tile(const zone_t *zone, int x, int y, int w, int h)
{
    lv_obj_t *box = card(root, x, y, w, h);
    lv_obj_set_style_pad_all(box, 16, 0);
    char text[64];

    lv_obj_t *name = label(box, zone->name, &lv_font_montserrat_16, UI_COLOR_MUTED);
    lv_obj_set_width(name, w - 32);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 0);
    if (!zone->available) {
        lv_obj_align(label(box, tr(STR_UNAVAILABLE), &lv_font_montserrat_16, UI_COLOR_MUTED),
                     LV_ALIGN_BOTTOM_LEFT, 0, 0);
        return;
    }
    format_temp(text, sizeof(text), zone->current);
    lv_obj_align(label(box, text, &lv_font_montserrat_28, UI_COLOR_TEXT), LV_ALIGN_BOTTOM_LEFT,
                 0, 0);

    char target[16];
    format_temp(target, sizeof(target), zone->target);
    snprintf(text, sizeof(text), "%s %s", tr(STR_TARGET), target);
    lv_obj_align(label(box, text, &lv_font_montserrat_14, action_color(zone)),
                 LV_ALIGN_BOTTOM_RIGHT, 0, -4);
}

static void rebuild(void)
{
    lv_obj_clean(root);
    target_label = NULL;
    if (zone_count == 0) {
        lv_obj_center(label(root, tr(STR_NO_ZONES), &lv_font_montserrat_20, UI_COLOR_MUTED));
        return;
    }
    const int margin = 16, gap = 12;
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    int others = zone_count - 1;
    int primary_w = others > 0 ? (width - 2 * margin - gap) * 62 / 100 : width - 2 * margin;
    build_primary(&zones[0], margin, 8, primary_w, height - 8);
    if (others > 0) {
        int tile_x = margin + primary_w + gap;
        int tile_w = width - tile_x - margin;
        int tile_h = (height - 8 - gap * 2) / 3;
        for (int i = 0; i < others; i++) {
            build_tile(&zones[i + 1], tile_x, 8 + i * (tile_h + gap), tile_w, tile_h);
        }
    }
}

void page_climate_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    rebuild();
}

void page_climate_destroy(void)
{
    root = NULL;
    target_label = NULL;
}

void page_climate_update(const cJSON *model)
{
    const cJSON *unit_item = cJSON_GetObjectItemCaseSensitive(model, "unit");
    if (cJSON_IsString(unit_item)) {
        snprintf(unit, sizeof(unit), "%s", unit_item->valuestring);
    }
    zone_count = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(model, "zones"))
    {
        if (zone_count >= MAX_ZONES) {
            break;
        }
        zone_t *zone = &zones[zone_count++];
        copy_string(zone->key, sizeof(zone->key), item, "key");
        copy_string(zone->name, sizeof(zone->name), item, "name");
        copy_string(zone->mode, sizeof(zone->mode), item, "mode");
        copy_string(zone->action, sizeof(zone->action), item, "action");
        zone->available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "available"));
        zone->current = number_or_nan(item, "current");
        zone->target = number_or_nan(item, "target");
        zone->min = number_or_nan(item, "min");
        zone->max = number_or_nan(item, "max");
        zone->step = number_or_nan(item, "step");
        zone->humidity = number_or_nan(item, "humidity");
    }
    if (root != NULL) {
        rebuild();
    }
}

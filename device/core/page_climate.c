/* The climate page: one zone on a dial with its controls, the others as
 * tiles. Tapping a tile puts that zone on the dial. */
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
static char selected_key[16];

static void rebuild(void);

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

/* ---- The dial ---- */

#define ARC_START 135
#define ARC_SWEEP 270
#define RING 18

static lv_obj_t *dial;
static lv_obj_t *glow;

/* The zone shown large and controlled by the buttons. Tapping another zone's
 * tile puts that one here. */
static int selected(void)
{
    for (int i = 0; i < zone_count; i++) {
        if (strcmp(zones[i].key, selected_key) == 0) {
            return i;
        }
    }
    return 0;
}

static void range(const zone_t *zone, double *low, double *high)
{
    *low = isnan(zone->min) ? 5 : zone->min;
    *high = isnan(zone->max) ? 30 : zone->max;
    if (*high <= *low) {
        *high = *low + 1;
    }
}

static double fraction(const zone_t *zone, double value)
{
    double low, high;
    range(zone, &low, &high);
    double part = (value - low) / (high - low);
    return part < 0 ? 0 : part > 1 ? 1 : part;
}

static lv_obj_t *ring(lv_obj_t *parent, int x, int y, int size, int width, lv_color_t color,
                      lv_opa_t opa, int value)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_arc_set_bg_angles(arc, ARC_START, ARC_START + ARC_SWEEP);
    lv_arc_set_range(arc, 0, 1000);
    lv_arc_set_value(arc, value);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, value > 0 ? opa : LV_OPA_TRANSP, LV_PART_INDICATOR);
    return arc;
}

static void set_dial(const zone_t *zone)
{
    int value = isnan(zone->target) ? 0 : (int)lround(fraction(zone, zone->target) * 1000);
    if (dial != NULL) {
        lv_arc_set_value(dial, value);
    }
    if (glow != NULL) {
        lv_arc_set_value(glow, value);
    }
}

static void pulse(void *obj, int32_t value)
{
    lv_obj_set_style_arc_opa(obj, (lv_opa_t)value, LV_PART_INDICATOR);
}

static void step_target(lv_event_t *event)
{
    int direction = (int)(intptr_t)lv_event_get_user_data(event);
    if (zone_count == 0) {
        return;
    }
    zone_t *zone = &zones[selected()];
    if (!zone->available || isnan(zone->target)) {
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
    set_dial(zone);

    char value[16];
    snprintf(value, sizeof(value), "%.1f", target);
    panel_send_command("climate", "set_target", zone->key, value);
}

static void step_button(lv_obj_t *parent, const char *symbol, int direction, int x, int y,
                        lv_color_t color)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 68, 68);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x2a3644), 0);
    lv_obj_set_style_border_width(button, 2, 0);
    lv_obj_set_style_border_color(button, color, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_add_event_cb(button, step_target, LV_EVENT_CLICKED, (void *)(intptr_t)direction);
    lv_obj_t *text = lv_label_create(button);
    lv_label_set_text(text, symbol);
    lv_obj_set_style_text_font(text, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(text, color, 0);
    lv_obj_center(text);
}

static lv_obj_t *chip(lv_obj_t *parent, const char *text, lv_color_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_size(obj, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_radius(obj, 15, 0);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_20, 0);
    lv_obj_set_style_pad_hor(obj, 14, 0);
    lv_obj_center(label(obj, text, &lv_font_montserrat_14, color));
    return obj;
}

static void build_primary(const zone_t *zone, int x, int y, int w, int h)
{
    lv_obj_t *box = card(root, x, y, w, h);
    lv_obj_set_style_pad_all(box, 0, 0);
    char text[64];
    dial = NULL;
    glow = NULL;

    lv_obj_t *name = label(box, zone->name, &lv_font_montserrat_20, UI_COLOR_TEXT);
    lv_obj_set_width(name, w - 200);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(name, 20, 18);
    if (!zone->available) {
        lv_obj_center(label(box, tr(STR_UNAVAILABLE), &lv_font_montserrat_28, UI_COLOR_MUTED));
        target_label = NULL;
        return;
    }
    lv_color_t color = action_color(zone);
    bool active = strcmp(zone->action, "heating") == 0 || strcmp(zone->action, "cooling") == 0;
    lv_color_t accent = active ? color : UI_COLOR_ACCENT;

    mode_text(text, sizeof(text), zone);
    lv_obj_align(chip(box, text, color), LV_ALIGN_TOP_RIGHT, -16, 14);

    /* The ring fills up to the target; a dot marks the temperature now. */
    int size = h - 96 > w - 150 ? w - 150 : h - 96;
    int dial_x = (w - size) / 2, dial_y = 62;
    int value = isnan(zone->target) ? 0 : (int)lround(fraction(zone, zone->target) * 1000);
    lv_obj_t *track = ring(box, dial_x, dial_y, size, RING, UI_COLOR_BG, LV_OPA_COVER, 1000);
    LV_UNUSED(track);
    if (active) {
        glow = ring(box, dial_x - 8, dial_y - 8, size + 16, RING + 16, color, LV_OPA_20, value);
        lv_anim_t anim;
        lv_anim_init(&anim);
        lv_anim_set_var(&anim, glow);
        lv_anim_set_exec_cb(&anim, pulse);
        lv_anim_set_values(&anim, LV_OPA_10, LV_OPA_40);
        lv_anim_set_duration(&anim, 1400);
        lv_anim_set_reverse_duration(&anim, 1400);
        lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&anim);
    }
    dial = ring(box, dial_x, dial_y, size, RING, accent, LV_OPA_COVER, value);

    if (!isnan(zone->current)) {
        double angle = (ARC_START + ARC_SWEEP * fraction(zone, zone->current)) * 3.14159265358979 /
                       180;
        double radius = size / 2.0 - RING / 2.0;
        lv_obj_t *dot = lv_obj_create(box);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 22, 22);
        lv_obj_set_pos(dot, dial_x + size / 2 + (int)lround(radius * cos(angle)) - 11,
                       dial_y + size / 2 + (int)lround(radius * sin(angle)) - 11);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, UI_COLOR_TEXT, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, 4, 0);
        lv_obj_set_style_border_color(dot, UI_COLOR_CARD, 0);
    }

    int cx = dial_x + size / 2, cy = dial_y + size / 2;
    format_temp(text, sizeof(text), zone->current);
    lv_obj_t *now = label(box, text, &lv_font_montserrat_48, UI_COLOR_TEXT);
    lv_obj_update_layout(now);
    lv_obj_set_pos(now, cx - lv_obj_get_width(now) / 2, cy - 52);
    if (!isnan(zone->humidity)) {
        snprintf(text, sizeof(text), LV_SYMBOL_TINT "  %.0f%%", zone->humidity);
        lv_obj_t *humidity = label(box, text, &lv_font_montserrat_16, UI_COLOR_COOL);
        lv_obj_update_layout(humidity);
        lv_obj_set_pos(humidity, cx - lv_obj_get_width(humidity) / 2, cy + 6);
    }

    /* The target sits in the opening at the bottom of the ring, between the
     * buttons. */
    lv_obj_t *caption = label(box, tr(STR_TARGET), &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_update_layout(caption);
    lv_obj_set_pos(caption, cx - lv_obj_get_width(caption) / 2, h - 78);
    format_temp(text, sizeof(text), zone->target);
    target_label = label(box, text, &lv_font_montserrat_28, accent);
    lv_obj_set_width(target_label, 140);
    lv_obj_set_style_text_align(target_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(target_label, cx - 70, h - 56);

    step_button(box, LV_SYMBOL_MINUS, -1, 22, h - 90, accent);
    step_button(box, LV_SYMBOL_PLUS, 1, w - 90, h - 90, accent);
}

static void tile_clicked(lv_event_t *event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    if (index >= 0 && index < zone_count) {
        snprintf(selected_key, sizeof(selected_key), "%s", zones[index].key);
        rebuild();
    }
}

static void build_tile(int index, int x, int y, int w, int h)
{
    const zone_t *zone = &zones[index];
    lv_obj_t *box = card(root, x, y, w, h);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_clickable(box, true);
    lv_obj_add_event_cb(box, tile_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x263240), LV_STATE_PRESSED);
    char text[64];
    lv_color_t color = zone->available ? action_color(zone) : UI_COLOR_MUTED;
    bool active = zone->available && (strcmp(zone->action, "heating") == 0 ||
                                      strcmp(zone->action, "cooling") == 0);

    /* A stripe in the colour of what the zone is doing. */
    lv_obj_t *stripe = lv_obj_create(box);
    lv_obj_remove_style_all(stripe);
    lv_obj_set_size(stripe, 5, h - 32);
    lv_obj_set_pos(stripe, 12, 16);
    lv_obj_set_style_radius(stripe, 3, 0);
    lv_obj_set_style_bg_color(stripe, color, 0);
    lv_obj_set_style_bg_opa(stripe, active ? LV_OPA_COVER : LV_OPA_40, 0);

    lv_obj_t *name = label(box, zone->name, &lv_font_montserrat_16, UI_COLOR_MUTED);
    lv_obj_set_width(name, w - 120);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(name, 30, 14);
    if (!zone->available) {
        lv_obj_set_pos(label(box, tr(STR_UNAVAILABLE), &lv_font_montserrat_16, UI_COLOR_MUTED), 30,
                       h - 40);
        return;
    }
    format_temp(text, sizeof(text), zone->current);
    lv_obj_set_pos(label(box, text, &lv_font_montserrat_28, UI_COLOR_TEXT), 30, h / 2 - 12);
    if (zone->action[0] != '\0') {
        lv_obj_set_pos(label(box, tr_key(zone->action), &lv_font_montserrat_14, color), 30,
                       h - 30);
    }

    /* A small ring for the target. */
    int size = h - 36 > 84 ? 84 : h - 36;
    int ring_x = w - size - 16, ring_y = (h - size) / 2;
    ring(box, ring_x, ring_y, size, 7, UI_COLOR_BG, LV_OPA_COVER, 1000);
    ring(box, ring_x, ring_y, size, 7, active ? color : UI_COLOR_ACCENT, LV_OPA_COVER,
         isnan(zone->target) ? 0 : (int)lround(fraction(zone, zone->target) * 1000));
    format_temp(text, sizeof(text), zone->target);
    lv_obj_t *target = label(box, text, &lv_font_montserrat_14, UI_COLOR_TEXT);
    lv_obj_set_width(target, size);
    lv_obj_set_style_text_align(target, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(target, ring_x, ring_y + size / 2 - 8);
}

static void rebuild(void)
{
    lv_obj_clean(root);
    target_label = NULL;
    dial = NULL;
    glow = NULL;
    if (zone_count == 0) {
        lv_obj_center(label(root, tr(STR_NO_ZONES), &lv_font_montserrat_20, UI_COLOR_MUTED));
        return;
    }
    const int margin = 16, gap = 12;
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    int others = zone_count - 1, chosen = selected();
    int primary_w = others > 0 ? (width - 2 * margin - gap) * 60 / 100 : width - 2 * margin;
    build_primary(&zones[chosen], margin, 8, primary_w, height - 8);
    if (others > 0) {
        int tile_x = margin + primary_w + gap;
        int tile_w = width - tile_x - margin;
        int tile_h = (height - 8 - gap * 2) / 3;
        int row = 0;
        for (int i = 0; i < zone_count; i++) {
            if (i != chosen) {
                build_tile(i, tile_x, 8 + row++ * (tile_h + gap), tile_w, tile_h);
            }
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
    dial = NULL;
    glow = NULL;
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
    ui_set_page_empty("climate", zone_count == 0);
    if (root != NULL) {
        rebuild();
    }
}

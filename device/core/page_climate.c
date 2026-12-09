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

#define MAX_MODES 8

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
    char modes[MAX_MODES][16]; /* the modes this zone can be set to */
    int mode_count;
} zone_t;

static lv_obj_t *root;
static lv_obj_t *target_label;
static zone_t zones[MAX_ZONES];
static int zone_count;
static char unit[8] = "\xC2\xB0"
                      "C";
static char selected_key[16];
static bool picker_open; /* the list of modes is showing */
/* A narrow screen, such as a 320 x 480 ESP32 panel: the dial takes the full
 * width and the other zones stand in a row under it. */
static bool small;

static void rebuild(void);

/* Rebuild after the event that asked for it has finished, since rebuilding
 * deletes the widget the event came from. */
static void rebuild_async(void *unused)
{
    LV_UNUSED(unused);
    if (root != NULL) {
        rebuild();
    }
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
    lv_obj_set_size(button, small ? 60 : 68, small ? 60 : 68);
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

/* ---- Mode: a list to choose from, and a power button ---- */

static void send_mode(zone_t *zone, const char *mode)
{
    char value[24];
    snprintf(value, sizeof(value), "\"%s\"", mode);
    panel_send_command("climate", "set_mode", zone->key, value);
    /* Show the new mode at once; the hub's next state message confirms it. */
    snprintf(zone->mode, sizeof(zone->mode), "%s", mode);
    if (strcmp(mode, "off") == 0) {
        zone->action[0] = '\0';
    }
    picker_open = false;
    lv_async_call(rebuild_async, NULL);
}

static bool has_mode(const zone_t *zone, const char *mode)
{
    for (int i = 0; i < zone->mode_count; i++) {
        if (strcmp(zone->modes[i], mode) == 0) {
            return true;
        }
    }
    return false;
}

static void mode_chosen(lv_event_t *event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    zone_t *zone = &zones[selected()];
    if (zone_count > 0 && index >= 0 && index < zone->mode_count) {
        send_mode(zone, zone->modes[index]);
    }
}

/* Off if it is on. If it is off: on again, in the mode a home most often
 * wants, of those the zone has. */
static void power_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    if (zone_count == 0) {
        return;
    }
    zone_t *zone = &zones[selected()];
    if (strcmp(zone->mode, "off") != 0) {
        send_mode(zone, "off");
        return;
    }
    static const char *const preferred[] = {"heat", "auto", "heat_cool", "cool"};
    for (size_t i = 0; i < sizeof(preferred) / sizeof(preferred[0]); i++) {
        if (has_mode(zone, preferred[i])) {
            send_mode(zone, preferred[i]);
            return;
        }
    }
    for (int i = 0; i < zone->mode_count; i++) {
        if (strcmp(zone->modes[i], "off") != 0) {
            send_mode(zone, zone->modes[i]);
            return;
        }
    }
}

static void picker_toggled(lv_event_t *event)
{
    LV_UNUSED(event);
    picker_open = !picker_open;
    lv_async_call(rebuild_async, NULL);
}

static lv_color_t mode_color(const char *mode)
{
    if (strcmp(mode, "off") == 0) {
        return UI_COLOR_MUTED;
    }
    if (strcmp(mode, "heat") == 0) {
        return UI_COLOR_HEAT;
    }
    return strcmp(mode, "cool") == 0 ? UI_COLOR_COOL : UI_COLOR_ACCENT;
}

/* The modes, over the page: tap one to set it, or outside to close. */
static void build_picker(const zone_t *zone, int width, int height)
{
    lv_obj_t *shade = lv_obj_create(root);
    lv_obj_remove_style_all(shade);
    lv_obj_set_scrollable(shade, false);
    lv_obj_set_size(shade, width, height + 24);
    lv_obj_set_style_bg_color(shade, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shade, LV_OPA_60, 0);
    lv_obj_set_clickable(shade, true);
    lv_obj_add_event_cb(shade, picker_toggled, LV_EVENT_CLICKED, NULL);

    const int most = small ? 2 : 4;
    const int columns = zone->mode_count > most ? most : zone->mode_count;
    const int rows = (zone->mode_count + columns - 1) / columns;
    const int cell_w = small ? 124 : 150, cell_h = small ? 56 : 64, gap = 12, pad = 22;
    int box_w = columns * cell_w + (columns - 1) * gap + 2 * pad;
    int box_h = 52 + rows * cell_h + (rows - 1) * gap + 2 * pad;
    lv_obj_t *box = card(shade, (width - box_w) / 2, (height - box_h) / 2, box_w, box_h);
    lv_obj_set_style_pad_all(box, pad, 0);
    lv_obj_set_clickable(box, true);
    lv_obj_t *title = label(box, zone->name, &lv_font_montserrat_20, UI_COLOR_TEXT);
    lv_obj_set_width(title, box_w - 2 * pad);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    for (int i = 0; i < zone->mode_count; i++) {
        bool current = strcmp(zone->modes[i], zone->mode) == 0;
        lv_color_t color = mode_color(zone->modes[i]);
        lv_obj_t *button = lv_button_create(box);
        lv_obj_set_size(button, cell_w, cell_h);
        lv_obj_set_pos(button, (i % columns) * (cell_w + gap), 52 + (i / columns) * (cell_h + gap));
        lv_obj_set_style_radius(button, 14, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_bg_color(button, current ? color : lv_color_hex(0x2a3644), 0);
        lv_obj_set_style_border_width(button, 2, 0);
        lv_obj_set_style_border_color(button, color, 0);
        lv_obj_add_event_cb(button, mode_chosen, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(label(button, tr_key(zone->modes[i]), &lv_font_montserrat_16,
                            current ? UI_COLOR_BG : UI_COLOR_TEXT));
    }
}

static void build_primary(const zone_t *zone, int x, int y, int w, int h)
{
    lv_obj_t *box = card(root, x, y, w, h);
    lv_obj_set_style_pad_all(box, 0, 0);
    char text[64];
    dial = NULL;
    glow = NULL;

    lv_obj_t *name = label(box, zone->name, small ? &lv_font_montserrat_16 : &lv_font_montserrat_20,
                           UI_COLOR_TEXT);
    lv_obj_set_width(name, small ? w - 190 : w - 260);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name, lv_font_get_line_height(small ? &lv_font_montserrat_16
                                                          : &lv_font_montserrat_20));
    lv_obj_set_pos(name, small ? 16 : 20, small ? 20 : 18);
    if (!zone->available) {
        lv_obj_center(label(box, tr(STR_UNAVAILABLE), &lv_font_montserrat_28, UI_COLOR_MUTED));
        target_label = NULL;
        return;
    }
    lv_color_t color = action_color(zone);
    bool active = strcmp(zone->action, "heating") == 0 || strcmp(zone->action, "cooling") == 0;
    lv_color_t accent = active ? color : UI_COLOR_ACCENT;

    /* Top right: the mode, which opens the list of modes, and power. */
    bool off = strcmp(zone->mode, "off") == 0;
    int chip_right = -16;
    if (has_mode(zone, "off")) {
        lv_obj_t *power = lv_button_create(box);
        lv_obj_set_size(power, 44, 44);
        lv_obj_set_style_radius(power, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_shadow_width(power, 0, 0);
        lv_obj_set_style_bg_color(power, off ? lv_color_hex(0x2a3644) : UI_COLOR_HEAT, 0);
        lv_obj_set_style_bg_opa(power, off ? LV_OPA_COVER : LV_OPA_20, 0);
        lv_obj_set_style_border_width(power, 2, 0);
        lv_obj_set_style_border_color(power, off ? UI_COLOR_MUTED : UI_COLOR_HEAT, 0);
        lv_obj_set_ext_click_area(power, 6);
        lv_obj_add_event_cb(power, power_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_center(label(power, LV_SYMBOL_POWER, &lv_font_montserrat_16,
                            off ? UI_COLOR_MUTED : UI_COLOR_HEAT));
        lv_obj_align(power, LV_ALIGN_TOP_RIGHT, -14, 8);
        chip_right = -68;
    }
    mode_text(text, sizeof(text), zone);
    if (small) {
        /* No room for what the zone is doing as well: the ring's colour and
         * its glow say that. */
        snprintf(text, sizeof(text), "%s", tr_key(zone->mode));
    }
    if (zone->mode_count > 1) {
        char with_arrow[80];
        snprintf(with_arrow, sizeof(with_arrow), "%s  " LV_SYMBOL_DOWN, text);
        lv_obj_t *mode = chip(box, with_arrow, color);
        lv_obj_set_height(mode, 38);
        lv_obj_set_style_radius(mode, 19, 0);
        lv_obj_set_clickable(mode, true);
        lv_obj_set_ext_click_area(mode, 8);
        lv_obj_add_event_cb(mode, picker_toggled, LV_EVENT_CLICKED, NULL);
        lv_obj_align(mode, LV_ALIGN_TOP_RIGHT, chip_right, 11);
        if (small) {
            /* The name gets what the mode leaves. */
            lv_obj_update_layout(box);
            lv_obj_set_width(name, lv_obj_get_x(mode) - 24);
        }
    } else {
        lv_obj_t *mode = chip(box, text, color);
        lv_obj_align(mode, LV_ALIGN_TOP_RIGHT, chip_right, 14);
        if (small) {
            lv_obj_update_layout(box);
            lv_obj_set_width(name, lv_obj_get_x(mode) - 24);
        }
    }

    /* The ring fills up to the target; a dot marks the temperature now. */
    int size = h - 96 > w - 150 ? w - 150 : h - 96;
    int dial_y = 62;
    if (small) {
        /* As large as the card allows: nearly its width, but with the ends of
         * the ring (which reach 0.854 of the way down the circle) clear of
         * the buttons in the bottom corners. Then in the middle of the room
         * between the name and the buttons, which is a lot when this is the
         * only zone. */
        const int top = 58, buttons = h - 98;
        int by_height = (buttons - top - 9) * 1000 / 854;
        size = by_height > w - 32 ? w - 32 : by_height;
        int reach = size * 854 / 1000 + 9;
        dial_y = top + (buttons - top - reach) / 2;
    }
    int dial_x = (w - size) / 2;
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
    /* With the humidity under it, the temperature stands above the centre.
     * On a small screen, where the ring is all there is to look at, a
     * temperature by itself goes in the middle. */
    bool alone = small && isnan(zone->humidity);
    lv_obj_set_pos(now, cx - lv_obj_get_width(now) / 2,
                   alone ? cy - lv_obj_get_height(now) / 2 : cy - 52);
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

/* A zone in the row under the dial on a small screen: its name, the
 * temperature now, and a bar in the colour of what it is doing. */
static void build_small_tile(int index, int x, int y, int w, int h)
{
    const zone_t *zone = &zones[index];
    lv_obj_t *box = card(root, x, y, w, h);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_clickable(box, true);
    lv_obj_add_event_cb(box, tile_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x263240), LV_STATE_PRESSED);
    lv_color_t color = zone->available ? action_color(zone) : UI_COLOR_MUTED;
    bool active = zone->available && (strcmp(zone->action, "heating") == 0 ||
                                      strcmp(zone->action, "cooling") == 0);
    lv_obj_t *stripe = lv_obj_create(box);
    lv_obj_remove_style_all(stripe);
    lv_obj_set_size(stripe, w - 24, 4);
    lv_obj_set_pos(stripe, 12, h - 14);
    lv_obj_set_style_radius(stripe, 2, 0);
    lv_obj_set_style_bg_color(stripe, color, 0);
    lv_obj_set_style_bg_opa(stripe, active ? LV_OPA_COVER : LV_OPA_40, 0);

    lv_obj_t *name = label(box, zone->name, &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_set_width(name, w - 20);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_14));
    lv_obj_set_pos(name, 10, 10);
    char text[16];
    if (zone->available) {
        format_temp(text, sizeof(text), zone->current);
    } else {
        snprintf(text, sizeof(text), "--");
    }
    lv_obj_set_pos(label(box, text, &lv_font_montserrat_20, UI_COLOR_TEXT), 10, 32);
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
    small = width < 480;
    if (small) {
        const int tile_h = 76;
        int primary_h = others > 0 ? height - 8 - gap - tile_h : height - 8;
        build_primary(&zones[chosen], margin, 8, width - 2 * margin, primary_h);
        int tile_w = others > 0 ? (width - 2 * margin - (others - 1) * 8) / others : 0;
        int column = 0;
        for (int i = 0; i < zone_count; i++) {
            if (i != chosen) {
                build_small_tile(i, margin + column++ * (tile_w + 8), 8 + primary_h + gap, tile_w,
                                 tile_h);
            }
        }
    }
    int primary_w = others > 0 ? (width - 2 * margin - gap) * 60 / 100 : width - 2 * margin;
    if (!small) {
        build_primary(&zones[chosen], margin, 8, primary_w, height - 8);
    }
    if (others > 0 && !small) {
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
    if (picker_open && zones[chosen].available && zones[chosen].mode_count > 1) {
        build_picker(&zones[chosen], width, height);
    } else {
        picker_open = false;
    }
}

/* For the headless renderer: show the list of modes. */
void page_climate_show_modes(void)
{
    picker_open = true;
    if (root != NULL) {
        rebuild();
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
        zone->mode_count = 0;
        const cJSON *mode;
        cJSON_ArrayForEach(mode, cJSON_GetObjectItemCaseSensitive(item, "modes"))
        {
            if (cJSON_IsString(mode) && zone->mode_count < MAX_MODES) {
                snprintf(zone->modes[zone->mode_count++], sizeof(zone->modes[0]), "%s",
                         mode->valuestring);
            }
        }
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

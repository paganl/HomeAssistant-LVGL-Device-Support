/* Weather condition icons, drawn from simple shapes so they scale to any size
 * and need no image files. One icon per Home Assistant weather condition. */
#include <string.h>

#include "ui.h"

#define COLOR_SUN lv_color_hex(0xffc93c)
#define COLOR_MOON lv_color_hex(0xf2e7b4)
#define COLOR_CLOUD lv_color_hex(0xdde5ee)
#define COLOR_DARK_CLOUD lv_color_hex(0x8d9aab)
#define COLOR_RAIN lv_color_hex(0x4fc3f7)
#define COLOR_SNOW lv_color_hex(0xffffff)
#define COLOR_BOLT lv_color_hex(0xffd84a)
#define COLOR_MIST lv_color_hex(0xaab6c4)

typedef struct {
    lv_obj_t *parent;
    int size;
    lv_color_t background;
} icon_t;

/* Coordinates are in hundredths of the icon size. */
static int px(const icon_t *icon, int value)
{
    return value * icon->size / 100;
}

static lv_obj_t *shape(const icon_t *icon, int x, int y, int w, int h, lv_color_t color)
{
    lv_obj_t *obj = lv_obj_create(icon->parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, px(icon, x), px(icon, y));
    lv_obj_set_size(obj, px(icon, w), px(icon, h));
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
}

static void circle(const icon_t *icon, int cx, int cy, int r, lv_color_t color)
{
    shape(icon, cx - r, cy - r, 2 * r, 2 * r, color);
}

static void slanted(const icon_t *icon, int x, int y, int w, int h, lv_color_t color)
{
    lv_obj_t *obj = shape(icon, x, y, w, h, color);
    lv_obj_set_style_transform_pivot_x(obj, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(obj, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(obj, 200, 0);
}

static void sun(const icon_t *icon, int cx, int cy, int r)
{
    lv_obj_set_style_bg_opa(shape(icon, cx - r * 3 / 2, cy - r * 3 / 2, r * 3, r * 3, COLOR_SUN),
                            LV_OPA_30, 0);
    circle(icon, cx, cy, r, COLOR_SUN);
}

static void moon(const icon_t *icon, int cx, int cy, int r)
{
    circle(icon, cx, cy, r, COLOR_MOON);
    circle(icon, cx + r * 45 / 100, cy - r * 30 / 100, r * 85 / 100, icon->background);
}

static void cloud(const icon_t *icon, int x, int y, int scale, lv_color_t color)
{
    /* A cloud about 70 wide and 38 high at scale 100, with its top-left at x, y. */
    circle(icon, x + 20 * scale / 100, y + 24 * scale / 100, 14 * scale / 100, color);
    circle(icon, x + 38 * scale / 100, y + 16 * scale / 100, 16 * scale / 100, color);
    circle(icon, x + 54 * scale / 100, y + 24 * scale / 100, 12 * scale / 100, color);
    shape(icon, x + 6 * scale / 100, y + 20 * scale / 100, 60 * scale / 100, 18 * scale / 100,
          color);
}

static void drops(const icon_t *icon, int count, int length)
{
    int gap = 60 / (count + 1);
    for (int i = 0; i < count; i++) {
        slanted(icon, 22 + gap * (i + 1) - 3, 66, 5, length, COLOR_RAIN);
    }
}

static void flakes(const icon_t *icon, int count, int radius, int offset)
{
    int gap = 60 / (count + 1);
    for (int i = 0; i < count; i++) {
        circle(icon, 20 + gap * (i + 1), 72 + (i % 2) * offset, radius, COLOR_SNOW);
    }
}

static void bolt(const icon_t *icon, int x)
{
    slanted(icon, x + 4, 58, 7, 20, COLOR_BOLT);
    slanted(icon, x - 2, 74, 7, 20, COLOR_BOLT);
    shape(icon, x - 4, 73, 16, 6, COLOR_BOLT);
}

static void bars(const icon_t *icon, int y, int count, lv_color_t color)
{
    static const int LENGTHS[] = {64, 48, 58, 40};
    static const int STARTS[] = {18, 30, 14, 34};
    for (int i = 0; i < count; i++) {
        shape(icon, STARTS[i], y + i * 13, LENGTHS[i], 7, color);
    }
}

lv_obj_t *weather_icon_create(lv_obj_t *parent, int size, const char *condition, bool is_day,
                              lv_color_t background)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_clickable(root, false);
    lv_obj_set_size(root, size, size);
    icon_t icon = {root, size, background};

    if (strcmp(condition, "sunny") == 0) {
        sun(&icon, 50, 50, 22);
    } else if (strcmp(condition, "clear-night") == 0) {
        moon(&icon, 50, 50, 26);
    } else if (strcmp(condition, "partlycloudy") == 0) {
        if (is_day) {
            sun(&icon, 66, 34, 16);
        } else {
            moon(&icon, 66, 32, 18);
        }
        cloud(&icon, 8, 40, 100, COLOR_CLOUD);
    } else if (strcmp(condition, "cloudy") == 0) {
        cloud(&icon, 30, 22, 85, COLOR_DARK_CLOUD);
        cloud(&icon, 8, 40, 100, COLOR_CLOUD);
    } else if (strcmp(condition, "rainy") == 0) {
        cloud(&icon, 15, 22, 100, COLOR_CLOUD);
        drops(&icon, 3, 16);
    } else if (strcmp(condition, "pouring") == 0) {
        cloud(&icon, 15, 20, 100, COLOR_DARK_CLOUD);
        drops(&icon, 5, 22);
    } else if (strcmp(condition, "lightning") == 0) {
        cloud(&icon, 15, 20, 100, COLOR_DARK_CLOUD);
        bolt(&icon, 46);
    } else if (strcmp(condition, "lightning-rainy") == 0) {
        cloud(&icon, 15, 20, 100, COLOR_DARK_CLOUD);
        bolt(&icon, 34);
        slanted(&icon, 58, 66, 5, 16, COLOR_RAIN);
        slanted(&icon, 70, 66, 5, 16, COLOR_RAIN);
    } else if (strcmp(condition, "snowy") == 0) {
        cloud(&icon, 15, 22, 100, COLOR_CLOUD);
        flakes(&icon, 4, 4, 10);
    } else if (strcmp(condition, "snowy-rainy") == 0) {
        cloud(&icon, 15, 22, 100, COLOR_CLOUD);
        circle(&icon, 32, 72, 4, COLOR_SNOW);
        circle(&icon, 44, 82, 4, COLOR_SNOW);
        slanted(&icon, 58, 66, 5, 16, COLOR_RAIN);
        slanted(&icon, 70, 66, 5, 16, COLOR_RAIN);
    } else if (strcmp(condition, "hail") == 0) {
        cloud(&icon, 15, 20, 100, COLOR_DARK_CLOUD);
        flakes(&icon, 3, 6, 12);
    } else if (strcmp(condition, "fog") == 0) {
        bars(&icon, 26, 4, COLOR_MIST);
    } else if (strcmp(condition, "windy") == 0) {
        bars(&icon, 32, 3, COLOR_CLOUD);
    } else if (strcmp(condition, "windy-variant") == 0) {
        cloud(&icon, 15, 14, 100, COLOR_CLOUD);
        bars(&icon, 58, 3, COLOR_MIST);
    } else {
        /* "exceptional" and anything unknown */
        circle(&icon, 50, 50, 30, UI_COLOR_HEAT);
        lv_obj_t *mark = lv_label_create(root);
        lv_label_set_text(mark, "!");
        lv_obj_set_style_text_font(mark, size >= 80 ? &lv_font_montserrat_48 : &lv_font_montserrat_20,
                                   0);
        lv_obj_set_style_text_color(mark, UI_COLOR_TEXT, 0);
        lv_obj_center(mark);
    }
    return root;
}

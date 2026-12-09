/* The lights page: one room at a time, with a switcher to the other rooms.
 * A room's covers (blinds, shutters, curtains) stand after its lights. */
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "panel.h"
#include "widgets.h"

#define MAX_ROOMS 8
#define MAX_LIGHTS 12
#define MAX_SCENES 4
#define MAX_COVERS 8
#define COLUMNS 4

#define COLOR_WARM lv_color_hex(0xffc46b)
#define COLOR_COOL_WHITE lv_color_hex(0xdcecff)
#define COLOR_OFF lv_color_hex(0x3a4654)
#define COLOR_TILE_ON lv_color_hex(0x27384a)

typedef enum { VIEW_GRID, VIEW_ROOMS, VIEW_DETAIL, VIEW_COVER } view_t;

typedef struct {
    char key[12];
    char name[40];
    bool available, on;
    bool can_dim, can_temp, can_color, has_hs;
    int brightness; /* 1 to 100, or 0 when unknown */
    int color_temp, min_temp, max_temp;
    int hue, saturation;
} light_t;

typedef struct {
    char key[12];
    char name[40];
} scene_t;

typedef enum { COVER_OPEN, COVER_CLOSED, COVER_OPENING, COVER_CLOSING } cover_state_t;

typedef struct {
    char key[12];
    char name[40];
    bool available;
    cover_state_t state;
    bool can_position, can_stop, can_tilt;
    int position, tilt; /* 0 closed to 100 open, or -1 when unknown */
} cover_t;

typedef struct {
    char key[12];
    char name[40];
    bool favourites;
    light_t lights[MAX_LIGHTS];
    int light_count;
    scene_t scenes[MAX_SCENES];
    int scene_count;
    cover_t covers[MAX_COVERS];
    int cover_count;
} room_t;

static room_t rooms[MAX_ROOMS];
static int room_count;
static bool rooms_listed;
static int selected;
static int detail;

static lv_obj_t *root;
static view_t view;
static bool rebuild_queued;
static bool dragging;
static lv_obj_t *preview;

static room_t *current(void)
{
    return room_count > 0 ? &rooms[selected] : NULL;
}

static const char *room_name(const room_t *room)
{
    return room->favourites ? tr(STR_FAVOURITES) : room->name;
}

static void copy_string(char *dest, size_t size, const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    snprintf(dest, size, "%s", cJSON_IsString(item) ? item->valuestring : "");
}

static int int_or(const cJSON *object, const char *name, int fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? (int)item->valuedouble : fallback;
}

/* The colour a light is showing, for its indicator. */
static lv_color_t light_color(const light_t *light)
{
    if (!light->available || !light->on) {
        return COLOR_OFF;
    }
    if (light->has_hs && light->saturation > 5) {
        return lv_color_hsv_to_rgb((uint16_t)light->hue, (uint8_t)light->saturation, 100);
    }
    if (light->color_temp > 0 && light->max_temp > light->min_temp) {
        int cool = (light->color_temp - light->min_temp) * 255 / (light->max_temp - light->min_temp);
        return lv_color_mix(COLOR_COOL_WHITE, COLOR_WARM, (uint8_t)LV_CLAMP(0, cool, 255));
    }
    return COLOR_WARM;
}

/* ---- Rebuilding -------------------------------------------------------- */

static void rebuild(void);

static void rebuild_async(void *unused)
{
    LV_UNUSED(unused);
    rebuild_queued = false;
    if (root != NULL) {
        rebuild();
    }
}

/* Rebuild outside the event that asked for it, because rebuilding deletes the
 * widget that is still handling that event. */
static void queue_rebuild(void)
{
    if (!rebuild_queued) {
        rebuild_queued = true;
        lv_async_call(rebuild_async, NULL);
    }
}

static void show_view(view_t next)
{
    view = next;
    dragging = false;
    queue_rebuild();
}

static void open_view(lv_event_t *event)
{
    show_view((view_t)(intptr_t)lv_event_get_user_data(event));
}

/* ---- Grid -------------------------------------------------------------- */

static void tile_clicked(lv_event_t *event)
{
    room_t *room = current();
    light_t *light = &room->lights[(intptr_t)lv_event_get_user_data(event)];
    if (!light->available) {
        return;
    }
    /* Show the change at once; the hub's next state message confirms it. */
    light->on = !light->on;
    panel_send_command("lights", "toggle", light->key, "null");
    queue_rebuild();
}

static void tile_long_pressed(lv_event_t *event)
{
    const room_t *room = current();
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    const light_t *light = &room->lights[index];
    if (light->available && (light->can_dim || light->can_temp || light->can_color)) {
        detail = index;
        show_view(VIEW_DETAIL);
    }
}

static void scene_clicked(lv_event_t *event)
{
    const room_t *room = current();
    panel_send_command("lights", "scene", room->scenes[(intptr_t)lv_event_get_user_data(event)].key,
                       "null");
}

static void all_off_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    room_t *room = current();
    for (int i = 0; i < room->light_count; i++) {
        room->lights[i].on = false;
    }
    panel_send_command("lights", "all_off", room->key, "null");
    queue_rebuild();
}

static void build_tile(lv_obj_t *parent, const light_t *light, int index, int x, int y, int width,
                       int height)
{
    lv_obj_t *tile = ui_box(parent, x, y, width, height);
    lv_obj_set_style_radius(tile, 16, 0);
    lv_obj_set_style_bg_color(tile, light->available && light->on ? COLOR_TILE_ON : UI_COLOR_CARD,
                              0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tile, UI_COLOR_BG, LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(tile, 14, 0);
    lv_obj_set_clickable(tile, true);
    lv_obj_add_event_cb(tile, tile_clicked, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)index);
    lv_obj_add_event_cb(tile, tile_long_pressed, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)index);

    lv_obj_t *dot = ui_box(tile, 0, 0, 30, 30);
    lv_obj_set_clickable(dot, false);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, light_color(light), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

    char text[16] = "";
    if (!light->available) {
        snprintf(text, sizeof(text), "%s", "--");
    } else if (light->on && light->can_dim && light->brightness > 0) {
        snprintf(text, sizeof(text), "%d%%", light->brightness);
    } else {
        snprintf(text, sizeof(text), "%s", tr(light->on ? STR_ON : STR_OFF));
    }
    lv_obj_align(ui_label(tile, text, &lv_font_montserrat_14, UI_COLOR_MUTED), LV_ALIGN_TOP_RIGHT,
                 0, 6);

    lv_obj_t *name = ui_label(tile, light->name, &lv_font_montserrat_16,
                              light->available ? UI_COLOR_TEXT : UI_COLOR_MUTED);
    lv_obj_set_width(name, width - 28);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(name, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

/* A light as a row across a narrow screen: its colour, its name with the
 * width to itself, and how bright it is at the right. */
static void build_row(lv_obj_t *parent, const light_t *light, int index, int x, int y, int width,
                      int height)
{
    lv_obj_t *tile = ui_box(parent, x, y, width, height);
    lv_obj_set_style_radius(tile, 16, 0);
    lv_obj_set_style_bg_color(tile, light->available && light->on ? COLOR_TILE_ON : UI_COLOR_CARD,
                              0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tile, UI_COLOR_BG, LV_STATE_PRESSED);
    lv_obj_set_style_pad_hor(tile, 14, 0);
    lv_obj_set_clickable(tile, true);
    lv_obj_add_event_cb(tile, tile_clicked, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)index);
    lv_obj_add_event_cb(tile, tile_long_pressed, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)index);

    lv_obj_t *dot = ui_box(tile, 0, 0, 28, 28);
    lv_obj_set_clickable(dot, false);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, light_color(light), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);

    char text[16] = "";
    if (!light->available) {
        snprintf(text, sizeof(text), "%s", "--");
    } else if (light->on && light->can_dim && light->brightness > 0) {
        snprintf(text, sizeof(text), "%d%%", light->brightness);
    } else {
        snprintf(text, sizeof(text), "%s", tr(light->on ? STR_ON : STR_OFF));
    }
    lv_obj_t *state = ui_label(tile, text, &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_align(state, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_update_layout(state);

    lv_obj_t *name = ui_label(tile, light->name, &lv_font_montserrat_16,
                              light->available ? UI_COLOR_TEXT : UI_COLOR_MUTED);
    lv_obj_set_width(name, width - 28 - 40 - lv_obj_get_width(state) - 10);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_16));
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 40, 0);
}

/* ---- Covers ------------------------------------------------------------ */

static void cover_command(lv_event_t *event, const char *action)
{
    const room_t *room = current();
    const cover_t *cover = &room->covers[(intptr_t)lv_event_get_user_data(event)];
    if (cover->available) {
        panel_send_command("lights", action, cover->key, "null");
    }
}

static void cover_open_clicked(lv_event_t *event)
{
    cover_command(event, "cover_open");
}

static void cover_stop_clicked(lv_event_t *event)
{
    cover_command(event, "cover_stop");
}

static void cover_close_clicked(lv_event_t *event)
{
    cover_command(event, "cover_close");
}

/* A touch on the tile itself opens the cover's own view, if it has more to
 * set than open and closed. */
static void cover_tile_clicked(lv_event_t *event)
{
    const room_t *room = current();
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    const cover_t *cover = &room->covers[index];
    if (cover->available && (cover->can_position || cover->can_tilt)) {
        detail = index;
        show_view(VIEW_COVER);
    }
}

static void covers_all_clicked(lv_event_t *event)
{
    const room_t *room = current();
    panel_send_command("lights", lv_event_get_user_data(event) != NULL ? "covers_open"
                                                                       : "covers_close",
                       room->key, "null");
}

/* How far open a cover is, in words or as a percentage, with an arrow while
 * it moves. */
static void cover_status(const cover_t *cover, char *text, size_t size)
{
    const char *arrow = cover->state == COVER_OPENING   ? LV_SYMBOL_UP " "
                        : cover->state == COVER_CLOSING ? LV_SYMBOL_DOWN " "
                                                        : "";
    if (!cover->available) {
        snprintf(text, size, "%s", "--");
    } else if (cover->position > 0 && cover->position < 100) {
        snprintf(text, size, "%s%d%%", arrow, cover->position);
    } else {
        bool closed = cover->position == 0 || (cover->position < 0 && cover->state == COVER_CLOSED);
        snprintf(text, size, "%s%s", arrow, tr(closed ? STR_COVER_CLOSED : STR_COVER_OPEN));
    }
}

/* Open, stop and close, side by side. */
static void cover_buttons(lv_obj_t *parent, const cover_t *cover, int index, int x, int y,
                          int width, int height, lv_color_t color)
{
    const struct {
        const char *symbol;
        lv_event_cb_t clicked;
        bool active;
    } buttons[] = {
        {LV_SYMBOL_UP, cover_open_clicked, cover->state == COVER_OPENING},
        {LV_SYMBOL_STOP, cover_stop_clicked, false},
        {LV_SYMBOL_DOWN, cover_close_clicked, cover->state == COVER_CLOSING},
    };
    const int gap = 8, count = cover->can_stop ? 3 : 2;
    int each = (width - (count - 1) * gap) / count;
    for (int i = 0, shown = 0; i < 3; i++) {
        if (i == 1 && !cover->can_stop) {
            continue;
        }
        lv_obj_t *button = ui_button(parent, buttons[i].symbol, &lv_font_montserrat_16, each,
                                     height, buttons[i].active ? UI_COLOR_ACCENT : color,
                                     buttons[i].clicked, index);
        lv_obj_set_pos(button, x + shown++ * (each + gap), y);
        if (!cover->available) {
            lv_obj_set_style_opa(button, LV_OPA_40, 0);
        }
    }
}

static void build_cover_tile(lv_obj_t *parent, const cover_t *cover, int index, int x, int y,
                             int width, int height)
{
    lv_obj_t *tile = ui_box(parent, x, y, width, height);
    lv_obj_set_style_radius(tile, 16, 0);
    lv_obj_set_style_bg_color(tile, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(tile, 14, 0);
    lv_obj_set_clickable(tile, true);
    lv_obj_add_event_cb(tile, cover_tile_clicked, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)index);
    lv_obj_add_event_cb(tile, cover_tile_clicked, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)index);

    char text[24];
    cover_status(cover, text, sizeof(text));
    lv_obj_t *status = ui_label(tile, text, &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_align(status, LV_ALIGN_TOP_RIGHT, 0, 2);
    lv_obj_update_layout(status);

    lv_obj_t *name = ui_label(tile, cover->name, &lv_font_montserrat_16,
                              cover->available ? UI_COLOR_TEXT : UI_COLOR_MUTED);
    lv_obj_set_width(name, width - 28 - lv_obj_get_width(status) - 8);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 0);

    const int buttons_h = 40;
    cover_buttons(tile, cover, index, 0, height - 28 - buttons_h, width - 28, buttons_h,
                  UI_COLOR_BG);
}

/* A cover as a row across a narrow screen: its name and what it is doing at
 * the left, its buttons at the right. */
static void build_cover_row(lv_obj_t *parent, const cover_t *cover, int index, int x, int y,
                            int width, int height)
{
    lv_obj_t *tile = ui_box(parent, x, y, width, height);
    lv_obj_set_style_radius(tile, 16, 0);
    lv_obj_set_style_bg_color(tile, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(tile, 14, 0);
    lv_obj_set_clickable(tile, true);
    lv_obj_add_event_cb(tile, cover_tile_clicked, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)index);
    lv_obj_add_event_cb(tile, cover_tile_clicked, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)index);

    const int count = cover->can_stop ? 3 : 2, button_w = 44, gap = 8;
    int buttons_w = count * button_w + (count - 1) * gap;
    char text[24];
    cover_status(cover, text, sizeof(text));
    lv_obj_t *name = ui_label(tile, cover->name, &lv_font_montserrat_16,
                              cover->available ? UI_COLOR_TEXT : UI_COLOR_MUTED);
    lv_obj_set_width(name, width - 28 - buttons_w - 10);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_16));
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 0, -10);
    lv_obj_align(ui_label(tile, text, &lv_font_montserrat_14, UI_COLOR_MUTED), LV_ALIGN_LEFT_MID, 0,
                 12);
    cover_buttons(tile, cover, index, width - 28 - buttons_w, (height - 44) / 2, buttons_w, 44,
                  UI_COLOR_BG);
}

static void build_grid(int width, int height)
{
    const room_t *room = current();
    const int margin = 16;
    int gap = 12;
    char text[64];

    snprintf(text, sizeof(text), "%s  " LV_SYMBOL_DOWN, room_name(room));
    lv_obj_t *picker = ui_button(root, text, &lv_font_montserrat_16, LV_SIZE_CONTENT, 44,
                                 UI_COLOR_CARD, open_view, VIEW_ROOMS);
    lv_obj_set_style_pad_hor(picker, 18, 0);
    if (width < 480) {
        lv_obj_set_style_max_width(picker, width - 2 * margin - 110, 0);
    }
    lv_obj_set_pos(picker, margin, 8);
    lv_obj_update_layout(picker);
    int x = margin + lv_obj_get_width(picker) + 10;

    lv_obj_t *all_off = ui_button(root, tr(STR_ALL_OFF), &lv_font_montserrat_16, LV_SIZE_CONTENT,
                                  44, UI_COLOR_CARD, all_off_clicked, 0);
    lv_obj_set_style_pad_hor(all_off, 18, 0);
    lv_obj_align(all_off, LV_ALIGN_TOP_RIGHT, -margin, 8);
    lv_obj_update_layout(all_off);
    int limit = width - margin - lv_obj_get_width(all_off) - 10;
    if (room->light_count == 0) {
        /* A room with covers only has no lights to turn off. */
        lv_obj_delete(all_off);
        limit = width - margin;
    }
    if (room->cover_count > 0) {
        /* Every cover in the room, open or closed. */
        for (int open = 0; open < 2; open++) {
            if (limit - 48 < x) {
                /* No room beside the room's name, on a small screen. */
                break;
            }
            lv_obj_t *all = ui_button(root, open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN,
                                      &lv_font_montserrat_16, 48, 44, UI_COLOR_CARD,
                                      covers_all_clicked, open);
            limit -= 48;
            lv_obj_set_pos(all, limit, 8);
            limit -= 10;
        }
    }

    for (int i = 0; i < room->scene_count; i++) {
        lv_obj_t *chip = ui_button(root, room->scenes[i].name, &lv_font_montserrat_16,
                                   LV_SIZE_CONTENT, 44, UI_COLOR_ACCENT, scene_clicked, i);
        lv_obj_set_style_pad_hor(chip, 18, 0);
        lv_obj_set_pos(chip, x, 8);
        lv_obj_update_layout(chip);
        if (x + lv_obj_get_width(chip) > limit) {
            lv_obj_delete(chip);
            break;
        }
        x += lv_obj_get_width(chip) + 10;
    }

    /* A narrow screen, such as a 320 x 480 ESP32 panel, has one light or
     * cover to a row, which leaves the width for its name. */
    const bool small = width < 480;
    const int columns = small ? 1 : COLUMNS;
    int tile_w = (width - 2 * margin - (columns - 1) * gap) / columns;
    int rows = (MAX_LIGHTS + COLUMNS - 1) / COLUMNS;
    int tile_h = small ? 60 : (height - 64 - (rows - 1) * gap) / rows;
    if (small) {
        gap = 8;
    }
    /* Lights first, then covers. More than fit can be scrolled to. */
    lv_obj_t *area = ui_box(root, 0, 64, width, height - 64);
    lv_obj_set_scrollable(area, true);
    lv_obj_set_scroll_dir(area, LV_DIR_VER);
    for (int i = 0; i < room->light_count + room->cover_count; i++) {
        int x = margin + (i % columns) * (tile_w + gap), y = (i / columns) * (tile_h + gap);
        if (small && i < room->light_count) {
            build_row(area, &room->lights[i], i, x, y, tile_w, tile_h);
        } else if (small) {
            int cover = i - room->light_count;
            build_cover_row(area, &room->covers[cover], cover, x, y, tile_w, tile_h);
        } else if (i < room->light_count) {
            build_tile(area, &room->lights[i], i, x, y, tile_w, tile_h);
        } else {
            int cover = i - room->light_count;
            build_cover_tile(area, &room->covers[cover], cover, x, y, tile_w, tile_h);
        }
    }
}

/* ---- Room list --------------------------------------------------------- */

static void room_clicked(lv_event_t *event)
{
    selected = (int)(intptr_t)lv_event_get_user_data(event);
    show_view(VIEW_GRID);
}

static void build_rooms(int width, int height)
{
    lv_obj_align(ui_button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                           open_view, VIEW_GRID),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    lv_obj_set_pos(ui_label(root, tr(STR_CHOOSE_ROOM), &lv_font_montserrat_20, UI_COLOR_MUTED), 80,
                   20);
    lv_obj_t *list = ui_list(root, 16, 64, width - 32, height - 64);
    for (int i = 0; i < room_count; i++) {
        int lit = 0;
        for (int j = 0; j < rooms[i].light_count; j++) {
            lit += rooms[i].lights[j].available && rooms[i].lights[j].on;
        }
        ui_list_row(list, rooms[i].favourites ? LV_SYMBOL_OK : (lit > 0 ? LV_SYMBOL_CHARGE : LV_SYMBOL_HOME),
                    room_name(&rooms[i]), i == selected ? UI_COLOR_ACCENT : UI_COLOR_TEXT,
                    room_clicked, i);
    }
}

/* ---- One light --------------------------------------------------------- */

static light_t *detail_light(void)
{
    room_t *room = current();
    return room != NULL && detail < room->light_count ? &room->lights[detail] : NULL;
}

static void slider_pressed(lv_event_t *event)
{
    LV_UNUSED(event);
    dragging = true;
}

static void update_preview(void)
{
    const light_t *light = detail_light();
    if (preview != NULL && light != NULL) {
        lv_obj_set_style_bg_color(preview, light_color(light), 0);
    }
}

static void slider_released(lv_event_t *event)
{
    light_t *light = detail_light();
    int kind = (int)(intptr_t)lv_event_get_user_data(event);
    int value = lv_slider_get_value(lv_event_get_target_obj(event));
    dragging = false;
    if (light == NULL) {
        return;
    }
    char json[32];
    light->on = true;
    if (kind == 0) {
        light->brightness = value;
        light->on = value > 0;
        snprintf(json, sizeof(json), "%d", value);
        panel_send_command("lights", "set_brightness", light->key, json);
    } else if (kind == 1) {
        light->color_temp = value;
        light->saturation = 0;
        snprintf(json, sizeof(json), "%d", value);
        panel_send_command("lights", "set_color_temp", light->key, json);
    } else {
        if (kind == 2) {
            light->hue = value;
            if (light->saturation < 10) {
                light->saturation = 100;
            }
        } else {
            light->saturation = value;
        }
        light->has_hs = true;
        snprintf(json, sizeof(json), "[%d,%d]", light->hue, light->saturation);
        panel_send_command("lights", "set_color", light->key, json);
    }
    update_preview();
}

static void power_changed(lv_event_t *event)
{
    light_t *light = detail_light();
    if (light == NULL) {
        return;
    }
    light->on = lv_obj_has_state(lv_event_get_target_obj(event), LV_STATE_CHECKED);
    panel_send_command("lights", "toggle", light->key, "null");
    update_preview();
}

static void slider_row(const char *title, int y, int width, int kind, int low, int high, int value,
                       const lv_grad_dsc_t *gradient, lv_event_cb_t released)
{
    lv_obj_set_pos(ui_label(root, title, &lv_font_montserrat_16, UI_COLOR_MUTED), 32, y);
    lv_obj_t *slider = lv_slider_create(root);
    lv_slider_set_range(slider, low, high);
    lv_slider_set_value(slider, LV_CLAMP(low, value, high), LV_ANIM_OFF);
    lv_obj_set_size(slider, width - 96, 16);
    lv_obj_set_pos(slider, 48, y + 34);
    lv_obj_set_style_bg_color(slider, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(slider, UI_COLOR_TEXT, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 6, LV_PART_KNOB);
    if (gradient != NULL) {
        lv_obj_set_style_bg_grad(slider, gradient, 0);
        lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_INDICATOR);
    } else {
        lv_obj_set_style_bg_color(slider, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    }
    lv_obj_add_event_cb(slider, slider_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(slider, released, LV_EVENT_RELEASED, (void *)(intptr_t)kind);
}

static void build_detail(int width, int height)
{
    LV_UNUSED(height);
    static lv_grad_dsc_t warmth, rainbow, fade;
    static bool gradients_ready;
    if (!gradients_ready) {
        const lv_color_t warm_cool[] = {COLOR_WARM, COLOR_COOL_WHITE};
        lv_grad_horizontal_init(&warmth);
        lv_grad_init_stops(&warmth, warm_cool, NULL, NULL, 2);
        lv_color_t hues[7];
        for (int i = 0; i < 7; i++) {
            hues[i] = lv_color_hsv_to_rgb((uint16_t)(i * 60 % 360), 100, 100);
        }
        lv_grad_horizontal_init(&rainbow);
        lv_grad_init_stops(&rainbow, hues, NULL, NULL, 7);
        gradients_ready = true;
    }
    const light_t *light = detail_light();
    if (light == NULL || !light->available) {
        view = VIEW_GRID;
        build_grid(width, height);
        return;
    }
    const lv_color_t pale_full[] = {lv_color_hex(0xffffff),
                                    lv_color_hsv_to_rgb((uint16_t)light->hue, 100, 100)};
    lv_grad_horizontal_init(&fade);
    lv_grad_init_stops(&fade, pale_full, NULL, NULL, 2);

    lv_obj_align(ui_button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                           open_view, VIEW_GRID),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    preview = ui_box(root, 80, 14, 36, 36);
    lv_obj_set_style_radius(preview, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(preview, LV_OPA_COVER, 0);
    update_preview();
    const bool small = width < 480;
    lv_obj_t *name = ui_label(root, light->name,
                              small ? &lv_font_montserrat_16 : &lv_font_montserrat_20, UI_COLOR_TEXT);
    lv_obj_set_width(name, small ? width - 240 : width - 260);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    if (small) {
        lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_16));
    }
    lv_obj_set_pos(name, 128, small ? 22 : 20);

    lv_obj_t *power = lv_switch_create(root);
    lv_obj_set_size(power, 76, 40);
    lv_obj_align(power, LV_ALIGN_TOP_RIGHT, -24, 12);
    lv_obj_set_style_bg_color(power, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_color(power, UI_COLOR_ACCENT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (light->on) {
        lv_obj_add_state(power, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(power, power_changed, LV_EVENT_VALUE_CHANGED, NULL);

    int y = 80;
    if (light->can_dim) {
        slider_row(tr(STR_BRIGHTNESS), y, width, 0, 0, 100, light->on ? light->brightness : 0, NULL, slider_released);
        y += 84;
    }
    if (light->can_temp && light->max_temp > light->min_temp) {
        slider_row(tr(STR_WARMTH), y, width, 1, light->min_temp, light->max_temp,
                   light->color_temp > 0 ? light->color_temp : light->min_temp, &warmth, slider_released);
        y += 84;
    }
    if (light->can_color) {
        slider_row(tr(STR_COLOUR), y, width, 2, 0, 359, light->hue, &rainbow, slider_released);
        y += 84;
        slider_row(tr(STR_SATURATION), y, width, 3, 0, 100, light->saturation, &fade, slider_released);
    }
}

/* ---- One cover --------------------------------------------------------- */

static cover_t *detail_cover(void)
{
    room_t *room = current();
    return room != NULL && detail < room->cover_count ? &room->covers[detail] : NULL;
}

static void cover_slider_released(lv_event_t *event)
{
    cover_t *cover = detail_cover();
    bool tilt = lv_event_get_user_data(event) != NULL;
    int value = lv_slider_get_value(lv_event_get_target_obj(event));
    dragging = false;
    if (cover == NULL) {
        return;
    }
    char json[16];
    snprintf(json, sizeof(json), "%d", value);
    if (tilt) {
        cover->tilt = value;
    } else {
        cover->position = value;
    }
    panel_send_command("lights", tilt ? "cover_tilt" : "cover_position", cover->key, json);
}

static void build_cover(int width, int height)
{
    const cover_t *cover = detail_cover();
    if (cover == NULL || !cover->available) {
        view = VIEW_GRID;
        build_grid(width, height);
        return;
    }
    lv_obj_align(ui_button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                           open_view, VIEW_GRID),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    char text[24];
    cover_status(cover, text, sizeof(text));
    const bool small = width < 480;
    lv_obj_t *name = ui_label(root, cover->name, &lv_font_montserrat_20, UI_COLOR_TEXT);
    int y = 96;
    if (small) {
        /* The name and what the cover is doing beside the back button, and
         * the buttons across the screen under them. */
        lv_obj_set_width(name, width - 96);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(name, lv_font_get_line_height(&lv_font_montserrat_20));
        lv_obj_set_pos(name, 80, 8);
        lv_obj_set_pos(ui_label(root, text, &lv_font_montserrat_14, UI_COLOR_MUTED), 80, 36);
        cover_buttons(root, cover, detail, 16, 68, width - 32, 48, UI_COLOR_CARD);
        y = 136;
    } else {
        lv_obj_set_width(name, width - 440);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 80, 20);
        lv_obj_align(ui_label(root, text, &lv_font_montserrat_16, UI_COLOR_MUTED),
                     LV_ALIGN_TOP_RIGHT, -264, 22);
        cover_buttons(root, cover, detail, width - 240, 8, 224, 48, UI_COLOR_CARD);
    }

    if (cover->can_position) {
        slider_row(tr(STR_COVER_POSITION), y, width, 0, 0, 100,
                   cover->position < 0 ? 0 : cover->position, NULL, cover_slider_released);
        lv_obj_set_pos(ui_label(root, tr(STR_COVER_CLOSED), &lv_font_montserrat_14, UI_COLOR_MUTED),
                       48, y + 62);
        lv_obj_align(ui_label(root, tr(STR_COVER_OPEN), &lv_font_montserrat_14, UI_COLOR_MUTED),
                     LV_ALIGN_TOP_RIGHT, -48, y + 62);
        y += 110;
    }
    if (cover->can_tilt) {
        slider_row(tr(STR_COVER_TILT), y, width, 1, 0, 100, cover->tilt < 0 ? 0 : cover->tilt, NULL,
                   cover_slider_released);
    }
}

static void rebuild(void)
{
    lv_obj_clean(root);
    preview = NULL;
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    if (current() == NULL) {
        char hint[160];
        snprintf(hint, sizeof(hint), tr(STR_NO_LIGHTS), panel_id());
        lv_obj_t *label = ui_label(root, hint, &lv_font_montserrat_20, UI_COLOR_MUTED);
        lv_obj_set_width(label, width - 80);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(label);
    } else if (view == VIEW_ROOMS) {
        build_rooms(width, height);
    } else if (view == VIEW_DETAIL) {
        build_detail(width, height);
    } else if (view == VIEW_COVER) {
        build_cover(width, height);
    } else {
        build_grid(width, height);
    }
}

/* ---- Page interface ---------------------------------------------------- */

void page_lights_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    view = VIEW_GRID;
    rebuild();
}

void page_lights_destroy(void)
{
    root = NULL;
    preview = NULL;
}

void page_lights_show_view(int next, int light_index)
{
    view = (view_t)next;
    detail = light_index;
    if (root != NULL) {
        rebuild();
    }
}

void page_lights_set_rooms(const cJSON *model)
{
    char previous[12];
    snprintf(previous, sizeof(previous), "%s", room_count > 0 ? rooms[selected].key : "");
    static room_t old[MAX_ROOMS];
    int old_count = room_count;
    memcpy(old, rooms, sizeof(old));

    room_count = 0;
    selected = 0;
    rooms_listed = true;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "rooms"))
    {
        if (room_count >= MAX_ROOMS) {
            break;
        }
        room_t *room = &rooms[room_count];
        memset(room, 0, sizeof(*room));
        copy_string(room->key, sizeof(room->key), entry, "key");
        /* Keep the lights already received for this room. */
        for (int i = 0; i < old_count; i++) {
            if (strcmp(old[i].key, room->key) == 0) {
                *room = old[i];
            }
        }
        copy_string(room->name, sizeof(room->name), entry, "name");
        char kind[16];
        copy_string(kind, sizeof(kind), entry, "kind");
        room->favourites = strcmp(kind, "favourites") == 0;
        if (strcmp(room->key, previous) == 0) {
            selected = room_count;
        }
        room_count++;
    }
    ui_set_page_empty("lights", room_count == 0);
    if (root != NULL) {
        if (view == VIEW_DETAIL || view == VIEW_COVER) {
            view = VIEW_GRID;
        }
        rebuild();
    }
}

static bool supports(const cJSON *light, const char *feature)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(light, "supports"))
    {
        if (cJSON_IsString(item) && strcmp(item->valuestring, feature) == 0) {
            return true;
        }
    }
    return false;
}

void page_lights_set_room(const char *key, const cJSON *model)
{
    room_t *room = NULL;
    for (int i = 0; i < room_count; i++) {
        if (strcmp(rooms[i].key, key) == 0) {
            room = &rooms[i];
        }
    }
    if (room == NULL && !rooms_listed && room_count < MAX_ROOMS) {
        /* State can arrive before the panel's room list; keep it until the
         * list says which rooms this panel offers. */
        room = &rooms[room_count++];
        memset(room, 0, sizeof(*room));
        snprintf(room->key, sizeof(room->key), "%s", key);
    }
    if (room == NULL) {
        return;
    }
    room->light_count = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "lights"))
    {
        if (room->light_count >= MAX_LIGHTS) {
            break;
        }
        light_t *light = &room->lights[room->light_count++];
        memset(light, 0, sizeof(*light));
        copy_string(light->key, sizeof(light->key), entry, "key");
        copy_string(light->name, sizeof(light->name), entry, "name");
        light->available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "available"));
        light->on = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "on"));
        light->can_dim = supports(entry, "brightness");
        light->can_temp = supports(entry, "color_temp");
        light->can_color = supports(entry, "color");
        light->brightness = int_or(entry, "brightness", 0);
        light->color_temp = int_or(entry, "color_temp", 0);
        light->min_temp = int_or(entry, "min_temp", 0);
        light->max_temp = int_or(entry, "max_temp", 0);
        const cJSON *hs = cJSON_GetObjectItemCaseSensitive(entry, "hs");
        if (cJSON_IsArray(hs) && cJSON_GetArraySize(hs) == 2) {
            light->has_hs = true;
            light->hue = (int)cJSON_GetArrayItem(hs, 0)->valuedouble;
            light->saturation = (int)cJSON_GetArrayItem(hs, 1)->valuedouble;
        }
    }
    room->scene_count = 0;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "scenes"))
    {
        if (room->scene_count >= MAX_SCENES) {
            break;
        }
        scene_t *scene = &room->scenes[room->scene_count++];
        copy_string(scene->key, sizeof(scene->key), entry, "key");
        copy_string(scene->name, sizeof(scene->name), entry, "name");
    }
    room->cover_count = 0;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "covers"))
    {
        if (room->cover_count >= MAX_COVERS) {
            break;
        }
        cover_t *cover = &room->covers[room->cover_count++];
        memset(cover, 0, sizeof(*cover));
        copy_string(cover->key, sizeof(cover->key), entry, "key");
        copy_string(cover->name, sizeof(cover->name), entry, "name");
        cover->available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(entry, "available"));
        char state[12];
        copy_string(state, sizeof(state), entry, "state");
        cover->state = strcmp(state, "closed") == 0    ? COVER_CLOSED
                       : strcmp(state, "opening") == 0 ? COVER_OPENING
                       : strcmp(state, "closing") == 0 ? COVER_CLOSING
                                                       : COVER_OPEN;
        cover->can_position = supports(entry, "position");
        cover->can_stop = supports(entry, "stop");
        cover->can_tilt = supports(entry, "tilt");
        cover->position = int_or(entry, "position", -1);
        cover->tilt = int_or(entry, "tilt", -1);
    }
    /* Leave the screen alone while a slider is being dragged. */
    if (root != NULL && !dragging && (room == current() || view == VIEW_ROOMS)) {
        rebuild();
    }
}

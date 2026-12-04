#include "widgets.h"

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, color, 0);
    return obj;
}

lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    return obj;
}

lv_obj_t *ui_button(lv_obj_t *parent, const char *text, const lv_font_t *font, int width,
                    int height, lv_color_t color, lv_event_cb_t handler, intptr_t data)
{
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_radius(obj, height / 2, 0);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, handler, LV_EVENT_CLICKED, (void *)data);
    lv_obj_center(ui_label(obj, text, font, UI_COLOR_TEXT));
    return obj;
}

lv_obj_t *ui_list(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *list = lv_obj_create(parent);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, x, y);
    lv_obj_set_size(list, width, height);
    lv_obj_set_style_bg_color(list, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(list, 16, 0);
    lv_obj_set_style_clip_corner(list, true, 0);
    lv_obj_set_style_pad_all(list, 8, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    return list;
}

lv_obj_t *ui_list_row(lv_obj_t *list, const char *symbol, const char *text, lv_color_t color,
                      lv_event_cb_t handler, intptr_t data)
{
    lv_obj_t *row = lv_button_create(list);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 56);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(row, UI_COLOR_BG, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_radius(row, 10, 0);
    lv_obj_set_style_pad_hor(row, 16, 0);
    lv_obj_add_event_cb(row, handler, LV_EVENT_CLICKED, (void *)data);

    lv_obj_align(ui_label(row, symbol, &lv_font_montserrat_20, UI_COLOR_MUTED), LV_ALIGN_LEFT_MID,
                 0, 0);
    lv_obj_t *name = ui_label(row, text, &lv_font_montserrat_20, color);
    lv_obj_set_width(name, lv_pct(88));
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 44, 0);
    return row;
}

/* Small building blocks shared by pages. */
#ifndef PANEL_WIDGETS_H
#define PANEL_WIDGETS_H

#include "ui.h"

/* A label with a font and colour. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color);

/* An invisible, non-scrolling container. */
lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int width, int height);

/* A pill-shaped button with centred text; data is passed to the handler. */
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, const lv_font_t *font, int width,
                    int height, lv_color_t color, lv_event_cb_t handler, intptr_t data);

/* A scrolling list card, and a row in it with a symbol and a name. */
lv_obj_t *ui_list(lv_obj_t *parent, int x, int y, int width, int height);
lv_obj_t *ui_list_row(lv_obj_t *list, const char *symbol, const char *text, lv_color_t color,
                      lv_event_cb_t handler, intptr_t data);

#endif /* PANEL_WIDGETS_H */

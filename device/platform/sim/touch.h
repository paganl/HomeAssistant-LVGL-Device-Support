/* Touch read straight from a Linux input device. */
#ifndef PANEL_TOUCH_H
#define PANEL_TOUCH_H

#include <stdbool.h>

#include "lvgl.h"

/* Read touch from the named device, or with "auto" from the first
 * touchscreen found. Returns false when there is none to read. */
bool touch_init(lv_display_t *display, const char *choice);

#endif /* PANEL_TOUCH_H */

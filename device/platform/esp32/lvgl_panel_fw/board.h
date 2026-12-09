/* Guition JC3248W535: 3.5 inch 320 x 480 IPS, AXS15231B over quad SPI, with
 * the touch controller in the same chip on I2C. */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stddef.h>

#include "lvgl.h"

#define BOARD_NAME "jc3248w535"
#define BOARD_WIDTH 320
#define BOARD_HEIGHT 480

#define BOARD_LCD_CS 45
#define BOARD_LCD_CLK 47
#define BOARD_LCD_D0 21
#define BOARD_LCD_D1 48
#define BOARD_LCD_D2 40
#define BOARD_LCD_D3 39
#define BOARD_LCD_HZ (40 * 1000 * 1000)
#define BOARD_BACKLIGHT 1

#define BOARD_TOUCH_SDA 4
#define BOARD_TOUCH_SCL 8
#define BOARD_TOUCH_ADDRESS 0x3B

/* display.c */
lv_display_t *display_init(void);
void display_set_backlight(int percent); /* 0 off, 1 to 100 */

/* touch.c */
void touch_init(lv_display_t *display);

/* net.c: the MQTT connection. net_start only notes the settings; the
 * client connects once net_network_up has been called. net_poll hands what
 * arrived to the core and must be called from the UI task. */
void net_start(const char *client_id, const char *uri, const char *user, const char *password);
void net_network_up(void);
void net_poll(void);
void net_publish(const char *topic, const char *payload, int qos, bool retain);
void net_subscribe(const char *filter, int qos);

#endif /* BOARD_H */

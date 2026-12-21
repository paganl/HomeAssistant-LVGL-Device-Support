/* Updates on a Raspberry Pi: hands the hub's request to the updater service
 * and passes the updater's verdict back. See platform/pi/lvgl-panel-update. */
#ifndef SIM_UPDATE_H
#define SIM_UPDATE_H

/* dir is the updater's folder, /var/lib/lvgl-panel on a Pi. */
void update_init(const char *dir, const char *version);

/* Call regularly from the main loop. */
void update_poll(void);

#endif /* SIM_UPDATE_H */

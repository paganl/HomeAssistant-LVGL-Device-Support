/* The panel as a whole, for the firmware that hosts it. */
#ifndef PANEL_APP_H
#define PANEL_APP_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *mqtt_uri;      /* e.g. "mqtt://homeassistant.local:1883" */
    const char *mqtt_user;     /* NULL or "" for none */
    const char *mqtt_password; /* NULL or "" for none */
    const char *base_topic;    /* the hub's base topic, e.g. "lvgl" */
    int idle_seconds;          /* without touch before the idle screen; 0 never */
} panel_app_config_t;

/* Start the display, touch and UI in a task of their own, and return. The
 * struct and its strings must stay valid. */
void panel_app_start(const panel_app_config_t *config);

/* Tell the panel the network is up. It connects to the broker from then on. */
void panel_app_network_up(void);

#ifdef __cplusplus
}
#endif

#endif /* PANEL_APP_H */

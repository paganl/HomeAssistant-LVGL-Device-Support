/* The MQTT connection. Wi-Fi and the clock belong to the firmware that hosts
 * the panel (ESPHome), which says when the network is up.
 *
 * ESP-IDF delivers MQTT events on its own task, and LVGL may only be touched
 * from the UI task. So nothing here calls the core directly: events and
 * messages are put on a queue, and net_poll, called from the UI task, hands
 * them to the core.
 */
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "mqtt_client.h"

#include "board.h"
#include "panel.h"

static const char *TAG = "net";

typedef enum { EVENT_CONNECTED, EVENT_DISCONNECTED, EVENT_MESSAGE } event_kind_t;

typedef struct {
    event_kind_t kind;
    char *topic;   /* owned by the event, for a message */
    char *payload; /* owned by the event, for a message */
    size_t length;
} net_event_t;

static QueueHandle_t events;
static esp_mqtt_client_handle_t client;
static const char *mqtt_client_id, *mqtt_uri, *mqtt_user, *mqtt_password;
static volatile bool network_up;
static bool mqtt_started;

/* A message being put together: a large one arrives in several pieces. */
static char *partial_topic;
static char *partial_payload;

static void push(event_kind_t kind, char *topic, char *payload, size_t length)
{
    net_event_t event = {kind, topic, payload, length};
    if (xQueueSend(events, &event, pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full; dropped %s", topic != NULL ? topic : "a connection event");
        free(topic);
        free(payload);
    }
}

static void on_mqtt(void *user, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(user);
    LV_UNUSED(base);
    esp_mqtt_event_handle_t event = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        push(EVENT_CONNECTED, NULL, NULL, 0);
        break;
    case MQTT_EVENT_DISCONNECTED:
        push(EVENT_DISCONNECTED, NULL, NULL, 0);
        break;
    case MQTT_EVENT_DATA:
        if (event->current_data_offset == 0) {
            free(partial_topic);
            free(partial_payload);
            partial_topic = strndup(event->topic, (size_t)event->topic_len);
            partial_payload = malloc((size_t)event->total_data_len + 1);
        }
        if (partial_topic == NULL || partial_payload == NULL) {
            free(partial_topic);
            free(partial_payload);
            partial_topic = partial_payload = NULL;
            break;
        }
        memcpy(partial_payload + event->current_data_offset, event->data, (size_t)event->data_len);
        if (event->current_data_offset + event->data_len >= event->total_data_len) {
            partial_payload[event->total_data_len] = '\0';
            push(EVENT_MESSAGE, partial_topic, partial_payload, (size_t)event->total_data_len);
            partial_topic = partial_payload = NULL;
        }
        break;
    default:
        break;
    }
}

static void mqtt_start(void)
{
    const esp_mqtt_client_config_t config = {
        .broker.address.uri = mqtt_uri,
        .credentials.client_id = mqtt_client_id,
        .credentials.username = mqtt_user != NULL && mqtt_user[0] != '\0' ? mqtt_user : NULL,
        .credentials.authentication.password =
            mqtt_password != NULL && mqtt_password[0] != '\0' ? mqtt_password : NULL,
        .session.keepalive = 30,
        .session.last_will.topic = panel_status_topic(),
        .session.last_will.msg = PANEL_STATUS_OFFLINE,
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .buffer.size = 4096,
    };
    client = esp_mqtt_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "cannot create the MQTT client (check the broker address)");
        return;
    }
    esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_mqtt, NULL);
    esp_mqtt_client_start(client);
    ESP_LOGI(TAG, "connecting to %s as %s", mqtt_uri, mqtt_client_id);
}

void net_start(const char *client_id, const char *uri, const char *user, const char *password)
{
    mqtt_client_id = client_id;
    mqtt_uri = uri;
    mqtt_user = user;
    mqtt_password = password;
    events = xQueueCreate(64, sizeof(net_event_t));
}

void net_network_up(void)
{
    network_up = true;
}

void net_poll(void)
{
    /* The MQTT client reconnects by itself, so it is started once. */
    if (network_up && !mqtt_started && events != NULL) {
        mqtt_started = true;
        mqtt_start();
    }
    net_event_t event;
    while (events != NULL && xQueueReceive(events, &event, 0) == pdTRUE) {
        switch (event.kind) {
        case EVENT_CONNECTED:
            panel_on_connected();
            break;
        case EVENT_DISCONNECTED:
            panel_on_disconnected();
            break;
        case EVENT_MESSAGE:
            panel_on_message(event.topic, event.payload, event.length);
            free(event.topic);
            free(event.payload);
            break;
        }
    }
}

void net_publish(const char *topic, const char *payload, int qos, bool retain)
{
    if (client != NULL) {
        /* Queued, so a slow network never holds up the UI task. */
        esp_mqtt_client_enqueue(client, topic, payload, 0, qos, retain, true);
    }
}

void net_subscribe(const char *filter, int qos)
{
    if (client != NULL) {
        esp_mqtt_client_subscribe_single(client, filter, qos);
    }
}

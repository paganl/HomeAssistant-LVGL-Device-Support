/* Wi-Fi, the clock and the MQTT connection.
 *
 * ESP-IDF delivers network events on its own tasks, and LVGL may only be
 * touched from the UI task. So nothing here calls the core directly: events
 * and messages are put on a queue, and net_poll, called from the UI task,
 * hands them to the core.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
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
static const char *mqtt_client_id;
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
        .broker.address.uri = CONFIG_PANEL_MQTT_URI,
        .credentials.client_id = mqtt_client_id,
        .credentials.username = CONFIG_PANEL_MQTT_USER[0] != '\0' ? CONFIG_PANEL_MQTT_USER : NULL,
        .credentials.authentication.password =
            CONFIG_PANEL_MQTT_PASSWORD[0] != '\0' ? CONFIG_PANEL_MQTT_PASSWORD : NULL,
        .session.keepalive = 30,
        .session.last_will.topic = panel_status_topic(),
        .session.last_will.msg = PANEL_STATUS_OFFLINE,
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .buffer.size = 4096,
    };
    client = esp_mqtt_client_init(&config);
    esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_mqtt, NULL);
    esp_mqtt_client_start(client);
}

static void on_network(void *user, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(user);
    LV_UNUSED(data);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "Wi-Fi lost, reconnecting");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ESP_LOGI(TAG, "Wi-Fi connected");
        /* The MQTT client reconnects by itself, so it is started once. */
        if (!mqtt_started) {
            mqtt_started = true;
            mqtt_start();
        }
    }
}

void net_start(const char *client_id)
{
    mqtt_client_id = client_id;
    events = xQueueCreate(64, sizeof(net_event_t));

    setenv("TZ", CONFIG_PANEL_TZ, 1);
    tzset();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_network, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_network, NULL);

    wifi_config_t wifi = {0};
    strlcpy((char *)wifi.sta.ssid, CONFIG_PANEL_WIFI_SSID, sizeof(wifi.sta.ssid));
    strlcpy((char *)wifi.sta.password, CONFIG_PANEL_WIFI_PASSWORD, sizeof(wifi.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());

    /* The time comes from the network once it is up. */
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&sntp);
}

void net_poll(void)
{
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

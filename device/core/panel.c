/* Contract handling: topics, hello, config and state messages, commands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "i18n.h"
#include "panel.h"
#include "ui.h"

static const panel_info_t *info;
static const panel_transport_t *transport;
static char prefix[128];
static char shared_prefix[128];
static char status_topic[160];
static char config_rev[16];
static char *climate_cache;
static unsigned command_counter;
static bool connected;
static bool awaiting_ack;
static uint32_t sent_at;

static bool demo;

static uint32_t ack_timeout;
static char own_id[64];

static panel_update_t update_handler;
static void (*ready_handler)(void);
/* A failed update the hub has not been told about yet. */
static char update_failure[160];

/* Most intents are answered at once. Starting music is answered only when the
 * player has started, and a radio stream can take a while to connect. */
#define ACK_TIMEOUT_MS 5000
#define ACK_TIMEOUT_SLOW_MS 30000

static panel_link_t link;

static void check_ack(lv_timer_t *timer);
static void screen_changed(bool on);

static void topic(char *dest, size_t size, const char *suffix)
{
    snprintf(dest, size, "%s/%s", prefix, suffix);
}

void panel_init(const panel_info_t *panel_info, const panel_transport_t *panel_transport)
{
    info = panel_info;
    transport = panel_transport;
    snprintf(prefix, sizeof(prefix), "%s/panel/%s", info->base_topic, info->panel_id);
    snprintf(own_id, sizeof(own_id), "%s", info->panel_id);
    snprintf(shared_prefix, sizeof(shared_prefix), "%s/shared", info->base_topic);
    topic(status_topic, sizeof(status_topic), "status");
    ui_init(info->width, info->height);
    ui_set_screen_handler(screen_changed);
    lv_timer_create(check_ack, 1000, NULL);
}

const char *panel_id(void)
{
    return own_id;
}

const panel_info_t *panel_info(void)
{
    return info;
}

const panel_link_t *panel_link(void)
{
    return &link;
}

/* Tell the hub whether the screen is on. Retained, so that the hub knows it
 * after a restart of its own. */
static void screen_changed(bool on)
{
    if (connected) {
        char name[192];
        topic(name, sizeof(name), "screen");
        transport->publish(name, on ? "{\"on\":true}" : "{\"on\":false}", 1, true);
    }
}

const char *panel_status_topic(void)
{
    return status_topic;
}

void panel_on_connected(void)
{
    char name[192];
    char hello[448];
    char ota[80] = "";

    topic(name, sizeof(name), "config");
    transport->subscribe(name, 1);
    topic(name, sizeof(name), "state/#");
    transport->subscribe(name, 1);
    topic(name, sizeof(name), "ack");
    transport->subscribe(name, 1);
    topic(name, sizeof(name), "notify");
    transport->subscribe(name, 1);
    topic(name, sizeof(name), "search");
    transport->subscribe(name, 1);
    topic(name, sizeof(name), "screen/set");
    transport->subscribe(name, 1);
    if (update_handler != NULL) {
        topic(name, sizeof(name), "update");
        transport->subscribe(name, 1);
    }
    snprintf(name, sizeof(name), "%s/media/#", shared_prefix);
    transport->subscribe(name, 1);
    snprintf(name, sizeof(name), "%s/weather", shared_prefix);
    transport->subscribe(name, 1);
    snprintf(name, sizeof(name), "%s/lights/#", shared_prefix);
    transport->subscribe(name, 1);
    snprintf(name, sizeof(name), "%s/energy/#", shared_prefix);
    transport->subscribe(name, 1);
    snprintf(name, sizeof(name), "%s/winder/state", shared_prefix);
    transport->subscribe(name, 1);
    snprintf(name, sizeof(name), "%s/ev/state", shared_prefix);
    transport->subscribe(name, 1);

    transport->publish(status_topic, PANEL_STATUS_ONLINE, 1, true);

    char rev[24] = "null";
    if (config_rev[0] != '\0') {
        snprintf(rev, sizeof(rev), "\"%s\"", config_rev);
    }
    if (info->ota != NULL && update_handler != NULL) {
        snprintf(ota, sizeof(ota), ",\"ota\":\"%s\"", info->ota);
    }
    snprintf(hello, sizeof(hello),
             "{\"contract\":%d,\"hw\":\"%s\",\"fw\":\"%s\",\"screen\":[%d,%d],"
             "\"pages\":[\"climate\",\"music\",\"lights\",\"energy\",\"ev\",\"winder\"],"
             "\"languages\":[" I18N_LANGUAGES_JSON "],\"config_rev\":%s%s}",
             PANEL_CONTRACT_VERSION, info->hardware, info->firmware, info->width, info->height,
             rev, ota);
    topic(name, sizeof(name), "hello");
    transport->publish(name, hello, 1, false);
    if (update_failure[0] != '\0') {
        topic(name, sizeof(name), "update_state");
        transport->publish(name, update_failure, 1, false);
        update_failure[0] = '\0';
    }
    if (link.since != 0) {
        link.reconnects++;
    }
    link.connected = connected = true;
    link.since = info_uptime();
    screen_changed(!ui_is_asleep());
    ui_set_connected(true);
}

void panel_on_disconnected(void)
{
    link.connected = connected = false;
    awaiting_ack = false;
    ui_set_connected(false);
}

static void apply_climate(const char *payload, size_t len)
{
    cJSON *model = cJSON_ParseWithLength(payload, len);
    if (model != NULL) {
        ui_set_state("climate", model);
        cJSON_Delete(model);
    }
}

void panel_set_update_handler(panel_update_t handler)
{
    update_handler = handler;
}

void panel_set_ready_handler(void (*handler)(void))
{
    ready_handler = handler;
}

/* Only these characters, and at least one: what a version, an address and a
 * checksum are made of, and nothing a shell or a JSON string could trip on. */
static bool made_of(const char *text, const char *allowed, size_t max)
{
    size_t length = strlen(text);
    return length > 0 && length <= max && strspn(text, allowed) == length;
}

#define VERSION_CHARS "0123456789abcdefghijklmnopqrstuvwxyz.-"
#define WORD_CHARS "abcdefghijklmnopqrstuvwxyz_"

void panel_report_update_failure(const char *version, const char *error)
{
    if (!made_of(version, VERSION_CHARS, 32) || !made_of(error, WORD_CHARS, 32)) {
        return;
    }
    snprintf(update_failure, sizeof(update_failure),
             "{\"state\":\"failed\",\"version\":\"%s\",\"error\":\"%s\"}", version, error);
    if (connected) {
        char name[192];
        topic(name, sizeof(name), "update_state");
        transport->publish(name, update_failure, 1, false);
        update_failure[0] = '\0';
    }
}

static void handle_update(const cJSON *request)
{
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(request, "version");
    const cJSON *url = cJSON_GetObjectItemCaseSensitive(request, "url");
    const cJSON *sha256 = cJSON_GetObjectItemCaseSensitive(request, "sha256");
    if (update_handler == NULL || !cJSON_IsString(version) || !cJSON_IsString(url) ||
        !cJSON_IsString(sha256) || !made_of(version->valuestring, VERSION_CHARS, 32)) {
        return;
    }
    if (strcmp(version->valuestring, info->firmware) == 0) {
        return;
    }
    if (strncmp(url->valuestring, "https://", 8) != 0 ||
        !made_of(url->valuestring,
                 "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789./:_-", 400) ||
        strlen(sha256->valuestring) != 64 ||
        !made_of(sha256->valuestring, "0123456789abcdef", 64) ||
        !update_handler(version->valuestring, url->valuestring, sha256->valuestring)) {
        panel_report_update_failure(version->valuestring, "request");
        return;
    }
    ui_toast(tr(STR_UPDATING), false);
}

static void handle_config(const cJSON *config)
{
    if (cJSON_GetObjectItemCaseSensitive(config, "error") != NULL) {
        config_rev[0] = '\0';
        ui_show_message(tr(STR_UPDATE_REQUIRED));
        return;
    }
    if (ready_handler != NULL) {
        ready_handler();
    }
    const cJSON *called = cJSON_GetObjectItemCaseSensitive(config, "name");
    snprintf(link.name, sizeof(link.name), "%s", cJSON_IsString(called) ? called->valuestring : "");
    const cJSON *hub = cJSON_GetObjectItemCaseSensitive(config, "hub_version");
    snprintf(link.hub_version, sizeof(link.hub_version), "%s",
             cJSON_IsString(hub) ? hub->valuestring : "");
    const cJSON *rev = cJSON_GetObjectItemCaseSensitive(config, "rev");
    if (cJSON_IsString(rev) && strcmp(rev->valuestring, config_rev) == 0) {
        return;
    }
    const cJSON *language = cJSON_GetObjectItemCaseSensitive(config, "language");
    i18n_set_language(cJSON_IsString(language) ? language->valuestring : NULL);
    ui_set_pages(cJSON_GetObjectItemCaseSensitive(config, "pages"));
    weather_refresh();
    ui_set_connected(true);
    snprintf(config_rev, sizeof(config_rev), "%s", cJSON_IsString(rev) ? rev->valuestring : "");
    if (climate_cache != NULL) {
        apply_climate(climate_cache, strlen(climate_cache));
    }
}

static void handle_shared(const char *suffix, const char *payload, size_t len)
{
    if (strcmp(suffix, "weather") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            weather_set(model);
            cJSON_Delete(model);
        }
        return;
    }
    if (strcmp(suffix, "winder/state") == 0 || strcmp(suffix, "ev/state") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            if (suffix[0] == 'e') {
                page_car_set(model);
            } else {
                page_winder_set(model);
            }
            cJSON_Delete(model);
        }
        return;
    }
    if (strcmp(suffix, "energy/today") == 0 || strcmp(suffix, "energy/live") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            if (strcmp(suffix, "energy/today") == 0) {
                page_energy_set_today(model);
            } else {
                page_energy_set_live(model);
            }
            cJSON_Delete(model);
        }
        return;
    }
    /* media/library, media/<player key>/state or lights/<room key>/state */
    bool media = strncmp(suffix, "media/", 6) == 0;
    bool lights = strncmp(suffix, "lights/", 7) == 0;
    if (!media && !lights) {
        return;
    }
    const char *rest = suffix + (media ? 6 : 7);
    cJSON *model = cJSON_ParseWithLength(payload, len);
    if (model == NULL) {
        return;
    }
    const char *slash = strchr(rest, '/');
    if (media && strcmp(rest, "library") == 0) {
        page_music_set_library(model);
    } else if (slash != NULL && strcmp(slash, "/state") == 0 && slash - rest < 12) {
        char key[12];
        snprintf(key, sizeof(key), "%.*s", (int)(slash - rest), rest);
        if (media) {
            page_music_set_player(key, model);
        } else {
            page_lights_set_room(key, model);
        }
    }
    cJSON_Delete(model);
}

/* Tell the user what a tap did, or why it did not work. */
static void handle_ack(const cJSON *ack)
{
    awaiting_ack = false;
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(ack, "message");
    const char *message = cJSON_IsString(text) ? text->valuestring : NULL;
    if (!cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(ack, "ok"))) {
        if (message != NULL) {
            char line[96];
            snprintf(line, sizeof(line), LV_SYMBOL_PLAY "  %s", message);
            ui_toast(line, false);
        }
        return;
    }
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(ack, "error");
    const char *error = cJSON_IsString(code) ? code->valuestring : "";
    if (strcmp(error, "failed") == 0) {
        ui_toast(message != NULL ? message : tr(STR_ERR_FAILED), true);
    } else if (strcmp(error, "unknown_item") == 0) {
        ui_toast(tr(STR_ERR_UNKNOWN_ITEM), true);
    } else if (strcmp(error, "unavailable") == 0) {
        ui_toast(tr(STR_ERR_UNAVAILABLE), true);
    } else if (strcmp(error, "unsupported") == 0) {
        ui_toast(tr(STR_ERR_CANNOT_GROUP), true);
    } else if (strcmp(error, "not_configured") == 0) {
        ui_toast(tr(STR_ERR_NOT_CONFIGURED), true);
    } else {
        ui_toast(tr(STR_ERR_REFUSED), true);
    }
    /* Undo what was shown in advance: go back to the last confirmed state. */
    if (climate_cache != NULL) {
        apply_climate(climate_cache, strlen(climate_cache));
    }
    page_music_refresh();
}

static void check_ack(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (awaiting_ack && lv_tick_elaps(sent_at) > ack_timeout) {
        awaiting_ack = false;
        ui_toast(tr(STR_ERR_NO_RESPONSE), true);
    }
}

void panel_on_message(const char *name, const char *payload, size_t len)
{
    size_t shared_len = strlen(shared_prefix);
    if (len > 0 && strncmp(name, shared_prefix, shared_len) == 0 && name[shared_len] == '/') {
        /* For the information screen: what kind of data this is, from the
         * first part of the topic ("media" is the music page's). */
        char kind[16];
        snprintf(kind, sizeof(kind), "%.*s", (int)strcspn(name + shared_len + 1, "/"),
                 name + shared_len + 1);
        info_note(strcmp(kind, "media") == 0 ? "music" : kind);
        link.last_message = info_uptime();
        handle_shared(name + shared_len + 1, payload, len);
        return;
    }
    size_t prefix_len = strlen(prefix);
    if (strncmp(name, prefix, prefix_len) != 0 || name[prefix_len] != '/' || len == 0) {
        return;
    }
    const char *suffix = name + prefix_len + 1;
    link.last_message = info_uptime();
    if (strncmp(suffix, "state/", 6) == 0) {
        info_note(suffix + 6);
    }

    if (strcmp(suffix, "config") == 0) {
        cJSON *config = cJSON_ParseWithLength(payload, len);
        if (config != NULL) {
            handle_config(config);
            cJSON_Delete(config);
        }
    } else if (strcmp(suffix, "state/climate") == 0) {
        free(climate_cache);
        climate_cache = malloc(len + 1);
        if (climate_cache != NULL) {
            memcpy(climate_cache, payload, len);
            climate_cache[len] = '\0';
        }
        apply_climate(payload, len);
    } else if (strcmp(suffix, "state/display") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            const cJSON *idle = cJSON_GetObjectItemCaseSensitive(model, "idle_after_s");
            const cJSON *sleep = cJSON_GetObjectItemCaseSensitive(model, "sleep_after_s");
            const cJSON *level = cJSON_GetObjectItemCaseSensitive(model, "brightness");
            if (cJSON_IsNumber(idle)) {
                ui_set_idle_timeout(idle->valueint);
            }
            if (cJSON_IsNumber(sleep)) {
                ui_set_sleep_timeout(sleep->valueint);
            }
            if (cJSON_IsNumber(level)) {
                ui_set_brightness(level->valueint);
            }
            ui_set_night(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "night")));
            /* Which idle screen, and whether the brightness was set from
             * Home Assistant. A hub that says neither leaves both as they
             * were: by the time of day. */
            const cJSON *saver = cJSON_GetObjectItemCaseSensitive(model, "saver");
            if (cJSON_IsString(saver)) {
                ui_set_saver(strcmp(saver->valuestring, "clock") == 0  ? UI_SAVER_CLOCK
                             : strcmp(saver->valuestring, "ring") == 0 ? UI_SAVER_RING
                             : strcmp(saver->valuestring, "none") == 0 ? UI_SAVER_NONE
                                                                       : UI_SAVER_AUTO);
            }
            ui_set_brightness_automatic(
                !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(model, "auto")));
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "state/lights") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            page_lights_set_rooms(model);
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "state/music") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            page_music_set_players(model);
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "search") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            page_music_set_search(model);
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "notify") == 0) {
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            notify_show(model);
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "screen/set") == 0) {
        /* Home Assistant turns the screen off or on. A touch wakes it. */
        cJSON *model = cJSON_ParseWithLength(payload, len);
        if (model != NULL) {
            const cJSON *on = cJSON_GetObjectItemCaseSensitive(model, "on");
            if (cJSON_IsFalse(on)) {
                info_show(false);
                ui_sleep();
            } else if (cJSON_IsTrue(on)) {
                ui_wake();
            }
            cJSON_Delete(model);
        }
    } else if (strcmp(suffix, "update") == 0) {
        cJSON *request = cJSON_ParseWithLength(payload, len);
        if (request != NULL) {
            handle_update(request);
            cJSON_Delete(request);
        }
    } else if (strcmp(suffix, "ack") == 0) {
        cJSON *ack = cJSON_ParseWithLength(payload, len);
        if (ack != NULL) {
            handle_ack(ack);
            cJSON_Delete(ack);
        }
    }
}

void panel_send_command(const char *page, const char *action, const char *key,
                        const char *value_json)
{
    char name[192];
    char payload[256];
    if (!connected) {
        ui_toast(tr(STR_ERR_OFFLINE), true);
        return;
    }
    /* Sample data has no hub behind it, so there is no reply to wait for. */
    awaiting_ack = !demo;
    sent_at = lv_tick_get();
    ack_timeout = strcmp(page, "music") == 0 ? ACK_TIMEOUT_SLOW_MS : ACK_TIMEOUT_MS;
    snprintf(payload, sizeof(payload),
             "{\"id\":\"c%u\",\"page\":\"%s\",\"action\":\"%s\",\"key\":\"%s\",\"value\":%s}",
             ++command_counter, page, action, key, value_json);
    topic(name, sizeof(name), "cmd");
    transport->publish(name, payload, 1, false);
}

/* Used by the demo data to go through the normal message path. */
void panel_inject(const char *suffix, const char *payload)
{
    demo = true;
    char name[192];
    topic(name, sizeof(name), suffix);
    panel_on_message(name, payload, strlen(payload));
}

void panel_inject_shared(const char *suffix, const char *payload)
{
    char name[192];
    snprintf(name, sizeof(name), "%s/%s", shared_prefix, suffix);
    panel_on_message(name, payload, strlen(payload));
}

/* The music page: pick a player, pick something to play, see what is playing. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/misc/cache/instance/lv_image_cache.h"

#include "i18n.h"
#include "icons.h"
#include "panel.h"
#include "ui.h"

#define MAX_PLAYERS 8
#define MAX_ITEMS 200
#define EQ_BARS 14
#define EQ_MAX 150
#define EQ_REST 10

#define MAX_JOINABLE 24

typedef enum { VIEW_NOW, VIEW_BROWSE, VIEW_PLAYERS, VIEW_SEARCH, VIEW_GROUP } view_t;
typedef enum { TAB_FAVOURITES, TAB_PLAYLISTS, TAB_RADIO, TAB_AUDIOBOOKS, TAB_COUNT } tab_t;
typedef enum { PLAY_IDLE, PLAY_PAUSED, PLAY_PLAYING } play_state_t;

typedef struct {
    char key[12];
    char name[48];
    bool available;
    play_state_t state;
    char title[96];
    char artist[64];
    char album[64];
    double duration;
    double position;
    double position_at;
    int volume;
    bool muted;
    char image[320]; /* where the cover can be fetched from; empty if none */
    bool can_group;  /* it can play in step with other players */
    char group[MAX_PLAYERS][12]; /* the keys of those it plays in step with */
    int group_count;
    char leader[12]; /* the key of the player that leads its group, if another does */
    /* The keys of the players the hub says can be added to its group. They
     * may name players this panel does not offer. */
    char joinable[MAX_JOINABLE][12];
    int joinable_count;
    bool joinable_known; /* false with an older hub, which does not say */
} player_t;

typedef struct {
    char key[12];
    char name[64];
    char kind[12];
} item_t;

static const char *const TAB_NAMES[TAB_COUNT] = {"favourites", "playlists", "radio",
                                                 "audiobooks"};
static const str_id_t TAB_TITLES[TAB_COUNT] = {STR_FAVOURITES, STR_PLAYLISTS, STR_RADIO,
                                               STR_AUDIOBOOKS};

static player_t players[MAX_PLAYERS];
static int player_count;
static bool players_listed;
static int selected;
static bool followed; /* the player on show was chosen by following the music */
static char pending_key[12]; /* a player being added to or taken out of the group */
static lv_timer_t *pending_timer; /* gives up waiting for the group to change */
#define PENDING_TIMEOUT_MS 8000
static item_t items[TAB_COUNT][MAX_ITEMS];
static int item_count[TAB_COUNT];

static lv_obj_t *root;
static view_t view;
static tab_t tab;
static bool rebuild_queued;
static lv_timer_t *eq_timer;
static lv_timer_t *progress_timer;

/* Widgets of the now-playing view, NULL in the other views. */
static lv_obj_t *eq_bars[EQ_BARS];
static int eq_max = EQ_MAX;

/* Album art: one cover at a time, the one for the player on show. */
static panel_art_fetch_t art_fetch;
static uint8_t art_pixels[PANEL_ART_SIZE * PANEL_ART_SIZE * 3];
/* The cover as the backdrop of the page: see backdrop_make. */
static uint8_t *backdrop_pixels;
static int backdrop_width, backdrop_height;
static char backdrop_of[320]; /* the address the backdrop was made from */
static lv_image_dsc_t backdrop_image;
static char art_have[320];   /* the address art_pixels came from */
static char art_asked[320];  /* the address last asked for */
static lv_obj_t *title_label, *artist_label, *album_label;
static lv_obj_t *progress_bar, *elapsed_label, *duration_label;
static lv_obj_t *play_icon, *mute_icon, *volume_slider;
static lv_obj_t *play_button, *volume_label, *spinner, *disc_icon;
static lv_obj_t *paused_badge;

#define COLOR_VIOLET lv_color_hex(0xa56bff)
#define COLOR_PINK lv_color_hex(0xff5c9a)

static player_t *current(void)
{
    return player_count > 0 ? &players[selected] : NULL;
}

static void copy_string(char *dest, size_t size, const cJSON *object, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    snprintf(dest, size, "%s", cJSON_IsString(item) ? item->valuestring : "");
}

static double number_or(const cJSON *object, const char *name, double fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valuedouble : fallback;
}

static void format_time(char *dest, size_t size, double seconds)
{
    int total = seconds > 0 ? (int)seconds : 0;
    snprintf(dest, size, "%d:%02d", total / 60, total % 60);
}

static double elapsed_now(const player_t *player)
{
    double elapsed = player->position;
    if (player->state == PLAY_PLAYING && player->position_at > 0) {
        elapsed += difftime(time(NULL), (time_t)player->position_at);
    }
    if (player->duration > 0 && elapsed > player->duration) {
        elapsed = player->duration;
    }
    return elapsed > 0 ? elapsed : 0;
}

/* ---- Rebuilding -------------------------------------------------------- */

static void rebuild(void);
static int group_size(const player_t *player);
static void result_clicked(lv_event_t *event);

static void rebuild_async(void *unused)
{
    LV_UNUSED(unused);
    rebuild_queued = false;
    if (root != NULL) {
        rebuild();
    }
}

/* Views are rebuilt outside the event that asked for it, because rebuilding
 * deletes the widget that is still handling that event. */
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
    queue_rebuild();
}

/* ---- Shared widgets ---------------------------------------------------- */

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       lv_color_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, color, 0);
    return obj;
}

static lv_obj_t *line_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int x,
                            int y, int width)
{
    lv_obj_t *obj = label(parent, "", font, color);
    lv_obj_set_width(obj, width);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(obj, x, y);
    return obj;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, const lv_font_t *font, int width,
                        int height, lv_color_t color, lv_event_cb_t handler, intptr_t data)
{
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_size(obj, width, height);
    lv_obj_set_style_radius(obj, height / 2, 0);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, handler, LV_EVENT_CLICKED, (void *)data);
    lv_obj_t *text_label = label(obj, text, font, UI_COLOR_TEXT);
    lv_obj_center(text_label);
    return obj;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, height);
    return obj;
}

/* ---- Now playing ------------------------------------------------------- */

static void refresh_now(void)
{
    const player_t *player = current();
    if (view != VIEW_NOW || player == NULL || title_label == NULL) {
        return;
    }
    bool has_track = player->available && player->title[0] != '\0';
    bool active = player->available && player->state != PLAY_IDLE;
    /* Something can be playing without a title, a radio stream for one. */
    lv_label_set_text(title_label,
                      has_track ? player->title
                                : tr(!player->available ? STR_UNAVAILABLE
                                     : active           ? STR_PLAYING
                                                        : STR_NOTHING_PLAYING));
    bool playing = player->available && player->state == PLAY_PLAYING;
    /* Paused must not look like playing: the title greys out and a badge
     * says so, where the equaliser has come to rest. */
    bool paused = player->available && player->state == PLAY_PAUSED;
    lv_obj_set_style_text_color(
        title_label, (has_track || active) && !paused ? UI_COLOR_TEXT : UI_COLOR_MUTED, 0);
    if (paused_badge != NULL) {
        lv_obj_set_hidden(paused_badge, !paused);
    }
    lv_obj_set_style_bg_color(progress_bar, paused ? UI_COLOR_MUTED : UI_COLOR_ACCENT,
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(progress_bar, paused ? UI_COLOR_MUTED : COLOR_VIOLET,
                                   LV_PART_INDICATOR);
    lv_obj_set_style_outline_opa(play_button, playing ? LV_OPA_30 : LV_OPA_TRANSP, 0);
    if (spinner != NULL) {
        /* There is no disc while a cover is showing. */
        lv_obj_set_style_arc_opa(spinner, playing ? LV_OPA_COVER : LV_OPA_TRANSP,
                                 LV_PART_INDICATOR);
        lv_obj_set_style_text_color(disc_icon, active ? UI_COLOR_TEXT : UI_COLOR_MUTED, 0);
    }
    lv_label_set_text_fmt(volume_label, "%d%%", player->volume);
    lv_label_set_text(artist_label, has_track ? player->artist : "");
    lv_label_set_text(album_label, has_track ? player->album : "");
    lv_label_set_text(play_icon, player->state == PLAY_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_label_set_text(mute_icon, player->muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    if (!lv_obj_has_state(volume_slider, LV_STATE_PRESSED)) {
        lv_slider_set_value(volume_slider, player->volume, LV_ANIM_OFF);
    }

    char text[16];
    double elapsed = elapsed_now(player);
    lv_bar_set_range(progress_bar, 0, player->duration > 0 ? (int)player->duration : 1);
    lv_bar_set_value(progress_bar, (int)elapsed, LV_ANIM_OFF);
    format_time(text, sizeof(text), elapsed);
    /* A stream has no length, so there is no position to show. */
    lv_label_set_text(elapsed_label, has_track && player->duration > 0 ? text : "");
    lv_obj_set_hidden(progress_bar, player->duration <= 0);
    format_time(text, sizeof(text), player->duration);
    lv_label_set_text(duration_label, has_track && player->duration > 0 ? text : "");
}

static void transport_clicked(lv_event_t *event)
{
    static const char *const ACTIONS[] = {"previous", "toggle", "next"};
    player_t *player = current();
    if (player == NULL || !player->available) {
        return;
    }
    const char *action = ACTIONS[(intptr_t)lv_event_get_user_data(event)];
    if (strcmp(action, "toggle") == 0) {
        bool playing = player->state == PLAY_PLAYING;
        action = playing ? "pause" : "play";
        /* Show the change at once; the next state message confirms it. */
        player->position = elapsed_now(player);
        player->position_at = (double)time(NULL);
        player->state = playing ? PLAY_PAUSED : PLAY_PLAYING;
        refresh_now();
    }
    followed = false; /* worked from this panel: it is this panel's player now */
    panel_send_command("music", action, player->key, "null");
}

static void mute_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    player_t *player = current();
    if (player == NULL || !player->available) {
        return;
    }
    player->muted = !player->muted;
    refresh_now();
    followed = false; /* worked from this panel: it is this panel's player now */
    panel_send_command("music", "mute", player->key, player->muted ? "true" : "false");
}

static void volume_released(lv_event_t *event)
{
    player_t *player = current();
    if (player == NULL || !player->available) {
        return;
    }
    player->volume = lv_slider_get_value(lv_event_get_target_obj(event));
    char value[8];
    snprintf(value, sizeof(value), "%d", player->volume);
    followed = false; /* worked from this panel: it is this panel's player now */
    panel_send_command("music", "set_volume", player->key, value);
}

static void open_view(lv_event_t *event)
{
    show_view((view_t)(intptr_t)lv_event_get_user_data(event));
}

void panel_set_art_fetcher(panel_art_fetch_t fetch)
{
    art_fetch = fetch;
}

/* Whether the cover for this player is in hand. If it is not, and has not
 * been asked for yet, ask for it. */
static bool art_shown(const player_t *player)
{
    if (art_fetch == NULL || !player->available || player->state == PLAY_IDLE ||
        player->image[0] == '\0') {
        return false;
    }
    if (strcmp(player->image, art_have) == 0) {
        return true;
    }
    if (strcmp(player->image, art_asked) != 0) {
        snprintf(art_asked, sizeof(art_asked), "%s", player->image);
        art_fetch(player->image, PANEL_ART_SIZE);
    }
    return false;
}

void panel_art_ready(const char *url, const uint8_t *rgb, int size)
{
    /* An answer for a cover that is no longer wanted is dropped. */
    if (strcmp(url, art_asked) != 0) {
        return;
    }
    if (rgb == NULL || size != PANEL_ART_SIZE) {
        /* It could not be had. Keep the disc, and do not ask again for the
         * same address. */
        return;
    }
    /* LVGL keeps a pixel as blue, green, red. */
    for (int i = 0; i < PANEL_ART_SIZE * PANEL_ART_SIZE; i++) {
        art_pixels[3 * i] = rgb[3 * i + 2];
        art_pixels[3 * i + 1] = rgb[3 * i + 1];
        art_pixels[3 * i + 2] = rgb[3 * i];
    }
    snprintf(art_have, sizeof(art_have), "%s", url);
    const player_t *player = current();
    if (root != NULL && view == VIEW_NOW && player != NULL &&
        strcmp(player->image, art_have) == 0) {
        queue_rebuild();
    }
}

/* One pixel of a square picture of side `size`, between its samples. */
static void sample(const uint8_t *pixels, int size, float x, float y, float out[3])
{
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    int x0 = (int)x, y0 = (int)y;
    if (x0 > size - 2) {
        x0 = size - 2;
        x = (float)(size - 1);
    }
    if (y0 > size - 2) {
        y0 = size - 2;
        y = (float)(size - 1);
    }
    float fx = x - (float)x0, fy = y - (float)y0;
    const uint8_t *a = pixels + 3 * (y0 * size + x0), *b = a + 3 * size;
    for (int c = 0; c < 3; c++) {
        float top = (float)a[c] + ((float)a[3 + c] - (float)a[c]) * fx;
        float bottom = (float)b[c] + ((float)b[3 + c] - (float)b[c]) * fx;
        out[c] = top + (bottom - top) * fy;
    }
}

/* Make the backdrop of the page from the cover in hand: the cover itself on
 * the left, as tall as the page, dissolving to the right into a faint and
 * blurred copy of itself that fills the page. So the picture has no edge,
 * and the text beside it stands on a dark ground. */
#define WASH_SIZE (PANEL_ART_SIZE / 8)
static bool backdrop_make(int width, int height)
{
    if (backdrop_pixels != NULL && backdrop_width == width && backdrop_height == height &&
        strcmp(backdrop_of, art_have) == 0) {
        return true;
    }
    if (backdrop_pixels == NULL || backdrop_width != width || backdrop_height != height) {
        free(backdrop_pixels);
        backdrop_pixels = malloc((size_t)width * height * 3);
        if (backdrop_pixels == NULL) {
            return false;
        }
        backdrop_width = width;
        backdrop_height = height;
    }

    /* The blurred copy: the cover at an eighth of its size, smoothed. */
    static uint8_t wash[WASH_SIZE * WASH_SIZE * 3], scratch[WASH_SIZE * WASH_SIZE * 3];
    for (int y = 0; y < WASH_SIZE; y++) {
        for (int x = 0; x < WASH_SIZE; x++) {
            int sum[3] = {0, 0, 0};
            for (int j = 0; j < 8; j++) {
                const uint8_t *row = art_pixels + 3 * ((y * 8 + j) * PANEL_ART_SIZE + x * 8);
                for (int i = 0; i < 8 * 3; i++) {
                    sum[i % 3] += row[i];
                }
            }
            for (int c = 0; c < 3; c++) {
                wash[3 * (y * WASH_SIZE + x) + c] = (uint8_t)(sum[c] / 64);
            }
        }
    }
    for (int pass = 0; pass < 4; pass++) {
        /* Across on even passes, down on odd ones. */
        int step = pass % 2 == 0 ? 1 : WASH_SIZE;
        const uint8_t *from = pass % 2 == 0 ? wash : scratch;
        uint8_t *to = pass % 2 == 0 ? scratch : wash;
        for (int y = 0; y < WASH_SIZE; y++) {
            for (int x = 0; x < WASH_SIZE; x++) {
                int along = pass % 2 == 0 ? x : y;
                int sum[3] = {0, 0, 0}, count = 0;
                for (int d = -2; d <= 2; d++) {
                    if (along + d < 0 || along + d >= WASH_SIZE) {
                        continue;
                    }
                    const uint8_t *pixel = from + 3 * (y * WASH_SIZE + x + d * step);
                    sum[0] += pixel[0];
                    sum[1] += pixel[1];
                    sum[2] += pixel[2];
                    count++;
                }
                for (int c = 0; c < 3; c++) {
                    to[3 * (y * WASH_SIZE + x) + c] = (uint8_t)(sum[c] / count);
                }
            }
        }
    }

    lv_color_t ground_color = UI_COLOR_BG;
    const float ground[3] = {ground_color.blue, ground_color.green, ground_color.red};
    /* The faint copy must show on a real screen and with a dark cover, so it
     * is mixed in firmly, and a dark cover is brightened first: up to three
     * times, towards a middling brightness. */
    const float wash_strength = 0.42f;
    long total = 0;
    for (int i = 0; i < WASH_SIZE * WASH_SIZE * 3; i++) {
        total += wash[i];
    }
    float mean = (float)total / (float)(WASH_SIZE * WASH_SIZE * 3);
    float gain = mean < 1.0f ? 3.0f : 105.0f / mean;
    gain = gain < 1.0f ? 1.0f : gain > 3.0f ? 3.0f : gain;
    int side = height; /* the cover is a square as tall as the page */
    float full = 0.29f * (float)side, run = 0.58f * (float)side;
    float wash_scale = (float)WASH_SIZE / (float)width;
    float cover_scale = (float)PANEL_ART_SIZE / (float)side;
    for (int y = 0; y < height; y++) {
        /* The cover dims towards the bottom, where the equaliser stands. */
        float down = 1.0f - ((float)y - 0.6f * (float)side) / (0.55f * (float)side);
        down = down > 1.0f ? 1.0f : down < 0.2f ? 0.2f : down;
        uint8_t *out = backdrop_pixels + (size_t)3 * y * width;
        for (int x = 0; x < width; x++, out += 3) {
            float pixel[3], color[3];
            sample(wash, WASH_SIZE, (float)x * wash_scale - 0.5f,
                   ((float)y + (float)(width - height) / 2) * wash_scale - 0.5f, color);
            for (int c = 0; c < 3; c++) {
                float lit = color[c] * gain;
                lit = lit > 255.0f ? 255.0f : lit;
                pixel[c] = ground[c] + (lit - ground[c]) * wash_strength;
            }
            float across = (float)x < full ? 1.0f : 1.0f - ((float)x - full) / run;
            if (x < side && across > 0) {
                float alpha = ((float)x < full ? 1.0f : across * sqrtf(across)) * down;
                sample(art_pixels, PANEL_ART_SIZE, (float)x * cover_scale, (float)y * cover_scale,
                       color);
                for (int c = 0; c < 3; c++) {
                    pixel[c] += (color[c] - pixel[c]) * alpha;
                }
            }
            out[0] = (uint8_t)pixel[0];
            out[1] = (uint8_t)pixel[1];
            out[2] = (uint8_t)pixel[2];
        }
    }
    backdrop_image.header.magic = LV_IMAGE_HEADER_MAGIC;
    backdrop_image.header.cf = LV_COLOR_FORMAT_RGB888;
    backdrop_image.header.w = (uint32_t)width;
    backdrop_image.header.h = (uint32_t)height;
    backdrop_image.header.stride = (uint32_t)width * 3;
    backdrop_image.data = backdrop_pixels;
    backdrop_image.data_size = (uint32_t)width * height * 3;
    lv_image_cache_drop(&backdrop_image);
    snprintf(backdrop_of, sizeof(backdrop_of), "%s", art_have);
    return true;
}

/* A colour along the run from blue through violet to pink. */
static lv_color_t spectrum(int index, int count)
{
    int half = (count - 1) / 2;
    if (index <= half) {
        return lv_color_mix(COLOR_VIOLET, UI_COLOR_ACCENT, (uint8_t)(index * 255 / (half ? half : 1)));
    }
    return lv_color_mix(COLOR_PINK, COLOR_VIOLET,
                        (uint8_t)((index - half) * 255 / (count - 1 - half)));
}

static void build_now(int width, int height)
{
    const player_t *player = current();
    if (player == NULL) {
        lv_obj_center(label(root, tr(STR_NO_PLAYERS), &lv_font_montserrat_20, UI_COLOR_MUTED));
        return;
    }
    /* A narrow screen, such as a 320 x 480 ESP32 panel, has one column: the
     * player and Browse at the top, a strip with the equaliser, then what is
     * playing and the controls. There is no room for the disc. */
    const bool small = width < 480;
    const int margin = 16, art = small ? width - 2 * margin : 300, card_h = height - 8;
    const int strip_y = 8 + 54, strip_h = 78;

    /* With a cover in hand it is the backdrop of the whole page, and the
     * equaliser stands on it. Without one a card stands in for it: a disc,
     * and the equaliser. */
    bool cover = art_shown(player) &&
                 backdrop_make(lv_obj_get_width(root), lv_obj_get_height(root));
    if (cover) {
        lv_obj_t *backdrop = lv_image_create(root);
        lv_image_set_src(backdrop, &backdrop_image);
        lv_obj_set_pos(backdrop, 0, 0);
    }
    lv_obj_t *card = small ? box(root, margin, strip_y, art, strip_h)
                           : box(root, margin, 8, art, card_h);
    disc_icon = spinner = NULL;
    if (cover) {
        eq_max = EQ_MAX;
    } else if (small) {
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x2c2052), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x2c2052), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        const int disc = 124, disc_y = 34;
        lv_obj_t *plate = box(card, (art - disc) / 2, disc_y, disc, disc);
        lv_obj_set_style_radius(plate, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(plate, UI_COLOR_BG, 0);
        lv_obj_set_style_bg_opa(plate, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(plate, 2, 0);
        lv_obj_set_style_border_color(plate, lv_color_hex(0x3a4658), 0);
        lv_obj_t *groove = box(plate, 0, 0, disc - 44, disc - 44);
        lv_obj_set_style_radius(groove, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(groove, 1, 0);
        lv_obj_set_style_border_color(groove, lv_color_hex(0x2a3442), 0);
        lv_obj_center(groove);
        disc_icon = label(plate, LV_SYMBOL_AUDIO, &lv_font_montserrat_28, UI_COLOR_TEXT);
        lv_obj_center(disc_icon);

        /* A short arc that circles the disc while music plays. */
        spinner = lv_arc_create(card);
        lv_obj_set_size(spinner, disc + 22, disc + 22);
        lv_obj_set_pos(spinner, (art - disc - 22) / 2, disc_y - 11);
        lv_obj_remove_style(spinner, NULL, LV_PART_KNOB);
        lv_obj_set_clickable(spinner, false);
        lv_arc_set_bg_angles(spinner, 0, 360);
        lv_arc_set_angles(spinner, 0, 110);
        lv_obj_set_style_arc_opa(spinner, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_width(spinner, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spinner, COLOR_VIOLET, LV_PART_INDICATOR);
        eq_max = EQ_MAX;
    }
    if (small) {
        eq_max = strip_h - 20;
    }
    if (eq_max < EQ_REST + 8) {
        eq_max = EQ_REST + 8;
    }

    const int bar_width = 12, bar_gap = 7;
    int bars_width = EQ_BARS * bar_width + (EQ_BARS - 1) * bar_gap;
    for (int i = 0; i < EQ_BARS; i++) {
        lv_obj_t *bar = lv_obj_create(card);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, bar_width, EQ_REST);
        lv_obj_set_style_radius(bar, 6, 0);
        lv_obj_set_style_bg_color(bar, spectrum(i, EQ_BARS), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, (art - bars_width) / 2 + i * (bar_width + bar_gap),
                     small ? -10 : -30);
        eq_bars[i] = bar;
    }

    char text[80];
    /* Shown only while the player is paused, above the resting bars. */
    snprintf(text, sizeof(text), LV_SYMBOL_PAUSE "  %s", tr(STR_PAUSED));
    paused_badge = label(card, text, &lv_font_montserrat_16, UI_COLOR_TEXT);
    lv_obj_set_style_bg_color(paused_badge, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(paused_badge, LV_OPA_70, 0);
    lv_obj_set_style_radius(paused_badge, 16, 0);
    lv_obj_set_style_pad_hor(paused_badge, 14, 0);
    lv_obj_set_style_pad_ver(paused_badge, 6, 0);
    lv_obj_align(paused_badge, LV_ALIGN_BOTTOM_MID, 0,
                 small ? -(10 + EQ_REST + 8) : -(30 + EQ_REST + 12));
    lv_obj_set_hidden(paused_badge, true);

    int x = small ? margin : margin + art + 20, w = width - x - margin;
    lv_obj_t *side = box(root, x, 8, w, card_h);

    int grouped = group_size(player);
    if (grouped > 0) {
        /* Other players are in step with this one. */
        snprintf(text, sizeof(text), LV_SYMBOL_VOLUME_MID "  %s +%d  " LV_SYMBOL_DOWN, player->name,
                 grouped);
    } else {
        snprintf(text, sizeof(text), LV_SYMBOL_VOLUME_MID "  %s  " LV_SYMBOL_DOWN, player->name);
    }
    lv_obj_t *picker = button(side, text, &lv_font_montserrat_16, LV_SIZE_CONTENT, 44, UI_COLOR_CARD,
                              open_view, VIEW_PLAYERS);
    lv_obj_set_style_pad_hor(picker, 18, 0);
    lv_obj_set_style_max_width(picker, small ? w - 136 : w - 150, 0);
    lv_obj_align(picker, LV_ALIGN_TOP_LEFT, 0, 0);

    snprintf(text, sizeof(text), LV_SYMBOL_LIST "  %s", tr(STR_BROWSE));
    lv_obj_t *browse = button(side, text, &lv_font_montserrat_16, LV_SIZE_CONTENT, 44, UI_COLOR_CARD,
                              open_view, VIEW_BROWSE);
    lv_obj_set_style_pad_hor(browse, 18, 0);
    lv_obj_set_style_border_width(browse, 2, 0);
    lv_obj_set_style_border_color(browse, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(browse, 0), UI_COLOR_ACCENT, 0);
    lv_obj_align(browse, LV_ALIGN_TOP_RIGHT, 0, 0);

    /* Where things stand down the side: lower on a small screen, under the
     * strip, and closer together. */
    const int title_y = small ? 144 : 64, artist_y = small ? 172 : 104, album_y = 134;
    const int progress_y = small ? 204 : 176, transport_y = small ? 236 : 218;
    const int transport_h = small ? 88 : 104, side_button = small ? 56 : 64;
    const int play_size = small ? 72 : 84, spread = small ? 92 : 104;
    title_label = line_label(side, small ? &lv_font_montserrat_20 : &lv_font_montserrat_28,
                             UI_COLOR_TEXT, 0, title_y, w);
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    artist_label = line_label(side, small ? &lv_font_montserrat_16 : &lv_font_montserrat_20,
                              lv_color_hex(0xb9a6ff), 0, artist_y, w);
    album_label = line_label(side, &lv_font_montserrat_16, UI_COLOR_MUTED, 0, album_y, w);
    if (small) {
        lv_obj_set_height(artist_label, lv_font_get_line_height(&lv_font_montserrat_16));
        lv_obj_set_hidden(album_label, true);
    }

    progress_bar = lv_bar_create(side);
    lv_obj_set_size(progress_bar, w, 8);
    lv_obj_set_pos(progress_bar, 0, progress_y);
    lv_obj_set_style_bg_color(progress_bar, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(progress_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(progress_bar, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(progress_bar, COLOR_VIOLET, LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(progress_bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    elapsed_label = label(side, "", &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_set_pos(elapsed_label, 0, progress_y + 16);
    duration_label = label(side, "", &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_align(duration_label, LV_ALIGN_TOP_RIGHT, 0, progress_y + 16);

    lv_obj_t *transport = box(side, 0, transport_y, w, transport_h);
    lv_obj_align(button(transport, LV_SYMBOL_PREV, &lv_font_montserrat_20, side_button, side_button,
                        UI_COLOR_CARD, transport_clicked, 0),
                 LV_ALIGN_CENTER, -spread, 0);
    play_button = button(transport, LV_SYMBOL_PLAY, &lv_font_montserrat_28, play_size, play_size,
                         UI_COLOR_ACCENT, transport_clicked, 1);
    lv_obj_set_style_bg_grad_color(play_button, COLOR_VIOLET, 0);
    lv_obj_set_style_bg_grad_dir(play_button, LV_GRAD_DIR_VER, 0);
    /* A halo while playing. */
    lv_obj_set_style_outline_width(play_button, 8, 0);
    lv_obj_set_style_outline_pad(play_button, 0, 0);
    lv_obj_set_style_outline_color(play_button, COLOR_VIOLET, 0);
    lv_obj_set_style_outline_opa(play_button, LV_OPA_TRANSP, 0);
    lv_obj_center(play_button);
    play_icon = lv_obj_get_child(play_button, 0);
    lv_obj_align(button(transport, LV_SYMBOL_NEXT, &lv_font_montserrat_20, side_button, side_button,
                        UI_COLOR_CARD, transport_clicked, 2),
                 LV_ALIGN_CENTER, spread, 0);

    lv_obj_t *volume = box(side, 0, small ? card_h - 54 : card_h - 60, w, 52);
    lv_obj_t *mute = button(volume, LV_SYMBOL_VOLUME_MAX, &lv_font_montserrat_20, 52, 52,
                            UI_COLOR_CARD, mute_clicked, 0);
    lv_obj_align(mute, LV_ALIGN_LEFT_MID, 0, 0);
    mute_icon = lv_obj_get_child(mute, 0);
    volume_slider = lv_slider_create(volume);
    lv_slider_set_range(volume_slider, 0, 100);
    lv_obj_set_size(volume_slider, w - 52 - 88, 10);
    lv_obj_align(volume_slider, LV_ALIGN_LEFT_MID, 72, 0);
    lv_obj_set_style_bg_color(volume_slider, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(volume_slider, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(volume_slider, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, UI_COLOR_TEXT, LV_PART_KNOB);
    lv_obj_add_event_cb(volume_slider, volume_released, LV_EVENT_RELEASED, NULL);
    volume_label = label(volume, "", &lv_font_montserrat_14, UI_COLOR_MUTED);
    lv_obj_align(volume_label, LV_ALIGN_RIGHT_MID, 0, 0);

    refresh_now();
}

/* ---- Browse and player lists ------------------------------------------- */

static void tab_clicked(lv_event_t *event)
{
    tab = (tab_t)(intptr_t)lv_event_get_user_data(event);
    queue_rebuild();
}

static void item_clicked(lv_event_t *event)
{
    const player_t *player = current();
    const item_t *item = &items[tab][(intptr_t)lv_event_get_user_data(event)];
    if (player != NULL) {
        char value[20];
        snprintf(value, sizeof(value), "\"%s\"", item->key);
        followed = false;
        panel_send_command("music", "play_item", player->key, value);
    }
    show_view(VIEW_NOW);
}

/* Whether two players play in step. Either may be the one that says so. */
static bool together(const player_t *a, const player_t *b)
{
    for (int i = 0; i < a->group_count; i++) {
        if (strcmp(a->group[i], b->key) == 0) {
            return true;
        }
    }
    for (int i = 0; i < b->group_count; i++) {
        if (strcmp(b->group[i], a->key) == 0) {
            return true;
        }
    }
    return false;
}

/* How many of the panel's other players play in step with this one. */
static int group_size(const player_t *player)
{
    int count = 0;
    for (int i = 0; i < player_count; i++) {
        if (&players[i] != player && together(player, &players[i])) {
            count++;
        }
    }
    return count;
}

/* The player that leads the group of the one on show: itself, unless it
 * follows another of the panel's players. Members are added to the leader
 * and taken from it. */
static const player_t *group_leader(void)
{
    const player_t *player = current();
    for (int i = 0; player != NULL && i < player_count; i++) {
        if (&players[i] != player && strcmp(players[i].key, player->leader) == 0) {
            return &players[i];
        }
    }
    return player;
}

/* Whether a player can be added to the group a leader leads. The hub says
 * which players can; an older hub only says whether each can be grouped. */
static bool can_join(const player_t *leader, const player_t *other)
{
    if (leader == other || !leader->available || !other->available) {
        return false;
    }
    if (!leader->joinable_known) {
        return leader->can_group && other->can_group;
    }
    for (int i = 0; i < leader->joinable_count; i++) {
        if (strcmp(leader->joinable[i], other->key) == 0) {
            return true;
        }
    }
    return false;
}

/* Whether the group of the player on show has members, or could have. */
static bool group_possible(void)
{
    const player_t *leader = group_leader();
    for (int i = 0; leader != NULL && i < player_count; i++) {
        if (&players[i] != leader &&
            (together(leader, &players[i]) || can_join(leader, &players[i]))) {
            return true;
        }
    }
    return false;
}

/* The hub accepted a change to the group, but no player reported one. Stop
 * waiting, so that the list can be used again. */
static void pending_expired(lv_timer_t *timer)
{
    (void)timer;
    pending_timer = NULL;
    if (pending_key[0] != '\0') {
        pending_key[0] = '\0';
        if (root != NULL && view == VIEW_GROUP) {
            queue_rebuild();
        }
    }
}

/* Add a player to the group, or take it out. The tick changes when the hub
 * reports the new group, not before. */
static void group_clicked(lv_event_t *event)
{
    const player_t *other = &players[(intptr_t)lv_event_get_user_data(event)];
    const player_t *leader = group_leader();
    if (leader == NULL || other == leader || pending_key[0] != '\0') {
        return;
    }
    char value[16];
    snprintf(value, sizeof(value), "\"%s\"", other->key);
    snprintf(pending_key, sizeof(pending_key), "%s", other->key);
    if (pending_timer != NULL) {
        lv_timer_delete(pending_timer);
    }
    pending_timer = lv_timer_create(pending_expired, PENDING_TIMEOUT_MS, NULL);
    lv_timer_set_repeat_count(pending_timer, 1);
    followed = false;
    panel_send_command("music", together(leader, other) ? "unjoin" : "join", leader->key, value);
    queue_rebuild();
}

static void player_clicked(lv_event_t *event)
{
    selected = (int)(intptr_t)lv_event_get_user_data(event);
    followed = false;
    show_view(VIEW_NOW);
}

static lv_obj_t *list_below_header(int width, int height)
{
    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 16, 64);
    lv_obj_set_size(list, width - 32, height - 64);
    lv_obj_set_style_bg_color(list, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(list, 16, 0);
    lv_obj_set_style_clip_corner(list, true, 0);
    lv_obj_set_style_pad_all(list, 8, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    /* A bar at the side while the list is longer than the screen, so it is
     * plain that there is more below. It stays on rather than fading. */
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(list, UI_COLOR_MUTED, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list, LV_OPA_70, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(list, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(list, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_ver(list, 12, LV_PART_SCROLLBAR);
    return list;
}

static lv_obj_t *list_row(lv_obj_t *list, const char *symbol, const char *text, lv_color_t color,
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

    /* The icon font falls back to the text font, so LVGL's own symbols work
     * here too. */
    lv_obj_align(label(row, symbol, &font_icons_20, UI_COLOR_MUTED), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *name = label(row, text, &lv_font_montserrat_20, color);
    lv_obj_set_width(name, lv_pct(88));
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 44, 0);
    return row;
}

static const char *kind_symbol(const char *kind)
{
    static const struct {
        const char *kind, *icon;
    } icons[] = {
        {"radio", ICON_RADIO},   {"album", ICON_ALBUM},         {"audiobook", ICON_AUDIOBOOK},
        {"track", ICON_TRACK},   {"artist", ICON_ARTIST},
    };
    for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
        if (strcmp(kind, icons[i].kind) == 0) {
            return icons[i].icon;
        }
    }
    return ICON_PLAYLIST;
}

/* ---- Search: a text box, an on-screen keyboard and the results ---- */

#define MAX_RESULTS 36
#define SEARCH_DELAY_MS 700
#define KEYBOARD_HEIGHT 188

typedef struct {
    char key[12];
    char name[64];
    char sub[48];
    char kind[12];
} result_t;

/* The filters above the results: everything, or one kind. */
static const struct {
    str_id_t title;
    const char *kind;
} FILTERS[] = {
    {STR_ALL, NULL},           {STR_ARTISTS, "artist"}, {STR_ALBUMS, "album"},
    {STR_TRACKS, "track"},     {STR_PLAYLISTS, "playlist"},
    {STR_RADIO, "radio"},      {STR_AUDIOBOOKS, "audiobook"},
};
#define FILTER_COUNT ((int)(sizeof(FILTERS) / sizeof(FILTERS[0])))

static result_t results[MAX_RESULTS];
static int result_count;
static char search_text[64];  /* what is in the box */
static char search_asked[64]; /* what the hub was last asked for */
static bool search_waiting;
static bool keyboard_shown = true;
static int filter;
static lv_obj_t *search_box, *search_list, *keyboard;
static lv_timer_t *search_timer;

static void fill_results(void)
{
    if (search_list == NULL) {
        return;
    }
    lv_obj_clean(search_list);
    int shown = 0;
    for (int i = 0; i < result_count; i++) {
        const result_t *result = &results[i];
        if (FILTERS[filter].kind != NULL && strcmp(result->kind, FILTERS[filter].kind) != 0) {
            continue;
        }
        char text[128];
        if (result->sub[0] != '\0') {
            snprintf(text, sizeof(text), "%s  \xE2\x80\xA2  %s", result->name, result->sub);
        } else {
            snprintf(text, sizeof(text), "%s", result->name);
        }
        lv_obj_t *row = list_row(search_list, kind_symbol(result->kind), text, UI_COLOR_TEXT,
                                 result_clicked, i);
        lv_obj_set_height(row, 42);
        lv_obj_set_style_text_font(lv_obj_get_child(row, 1), &lv_font_montserrat_16, 0);
        /* Less of the row for the name on a narrow screen, to keep it clear of
         * the kind at the right. */
        lv_obj_set_width(lv_obj_get_child(row, 1),
                         lv_obj_get_width(root) < 480 ? lv_pct(56) : lv_pct(72));
        char kind[24];
        snprintf(kind, sizeof(kind), "kind_%s", result->kind);
        lv_obj_align(label(row, tr_key(kind), &lv_font_montserrat_14, UI_COLOR_MUTED),
                     LV_ALIGN_RIGHT_MID, 0, 0);
        shown++;
    }
    if (shown == 0) {
        const char *hint = search_waiting              ? tr(STR_SEARCHING)
                           : search_asked[0] != '\0' ? tr(STR_NO_RESULTS)
                                                      : tr(STR_SEARCH_HINT);
        lv_obj_t *note = label(search_list, hint, &lv_font_montserrat_16, UI_COLOR_MUTED);
        lv_obj_set_style_pad_all(note, 12, 0);
    }
}

/* Ask the hub. The query goes inside a JSON string, so quotes and
 * backslashes are escaped. */
static void send_search(void)
{
    const char *start = search_text;
    while (*start == ' ') {
        start++;
    }
    if (strlen(start) < 2 || strcmp(start, search_asked) == 0) {
        return;
    }
    snprintf(search_asked, sizeof(search_asked), "%s", start);
    char value[140] = "\"";
    size_t length = 1;
    for (const char *c = start; *c != '\0' && length < sizeof(value) - 3; c++) {
        if (*c == '"' || *c == '\\') {
            value[length++] = '\\';
        }
        if ((unsigned char)*c >= 0x20) {
            value[length++] = *c;
        }
    }
    value[length++] = '"';
    value[length] = '\0';
    search_waiting = true;
    result_count = 0;
    fill_results();
    panel_send_command("music", "search", "", value);
}

static void search_due(lv_timer_t *timer)
{
    lv_timer_pause(timer);
    send_search();
}

static void search_changed(lv_event_t *event)
{
    snprintf(search_text, sizeof(search_text), "%s",
             lv_textarea_get_text(lv_event_get_target_obj(event)));
    if (search_timer == NULL) {
        search_timer = lv_timer_create(search_due, SEARCH_DELAY_MS, NULL);
    }
    /* Wait for a pause in the typing before asking. */
    lv_timer_reset(search_timer);
    lv_timer_resume(search_timer);
}

static void set_keyboard(bool shown)
{
    if (keyboard_shown != shown) {
        keyboard_shown = shown;
        queue_rebuild();
    }
}

static void keyboard_done(lv_event_t *event)
{
    /* The tick sends the search now; the other key just puts the keyboard away. */
    if (lv_event_get_code(event) == LV_EVENT_READY) {
        send_search();
    }
    set_keyboard(false);
}

static void search_box_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    set_keyboard(true);
}

static void search_cleared(lv_event_t *event)
{
    LV_UNUSED(event);
    search_text[0] = search_asked[0] = '\0';
    result_count = 0;
    search_waiting = false;
    keyboard_shown = true;
    queue_rebuild();
}

static void filter_clicked(lv_event_t *event)
{
    filter = (int)(intptr_t)lv_event_get_user_data(event);
    queue_rebuild();
}

static void result_clicked(lv_event_t *event)
{
    const player_t *player = current();
    const result_t *result = &results[(intptr_t)lv_event_get_user_data(event)];
    if (player != NULL) {
        char value[20];
        snprintf(value, sizeof(value), "\"%s\"", result->key);
        followed = false;
        panel_send_command("music", "play_item", player->key, value);
    }
    show_view(VIEW_NOW);
}

static void build_search(int width, int height)
{
    lv_obj_align(button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                        open_view, VIEW_BROWSE),
                 LV_ALIGN_TOP_LEFT, 16, 8);

    search_box = lv_textarea_create(root);
    lv_textarea_set_one_line(search_box, true);
    lv_textarea_set_max_length(search_box, sizeof(search_text) - 1);
    lv_textarea_set_placeholder_text(search_box, tr(STR_SEARCH));
    lv_textarea_set_text(search_box, search_text);
    lv_obj_set_pos(search_box, 76, 8);
    lv_obj_set_size(search_box, width - 76 - 16 - 58, 48);
    lv_obj_set_style_radius(search_box, 24, 0);
    lv_obj_set_style_bg_color(search_box, UI_COLOR_CARD, 0);
    lv_obj_set_style_border_width(search_box, 2, 0);
    lv_obj_set_style_border_color(search_box, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_text_color(search_box, UI_COLOR_TEXT, 0);
    lv_obj_set_style_text_font(search_box, &lv_font_montserrat_20, 0);
    lv_obj_set_style_pad_hor(search_box, 20, 0);
    lv_obj_set_style_pad_ver(search_box, 10, 0);
    lv_obj_add_event_cb(search_box, search_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(search_box, search_box_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_align(button(root, LV_SYMBOL_CLOSE, &lv_font_montserrat_16, 48, 48, UI_COLOR_CARD,
                        search_cleared, 0),
                 LV_ALIGN_TOP_RIGHT, -16, 8);

    /* On a narrow screen the row of filters scrolls sideways. */
    const bool small = width < 480;
    lv_obj_t *pills = root;
    int x = 16, pill_y = 62;
    if (small) {
        pills = box(root, 0, 62, width, 30);
        lv_obj_set_scrollable(pills, true);
        lv_obj_set_scroll_dir(pills, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(pills, LV_SCROLLBAR_MODE_OFF);
        pill_y = 0;
    }
    for (int i = 0; i < FILTER_COUNT; i++) {
        lv_obj_t *pill = button(pills, tr(FILTERS[i].title), &lv_font_montserrat_14, LV_SIZE_CONTENT,
                                30, i == filter ? UI_COLOR_ACCENT : UI_COLOR_CARD, filter_clicked, i);
        lv_obj_set_style_pad_hor(pill, 13, 0);
        lv_obj_set_pos(pill, x, pill_y);
        lv_obj_update_layout(pill);
        if (small && i == filter) {
            lv_obj_scroll_to_view(pill, LV_ANIM_OFF);
        }
        x += lv_obj_get_width(pill) + 8;
    }
    if (small) {
        box(pills, x - 8, 0, 16, 1);
    }

    int list_height = height - 98 - (keyboard_shown ? KEYBOARD_HEIGHT + 6 : 0);
    search_list = list_below_header(width, height);
    lv_obj_set_pos(search_list, 16, 98);
    lv_obj_set_height(search_list, list_height);
    lv_obj_set_style_pad_all(search_list, 4, 0);
    lv_obj_set_style_pad_row(search_list, 0, 0);
    fill_results();

    if (keyboard_shown) {
        keyboard = lv_keyboard_create(root);
        lv_obj_set_align(keyboard, LV_ALIGN_TOP_LEFT);
        lv_obj_set_size(keyboard, width, KEYBOARD_HEIGHT);
        lv_obj_set_pos(keyboard, 0, height - KEYBOARD_HEIGHT);
        lv_obj_set_style_text_font(keyboard,
                                   small ? &lv_font_montserrat_16 : &lv_font_montserrat_20, 0);
        lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x161d26), 0);
        lv_keyboard_set_textarea(keyboard, search_box);
        /* A finger sliding across the keys must not swipe to the next page. */
        lv_obj_set_scroll_chain_hor(keyboard, false);
        lv_obj_set_scroll_chain_hor(search_box, false);
        lv_obj_add_event_cb(keyboard, keyboard_done, LV_EVENT_READY, NULL);
        lv_obj_add_event_cb(keyboard, keyboard_done, LV_EVENT_CANCEL, NULL);
    }
}

void page_music_set_search(const cJSON *model)
{
    /* Answers to an earlier query are out of date. */
    const cJSON *query = cJSON_GetObjectItemCaseSensitive(model, "query");
    if (!cJSON_IsString(query) || strcmp(query->valuestring, search_asked) != 0) {
        return;
    }
    search_waiting = false;
    result_count = 0;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "results"))
    {
        if (result_count >= MAX_RESULTS) {
            break;
        }
        result_t *result = &results[result_count];
        copy_string(result->key, sizeof(result->key), entry, "key");
        copy_string(result->name, sizeof(result->name), entry, "name");
        copy_string(result->sub, sizeof(result->sub), entry, "sub");
        copy_string(result->kind, sizeof(result->kind), entry, "kind");
        if (result->key[0] != '\0') {
            result_count++;
        }
    }
    if (root != NULL && view == VIEW_SEARCH) {
        fill_results();
    }
}

static void build_browse(int width, int height)
{
    lv_obj_align(button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                        open_view, VIEW_NOW),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    /* On a narrow screen the tabs do not fit beside the buttons: they get a
     * row of their own, which scrolls sideways. */
    const bool small = width < 480;
    lv_obj_t *tabs = root;
    int x = 80, tab_y = 8;
    if (small) {
        tabs = box(root, 0, 62, width, 48);
        lv_obj_set_scrollable(tabs, true);
        lv_obj_set_scroll_dir(tabs, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(tabs, LV_SCROLLBAR_MODE_OFF);
        x = 16;
        tab_y = 0;
    }
    for (int i = 0; i < TAB_COUNT; i++) {
        lv_obj_t *tab_button =
            button(tabs, tr(TAB_TITLES[i]), &lv_font_montserrat_16, LV_SIZE_CONTENT, 48,
                   i == (int)tab ? UI_COLOR_ACCENT : UI_COLOR_CARD, tab_clicked, i);
        lv_obj_set_style_pad_hor(tab_button, 18, 0);
        lv_obj_set_pos(tab_button, x, tab_y);
        lv_obj_update_layout(tab_button);
        if (small && i == (int)tab) {
            lv_obj_scroll_to_view(tab_button, LV_ANIM_OFF);
        }
        x += lv_obj_get_width(tab_button) + 10;
    }
    if (small) {
        /* Room to scroll the last tab clear of the edge. */
        box(tabs, x - 10, 0, 16, 1);
    }
    lv_obj_align(button(root, ICON_SEARCH, &font_icons_20, 56, 48, UI_COLOR_CARD, open_view,
                        VIEW_SEARCH),
                 LV_ALIGN_TOP_RIGHT, -16, 8);
    if (item_count[tab] == 0) {
        lv_obj_align(label(root, tr(STR_NOTHING_HERE), &lv_font_montserrat_20, UI_COLOR_MUTED),
                     LV_ALIGN_CENTER, 0, 20);
        return;
    }
    lv_obj_t *list = list_below_header(width, height);
    if (small) {
        lv_obj_set_y(list, 118);
        lv_obj_set_height(list, height - 118);
    }
    for (int i = 0; i < item_count[tab]; i++) {
        list_row(list, kind_symbol(items[tab][i].kind), items[tab][i].name, UI_COLOR_TEXT,
                 item_clicked, i);
    }
}

/* Choosing the player this panel works. Grouping players is a view of its
 * own, reached from here, so that a touch on a player only ever chooses. */
static void build_players(int width, int height)
{
    lv_obj_align(button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                        open_view, VIEW_NOW),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    lv_obj_t *heading = label(root, tr(STR_CHOOSE_PLAYER), &lv_font_montserrat_20, UI_COLOR_MUTED);
    lv_obj_set_pos(heading, 80, 20);
    const player_t *shown = current();
    /* Only offered when there is a player to add or to take out. */
    if (shown->available && group_possible()) {
        if (width < 480) {
            /* No room for the heading beside the button on a narrow screen. */
            lv_obj_set_hidden(heading, true);
        }
        char text[64];
        snprintf(text, sizeof(text), LV_SYMBOL_PLUS "  %s", tr(STR_GROUP_SPEAKERS));
        lv_obj_t *group = button(root, text, &lv_font_montserrat_16, LV_SIZE_CONTENT, 44,
                                 UI_COLOR_CARD, open_view, VIEW_GROUP);
        lv_obj_set_style_pad_hor(group, 18, 0);
        lv_obj_set_style_border_width(group, 2, 0);
        lv_obj_set_style_border_color(group, UI_COLOR_ACCENT, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(group, 0), UI_COLOR_ACCENT, 0);
        lv_obj_align(group, LV_ALIGN_TOP_RIGHT, -16, 10);
    }
    lv_obj_t *list = list_below_header(width, height);
    for (int i = 0; i < player_count; i++) {
        const player_t *player = &players[i];
        const char *symbol = player->state == PLAY_PLAYING  ? LV_SYMBOL_PLAY
                             : player->state == PLAY_PAUSED ? LV_SYMBOL_PAUSE
                                                            : LV_SYMBOL_AUDIO;
        char text[160];
        if (player->state != PLAY_IDLE && player->title[0] != '\0') {
            /* Name, then what it is playing. */
            snprintf(text, sizeof(text), "%s  \xE2\x80\xA2  %s", player->name, player->title);
        } else {
            snprintf(text, sizeof(text), "%s", player->name);
        }
        lv_obj_t *row = list_row(list, symbol, text,
                                 i == selected ? UI_COLOR_ACCENT : UI_COLOR_TEXT, player_clicked, i);
        if (player->state == PLAY_PLAYING) {
            lv_obj_set_style_text_color(lv_obj_get_child(row, 0), COLOR_VIOLET, 0);
        }
    }
}

/* A heading within a list. */
static void list_heading(lv_obj_t *list, const char *text)
{
    lv_obj_t *heading = label(list, text, &lv_font_montserrat_16, UI_COLOR_MUTED);
    lv_obj_set_style_pad_left(heading, 12, 0);
    lv_obj_set_style_pad_top(heading, 8, 0);
    lv_obj_set_style_pad_bottom(heading, 2, 0);
}

/* The members of the group, as Music Assistant shows them: the players in
 * the group first, then those that could join. A touch on a row adds the
 * player or takes it out. The leader is named in the title and is not in
 * the list; if the player on show follows another, it is. */
static void build_group(int width, int height)
{
    lv_obj_align(button(root, LV_SYMBOL_LEFT, &lv_font_montserrat_20, 48, 48, UI_COLOR_CARD,
                        open_view, VIEW_PLAYERS),
                 LV_ALIGN_TOP_LEFT, 16, 8);
    const player_t *leader = group_leader();
    char text[160];
    snprintf(text, sizeof(text), "%s  \xE2\x80\xA2  %s", tr(STR_GROUP_MEMBERS), leader->name);
    lv_obj_t *title = label(root, text, &lv_font_montserrat_20, UI_COLOR_MUTED);
    lv_obj_set_width(title, width - 110);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(title, 80, 20);
    if (width < 480) {
        /* One line, cut short, on a narrow screen. */
        lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
        lv_obj_set_height(title, lv_font_get_line_height(&lv_font_montserrat_16));
        lv_obj_set_y(title, 22);
    }
    lv_obj_t *list = list_below_header(width, height);

    bool any = false;
    for (int pass = 0; pass < 2; pass++) {
        /* First the players in the group, then the others. */
        bool heading = false;
        for (int i = 0; i < player_count; i++) {
            const player_t *player = &players[i];
            bool in_group = together(leader, player);
            bool offered = in_group || can_join(leader, player);
            if (player == leader || !offered || in_group != (pass == 0)) {
                continue;
            }
            if (!heading) {
                list_heading(list, tr(pass == 0 ? STR_GROUP_IN : STR_GROUP_OUT));
                heading = true;
            }
            any = true;
            bool pending = strcmp(pending_key, player->key) == 0;
            lv_obj_t *row = list_row(list, LV_SYMBOL_AUDIO, player->name,
                                     in_group ? UI_COLOR_ACCENT : UI_COLOR_TEXT, group_clicked, i);
            lv_obj_set_width(lv_obj_get_child(row, 1), lv_pct(76));
            /* The box is a label, so that a touch on it falls to the row. */
            lv_obj_t *tick = label(row, pending ? LV_SYMBOL_REFRESH : in_group ? LV_SYMBOL_OK : "",
                                   &lv_font_montserrat_16, UI_COLOR_TEXT);
            lv_obj_set_size(tick, 36, 36);
            lv_obj_set_style_text_align(tick, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_pad_top(tick, 7, 0);
            lv_obj_set_style_radius(tick, 10, 0);
            lv_obj_set_style_border_width(tick, 2, 0);
            lv_obj_set_style_border_color(
                tick, in_group || pending ? UI_COLOR_ACCENT : UI_COLOR_MUTED, 0);
            lv_obj_set_style_bg_color(tick, UI_COLOR_ACCENT, 0);
            lv_obj_set_style_bg_opa(tick, in_group && !pending ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_align(tick, LV_ALIGN_RIGHT_MID, -8, 0);
        }
    }
    if (!any) {
        snprintf(text, sizeof(text), tr(STR_GROUP_NONE), leader->name);
        list_heading(list, text);
    }
}

static void rebuild(void)
{
    lv_obj_clean(root);
    memset(eq_bars, 0, sizeof(eq_bars));
    title_label = artist_label = album_label = NULL;
    progress_bar = elapsed_label = duration_label = NULL;
    play_icon = mute_icon = volume_slider = NULL;
    play_button = volume_label = spinner = disc_icon = NULL;
    paused_badge = NULL;
    search_box = search_list = keyboard = NULL;

    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    if (view == VIEW_SEARCH && player_count > 0) {
        build_search(width, height);
    } else if (view == VIEW_BROWSE && player_count > 0) {
        build_browse(width, height);
    } else if (view == VIEW_GROUP && player_count > 0) {
        build_group(lv_obj_get_width(root), lv_obj_get_height(root) - 24);
    } else if (view == VIEW_PLAYERS && player_count > 0) {
        build_players(width, height);
    } else {
        view = VIEW_NOW;
        build_now(width, height);
    }
}

/* ---- Timers ------------------------------------------------------------ */

/* The equaliser is decoration: it moves while music plays and has no
 * connection to the audio. */
static void animate_equaliser(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    const player_t *player = current();
    if (view != VIEW_NOW || eq_bars[0] == NULL) {
        return;
    }
    bool playing = player != NULL && player->available && player->state == PLAY_PLAYING;
    if (playing && spinner != NULL) {
        static int angle;
        angle = (angle + 14) % 360;
        lv_arc_set_rotation(spinner, angle);
    }
    for (int i = 0; i < EQ_BARS; i++) {
        int now = lv_obj_get_height(eq_bars[i]);
        int target = playing ? EQ_REST + rand() % (eq_max - EQ_REST) : EQ_REST;
        lv_obj_set_height(eq_bars[i], now + (target - now) / 2);
    }
}

static void update_progress(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    refresh_now();
}

/* ---- Page interface ---------------------------------------------------- */

void page_music_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    view = VIEW_NOW;
    eq_timer = lv_timer_create(animate_equaliser, 120, NULL);
    progress_timer = lv_timer_create(update_progress, 1000, NULL);
    rebuild();
}

void page_music_destroy(void)
{
    if (eq_timer != NULL) {
        lv_timer_delete(eq_timer);
        lv_timer_delete(progress_timer);
        eq_timer = progress_timer = NULL;
    }
    root = NULL;
    memset(eq_bars, 0, sizeof(eq_bars));
    title_label = NULL;
    paused_badge = NULL;
}

void page_music_refresh(void)
{
    /* A change to a group that was refused is no longer under way. */
    bool was_pending = pending_key[0] != '\0';
    pending_key[0] = '\0';
    if (root != NULL && view == VIEW_GROUP && was_pending) {
        queue_rebuild();
    } else if (root != NULL) {
        refresh_now();
    }
}

void page_music_show_view(int next)
{
    view = (view_t)next;
    if (root != NULL) {
        rebuild();
    }
}

void page_music_set_players(const cJSON *model)
{
    char previous[12];
    snprintf(previous, sizeof(previous), "%s", player_count > 0 ? players[selected].key : "");
    player_t old[MAX_PLAYERS];
    int old_count = player_count;
    memcpy(old, players, sizeof(old));

    player_count = 0;
    selected = 0;
    players_listed = true;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, "players"))
    {
        if (player_count >= MAX_PLAYERS) {
            break;
        }
        player_t *player = &players[player_count];
        memset(player, 0, sizeof(*player));
        copy_string(player->key, sizeof(player->key), entry, "key");
        /* Keep the state already received for this player. */
        for (int i = 0; i < old_count; i++) {
            if (strcmp(old[i].key, player->key) == 0) {
                *player = old[i];
            }
        }
        copy_string(player->name, sizeof(player->name), entry, "name");
        if (strcmp(player->key, previous) == 0) {
            selected = player_count;
        }
        player_count++;
    }
    ui_set_page_empty("music", player_count == 0);
    if (root != NULL) {
        rebuild();
    }
}

void page_music_set_player(const char *key, const cJSON *model)
{
    player_t *player = NULL;
    for (int i = 0; i < player_count; i++) {
        if (strcmp(players[i].key, key) == 0) {
            player = &players[i];
        }
    }
    if (player == NULL && !players_listed && player_count < MAX_PLAYERS) {
        /* State can arrive before the panel's player list; keep it until the
         * list says which players this panel offers. After that, state for
         * any other player is not for this panel. */
        player = &players[player_count++];
        memset(player, 0, sizeof(*player));
        snprintf(player->key, sizeof(player->key), "%s", key);
    }
    if (player == NULL) {
        return;
    }
    play_state_t before = player->state;
    char state[12];
    copy_string(state, sizeof(state), model, "state");
    player->available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available"));
    player->state = strcmp(state, "playing") == 0  ? PLAY_PLAYING
                    : strcmp(state, "paused") == 0 ? PLAY_PAUSED
                                                   : PLAY_IDLE;
    copy_string(player->title, sizeof(player->title), model, "title");
    copy_string(player->artist, sizeof(player->artist), model, "artist");
    copy_string(player->album, sizeof(player->album), model, "album");
    int grouped_before = group_size(player);
    player->can_group = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "can_group"));
    player->group_count = 0;
    const cJSON *member;
    cJSON_ArrayForEach(member, cJSON_GetObjectItemCaseSensitive(model, "group"))
    {
        if (cJSON_IsString(member) && player->group_count < MAX_PLAYERS) {
            snprintf(player->group[player->group_count++], sizeof(player->group[0]), "%s",
                     member->valuestring);
        }
    }
    copy_string(player->leader, sizeof(player->leader), model, "leader");
    const cJSON *joinable = cJSON_GetObjectItemCaseSensitive(model, "joinable");
    player->joinable_known = cJSON_IsArray(joinable);
    player->joinable_count = 0;
    cJSON_ArrayForEach(member, joinable)
    {
        if (cJSON_IsString(member) && player->joinable_count < MAX_JOINABLE) {
            snprintf(player->joinable[player->joinable_count++], sizeof(player->joinable[0]),
                     "%s", member->valuestring);
        }
    }
    bool regrouped = group_size(player) != grouped_before;
    if (pending_key[0] != '\0' && (regrouped || strcmp(pending_key, player->key) == 0)) {
        pending_key[0] = '\0';
    }
    char image[sizeof(player->image)];
    copy_string(image, sizeof(image), model, "image");
    bool new_cover = strcmp(image, player->image) != 0;
    snprintf(player->image, sizeof(player->image), "%s", image);
    player->duration = number_or(model, "duration", 0);
    player->position = number_or(model, "position", 0);
    player->position_at = number_or(model, "position_at", 0);
    player->volume = (int)number_or(model, "volume", 0);
    player->muted = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "muted"));
    /* Follow the music: when a player starts and the one on show is not
     * playing, show the one that started. A player that is playing is never
     * taken off the screen this way. */
    if (player->state == PLAY_PLAYING && before != PLAY_PLAYING && player != current() &&
        current() != NULL && current()->state != PLAY_PLAYING) {
        selected = (int)(player - players);
        followed = true;
        if (root != NULL) {
            queue_rebuild();
        }
        return;
    }
    if (root != NULL &&
        (view == VIEW_PLAYERS || view == VIEW_GROUP || (view == VIEW_NOW && regrouped))) {
        /* The list shows every player; the view of what is playing names
         * the size of the group. */
        queue_rebuild();
    } else if (root != NULL && player == current()) {
        /* A different cover, or none, changes the layout of the left card. */
        if (view == VIEW_NOW && (new_cover || (spinner == NULL) != art_shown(player))) {
            queue_rebuild();
        } else {
            refresh_now();
        }
    }
}

void page_music_set_library(const cJSON *model)
{
    for (int t = 0; t < TAB_COUNT; t++) {
        item_count[t] = 0;
        const cJSON *entry;
        cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(model, TAB_NAMES[t]))
        {
            if (item_count[t] >= MAX_ITEMS) {
                break;
            }
            item_t *item = &items[t][item_count[t]++];
            copy_string(item->key, sizeof(item->key), entry, "key");
            copy_string(item->name, sizeof(item->name), entry, "name");
            copy_string(item->kind, sizeof(item->kind), entry, "kind");
        }
    }
    if (root != NULL && view == VIEW_BROWSE) {
        rebuild();
    }
}

/* For the headless renderer: the search view as if this had been typed and
 * asked for. */
void page_music_demo_search(const char *text)
{
    snprintf(search_text, sizeof(search_text), "%s", text);
    snprintf(search_asked, sizeof(search_asked), "%s", text);
}

/* Whether this panel is itself playing music: the player it is set to is
 * playing. A player that was only put on show because music started on it
 * elsewhere does not count, until it is worked from this panel. */
bool page_music_playing_here(void)
{
    const player_t *player = current();
    return player != NULL && player->available && player->state == PLAY_PLAYING && !followed;
}

/* What is playing, on the player on show if it is playing, else on any. */
bool page_music_now_playing(const char **title, const char **artist, const char **player)
{
    const player_t *found = current();
    if (found == NULL || !found->available || found->state != PLAY_PLAYING) {
        found = NULL;
        for (int i = 0; i < player_count && found == NULL; i++) {
            if (players[i].available && players[i].state == PLAY_PLAYING) {
                found = &players[i];
            }
        }
    }
    if (found == NULL) {
        return false;
    }
    *title = found->title[0] != '\0' ? found->title : tr(STR_PLAYING);
    *artist = found->artist;
    *player = found->name;
    return true;
}

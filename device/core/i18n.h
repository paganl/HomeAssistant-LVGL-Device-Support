/* Fixed UI text, keyed by ID. The hub sends keys and raw values; the panel
 * translates them here. */
#ifndef PANEL_I18N_H
#define PANEL_I18N_H

#include <stdbool.h>

typedef enum {
    STR_WAITING_FOR_HUB,
    STR_UPDATE_REQUIRED,
    STR_UPDATING,
    STR_OFFLINE,
    STR_ONLINE,
    STR_COMING_SOON,
    STR_PAGE_CLIMATE,
    STR_PAGE_MUSIC,
    STR_PAGE_LIGHTS,
    STR_PAGE_ENERGY,
    STR_PAGE_EV,
    STR_PAGE_WINDER,
    STR_TARGET,
    STR_HUMIDITY,
    STR_NO_ZONES,
    STR_UNAVAILABLE,
    STR_BROWSE,
    STR_FAVOURITES,
    STR_PLAYLISTS,
    STR_RADIO,
    STR_AUDIOBOOKS,
    STR_SEARCH,
    STR_SEARCH_HINT,
    STR_SEARCHING,
    STR_NO_RESULTS,
    STR_ALL,
    STR_ARTISTS,
    STR_ALBUMS,
    STR_TRACKS,
    STR_NOTHING_PLAYING,
    STR_PLAYING,
    STR_PAUSED,
    STR_NO_PLAYERS,
    STR_NOTHING_HERE,
    STR_CHOOSE_PLAYER,
    STR_GROUP_SPEAKERS,
    STR_GROUP_MEMBERS,
    STR_GROUP_IN,
    STR_GROUP_OUT,
    STR_GROUP_NONE,
    STR_RAIN_NEXT_HOURS,
    STR_RAIN_AMOUNT,
    STR_WEATHER,
    STR_ALL_OFF,
    STR_CHOOSE_ROOM,
    STR_NO_LIGHTS,
    STR_BRIGHTNESS,
    STR_WARMTH,
    STR_COLOUR,
    STR_SATURATION,
    STR_COVER_OPEN,
    STR_COVER_CLOSED,
    STR_COVER_POSITION,
    STR_COVER_TILT,
    STR_ON,
    STR_OFF,
    STR_SOLAR,
    STR_GRID,
    STR_HOME,
    STR_BATTERY,
    STR_NOW,
    STR_TODAY,
    STR_USED,
    STR_IMPORTED,
    STR_EXPORTED,
    STR_GAS,
    STR_WATER,
    STR_NO_ENERGY,
    STR_TURNS_TODAY,
    STR_TURNS,
    STR_CLOCKWISE,
    STR_COUNTER_CLOCKWISE,
    STR_CURRENT_CYCLE,
    STR_NEXT_CYCLE,
    STR_INTERVAL,
    STR_SCHEDULE,
    STR_START,
    STR_STOP,
    STR_NO_WINDER,
    STR_RANGE,
    STR_CHARGING,
    STR_PLUGGED_IN,
    STR_UNPLUGGED,
    STR_POWER,
    STR_LIMIT,
    STR_READY_AT,
    STR_TIME_LEFT,
    STR_NO_CAR,
    STR_NOTIFICATIONS,
    STR_NO_NOTIFICATIONS,
    STR_CLEAR,
    STR_ERR_NO_RESPONSE,
    STR_ERR_FAILED,
    STR_ERR_REFUSED,
    STR_ERR_UNKNOWN_ITEM,
    STR_ERR_UNAVAILABLE,
    STR_ERR_NOT_CONFIGURED,
    STR_ERR_CANNOT_GROUP,
    STR_ERR_OFFLINE,
    STR_COUNT
} str_id_t;

/* Returns false if the language is not shipped; English stays active. */
bool i18n_set_language(const char *code);
const char *i18n_language(void);
const char *tr(str_id_t id);

/* Translate a Home Assistant key such as an HVAC mode ("heat") or action
 * ("heating"). Unknown keys are returned unchanged. */
const char *tr_key(const char *key);

/* Day of the week (0 = Sunday) and month (0 = January) names. */
const char *i18n_weekday(int day);
const char *i18n_month(int month);

/* Languages shipped in this firmware, as a JSON array body: "\"en\",\"nl\"". */
#define I18N_LANGUAGES_JSON "\"en\",\"nl\""

#endif /* PANEL_I18N_H */

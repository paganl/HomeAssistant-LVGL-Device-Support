#include <stdbool.h>
#include <string.h>

#include "i18n.h"

enum { LANG_EN, LANG_NL, LANG_COUNT };

static const char *const LANG_CODES[LANG_COUNT] = {"en", "nl"};

static const char *const STRINGS[LANG_COUNT][STR_COUNT] = {
    [LANG_EN] =
        {
            [STR_WAITING_FOR_HUB] = "Waiting for Home Assistant",
            [STR_UPDATE_REQUIRED] = "Update required",
            [STR_UPDATING] = "Updating the panel",
            [STR_OFFLINE] = "Offline",
            [STR_ONLINE] = "Online",
            [STR_COMING_SOON] = "Coming soon",
            [STR_PAGE_CLIMATE] = "Climate",
            [STR_PAGE_MUSIC] = "Music",
            [STR_PAGE_LIGHTS] = "Lights",
            [STR_PAGE_ENERGY] = "Energy",
            [STR_PAGE_EV] = "Car",
            [STR_PAGE_WINDER] = "Watch winder",
            [STR_TARGET] = "Target",
            [STR_HUMIDITY] = "Humidity",
            [STR_NO_ZONES] = "No thermostats for this panel",
            [STR_UNAVAILABLE] = "Unavailable",
            [STR_BROWSE] = "Browse",
            [STR_FAVOURITES] = "Favourites",
            [STR_PLAYLISTS] = "Playlists",
            [STR_RADIO] = "Radio",
            [STR_AUDIOBOOKS] = "Audiobooks",
            [STR_SEARCH] = "Search",
            [STR_SEARCH_HINT] = "Type an artist, album, track or station",
            [STR_SEARCHING] = "Searching...",
            [STR_NO_RESULTS] = "Nothing found",
            [STR_ALL] = "All",
            [STR_ARTISTS] = "Artists",
            [STR_ALBUMS] = "Albums",
            [STR_TRACKS] = "Tracks",
            [STR_NOTHING_PLAYING] = "Nothing playing",
            [STR_PLAYING] = "Playing",
            [STR_PAUSED] = "Paused",
            [STR_NO_PLAYERS] = "No music players found",
            [STR_NOTHING_HERE] = "Nothing here yet",
            [STR_CHOOSE_PLAYER] = "Choose a player",
            [STR_GROUP_SPEAKERS] = "Group speakers",
            [STR_GROUP_MEMBERS] = "Group members",
            [STR_GROUP_IN] = "Players in group",
            [STR_GROUP_OUT] = "Players",
            [STR_GROUP_NONE] = "No other speakers can play together with %s",
            [STR_RAIN_NEXT_HOURS] = "Chance of rain",
            [STR_RAIN_AMOUNT] = "Rain, mm an hour",
            [STR_WEATHER] = "Weather",
            [STR_ALL_OFF] = "All off",
            [STR_CHOOSE_ROOM] = "Choose a room",
            [STR_NO_LIGHTS] = "No lights yet. In Home Assistant, give lights a label named %s",
            [STR_BRIGHTNESS] = "Brightness",
            [STR_WARMTH] = "Warmth",
            [STR_COLOUR] = "Colour",
            [STR_SATURATION] = "Colour strength",
            [STR_COVER_OPEN] = "Open",
            [STR_COVER_CLOSED] = "Closed",
            [STR_COVER_POSITION] = "Position",
            [STR_COVER_TILT] = "Tilt",
            [STR_ON] = "On",
            [STR_OFF] = "Off",
            [STR_SOLAR] = "Solar",
            [STR_GRID] = "Grid",
            [STR_HOME] = "Home",
            [STR_BATTERY] = "Battery",
            [STR_NOW] = "Now",
            [STR_TODAY] = "Today",
            [STR_USED] = "Used",
            [STR_IMPORTED] = "Imported",
            [STR_EXPORTED] = "Exported",
            [STR_GAS] = "Gas",
            [STR_WATER] = "Water",
            [STR_NO_ENERGY] = "Set up the Energy dashboard in Home Assistant",
            [STR_TURNS_TODAY] = "Today's turns",
            [STR_TURNS] = "turns",
            [STR_CLOCKWISE] = "Clockwise",
            [STR_COUNTER_CLOCKWISE] = "Counter-clockwise",
            [STR_CURRENT_CYCLE] = "Current cycle",
            [STR_NEXT_CYCLE] = "Next cycle",
            [STR_INTERVAL] = "Interval",
            [STR_SCHEDULE] = "Schedule",
            [STR_START] = "Start",
            [STR_STOP] = "Stop",
            [STR_NO_WINDER] = "Choose the watch winder's entities in the LVGL Panels settings",
            [STR_RANGE] = "Range",
            [STR_CHARGING] = "Charging",
            [STR_PLUGGED_IN] = "Plugged in",
            [STR_UNPLUGGED] = "Unplugged",
            [STR_POWER] = "Power",
            [STR_LIMIT] = "Charge limit",
            [STR_READY_AT] = "Ready at",
            [STR_TIME_LEFT] = "Time left",
            [STR_NO_CAR] = "Choose the car's entities in the LVGL Panels settings",
            [STR_NOTIFICATIONS] = "Notifications",
            [STR_NO_NOTIFICATIONS] = "No notifications",
            [STR_CLEAR] = "Clear all",
            [STR_ERR_NO_RESPONSE] = "No response from Home Assistant",
            [STR_ERR_FAILED] = "Home Assistant could not do that",
            [STR_ERR_REFUSED] = "Home Assistant refused that",
            [STR_ERR_UNKNOWN_ITEM] = "That item is no longer in the library",
            [STR_ERR_UNAVAILABLE] = "That device is unavailable",
            [STR_ERR_NOT_CONFIGURED] = "Not set up in the LVGL Panels settings",
            [STR_ERR_CANNOT_GROUP] = "These speakers cannot play together",
            [STR_ERR_OFFLINE] = "Not connected to Home Assistant",
        },
    [LANG_NL] =
        {
            [STR_WAITING_FOR_HUB] = "Wachten op Home Assistant",
            [STR_UPDATE_REQUIRED] = "Update vereist",
            [STR_UPDATING] = "Paneel wordt bijgewerkt",
            [STR_OFFLINE] = "Offline",
            [STR_ONLINE] = "Online",
            [STR_COMING_SOON] = "Binnenkort",
            [STR_PAGE_CLIMATE] = "Klimaat",
            [STR_PAGE_MUSIC] = "Muziek",
            [STR_PAGE_LIGHTS] = "Verlichting",
            [STR_PAGE_ENERGY] = "Energie",
            [STR_PAGE_EV] = "Auto",
            [STR_PAGE_WINDER] = "Horlogeopwinder",
            [STR_TARGET] = "Doel",
            [STR_HUMIDITY] = "Luchtvochtigheid",
            [STR_NO_ZONES] = "Geen thermostaten voor dit paneel",
            [STR_UNAVAILABLE] = "Niet beschikbaar",
            [STR_BROWSE] = "Bladeren",
            [STR_FAVOURITES] = "Favorieten",
            [STR_PLAYLISTS] = "Afspeellijsten",
            [STR_RADIO] = "Radio",
            [STR_AUDIOBOOKS] = "Luisterboeken",
            [STR_SEARCH] = "Zoeken",
            [STR_SEARCH_HINT] = "Typ een artiest, album, nummer of zender",
            [STR_SEARCHING] = "Zoeken...",
            [STR_NO_RESULTS] = "Niets gevonden",
            [STR_ALL] = "Alles",
            [STR_ARTISTS] = "Artiesten",
            [STR_ALBUMS] = "Albums",
            [STR_TRACKS] = "Nummers",
            [STR_NOTHING_PLAYING] = "Er speelt niets",
            [STR_PLAYING] = "Speelt af",
            [STR_PAUSED] = "Gepauzeerd",
            [STR_NO_PLAYERS] = "Geen muziekspelers gevonden",
            [STR_NOTHING_HERE] = "Hier staat nog niets",
            [STR_CHOOSE_PLAYER] = "Kies een speler",
            [STR_GROUP_SPEAKERS] = "Luidsprekers groeperen",
            [STR_GROUP_MEMBERS] = "Groepsleden",
            [STR_GROUP_IN] = "Spelers in groep",
            [STR_GROUP_OUT] = "Spelers",
            [STR_GROUP_NONE] = "Geen andere luidsprekers kunnen samen spelen met %s",
            [STR_RAIN_NEXT_HOURS] = "Kans op regen",
            [STR_RAIN_AMOUNT] = "Regen, mm per uur",
            [STR_WEATHER] = "Weer",
            [STR_ALL_OFF] = "Alles uit",
            [STR_CHOOSE_ROOM] = "Kies een kamer",
            [STR_NO_LIGHTS] = "Nog geen lampen. Geef lampen in Home Assistant een label met de naam %s",
            [STR_BRIGHTNESS] = "Helderheid",
            [STR_WARMTH] = "Kleurtemperatuur",
            [STR_COLOUR] = "Kleur",
            [STR_SATURATION] = "Kleursterkte",
            [STR_COVER_OPEN] = "Open",
            [STR_COVER_CLOSED] = "Dicht",
            [STR_COVER_POSITION] = "Stand",
            [STR_COVER_TILT] = "Kanteling",
            [STR_ON] = "Aan",
            [STR_OFF] = "Uit",
            [STR_SOLAR] = "Zon",
            [STR_GRID] = "Net",
            [STR_HOME] = "Thuis",
            [STR_BATTERY] = "Batterij",
            [STR_NOW] = "Nu",
            [STR_TODAY] = "Vandaag",
            [STR_USED] = "Verbruikt",
            [STR_IMPORTED] = "Afgenomen",
            [STR_EXPORTED] = "Teruggeleverd",
            [STR_GAS] = "Gas",
            [STR_WATER] = "Water",
            [STR_NO_ENERGY] = "Stel het Energiedashboard in Home Assistant in",
            [STR_TURNS_TODAY] = "Omwentelingen vandaag",
            [STR_TURNS] = "omwentelingen",
            [STR_CLOCKWISE] = "Rechtsom",
            [STR_COUNTER_CLOCKWISE] = "Linksom",
            [STR_CURRENT_CYCLE] = "Huidige cyclus",
            [STR_NEXT_CYCLE] = "Volgende cyclus",
            [STR_INTERVAL] = "Interval",
            [STR_SCHEDULE] = "Schema",
            [STR_START] = "Start",
            [STR_STOP] = "Stop",
            [STR_NO_WINDER] = "Kies de entiteiten van de horlogeopwinder in de instellingen van LVGL Panels",
            [STR_RANGE] = "Actieradius",
            [STR_CHARGING] = "Laden",
            [STR_PLUGGED_IN] = "Aangesloten",
            [STR_UNPLUGGED] = "Niet aangesloten",
            [STR_POWER] = "Vermogen",
            [STR_LIMIT] = "Laadlimiet",
            [STR_READY_AT] = "Klaar om",
            [STR_TIME_LEFT] = "Resterend",
            [STR_NO_CAR] = "Kies de entiteiten van de auto in de instellingen van LVGL Panels",
            [STR_NOTIFICATIONS] = "Meldingen",
            [STR_NO_NOTIFICATIONS] = "Geen meldingen",
            [STR_CLEAR] = "Alles wissen",
            [STR_ERR_NO_RESPONSE] = "Geen reactie van Home Assistant",
            [STR_ERR_FAILED] = "Home Assistant kon dat niet doen",
            [STR_ERR_REFUSED] = "Home Assistant weigerde dat",
            [STR_ERR_UNKNOWN_ITEM] = "Dat item staat niet meer in de bibliotheek",
            [STR_ERR_UNAVAILABLE] = "Dat apparaat is niet beschikbaar",
            [STR_ERR_NOT_CONFIGURED] = "Niet ingesteld in de instellingen van LVGL Panels",
            [STR_ERR_CANNOT_GROUP] = "Deze luidsprekers kunnen niet samen spelen",
            [STR_ERR_OFFLINE] = "Niet verbonden met Home Assistant",
        },
};

typedef struct {
    const char *key;
    const char *text[LANG_COUNT];
} key_text_t;

static const key_text_t KEYS[] = {
    {"off", {"Off", "Uit"}},
    {"heat", {"Heat", "Verwarmen"}},
    {"cool", {"Cool", "Koelen"}},
    {"heat_cool", {"Heat/cool", "Verwarmen/koelen"}},
    {"auto", {"Auto", "Auto"}},
    {"dry", {"Dry", "Drogen"}},
    {"fan_only", {"Fan", "Ventilator"}},
    {"heating", {"Heating", "Verwarmt"}},
    {"cooling", {"Cooling", "Koelt"}},
    {"idle", {"Idle", "In rust"}},
    {"drying", {"Drying", "Droogt"}},
    {"fan", {"Fan", "Ventilator"}},
    {"charging", {"Charging", "Laden"}},
    {"complete", {"Complete", "Voltooid"}},
    {"connected", {"Plugged in", "Aangesloten"}},
    {"disconnected", {"Unplugged", "Niet aangesloten"}},
    {"car_plugged_in", {"Plugged in", "Aangesloten"}},
    {"car_charging_started", {"Charging started", "Laden gestart"}},
    {"car_charging_finished", {"Charging finished", "Laden voltooid"}},
    {"car_charging_stopped", {"Charging stopped before the limit", "Laden gestopt voor de limiet"}},
    {"music_track_skipped",
     {"Could not be played. Skipped to the next.",
      "Kon niet worden afgespeeld. Doorgegaan naar het volgende."}},
    {"music_stopped",
     {"Playback stopped: several tracks in a row failed",
      "Afspelen gestopt: meerdere nummers achter elkaar mislukt"}},
    {"music_player_unavailable", {"The speaker cannot be reached", "De luidspreker is niet bereikbaar"}},
    {"music_left_group", {"Now plays apart from its group", "Speelt nu los van de groep"}},
    {"kind_artist", {"Artist", "Artiest"}},
    {"kind_album", {"Album", "Album"}},
    {"kind_track", {"Track", "Nummer"}},
    {"kind_playlist", {"Playlist", "Afspeellijst"}},
    {"kind_radio", {"Radio", "Radio"}},
    {"kind_audiobook", {"Audiobook", "Luisterboek"}},
    {"winding", {"Winding", "Opwinden"}},
    {"paused", {"Paused", "Gepauzeerd"}},
    {"stopped", {"Stopped", "Gestopt"}},
    {"waiting", {"Waiting", "Wachten"}},
    {"sunny", {"Sunny", "Zonnig"}},
    {"clear-night", {"Clear", "Helder"}},
    {"partlycloudy", {"Partly cloudy", "Half bewolkt"}},
    {"cloudy", {"Cloudy", "Bewolkt"}},
    {"rainy", {"Rain", "Regen"}},
    {"pouring", {"Heavy rain", "Zware regen"}},
    {"lightning", {"Thunderstorm", "Onweer"}},
    {"lightning-rainy", {"Thunder and rain", "Onweer en regen"}},
    {"snowy", {"Snow", "Sneeuw"}},
    {"snowy-rainy", {"Sleet", "Natte sneeuw"}},
    {"hail", {"Hail", "Hagel"}},
    {"fog", {"Fog", "Mist"}},
    {"windy", {"Windy", "Winderig"}},
    {"windy-variant", {"Windy", "Winderig"}},
    {"exceptional", {"Severe weather", "Extreem weer"}},
};

static int current = LANG_EN;

bool i18n_set_language(const char *code)
{
    if (code != NULL) {
        for (int i = 0; i < LANG_COUNT; i++) {
            if (strcmp(code, LANG_CODES[i]) == 0) {
                current = i;
                return true;
            }
        }
    }
    current = LANG_EN;
    return false;
}

const char *i18n_language(void)
{
    return LANG_CODES[current];
}

const char *tr(str_id_t id)
{
    const char *text = STRINGS[current][id];
    return text != NULL ? text : STRINGS[LANG_EN][id];
}

const char *tr_key(const char *key)
{
    if (key == NULL) {
        return "";
    }
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if (strcmp(key, KEYS[i].key) == 0) {
            return KEYS[i].text[current];
        }
    }
    return key;
}

static const char *const WEEKDAYS[LANG_COUNT][7] = {
    {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
    {"zondag", "maandag", "dinsdag", "woensdag", "donderdag", "vrijdag", "zaterdag"},
};

static const char *const MONTHS[LANG_COUNT][12] = {
    {"January", "February", "March", "April", "May", "June", "July", "August", "September",
     "October", "November", "December"},
    {"januari", "februari", "maart", "april", "mei", "juni", "juli", "augustus", "september",
     "oktober", "november", "december"},
};

const char *i18n_weekday(int day)
{
    return WEEKDAYS[current][day >= 0 && day < 7 ? day : 0];
}

const char *i18n_month(int month)
{
    return MONTHS[current][month >= 0 && month < 12 ? month : 0];
}

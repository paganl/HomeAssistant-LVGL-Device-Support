/* Sample data, so the UI can be seen without a broker or Home Assistant. */
#include <stdio.h>
#include <string.h>

#include <time.h>

#include "panel.h"

void panel_inject(const char *suffix, const char *payload);
void panel_inject_shared(const char *suffix, const char *payload);

void panel_demo_load(const char *language)
{
    char config[256];
    snprintf(config, sizeof(config),
             "{\"contract\":1,\"language\":\"%s\",\"timezone\":\"Europe/London\","
             "\"pages\":[\"climate\",\"music\",\"lights\",\"energy\",\"ev\",\"winder\"],"
             "\"shared\":[],\"rev\":\"demo-%s\"}",
             language, language);
    bool dutch = strcmp(language, "nl") == 0;
    char climate[1024];
    snprintf(climate, sizeof(climate),
             "{\"unit\":\"\xC2\xB0"
             "C\",\"zones\":["
             "{\"key\":\"z1\",\"name\":\"%s\",\"available\":true,\"current\":20.5,"
             "\"target\":21.0,\"min\":7,\"max\":30,\"step\":0.5,\"mode\":\"heat\","
             "\"modes\":[\"off\",\"heat\",\"cool\",\"heat_cool\",\"dry\",\"fan_only\"],"
             "\"action\":\"heating\",\"humidity\":48},"
             "{\"key\":\"z2\",\"name\":\"%s\",\"available\":true,\"current\":18.2,"
             "\"target\":18.0,\"mode\":\"heat\",\"action\":\"idle\"},"
             "{\"key\":\"z3\",\"name\":\"%s\",\"available\":true,\"current\":19.4,"
             "\"target\":20.0,\"mode\":\"heat\",\"action\":\"heating\"},"
             "{\"key\":\"z4\",\"name\":\"%s\",\"available\":false}]}",
             dutch ? "Woonkamer" : "Living room", dutch ? "Slaapkamer" : "Bedroom",
             dutch ? "Keuken" : "Kitchen", dutch ? "Kantoor" : "Office");
    panel_inject("config", config);
    panel_inject("state/climate", climate);

    char music[256];
    snprintf(music, sizeof(music),
             "{\"players\":[{\"key\":\"p1\",\"name\":\"%s\"},"
             "{\"key\":\"p2\",\"name\":\"%s\"},{\"key\":\"p3\",\"name\":\"%s\"}]}",
             dutch ? "Woonkamer" : "Living room", dutch ? "Keuken" : "Kitchen",
             dutch ? "Slaapkamer" : "Bedroom");
    panel_inject("state/music", music);

    char player[384];
    snprintf(player, sizeof(player),
             "{\"available\":true,\"state\":\"playing\",\"title\":\"Blue in Green\","
             "\"artist\":\"Miles Davis\",\"album\":\"Kind of Blue\",\"duration\":337,"
             "\"position\":94,\"position_at\":%ld,\"volume\":40,\"muted\":false,\"can_group\":true,\"joinable\":[\"p2\"]}",
             (long)time(NULL));
    panel_inject_shared("media/p1/state", player);
    char lights[256];
    snprintf(lights, sizeof(lights),
             "{\"rooms\":[{\"key\":\"r1\",\"name\":\"%s\",\"kind\":\"room\"},"
             "{\"key\":\"r0\",\"name\":\"\",\"kind\":\"favourites\"},"
             "{\"key\":\"r2\",\"name\":\"%s\",\"kind\":\"room\"},"
             "{\"key\":\"r3\",\"name\":\"%s\",\"kind\":\"room\"}]}",
             dutch ? "Woonkamer" : "Living room", dutch ? "Keuken" : "Kitchen",
             dutch ? "Slaapkamer" : "Bedroom");
    panel_inject("state/lights", lights);
    panel_inject_shared(
        "lights/r1/state",
        "{\"lights\":["
        "{\"key\":\"l1\",\"name\":\"Ceiling\",\"available\":true,\"on\":true,\"brightness\":80,"
        "\"supports\":[\"brightness\",\"color_temp\"],\"color_temp\":2700,\"min_temp\":2200,\"max_temp\":6500},"
        "{\"key\":\"l2\",\"name\":\"Floor lamp\",\"available\":true,\"on\":true,\"brightness\":45,"
        "\"supports\":[\"brightness\",\"color_temp\",\"color\"],\"min_temp\":2000,\"max_temp\":6500,\"hs\":[285,70]},"
        "{\"key\":\"l3\",\"name\":\"Reading light\",\"available\":true,\"on\":false,\"supports\":[\"brightness\"]},"
        "{\"key\":\"l4\",\"name\":\"TV backlight\",\"available\":true,\"on\":true,\"brightness\":60,"
        "\"supports\":[\"brightness\",\"color\"],\"hs\":[200,90]},"
        "{\"key\":\"l5\",\"name\":\"Cabinet\",\"available\":true,\"on\":false,\"supports\":[]},"
        "{\"key\":\"l6\",\"name\":\"Window sill\",\"available\":false}],"
        "\"scenes\":[{\"key\":\"s1\",\"name\":\"Movie\"},{\"key\":\"s2\",\"name\":\"Bright\"}],"
        "\"covers\":["
        "{\"key\":\"c1\",\"name\":\"Blind\",\"available\":true,\"state\":\"open\",\"position\":60,"
        "\"tilt\":40,\"supports\":[\"position\",\"stop\",\"tilt\"]},"
        "{\"key\":\"c2\",\"name\":\"Curtains\",\"available\":true,\"state\":\"closing\","
        "\"position\":35,\"supports\":[\"position\",\"stop\"]},"
        "{\"key\":\"c3\",\"name\":\"Shutter\",\"available\":true,\"state\":\"closed\","
        "\"supports\":[]}]}");
    panel_inject_shared(
        "lights/r0/state",
        "{\"lights\":[{\"key\":\"l1\",\"name\":\"Ceiling\",\"available\":true,\"on\":true,\"brightness\":80,"
        "\"supports\":[\"brightness\"]},{\"key\":\"l7\",\"name\":\"Hall\",\"available\":true,\"on\":false,"
        "\"supports\":[]}],\"scenes\":[]}");
    panel_inject_shared(
        "lights/r2/state",
        "{\"lights\":[{\"key\":\"l8\",\"name\":\"Worktop\",\"available\":true,\"on\":false,"
        "\"supports\":[\"brightness\"]}],\"scenes\":[]}");
    panel_inject_shared(
        "lights/r3/state",
        "{\"lights\":[{\"key\":\"l9\",\"name\":\"Bedside\",\"available\":true,\"on\":true,"
        "\"brightness\":20,\"supports\":[\"brightness\"]}],\"scenes\":[]}");

    panel_inject_shared(
        "energy/today",
        "{\"available\":true,\"has_solar\":true,\"has_battery\":true,\"has_export\":true,"
        "\"import_kwh\":6.0,\"export_kwh\":1.5,\"solar_kwh\":8.3,\"battery_in_kwh\":2.0,"
        "\"battery_out_kwh\":1.2,\"consumption_kwh\":12.0,"
        "\"gas\":{\"value\":3.46,\"unit\":\"m\xC2\xB3\"},\"water\":{\"value\":312,\"unit\":\"L\"}}");
    panel_inject_shared(
        "energy/live",
        "{\"available\":true,\"grid_w\":350,\"solar_w\":2400,\"battery_w\":-500,\"home_w\":2250}");

    panel_inject_shared(
        "winder/state",
        "{\"available\":true,\"status\":\"Winding\",\"running\":true,\"can_start\":true,"
        "\"can_stop\":true,\"schedule_start\":\"06:00\",\"schedule_end\":\"23:00\","
        "\"turns_today\":122,\"turns_target\":650,\"turns_cw\":72,\"turns_ccw\":50,"
        "\"cycle_turns\":22,\"cycle_target\":25,\"next_cycle\":0.0,\"interval\":14.0}");

    char car[384];
    snprintf(car, sizeof(car),
             "{\"available\":true,\"soc_pct\":64,\"range\":212,\"range_unit\":\"km\","
             "\"status\":\"Charging\",\"plugged\":true,\"charging\":true,\"power_w\":7200,"
             "\"limit_pct\":80,\"finish_at\":%ld,\"finish_min\":null,\"can_start\":true,"
             "\"can_stop\":true}",
             (long)time(NULL) / 3600 * 3600 + 3 * 3600 + 1800);
    panel_inject_shared("ev/state", car);
    panel_inject("state/display",
                 "{\"night\":false,\"brightness\":100,\"idle_after_s\":120,\"sleep_after_s\":0}");

    long hour = (long)time(NULL) / 3600 * 3600;
    char weather[640];
    snprintf(weather, sizeof(weather),
             "{\"available\":true,\"condition\":\"rainy\",\"is_day\":true,\"temp\":11.5,"
             "\"unit\":\"\xC2\xB0"
             "C\",\"high\":14,\"low\":6,\"rain_next_hours\":["
             "{\"at\":%ld,\"mm\":0.3,\"probability\":40,\"temp\":11},"
             "{\"at\":%ld,\"mm\":1.8,\"probability\":80,\"temp\":11},"
             "{\"at\":%ld,\"mm\":3.2,\"probability\":90,\"temp\":10},"
             "{\"at\":%ld,\"mm\":0,\"probability\":10,\"temp\":9}]}",
             hour, hour + 3600, hour + 7200, hour + 10800);
    panel_inject_shared("weather", weather);
    panel_inject_shared("media/p2/state", "{\"available\":true,\"state\":\"idle\",\"volume\":25,\"can_group\":true}");
    panel_inject_shared("media/p3/state",
                        "{\"available\":true,\"state\":\"idle\",\"volume\":30,\"can_group\":true}");
    panel_inject_shared(
        "media/library",
        "{\"favourites\":[{\"key\":\"i1\",\"name\":\"Dinner jazz\",\"kind\":\"playlist\"},"
        "{\"key\":\"i2\",\"name\":\"NPO Radio 2\",\"kind\":\"radio\"},"
        "{\"key\":\"i3\",\"name\":\"Kind of Blue\",\"kind\":\"album\"}],"
        "\"playlists\":[{\"key\":\"i1\",\"name\":\"Dinner jazz\",\"kind\":\"playlist\"},"
        "{\"key\":\"i4\",\"name\":\"Focus\",\"kind\":\"playlist\"},"
        "{\"key\":\"i5\",\"name\":\"Sunday morning\",\"kind\":\"playlist\"},"
        "{\"key\":\"i6\",\"name\":\"Workout\",\"kind\":\"playlist\"}],"
        "\"audiobooks\":[{\"key\":\"i9\",\"name\":\"Dune\",\"kind\":\"audiobook\"},"
        "{\"key\":\"i10\",\"name\":\"Emma\",\"kind\":\"audiobook\"}],"
        "\"radio\":[{\"key\":\"i2\",\"name\":\"NPO Radio 2\",\"kind\":\"radio\"},"
        "{\"key\":\"i7\",\"name\":\"BBC Radio 6 Music\",\"kind\":\"radio\"},"
        "{\"key\":\"i8\",\"name\":\"Sublime\",\"kind\":\"radio\"}]}");
}

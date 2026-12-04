/* Sample data, so the UI can be seen without a broker or Home Assistant. */
#include <stdio.h>
#include <string.h>

#include "panel.h"

void panel_inject(const char *suffix, const char *payload);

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
             "\"modes\":[\"off\",\"heat\"],\"action\":\"heating\",\"humidity\":48},"
             "{\"key\":\"z2\",\"name\":\"%s\",\"available\":true,\"current\":18.2,"
             "\"target\":18.0,\"mode\":\"heat\",\"action\":\"idle\"},"
             "{\"key\":\"z3\",\"name\":\"%s\",\"available\":true,\"current\":19.4,"
             "\"target\":20.0,\"mode\":\"heat\",\"action\":\"heating\"},"
             "{\"key\":\"z4\",\"name\":\"%s\",\"available\":false}]}",
             dutch ? "Woonkamer" : "Living room", dutch ? "Slaapkamer" : "Bedroom",
             dutch ? "Keuken" : "Kitchen", dutch ? "Kantoor" : "Office");
    panel_inject("config", config);
    panel_inject("state/climate", climate);
}

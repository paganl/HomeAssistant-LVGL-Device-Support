/* The panel's side of an update. The panel runs as an ordinary user and
 * cannot replace its own program, so it only leaves a request in a folder
 * of its own; the updater service, which runs as root, does the rest:
 *
 *   <dir>/panel/update-request   written here: version, address, checksum
 *   <dir>/panel/healthy          written here once the hub's config arrived:
 *                                the version that is running and working
 *   <dir>/result                 written by the updater: "failed <version>
 *                                <reason>" or "ok <version>"
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "panel.h"
#include "update.h"

static char folder[200];
static const char *running;
static bool marked_healthy;
static time_t result_seen;
static time_t last_poll;

/* Write a small file so that a reader never sees half of it. */
static bool write_file(const char *name, const char *text)
{
    char path[280];
    char temporary[290];
    snprintf(path, sizeof(path), "%s/panel/%s", folder, name);
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    FILE *file = fopen(temporary, "w");
    if (file == NULL) {
        fprintf(stderr, "update: cannot write %s\n", temporary);
        return false;
    }
    bool written = fputs(text, file) >= 0;
    written = fclose(file) == 0 && written;
    return written && rename(temporary, path) == 0;
}

static bool request(const char *version, const char *url, const char *sha256)
{
    char text[560];
    snprintf(text, sizeof(text), "%s\n%s\n%s\n", version, url, sha256);
    printf("update: asking for %s\n", version);
    return write_file("update-request", text);
}

static void ready(void)
{
    if (!marked_healthy) {
        char text[48];
        snprintf(text, sizeof(text), "%s\n", running);
        marked_healthy = write_file("healthy", text);
    }
}

void update_init(const char *dir, const char *version)
{
    snprintf(folder, sizeof(folder), "%s", dir);
    running = version;
    panel_set_update_handler(request);
    panel_set_ready_handler(ready);
}

void update_poll(void)
{
    time_t now = time(NULL);
    if (folder[0] == '\0' || now == last_poll) {
        return;
    }
    last_poll = now;
    char path[280];
    struct stat status;
    snprintf(path, sizeof(path), "%s/result", folder);
    if (stat(path, &status) != 0 || status.st_mtime == result_seen) {
        return;
    }
    result_seen = status.st_mtime;
    char state[16] = "";
    char version[40] = "";
    char error[40] = "";
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    int fields = fscanf(file, "%15s %39s %39s", state, version, error);
    fclose(file);
    if (fields == 3 && strcmp(state, "failed") == 0) {
        fprintf(stderr, "update: %s failed (%s)\n", version, error);
        panel_report_update_failure(version, error);
    }
}

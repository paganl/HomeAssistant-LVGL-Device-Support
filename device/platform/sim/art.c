/* Album art for platforms with a network library: fetch the picture at an
 * address, decode it, and scale it to the square the music page wants.
 *
 * Fetching can take seconds, so it happens on a worker thread. The page is
 * only ever interested in the newest request: one that has been overtaken is
 * dropped when it finishes. The result is handed over on the main thread by
 * art_poll(), which the main loop calls.
 */
#include "art.h"

#ifdef PANEL_HAVE_ART
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panel.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "stb_image.h"

#define MAX_DOWNLOAD (6 * 1024 * 1024) /* a cover is far smaller than this */
#define MAX_SIDE 5000                  /* pixels; anything larger is refused */
#define TIMEOUT_SECONDS 12

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static char wanted[512];   /* the newest address asked for */
static int wanted_size;
static unsigned wanted_serial; /* goes up with every request */
static char done_url[512]; /* a finished request waiting for the main thread */
static uint8_t *done_pixels;
static int done_size;
static bool done;

typedef struct {
    uint8_t *data;
    size_t length;
} download_t;

static size_t receive(char *chunk, size_t size, size_t count, void *user)
{
    download_t *download = user;
    size_t bytes = size * count;
    if (download->length + bytes > MAX_DOWNLOAD) {
        return 0; /* stops the transfer */
    }
    uint8_t *grown = realloc(download->data, download->length + bytes);
    if (grown == NULL) {
        return 0;
    }
    memcpy(grown + download->length, chunk, bytes);
    download->data = grown;
    download->length += bytes;
    return bytes;
}

/* The middle square of the picture, averaged down (or stretched up) to
 * size x size. Returns red, green, blue for each pixel, or NULL. */
static uint8_t *square(const uint8_t *source, int width, int height, int size)
{
    uint8_t *out = malloc((size_t)size * size * 3);
    if (out == NULL) {
        return NULL;
    }
    int side = width < height ? width : height;
    int left = (width - side) / 2, top = (height - side) / 2;
    for (int y = 0; y < size; y++) {
        int y0 = top + y * side / size, y1 = top + (y + 1) * side / size;
        if (y1 <= y0) {
            y1 = y0 + 1;
        }
        for (int x = 0; x < size; x++) {
            int x0 = left + x * side / size, x1 = left + (x + 1) * side / size;
            if (x1 <= x0) {
                x1 = x0 + 1;
            }
            unsigned sum[3] = {0, 0, 0};
            for (int sy = y0; sy < y1; sy++) {
                const uint8_t *row = source + ((size_t)sy * width + x0) * 3;
                for (int sx = x0; sx < x1; sx++, row += 3) {
                    sum[0] += row[0];
                    sum[1] += row[1];
                    sum[2] += row[2];
                }
            }
            unsigned count = (unsigned)((y1 - y0) * (x1 - x0));
            uint8_t *pixel = out + ((size_t)y * size + x) * 3;
            pixel[0] = (uint8_t)(sum[0] / count);
            pixel[1] = (uint8_t)(sum[1] / count);
            pixel[2] = (uint8_t)(sum[2] / count);
        }
    }
    return out;
}

static uint8_t *fetch(const char *url, int size)
{
    download_t download = {NULL, 0};
    CURL *curl = curl_easy_init();
    if (curl == NULL) {
        return NULL;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    /* Web addresses only: never a file on this machine. */
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);

    uint8_t *pixels = NULL;
    if (result != CURLE_OK) {
        /* Say which address and what the server answered, so that a cover
         * that does not appear can be traced. */
        fprintf(stderr, "art: %s (HTTP %ld) for %s\n", curl_easy_strerror(result), status, url);
    } else {
        int width = 0, height = 0, channels = 0;
        if (!stbi_info_from_memory(download.data, (int)download.length, &width, &height,
                                   &channels) ||
            width < 1 || height < 1 || width > MAX_SIDE || height > MAX_SIDE) {
            fprintf(stderr, "art: not a JPEG or PNG the panel can show\n");
        } else {
            uint8_t *decoded = stbi_load_from_memory(download.data, (int)download.length, &width,
                                                     &height, &channels, 3);
            if (decoded != NULL) {
                pixels = square(decoded, width, height, size);
                stbi_image_free(decoded);
            }
        }
    }
    free(download.data);
    return pixels;
}

static void *worker(void *unused)
{
    (void)unused;
    unsigned seen = 0;
    for (;;) {
        char url[sizeof(wanted)];
        int size;
        pthread_mutex_lock(&lock);
        while (wanted_serial == seen) {
            pthread_cond_wait(&wake, &lock);
        }
        seen = wanted_serial;
        snprintf(url, sizeof(url), "%s", wanted);
        size = wanted_size;
        pthread_mutex_unlock(&lock);

        uint8_t *pixels = fetch(url, size);

        pthread_mutex_lock(&lock);
        if (wanted_serial == seen) {
            /* Still the newest request: leave it for the main thread. */
            free(done_pixels);
            done_pixels = pixels;
            done_size = size;
            snprintf(done_url, sizeof(done_url), "%s", url);
            done = true;
        } else {
            free(pixels);
        }
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

static void request(const char *url, int size)
{
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        return;
    }
    pthread_mutex_lock(&lock);
    snprintf(wanted, sizeof(wanted), "%s", url);
    wanted_size = size;
    wanted_serial++;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

void art_init(void)
{
    pthread_t thread;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (pthread_create(&thread, NULL, worker, NULL) != 0) {
        fprintf(stderr, "art: cannot start; covers will not be shown\n");
        return;
    }
    pthread_detach(thread);
    panel_set_art_fetcher(request);
}

void art_poll(void)
{
    char url[sizeof(done_url)];
    uint8_t *pixels;
    int size;
    pthread_mutex_lock(&lock);
    if (!done) {
        pthread_mutex_unlock(&lock);
        return;
    }
    done = false;
    pixels = done_pixels;
    done_pixels = NULL;
    size = done_size;
    snprintf(url, sizeof(url), "%s", done_url);
    pthread_mutex_unlock(&lock);
    panel_art_ready(url, pixels, size);
    free(pixels);
}
#else
void art_init(void)
{
}

void art_poll(void)
{
}
#endif

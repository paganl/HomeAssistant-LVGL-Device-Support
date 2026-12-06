/* Touch read straight from the Linux input device, for the Raspberry Pi.
 *
 * SDL's own touch handling depends on which window has focus, which is not
 * dependable when drawing straight to the display with no desktop. Reading
 * the kernel's events directly does not depend on SDL at all.
 */
#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "lvgl.h"
#include "touch.h"

static int fd = -1;
static int min_x, max_x, min_y, max_y;
static int raw_x, raw_y, slot;
static bool down;
static bool reported;

static bool has_bit(const unsigned long *bits, int bit)
{
    return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

/* A touchscreen reports absolute positions, as multi-touch or single-touch. */
static bool is_touchscreen(int device, bool *multitouch)
{
    unsigned long bits[(ABS_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
    if (ioctl(device, EVIOCGBIT(EV_ABS, sizeof(bits)), bits) < 0) {
        return false;
    }
    *multitouch = has_bit(bits, ABS_MT_POSITION_X) && has_bit(bits, ABS_MT_POSITION_Y);
    return *multitouch || (has_bit(bits, ABS_X) && has_bit(bits, ABS_Y));
}

static void read_range(int code, int *low, int *high, int fallback)
{
    struct input_absinfo range;
    if (ioctl(fd, EVIOCGABS(code), &range) == 0 && range.maximum > range.minimum) {
        *low = range.minimum;
        *high = range.maximum;
    } else {
        *low = 0;
        *high = fallback - 1;
    }
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    lv_display_t *display = lv_indev_get_display(indev);
    struct input_event event;
    while (read(fd, &event, sizeof(event)) == (ssize_t)sizeof(event)) {
        if (event.type == EV_ABS) {
            switch (event.code) {
            case ABS_MT_SLOT:
                slot = event.value;
                break;
            case ABS_MT_TRACKING_ID:
                /* Only the first finger is followed. */
                if (slot == 0) {
                    down = event.value >= 0;
                }
                break;
            case ABS_MT_POSITION_X:
                if (slot == 0) {
                    raw_x = event.value;
                }
                break;
            case ABS_MT_POSITION_Y:
                if (slot == 0) {
                    raw_y = event.value;
                }
                break;
            case ABS_X:
                raw_x = event.value;
                break;
            case ABS_Y:
                raw_y = event.value;
                break;
            default:
                break;
            }
        } else if (event.type == EV_KEY && event.code == BTN_TOUCH) {
            down = event.value != 0;
        }
    }
    /* The untransformed size: LVGL turns the point itself when the display
     * is rotated. */
    int width = lv_display_get_original_horizontal_resolution(display);
    int height = lv_display_get_original_vertical_resolution(display);
    data->point.x = (int32_t)((int64_t)(raw_x - min_x) * width / (max_x - min_x + 1));
    data->point.y = (int32_t)((int64_t)(raw_y - min_y) * height / (max_y - min_y + 1));
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (down && !reported) {
        reported = true;
        printf("touch: first touch at %d,%d\n", (int)data->point.x, (int)data->point.y);
        fflush(stdout);
    }
}

bool touch_init(lv_display_t *display, const char *choice)
{
    char path[280] = "";
    bool multitouch = false;
    if (strcmp(choice, "auto") != 0) {
        snprintf(path, sizeof(path), "%s", choice);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) {
            fprintf(stderr, "touch: cannot open %s: %s\n", path, strerror(errno));
            return false;
        }
        is_touchscreen(fd, &multitouch);
    } else {
        /* The first input device that is a touchscreen, preferring multi-touch. */
        int denied = 0;
        DIR *dir = opendir("/dev/input");
        struct dirent *entry;
        while (dir != NULL && (entry = readdir(dir)) != NULL) {
            if (strncmp(entry->d_name, "event", 5) != 0) {
                continue;
            }
            char candidate[280];
            snprintf(candidate, sizeof(candidate), "/dev/input/%s", entry->d_name);
            int device = open(candidate, O_RDONLY | O_NONBLOCK);
            if (device < 0) {
                denied += errno == EACCES;
                continue;
            }
            bool multi = false;
            if (is_touchscreen(device, &multi) && (fd < 0 || (multi && !multitouch))) {
                if (fd >= 0) {
                    close(fd);
                }
                fd = device;
                multitouch = multi;
                snprintf(path, sizeof(path), "%s", candidate);
            } else {
                close(device);
            }
        }
        if (dir != NULL) {
            closedir(dir);
        }
        if (fd < 0) {
            fprintf(stderr, "touch: no touchscreen found under /dev/input%s\n",
                    denied > 0 ? " (some devices could not be opened: is this user in the "
                                 "input group?)"
                               : "");
            return false;
        }
    }
    char name[96] = "unknown";
    ioctl(fd, EVIOCGNAME(sizeof(name)), name);
    read_range(multitouch ? ABS_MT_POSITION_X : ABS_X, &min_x, &max_x,
               lv_display_get_original_horizontal_resolution(display));
    read_range(multitouch ? ABS_MT_POSITION_Y : ABS_Y, &min_y, &max_y,
               lv_display_get_original_vertical_resolution(display));
    printf("touch: %s (%s), x %d-%d, y %d-%d\n", path, name, min_x, max_x, min_y, max_y);
    fflush(stdout);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_touch);
    lv_indev_set_display(indev, display);
    return true;
}
#else
#include <stdio.h>

#include "touch.h"

bool touch_init(lv_display_t *display, const char *choice)
{
    (void)display;
    (void)choice;
    fprintf(stderr, "touch: --touch is only available on Linux\n");
    return false;
}
#endif

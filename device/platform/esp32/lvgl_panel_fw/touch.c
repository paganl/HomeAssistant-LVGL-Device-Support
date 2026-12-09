/* Touch on the JC3248W535. The AXS15231B answers on I2C: write a fixed
 * request, read back eight bytes holding the number of fingers and where the
 * first one is, already in screen pixels.
 *
 * While a finger rests on the glass the controller does not report it on
 * every read: some come back empty. Taken at face value those look like the
 * finger lifting and coming down again, which turns one long press into
 * several taps. So a finger only counts as lifted once several reads in a
 * row have come back empty and a short while has passed. Both, because a
 * slow redraw can keep the next read waiting longer than that while. */
#include "driver/i2c_master.h"
#include "esp_log.h"

#include "board.h"

#define RELEASE_AFTER_MS 120
#define RELEASE_AFTER_READS 3

static const char *TAG = "touch";
static i2c_master_dev_handle_t device;

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    LV_UNUSED(indev);
    static const uint8_t request[11] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x08};
    static int32_t last_x, last_y;
    static uint32_t last_seen;
    static int empty_reads;
    static bool down;
    uint8_t reply[8] = {0};

    bool seen = i2c_master_transmit(device, request, sizeof(request), 20) == ESP_OK &&
                i2c_master_receive(device, reply, sizeof(reply), 20) == ESP_OK &&
                reply[0] == 0 && reply[1] != 0;
    int32_t x = ((reply[2] & 0x0F) << 8) | reply[3];
    int32_t y = ((reply[4] & 0x0F) << 8) | reply[5];
    if (!seen || x >= BOARD_WIDTH || y >= BOARD_HEIGHT) {
        /* Nothing reported: still down unless that has gone on for a while.
         * LVGL wants the last position either way. */
        if (down && ++empty_reads >= RELEASE_AFTER_READS &&
            lv_tick_elaps(last_seen) > RELEASE_AFTER_MS) {
            down = false;
        }
        data->point.x = last_x;
        data->point.y = last_y;
        data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        return;
    }
    last_x = x;
    last_y = y;
    last_seen = lv_tick_get();
    empty_reads = 0;
    down = true;
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
}

void touch_init(lv_display_t *display)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_TOUCH_SDA,
        .scl_io_num = BOARD_TOUCH_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = {.enable_internal_pullup = true},
    };
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_TOUCH_ADDRESS,
        .scl_speed_hz = 400000,
    };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bus_config, &bus) != ESP_OK ||
        i2c_master_bus_add_device(bus, &device_config, &device) != ESP_OK) {
        ESP_LOGE(TAG, "cannot open the touch controller; the panel will not respond to touch");
        return;
    }
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_touch);
    lv_indev_set_display(indev, display);
}

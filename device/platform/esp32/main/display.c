/* The display of the JC3248W535: an AXS15231B driven over quad SPI.
 *
 * Two things shape this file. The controller cannot be told to start
 * drawing part-way down the screen over quad SPI, so every refresh sends the
 * whole frame from the top. And the pixels LVGL draws sit in PSRAM in the
 * processor's byte order, while the SPI driver wants memory it can use for
 * DMA and the panel wants the high byte first. So LVGL draws straight into
 * one full frame (direct mode), and each refresh that frame is copied out a
 * strip at a time, bytes swapped, through a small buffer in internal memory.
 */
#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "board.h"

#define LCD_HOST SPI2_HOST
#define STRIP_LINES 30
#define STRIP_BYTES (BOARD_WIDTH * STRIP_LINES * 2)

/* Over quad SPI every command is an opcode and a 24-bit address that carries
 * the command: 0x02 for a command with its parameters on one line, 0x32 for
 * pixels on four lines. */
#define QSPI_COMMAND(command) ((0x02u << 24) | ((uint32_t)(command) << 8))
#define QSPI_PIXELS(command) ((0x32u << 24) | ((uint32_t)(command) << 8))

#define LCD_SLEEP_OUT 0x11
#define LCD_INVERT_OFF 0x20
#define LCD_DISPLAY_ON 0x29
#define LCD_COLUMNS 0x2A
#define LCD_ROWS 0x2B
#define LCD_WRITE 0x2C
#define LCD_WRITE_CONTINUE 0x3C
#define LCD_MADCTL 0x36
#define LCD_PIXEL_FORMAT 0x3A

static const char *TAG = "display";

static esp_lcd_panel_io_handle_t io;
static SemaphoreHandle_t strip_sent;
static uint8_t *strip;
static uint16_t *frame;

static bool on_strip_sent(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *data,
                          void *user)
{
    LV_UNUSED(panel_io);
    LV_UNUSED(data);
    LV_UNUSED(user);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(strip_sent, &woken);
    return woken == pdTRUE;
}

static void command(uint8_t code, const uint8_t *parameters, size_t count)
{
    esp_lcd_panel_io_tx_param(io, (int)QSPI_COMMAND(code), parameters, count);
}

/* Send the whole frame, top to bottom. */
static void send_frame(void)
{
    const uint8_t columns[] = {0, 0, (BOARD_WIDTH - 1) >> 8, (BOARD_WIDTH - 1) & 0xFF};
    const uint8_t rows[] = {0, 0, (BOARD_HEIGHT - 1) >> 8, (BOARD_HEIGHT - 1) & 0xFF};
    command(LCD_COLUMNS, columns, sizeof(columns));
    command(LCD_ROWS, rows, sizeof(rows));

    for (int y = 0; y < BOARD_HEIGHT; y += STRIP_LINES) {
        int lines = BOARD_HEIGHT - y < STRIP_LINES ? BOARD_HEIGHT - y : STRIP_LINES;
        size_t pixels = (size_t)BOARD_WIDTH * lines;
        const uint16_t *src = frame + (size_t)y * BOARD_WIDTH;
        uint16_t *dst = (uint16_t *)strip;
        for (size_t i = 0; i < pixels; i++) {
            dst[i] = (uint16_t)((src[i] << 8) | (src[i] >> 8));
        }
        /* The first strip starts the frame; the rest carry on from it. */
        int code = (int)QSPI_PIXELS(y == 0 ? LCD_WRITE : LCD_WRITE_CONTINUE);
        if (esp_lcd_panel_io_tx_color(io, code, strip, pixels * 2) != ESP_OK) {
            ESP_LOGW(TAG, "could not send a strip");
            return;
        }
        /* The strip buffer is reused, so wait until this one has gone. */
        xSemaphoreTake(strip_sent, pdMS_TO_TICKS(200));
    }
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    LV_UNUSED(area);
    LV_UNUSED(pixels);
    /* In direct mode LVGL calls this once for each changed area. The frame
     * is complete at the last of them, and that is when it goes out. */
    if (lv_display_flush_is_last(display)) {
        send_frame();
    }
    lv_display_flush_ready(display);
}

static void panel_start(void)
{
    /* The start-up sequence ESPHome uses for this board, which is known to
     * work on it. There is no reset line and no software reset. */
    static const uint8_t unlock[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5A, 0xA5};
    static const uint8_t lock[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    vTaskDelay(pdMS_TO_TICKS(10));
    command(0xBB, unlock, sizeof(unlock));
    command(0xC1, (const uint8_t[]){0x33}, 1);
    command(0xBB, lock, sizeof(lock));
    command(LCD_PIXEL_FORMAT, (const uint8_t[]){0x55}, 1); /* 16 bits a pixel */
    command(LCD_MADCTL, (const uint8_t[]){0x00}, 1);       /* portrait, RGB */
    command(LCD_INVERT_OFF, NULL, 0);
    /* Sleep-out is only allowed 120 ms after power-on. */
    int64_t since_boot_ms = esp_timer_get_time() / 1000;
    if (since_boot_ms < 120) {
        vTaskDelay(pdMS_TO_TICKS(120 - since_boot_ms));
    }
    command(LCD_SLEEP_OUT, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    command(LCD_DISPLAY_ON, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
}

static void backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num = BOARD_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

void display_set_backlight(int percent)
{
    if (percent < 0) {
        percent = 0;
    } else if (percent > 100) {
        percent = 100;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)(1023 * percent / 100));
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

lv_display_t *display_init(void)
{
    backlight_init();

    const spi_bus_config_t bus = {
        .sclk_io_num = BOARD_LCD_CLK,
        .data0_io_num = BOARD_LCD_D0,
        .data1_io_num = BOARD_LCD_D1,
        .data2_io_num = BOARD_LCD_D2,
        .data3_io_num = BOARD_LCD_D3,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
        .max_transfer_sz = STRIP_BYTES + 8,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    strip_sent = xSemaphoreCreateBinary();
    const esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = BOARD_LCD_CS,
        .dc_gpio_num = -1,
        .spi_mode = 0,
        .pclk_hz = BOARD_LCD_HZ,
        .trans_queue_depth = 4,
        .on_color_trans_done = on_strip_sent,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .flags = {.quad_mode = 1},
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io));
    panel_start();

    size_t frame_bytes = (size_t)BOARD_WIDTH * BOARD_HEIGHT * 2;
    frame = heap_caps_calloc(1, frame_bytes, MALLOC_CAP_SPIRAM);
    strip = heap_caps_malloc(STRIP_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (frame == NULL || strip == NULL) {
        ESP_LOGE(TAG, "no memory for the frame buffer (is PSRAM enabled?)");
        abort();
    }

    lv_display_t *display = lv_display_create(BOARD_WIDTH, BOARD_HEIGHT);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, frame, NULL, frame_bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);

    /* Show black before the light comes on, not whatever the panel held. */
    send_frame();
    display_set_backlight(100);
    return display;
}

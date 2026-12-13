/* Pins, panel detection and init sequence follow Espressif's esp-box-3 BSP
 * (Apache-2.0). The BSP itself is not used: it pulls in LVGL, audio and more. */
#include "lcd.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_ili9341.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define PIN_MOSI      6
#define PIN_CLK       7
#define PIN_CS        5
#define PIN_DC        4
#define PIN_RST       48 /* active high, shared with touch */
#define PIN_BACKLIGHT 47
#define STRIPS        2

static const char *TAG = "lcd";
static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t strips_free;
static uint16_t *strip[STRIPS];

static const ili9341_lcd_init_cmd_t box3_init[] = {
    {0xC8, (uint8_t[]){0xFF, 0x93, 0x42}, 3, 0},
    {0xC0, (uint8_t[]){0x0E, 0x0E}, 2, 0},
    {0xC5, (uint8_t[]){0xD0}, 1, 0},
    {0xC1, (uint8_t[]){0x02}, 1, 0},
    {0xB4, (uint8_t[]){0x02}, 1, 0},
    {0xE0, (uint8_t[]){0x00, 0x03, 0x08, 0x06, 0x13, 0x09, 0x39, 0x39, 0x48, 0x02, 0x0a, 0x08, 0x17, 0x17, 0x0F}, 15, 0},
    {0xE1, (uint8_t[]){0x00, 0x28, 0x29, 0x01, 0x0d, 0x03, 0x3f, 0x33, 0x52, 0x04, 0x0f, 0x0e, 0x37, 0x38, 0x0F}, 15, 0},
    {0xB1, (uint8_t[]){0x00, 0x1B}, 2, 0},
    {0x36, (uint8_t[]){0x08}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0xB7, (uint8_t[]){0x06}, 1, 0},
    {0x11, (uint8_t[]){0}, 0, 120},
    {0x29, (uint8_t[]){0}, 0, 20},
};

static bool IRAM_ATTR strip_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    (void)io, (void)e, (void)ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(strips_free, &woken);
    return woken == pdTRUE;
}

void lcd_init(bool st7789) {
    const size_t bytes = LCD_W * LCD_STRIP_H * sizeof(uint16_t);
    strips_free = xSemaphoreCreateCounting(STRIPS, STRIPS);
    for (int i = 0; i < STRIPS; i++) {
        strip[i] = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        assert(strip[i]);
    }
    ESP_ERROR_CHECK(ledc_timer_config(&(ledc_timer_config_t){
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    }));
    ESP_ERROR_CHECK(ledc_channel_config(&(ledc_channel_config_t){
        .gpio_num = PIN_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0, /* dark until the first frame has been drawn */
    }));

    const spi_bus_config_t bus = {
        .sclk_io_num = PIN_CLK,
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = bytes,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .trans_queue_depth = 4,
        .on_color_trans_done = strip_sent,
    };
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &io_cfg, &io));

    ESP_LOGI(TAG, "panel: %s", st7789 ? "ST7789" : "ILI9342C");
    ili9341_vendor_config_t vendor = {
        .init_cmds = box3_init,
        .init_cmds_size = sizeof(box3_init) / sizeof(box3_init[0]),
    };
    esp_lcd_panel_dev_config_t cfg = {
        .reset_gpio_num = PIN_RST,
        .flags.reset_active_high = 1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
        .vendor_config = st7789 ? NULL : &vendor,
    };
    ESP_ERROR_CHECK(st7789 ? esp_lcd_new_panel_st7789(io, &cfg, &panel) : esp_lcd_new_panel_ili9341(io, &cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
}

void lcd_brightness(int percent) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 * percent / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void lcd_draw(lcd_render_fn render) {
    for (int y = 0, i = 0; y < LCD_H; y += LCD_STRIP_H, i = (i + 1) % STRIPS) {
        xSemaphoreTake(strips_free, portMAX_DELAY);
        render(y, strip[i]);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, LCD_W, y + LCD_STRIP_H, strip[i]));
    }
}

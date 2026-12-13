#include "input.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lcd_touch_tt21100.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lcd.h"

#define PIN_SDA 8
#define PIN_SCL 18
#define POLL_MS 15

static const char *TAG = "input";
static i2c_master_bus_handle_t bus;
static esp_lcd_touch_handle_t touch;
static QueueHandle_t events;

static bool present(uint8_t addr) {
    return i2c_master_probe(bus, addr, 100) == ESP_OK;
}

bool input_panel_is_st7789(void) {
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &bus));
    /* BOX-3 units with a TT21100 touch controller have an ST7789 panel. */
    return present(ESP_LCD_TOUCH_IO_I2C_TT21100_ADDRESS);
}

static esp_err_t find_touch(void) {
    esp_lcd_touch_config_t cfg = {
        .x_max = LCD_W,
        .y_max = LCD_H,
        .rst_gpio_num = GPIO_NUM_NC, /* shared with the LCD reset */
        .int_gpio_num = GPIO_NUM_NC, /* polled */
    };
    esp_lcd_panel_io_i2c_config_t gt = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    esp_lcd_panel_io_i2c_config_t tt = ESP_LCD_TOUCH_IO_I2C_TT21100_CONFIG();
    esp_lcd_panel_io_handle_t io;
    if (present(ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP)) gt.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    if (present(gt.dev_addr)) {
        gt.scl_speed_hz = 400000;
        ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &gt, &io), TAG, "io");
        ESP_LOGI(TAG, "touch: GT911 at 0x%02x", (unsigned)gt.dev_addr);
        return esp_lcd_touch_new_i2c_gt911(io, &cfg, &touch);
    }
    ESP_RETURN_ON_FALSE(present(tt.dev_addr), ESP_ERR_NOT_FOUND, TAG, "no touch controller");
    cfg.flags.mirror_x = 1;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &tt, &io), TAG, "io");
    ESP_LOGI(TAG, "touch: TT21100");
    return esp_lcd_touch_new_i2c_tt21100(io, &cfg, &touch);
}

static void input_task(void *arg) {
    (void)arg;
    input_event_t last = {0};
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (esp_lcd_touch_read_data(touch) != ESP_OK) continue;
        esp_lcd_touch_point_data_t p;
        uint8_t n = 0, button = 0;
        esp_lcd_touch_get_data(touch, &p, &n, 1);
#if CONFIG_ESP_LCD_TOUCH_MAX_BUTTONS > 0
        esp_lcd_touch_get_button_state(touch, 0, &button);
#endif
        input_event_t e = {.down = n > 0, .button = button != 0, .x = last.x, .y = last.y};
        if (n) e.x = p.x, e.y = p.y;
        if (e.down != last.down || e.button != last.button || e.x != last.x || e.y != last.y) {
            if (e.down && !last.down) ESP_LOGI(TAG, "touch %d,%d", e.x, e.y);
            if (e.button && !last.button) ESP_LOGI(TAG, "button");
            xQueueSend(events, &e, portMAX_DELAY);
            last = e;
        }
    }
}

void input_start(int core) {
    events = xQueueCreate(32, sizeof(input_event_t));
    if (find_touch() != ESP_OK) {
        ESP_LOGE(TAG, "continuing without touch");
        return;
    }
    xTaskCreatePinnedToCore(input_task, "input", 4096, NULL, 6, NULL, core);
}

bool input_next(input_event_t *e) {
    return xQueueReceive(events, e, 0);
}

void input_inject(input_event_t e) {
    xQueueSend(events, &e, portMAX_DELAY);
}

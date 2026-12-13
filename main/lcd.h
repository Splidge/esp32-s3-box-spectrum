/* ESP32-S3-BOX-3 320x240 SPI LCD, drawn in DMA strips. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LCD_W       320
#define LCD_H       240
#define LCD_STRIP_H 16

void lcd_init(bool st7789);
void lcd_brightness(int percent);
/* Draws rows [y, y + LCD_STRIP_H) into dst as byte-swapped RGB565. */
typedef void (*lcd_render_fn)(int y, uint16_t *dst);
void lcd_draw(lcd_render_fn render);

static inline uint16_t lcd_rgb(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
    return (uint16_t)((c << 8) | (c >> 8));
}

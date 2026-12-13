/* User settings, kept across power cycles. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { HOLD_OFF, HOLD_ON, HOLD_DECAY, HOLD_COUNT };
#define SPEED_COUNT   5
#define PALETTE_COUNT 4
#define GAIN_MAX      82

typedef struct {
    uint16_t mhz, span;
    int16_t gain;     /* -1 = automatic */
    int16_t floor_db; /* bottom of the scale when auto_range is off */
    uint16_t range_db;
    uint8_t speed, hold, auto_range, palette, brightness;
} settings_t;

#define SETTINGS_DEFAULT \
    {.mhz = 2442, .span = 80, .gain = 40, .floor_db = 8, .range_db = 55, .speed = 4, .hold = HOLD_OFF, .auto_range = 1, .palette = 0, .brightness = 90}

extern settings_t cfg;

void settings_load(void);
void settings_save(void);

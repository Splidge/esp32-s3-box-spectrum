/* Touchscreen and the red circle button below it. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool down, button;
    int16_t x, y;
} input_event_t;

/* Finds the touch controller. Call after the LCD reset (they share the pin),
 * except input_panel_is_st7789(), which is needed to choose the LCD driver. */
bool input_panel_is_st7789(void);
void input_start(int core);
bool input_next(input_event_t *e);
void input_inject(input_event_t e); /* simulated touches from the USB console */

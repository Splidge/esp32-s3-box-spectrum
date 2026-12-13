/* Spectrum trace and waterfall, computed one display strip at a time, with a
 * small paletted canvas for text and controls. No hardware access. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lcd.h"
#include "sdr.h"

#define HEADER_H 24
#define TRACE_Y  HEADER_H
#define TRACE_H  92
#define AXIS_H   12
#define AXIS_Y   (TRACE_Y + TRACE_H)
#define FALL_Y   (AXIS_Y + AXIS_H)
#define FALL_H   (LCD_H - FALL_Y)
#define CHAN_H   9 /* channel numbers along the top of the trace */

/* Touch targets: the panel is about 6.5 px/mm, so nothing is under 11 mm. */
#define TILE   80 /* menu grid: 4 x 3 tiles */
#define BAR_H  72 /* minus / done / plus bar */
#define BAR_Y  (LCD_H - BAR_H)

/* Canvas rows: header, channel numbers, axis, then either the bar or the text
 * lines of the three menu rows (tile backgrounds are drawn on the fly). */
#define CANVAS_CHAN HEADER_H
#define CANVAS_AXIS (CANVAS_CHAN + CHAN_H)
#define CANVAS_OVER (CANVAS_AXIS + AXIS_H)
#define TILE_TEXT_H 34
#define TILE_TEXT_Y 23 /* within the tile */
#define CANVAS_H    (CANVAS_OVER + 3 * TILE_TEXT_H)

typedef enum { VIEW_LIVE, VIEW_MENU, VIEW_BAR } view_mode_t;

enum { C_BACK, C_INK, C_DIM, C_ACCENT, C_BUTTON, C_PRESSED, C_AMBER, C_COUNT };

extern int view_shift;  /* pixels the picture is dragged right, until the radio retunes */
extern view_mode_t view_mode;
extern int view_pressed; /* highlighted menu tile, or -1 */

void view_init(void);
void view_update(const sdr_frame_t *f);
void view_restart(void); /* forget peak hold and auto-range history */
void view_render(int y, uint16_t *dst);
void view_set_palette(int palette);
const float *view_levels(float *floor_db);

void gfx_rect(int x, int y, int w, int h, uint8_t colour);
void gfx_text(int x, int y, int scale, uint8_t colour, const char *s);
int gfx_text_width(int scale, const char *s);
/* Frequency scale and channel numbers for a centre that may be mid-drag. */
void view_draw_axis(float centre_mhz, int span);

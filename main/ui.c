#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "view.h"

#define MHZ_MIN   2402
#define MHZ_MAX   2484
#define DRAG_PX   12
#define REPEAT_AFTER_MS 450
#define REPEAT_EVERY_MS 120
#define IDLE_MS   15000 /* menus close by themselves */

bool ui_paused;

/* Menu tiles, left to right, top to bottom. */
enum { CHANNEL, SPAN, GAIN, SPEED, HOLD, COLOUR, FLOOR, RANGE, BRIGHT, PAUSE, FULL_BAND, CLOSE, TILES };
static const char *const labels[TILES] = {"CHAN",  "SPAN",  "GAIN",   "SPEED", "PEAK", "COLOUR",
                                          "FLOOR", "RANGE", "BRIGHT", "PAUSE", "FULL", "CLOSE"};

static struct {
    bool down, dragging;
    int x0, y0, x;
    int direction; /* -1 / +1 while that end of the bar is held */
    int64_t repeat_at, last;
} t;
static int item; /* setting shown in the bar */

static int clamp(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static void resume(void) {
    ui_paused = false; /* retuning needs live data */
}

static int channel(void) { /* 1..13, 0 = full band, -1 = somewhere else */
    if (cfg.span == 80) return cfg.mhz == 2442 ? 0 : -1;
    int ch = (cfg.mhz - 2407) / 5;
    return (cfg.mhz - 2407) % 5 == 0 && ch >= 1 && ch <= 13 ? ch : -1;
}

static void full_band(void) {
    cfg.mhz = 2442, cfg.span = 80;
    resume();
}

static void step_channel(int d) {
    int ch = channel();
    if (ch < 0) { /* from between channels, go to the next one in that direction */
        float exact = (cfg.mhz - 2407) / 5.0f;
        ch = d > 0 ? (int)ceilf(exact) : (int)floorf(exact);
    } else {
        ch += d;
    }
    if (ch < 1) {
        full_band();
        return;
    }
    if (cfg.span == 80) cfg.span = 40;
    cfg.mhz = 2407 + 5 * clamp(ch, 1, 13);
    resume();
}

static void step_span(int d) {
    static const uint8_t spans[] = {16, 40, 80};
    int i = cfg.span == 16 ? 0 : cfg.span == 40 ? 1 : 2;
    cfg.span = spans[clamp(i + d, 0, 2)];
    if (cfg.span == 80) cfg.mhz = 2442;
    resume();
}

static void adjust(int d) {
    float floor_db;
    switch (item) {
    case CHANNEL: step_channel(d); break;
    case SPAN: step_span(d); break;
    case GAIN: /* below the lowest step is automatic */
        if (cfg.gain < 0) cfg.gain = d > 0 ? 10 : -1;
        else cfg.gain = cfg.gain + 2 * d < 10 ? -1 : clamp(cfg.gain + 2 * d, 10, GAIN_MAX);
        resume();
        break;
    case SPEED: cfg.speed = clamp(cfg.speed + d, 0, SPEED_COUNT - 1); break;
    case HOLD:
        cfg.hold = (cfg.hold + HOLD_COUNT + d) % HOLD_COUNT;
        view_restart();
        break;
    case COLOUR: cfg.palette = (cfg.palette + PALETTE_COUNT + d) % PALETTE_COUNT; break;
    case FLOOR: /* the first press takes over from automatic; below -20 returns to it */
        view_levels(&floor_db);
        if (cfg.auto_range) cfg.floor_db = (int16_t)lroundf(floor_db);
        cfg.auto_range = cfg.floor_db + 2 * d < -20;
        cfg.floor_db = clamp(cfg.floor_db + 2 * d, -20, 80);
        break;
    case RANGE: cfg.range_db = clamp(cfg.range_db + 5 * d, 20, 90); break;
    case BRIGHT: cfg.brightness = clamp(cfg.brightness + 10 * d, 10, 100); break;
    }
}

static bool repeats(void) { /* short lists only step once per press */
    return item == GAIN || item == FLOOR || item == RANGE || item == BRIGHT;
}

static void tap_tile(int i) {
    view_mode = VIEW_LIVE;
    if (i == PAUSE) ui_paused = !ui_paused;
    else if (i == FULL_BAND) full_band();
    else if (i != CLOSE) item = i, view_mode = VIEW_BAR;
}

static float mhz_per_px(void) {
    return (float)cfg.span / LCD_W;
}

static int drag_limit(int dx) {
    return clamp(dx, (int)((cfg.mhz - MHZ_MAX) / mhz_per_px()), (int)((cfg.mhz - MHZ_MIN) / mhz_per_px()));
}

static int tile_at(int x, int y) {
    return y / TILE * 4 + x / TILE;
}

/* Live: drag pans, a tap anywhere opens the menu. Menu: one tile per setting.
 * Bar: its left and right thirds step the value; a tap anywhere else is "done". */
void ui_touch(bool down, int x, int y, int64_t now) {
    x = clamp(x, 0, LCD_W - 1), y = clamp(y, 0, LCD_H - 1);
    t.last = now;
    if (down && !t.down) {
        t.down = true, t.dragging = false, t.direction = 0;
        t.x0 = t.x = x, t.y0 = y;
        if (view_mode == VIEW_MENU) view_pressed = tile_at(x, y);
        if (view_mode == VIEW_BAR && y >= BAR_Y && (x < LCD_W / 3 || x >= LCD_W - LCD_W / 3)) {
            t.direction = x < LCD_W / 3 ? -1 : 1;
            t.repeat_at = now + REPEAT_AFTER_MS;
            adjust(t.direction);
        }
    } else if (down) {
        t.x = x;
        if (view_mode == VIEW_MENU) { /* sliding to another tile selects that one */
            view_pressed = tile_at(x, y);
            return;
        }
        bool picture = !(view_mode == VIEW_BAR && t.y0 >= BAR_Y);
        if (picture && abs(x - t.x0) > DRAG_PX) t.dragging = true;
        if (t.dragging) view_shift = drag_limit(x - t.x0);
    } else if (t.down) {
        t.down = false;
        if (view_mode == VIEW_MENU) {
            int i = view_pressed;
            view_pressed = -1;
            if (i >= 0) tap_tile(i);
        } else if (t.dragging) {
            int mhz = cfg.mhz - (int)lroundf(drag_limit(t.x - t.x0) * mhz_per_px());
            if (mhz == cfg.mhz) view_shift = 0;
            else resume(); /* view_shift is cleared when the retuned picture arrives */
            cfg.mhz = (uint16_t)mhz;
        } else if (!t.direction) {
            view_mode = view_mode == VIEW_LIVE ? VIEW_MENU : VIEW_LIVE;
        }
        t.direction = 0;
    }
}

void ui_button(bool down) {
    if (!down) return;
    if (view_mode == VIEW_LIVE) ui_paused = !ui_paused;
    else view_mode = VIEW_LIVE, view_pressed = -1;
}

void ui_tick(int64_t now) {
    if (t.down && t.direction && now >= t.repeat_at && repeats()) {
        t.repeat_at = now + REPEAT_EVERY_MS;
        adjust(t.direction);
    }
    if (!t.down && view_mode != VIEW_LIVE && now - t.last > IDLE_MS) view_mode = VIEW_LIVE;
}

static void centred(int x, int w, int y, int scale, uint8_t colour, const char *s) {
    gfx_text(x + (w - gfx_text_width(scale, s)) / 2, y, scale, colour, s);
}

static void value_text(int i, char *s, size_t n) {
    static const char *const speeds[SPEED_COUNT] = {"1/S", "4/S", "8/S", "15/S", "30/S"};
    static const char *const holds[HOLD_COUNT] = {"OFF", "ON", "DECAY"};
    static const char *const colours[PALETTE_COUNT] = {"FIRE", "GREEN", "TURBO", "GREY"};
    switch (i) {
    case CHANNEL:
        if (channel() > 0) snprintf(s, n, "CH %d", channel());
        else snprintf(s, n, channel() ? "%d" : "ALL", cfg.mhz);
        break;
    case SPAN: snprintf(s, n, "%d MHz", cfg.span); break;
    case GAIN: snprintf(s, n, cfg.gain < 0 ? "AUTO" : "%d", cfg.gain); break;
    case SPEED: snprintf(s, n, "%s", speeds[cfg.speed]); break;
    case HOLD: snprintf(s, n, "%s", holds[cfg.hold]); break;
    case COLOUR: snprintf(s, n, "%s", colours[cfg.palette]); break;
    case FLOOR: snprintf(s, n, cfg.auto_range ? "AUTO" : "%d dB", cfg.floor_db); break;
    case RANGE: snprintf(s, n, "%d dB", cfg.range_db); break;
    case BRIGHT: snprintf(s, n, "%d%%", cfg.brightness); break;
    case PAUSE: snprintf(s, n, "%s", ui_paused ? "ON" : "OFF"); break;
    case FULL_BAND: snprintf(s, n, "BAND"); break;
    default: s[0] = 0;
    }
}

static void draw_menu(void) {
    char s[16];
    gfx_rect(0, CANVAS_OVER, LCD_W, 3 * TILE_TEXT_H, C_BACK);
    for (int i = 0; i < TILES; i++) {
        int x = i % 4 * TILE, y = CANVAS_OVER + i / 4 * TILE_TEXT_H;
        value_text(i, s, sizeof(s));
        centred(x, TILE, s[0] ? y : y + 10, 2, C_INK, labels[i]);
        centred(x, TILE, y + 20, 2, i == FULL_BAND ? C_INK : C_AMBER, s);
    }
}

static void draw_bar(void) {
    char s[16];
    const int third = LCD_W / 3, y = CANVAS_OVER;
    gfx_rect(0, y, LCD_W, BAR_H, C_BACK);
    gfx_rect(2, y + 2, third - 4, BAR_H - 4, t.direction < 0 ? C_PRESSED : C_BUTTON);
    gfx_rect(LCD_W - third + 2, y + 2, third - 4, BAR_H - 4, t.direction > 0 ? C_PRESSED : C_BUTTON);
    centred(0, third, y + 16, 6, C_INK, "-");
    centred(LCD_W - third, third, y + 16, 6, C_INK, "+");
    value_text(item, s, sizeof(s));
    centred(third, LCD_W - 2 * third, y + 6, 2, C_DIM, labels[item]);
    centred(third, LCD_W - 2 * third, y + 28, 2, C_AMBER, s);
    centred(third, LCD_W - 2 * third, y + 52, 2, C_INK, "DONE");
}

void ui_draw(float fps) {
    char s[16];
    const float centre = cfg.mhz - view_shift * mhz_per_px();
    char where[8] = "";
    if (!view_shift && channel() >= 0) value_text(CHANNEL, where, sizeof(where));
    if (view_mode == VIEW_MENU) {
        draw_menu();
        return;
    }

    gfx_rect(0, 0, LCD_W, HEADER_H, C_BACK);
    snprintf(s, sizeof(s), "%d", (int)lroundf(centre));
    gfx_text(4, 5, 2, C_INK, s);
    gfx_text(54, 4, 1, C_DIM, "MHz");
    gfx_text(54, 13, 1, C_AMBER, where);
    snprintf(s, sizeof(s), "%d", cfg.span);
    gfx_text(100, 5, 2, C_INK, s);
    gfx_text(126, 4, 1, C_DIM, "MHz");
    gfx_text(126, 13, 1, C_DIM, "SPAN");
    bool hold = cfg.hold != HOLD_OFF;
    gfx_text(178, 4, 1, ui_paused ? C_AMBER : hold ? C_ACCENT : C_DIM, ui_paused ? "PAUSED" : hold ? "HOLD" : "LIVE");
    if (cfg.gain < 0) strcpy(s, "AGC");
    else snprintf(s, sizeof(s), "GAIN %d", cfg.gain);
    gfx_text(178, 13, 1, C_DIM, s);
    snprintf(s, sizeof(s), "%d", (int)(fps + 0.5f));
    gfx_text(238, 4, 1, C_DIM, s);
    gfx_text(238, 13, 1, C_DIM, "FPS");
    for (int i = 0; i < 3; i++) gfx_rect(292, 6 + i * 5, 20, 2, C_DIM); /* hint: tap for the menu */
    view_draw_axis(centre, cfg.span);
    if (view_mode == VIEW_BAR) draw_bar();
}

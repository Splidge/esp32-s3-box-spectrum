#include "view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "settings.h"

#define NO_DATA (-99.0f)

int view_shift;
view_mode_t view_mode;
int view_pressed = -1;

static float mean_db[LCD_W], peak_db[LCD_W], hold_db[LCD_W], row_db[LCD_W];
static uint8_t mean_y[LCD_W], peak_y[LCD_W]; /* height above the trace's bottom */
static uint8_t (*fall)[LCD_W];               /* circular, fall_top = newest */
static uint8_t (*canvas)[LCD_W];
static bool guide[LCD_W];
static int fall_top, row_frames;
static unsigned shown_mhz, shown_span;
static int shown_gain;
static float floor_db;
static bool ranged;
static uint16_t lut[256];

static const uint8_t palettes[PALETTE_COUNT][9][3] = {
    /* inferno */ {{0, 0, 4}, {31, 12, 72}, {85, 15, 109}, {136, 34, 106}, {186, 54, 85}, {227, 89, 51}, {249, 140, 10}, {249, 201, 50}, {252, 255, 164}},
    /* viridis */ {{68, 1, 84}, {71, 44, 122}, {59, 81, 139}, {44, 113, 142}, {33, 144, 141}, {39, 173, 129}, {92, 200, 99}, {170, 220, 50}, {253, 231, 37}},
    /* turbo */ {{48, 18, 59}, {70, 98, 215}, {54, 170, 249}, {26, 228, 182}, {114, 254, 94}, {200, 239, 52}, {250, 186, 57}, {246, 107, 25}, {122, 4, 3}},
    /* grey */ {{0, 0, 0}, {32, 32, 32}, {64, 64, 64}, {96, 96, 96}, {128, 128, 128}, {160, 160, 160}, {192, 192, 192}, {224, 224, 224}, {255, 255, 255}},
};

/* 5x7 column glyphs, LSB at the top. */
static const struct {
    char c;
    uint8_t col[5];
} font[] = {
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}}, {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}}, {'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
    {'3', {0x21, 0x41, 0x45, 0x4B, 0x31}}, {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}}, {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
    {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}}, {'7', {0x01, 0x71, 0x09, 0x05, 0x03}}, {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x06, 0x49, 0x49, 0x29, 0x1E}}, {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}}, {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}}, {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}}, {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}}, {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}}, {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}}, {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}}, {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}}, {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}}, {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}}, {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}}, {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}}, {'S', {0x46, 0x49, 0x49, 0x49, 0x31}}, {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}}, {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}}, {'W', {0x7F, 0x20, 0x18, 0x20, 0x7F}},
    {'X', {0x63, 0x14, 0x08, 0x14, 0x63}}, {'Y', {0x03, 0x04, 0x78, 0x04, 0x03}}, {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
    {'d', {0x38, 0x44, 0x44, 0x48, 0x7F}}, {'z', {0x44, 0x64, 0x54, 0x4C, 0x44}}, {'-', {0x08, 0x08, 0x08, 0x08, 0x08}}, {'+', {0x08, 0x08, 0x3E, 0x08, 0x08}},
    {'/', {0x20, 0x10, 0x08, 0x04, 0x02}}, {'.', {0x00, 0x60, 0x60, 0x00, 0x00}}, {'%', {0x23, 0x13, 0x08, 0x64, 0x62}},
};

void gfx_rect(int x, int y, int w, int h, uint8_t colour) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < CANVAS_H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < LCD_W; i++) canvas[j][i] = colour;
}

void gfx_text(int x, int y, int scale, uint8_t colour, const char *s) {
    for (; *s; s++, x += 6 * scale)
        for (unsigned g = 0; g < sizeof(font) / sizeof(font[0]); g++)
            if (font[g].c == *s)
                for (int c = 0; c < 5; c++)
                    for (int r = 0; r < 7; r++)
                        if ((font[g].col[c] >> r) & 1) gfx_rect(x + c * scale, y + r * scale, scale, scale, colour);
}

int gfx_text_width(int scale, const char *s) {
    return ((int)strlen(s) * 6 - 1) * scale;
}

void view_set_palette(int palette) {
    const uint8_t(*a)[3] = palettes[palette];
    for (int i = 0; i < 256; i++) {
        int k = i >> 5, t = i & 31;
        uint8_t c[3];
        for (int j = 0; j < 3; j++) c[j] = (uint8_t)(a[k][j] + (a[k + 1][j] - a[k][j]) * t / 32);
        lut[i] = lcd_rgb(c[0], c[1], c[2]);
    }
}

void view_init(void) {
    fall = heap_caps_calloc(FALL_H, LCD_W, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    canvas = heap_caps_calloc(CANVAS_H, LCD_W, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    assert(fall && canvas);
    for (int x = 0; x < LCD_W; x++) hold_db[x] = row_db[x] = NO_DATA;
    view_set_palette(0);
}

void view_restart(void) {
    ranged = false;
    for (int x = 0; x < LCD_W; x++) hold_db[x] = NO_DATA;
}

/* Keeps the waterfall history under the right frequencies after a retune. */
static void remap_history(const sdr_frame_t *f) {
    static int16_t from[LCD_W];
    static uint8_t row[LCD_W];
    for (int x = 0; x < LCD_W; x++) {
        float mhz = f->mhz + (x + 0.5f - LCD_W / 2) * f->span / LCD_W;
        float old = (mhz - shown_mhz) * LCD_W / shown_span + LCD_W / 2;
        from[x] = old >= 0 && old < LCD_W ? (int16_t)old : -1;
    }
    for (int y = 0; y < FALL_H; y++) {
        memcpy(row, fall[y], LCD_W);
        for (int x = 0; x < LCD_W; x++) fall[y][x] = from[x] < 0 ? 0 : row[from[x]];
    }
}

static float to_db(float p) {
    return 10.0f * log10f(p + 0.01f);
}

static int clampi(float v, int hi) {
    return v < 0 ? 0 : v > hi ? hi : (int)v;
}

static void auto_range(void) {
    /* The floor follows the 25th percentile of the mean trace. */
    static uint16_t hist[256];
    memset(hist, 0, sizeof(hist));
    for (int x = 0; x < LCD_W; x++) hist[clampi((mean_db[x] + 20.0f) * 2.0f, 255)]++;
    int n = 0, h = 0;
    while (h < 255 && (n += hist[h]) < LCD_W / 4) h++;
    float target = h / 2.0f - 20.0f - 4.0f;
    floor_db = ranged ? floor_db + (target - floor_db) * 0.05f : target;
    ranged = true;
}

void view_update(const sdr_frame_t *f) {
    static const uint8_t frames_per_row[SPEED_COUNT] = {30, 8, 4, 2, 1};
    if (!f->ffts) return;
    if (f->mhz != shown_mhz || f->span != shown_span || f->gain != shown_gain) {
        if (shown_span && (f->mhz != shown_mhz || f->span != shown_span)) {
            remap_history(f);
            view_shift = 0;
        }
        shown_mhz = f->mhz, shown_span = f->span, shown_gain = f->gain;
        row_frames = 0;
        for (int x = 0; x < LCD_W; x++) row_db[x] = NO_DATA;
        view_restart();
    }
    const float scale = 1.0f / f->ffts;
    for (int x = 0; x < LCD_W; x++) {
        /* Columns cover -span/2..+span/2; each shows its strongest bin. */
        unsigned lo = x * SDR_FFT / LCD_W, hi = (x + 1) * SDR_FFT / LCD_W;
        float mean = 0;
        uint32_t peak = 0;
        for (unsigned k = lo; k < hi; k++) {
            unsigned bin = (k + SDR_FFT / 2) % SDR_FFT;
            if (f->sum[bin] > mean) mean = f->sum[bin];
            if (f->max[bin] > peak) peak = f->max[bin];
        }
        mean_db[x] = to_db(mean * scale);
        peak_db[x] = to_db((float)peak);
        if (cfg.hold == HOLD_DECAY) hold_db[x] -= 0.4f; /* about 12 dB/s */
        if (cfg.hold == HOLD_OFF || peak_db[x] > hold_db[x]) hold_db[x] = peak_db[x];
        if (peak_db[x] > row_db[x]) row_db[x] = peak_db[x];
    }
    if (cfg.auto_range) auto_range();
    else floor_db = cfg.floor_db;

    const float up = (float)TRACE_H / cfg.range_db;
    for (int x = 0; x < LCD_W; x++) {
        mean_y[x] = (uint8_t)clampi((mean_db[x] - floor_db) * up, TRACE_H - 1);
        peak_y[x] = (uint8_t)clampi((hold_db[x] - floor_db) * up, TRACE_H - 1);
    }
    if (++row_frames >= frames_per_row[cfg.speed]) {
        /* Peak power keeps short Wi-Fi bursts visible in the waterfall. */
        row_frames = 0;
        fall_top = (fall_top + FALL_H - 1) % FALL_H;
        for (int x = 0; x < LCD_W; x++) {
            fall[fall_top][x] = (uint8_t)clampi((row_db[x] - floor_db) * (255.0f / cfg.range_db), 255);
            row_db[x] = NO_DATA;
        }
    }
}

void view_draw_axis(float centre, int span) {
    char s[8];
    const float px = (float)LCD_W / span, first = centre - span / 2.0f;
    const int step = span == 80 ? 10 : span == 40 ? 5 : 2;
    gfx_rect(0, CANVAS_CHAN, LCD_W, CHAN_H + AXIS_H, C_BACK);
    memset(guide, 0, sizeof(guide));
    for (int mhz = ((int)first / step) * step; mhz <= first + span; mhz += step) {
        int x = (int)lroundf((mhz - first) * px);
        gfx_rect(x, CANVAS_AXIS, 1, 2, C_INK);
        snprintf(s, sizeof(s), "%d", mhz);
        if (x >= 12 && x < LCD_W - 12) gfx_text(x - 11, CANVAS_AXIS + 4, 1, C_INK, s);
    }
    for (int ch = 1; ch <= 13; ch++) {
        int x = (int)lroundf((2407 + 5 * ch - first) * px);
        bool main = ch == 1 || ch == 6 || ch == 11;
        snprintf(s, sizeof(s), "%d", ch);
        int w = gfx_text_width(1, s);
        if (x - w / 2 >= 0 && x + w / 2 < LCD_W) gfx_text(x - w / 2, CANVAS_CHAN + 2, 1, main ? C_AMBER : C_DIM, s);
        if (main && x >= 0 && x < LCD_W) guide[x] = true;
    }
}

void view_render(int y0, uint16_t *dst) {
    const uint16_t black = 0, grid = lcd_rgb(32, 40, 48), bar = lcd_rgb(16, 24, 32);
    const uint16_t fill = lcd_rgb(0, 70, 90), line = lcd_rgb(60, 230, 255), peak = lcd_rgb(255, 170, 40);
    const uint16_t marker = lcd_rgb(90, 70, 24);
    const uint16_t colour[C_COUNT] = {bar,
                                      lcd_rgb(225, 230, 235),
                                      lcd_rgb(125, 140, 150),
                                      line,
                                      lcd_rgb(40, 56, 70),
                                      lcd_rgb(0, 110, 140),
                                      peak};
    const bool hold = cfg.hold != HOLD_OFF;
    for (int y = y0; y < y0 + LCD_STRIP_H; y++, dst += LCD_W) {
        if (view_mode == VIEW_MENU) {
            const int row = y / TILE, ly = y % TILE, t = ly - TILE_TEXT_Y;
            const uint8_t *src = t >= 0 && t < TILE_TEXT_H ? canvas[CANVAS_OVER + row * TILE_TEXT_H + t] : NULL;
            for (int x = 0; x < LCD_W; x++) {
                int lx = x % TILE, c = src ? src[x] : C_BACK;
                bool gap = ly < 2 || ly >= TILE - 2 || lx < 2 || lx >= TILE - 2;
                if (!gap && c == C_BACK) c = view_pressed == row * 4 + x / TILE ? C_PRESSED : C_BUTTON;
                dst[x] = colour[gap ? C_BACK : c];
            }
        } else if (y >= FALL_Y && !(view_mode == VIEW_BAR && y >= BAR_Y)) {
            const uint8_t *row = fall[(fall_top + y - FALL_Y) % FALL_H];
            for (int x = 0; x < LCD_W; x++) {
                int s = x - view_shift;
                dst[x] = s >= 0 && s < LCD_W ? lut[row[s]] : black;
            }
        } else if (y >= TRACE_Y && y < AXIS_Y) {
            const int h = AXIS_Y - 1 - y, t = y - TRACE_Y;
            const uint16_t back = h % 18 == 0 ? grid : black;
            for (int x = 0; x < LCD_W; x++) {
                uint16_t c = guide[x] && (y & 2) && t >= CHAN_H ? marker : back;
                int s = x - view_shift;
                if (s >= 0 && s < LCD_W) {
                    int m = mean_y[s], a = s ? mean_y[s - 1] : m, p = peak_y[s], b = s ? peak_y[s - 1] : p;
                    if (h >= (a < m ? a : m) && h <= (a < m ? m : a)) c = line;
                    else if (hold ? h >= (b < p ? b : p) && h <= (b < p ? p : b) : h == p) c = peak;
                    else if (h < m) c = fill;
                }
                if (t < CHAN_H && canvas[CANVAS_CHAN + t][x]) c = colour[canvas[CANVAS_CHAN + t][x]];
                dst[x] = c;
            }
        } else {
            const uint8_t *src = canvas[y < HEADER_H ? y : y < FALL_Y ? y - AXIS_Y + CANVAS_AXIS : y - BAR_Y + CANVAS_OVER];
            for (int x = 0; x < LCD_W; x++) dst[x] = colour[src[x]];
        }
    }
}

const float *view_levels(float *floor_out) {
    *floor_out = floor_db;
    return mean_db;
}

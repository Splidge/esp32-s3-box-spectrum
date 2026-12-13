/* Host check of the real renderer and touch logic. The simulated band has a
 * 20 MHz burst on channel 6 and a carrier at 2470 MHz, whatever the tuning.
 * Writes <dir>/<name>.ppm for each state. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../main/settings.h"
#include "../main/ui.h"
#include "../main/view.h"

settings_t cfg = SETTINGS_DEFAULT;
static int64_t ms;
static const char *dir;

static void frames(int n) {
    static sdr_frame_t f;
    for (; n--; ms += 33) {
        memset(&f, 0, sizeof(f));
        f.mhz = cfg.mhz, f.span = cfg.span, f.gain = cfg.gain, f.ffts = 100;
        for (int k = 0; k < (int)SDR_FFT; k++) {
            float mhz = cfg.mhz + (k - 512) * (float)cfg.span / SDR_FFT, p = 20 + rand() % 10, peak = p * 6;
            if (mhz > 2428 && mhz < 2446 && ms / 33 % 12 < 5) p += 5000, peak += 60000;
            if (mhz > 2469.9 && mhz < 2470.1) p += 20000, peak += 25000;
            int bin = (k + 512) % SDR_FFT;
            f.sum[bin] = p * f.ffts, f.max[bin] = peak;
        }
        ui_tick(ms);
        if (!ui_paused) view_update(&f);
        ui_draw(30);
    }
}
static void tap(int x, int y) {
    ui_touch(true, x, y, ms);
    ui_touch(false, x, y, ms + 50);
}
static void shot(const char *name) {
    static uint16_t px[LCD_H * LCD_W];
    char path[256];
    for (int y = 0; y < LCD_H; y += LCD_STRIP_H) view_render(y, px + y * LCD_W);
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *o = fopen(path, "wb");
    fprintf(o, "P6\n%d %d\n255\n", LCD_W, LCD_H);
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        uint16_t c = (uint16_t)(px[i] << 8 | px[i] >> 8);
        fputc((c >> 11) << 3, o), fputc(((c >> 5) & 63) << 2, o), fputc((c & 31) << 3, o);
    }
    fclose(o);
}

int main(int argc, char **argv) {
    dir = argc > 1 ? argv[1] : ".";
    view_init();
    frames(130);
    shot("1-all");

    tap(160, 100); /* anywhere */
    assert(view_mode == VIEW_MENU);
    frames(1);
    shot("2-menu");
    tap(40, 40); /* CHAN */
    assert(view_mode == VIEW_BAR);
    tap(300, 200);
    assert(cfg.mhz == 2412 && cfg.span == 40);
    for (int i = 0; i < 5; i++) tap(300, 200);
    assert(cfg.mhz == 2437);
    frames(60);
    shot("3-bar");
    tap(160, 200); /* DONE */
    assert(view_mode == VIEW_LIVE);

    tap(160, 100), tap(120, 40), tap(20, 200); /* SPAN - */
    assert(cfg.span == 16 && cfg.mhz == 2437);
    tap(160, 60); /* tapping the picture is also done */
    assert(view_mode == VIEW_LIVE);
    frames(5);

    ui_touch(true, 100, 80, ms); /* drag right 100 px = 5 MHz down at 16 MHz span */
    ui_touch(true, 200, 80, ms);
    assert(view_shift == 100 && cfg.mhz == 2437);
    ui_draw(30);
    shot("4-dragging");
    ui_touch(false, 200, 80, ms);
    assert(cfg.mhz == 2432 && view_mode == VIEW_LIVE);
    frames(1);
    assert(view_shift == 0);
    for (int i = 0; i < 30; i++) { /* cannot leave the band */
        ui_touch(true, 0, 80, ms), ui_touch(true, 319, 80, ms), ui_touch(false, 319, 80, ms);
        frames(1);
    }
    assert(cfg.mhz >= 2402 && cfg.mhz <= 2403);
    tap(160, 100), tap(200, 200); /* FULL BAND */
    assert(cfg.mhz == 2442 && cfg.span == 80 && view_mode == VIEW_LIVE);

    int gain = cfg.gain;
    tap(160, 100), tap(200, 40), tap(300, 200);
    assert(cfg.gain == gain + 2);
    ui_touch(true, 20, 200, ms); /* hold "-" all the way down to automatic */
    frames(200);
    ui_touch(false, 20, 200, ms);
    assert(cfg.gain == -1 && view_mode == VIEW_BAR);
    ui_touch(true, 20, 200, ms), ui_touch(true, 200, 200, ms), ui_touch(false, 200, 200, ms);
    assert(cfg.mhz == 2442); /* sliding on the bar does not pan */
    ui_button(true), ui_button(false);
    assert(view_mode == VIEW_LIVE && !ui_paused);

    tap(160, 100), tap(40, 120), tap(300, 200), tap(160, 200); /* PEAK on */
    assert(cfg.hold == HOLD_ON);
    tap(160, 100), tap(200, 120), tap(20, 200), tap(160, 200); /* FLOOR -: leaves auto */
    assert(!cfg.auto_range);
    tap(160, 100), tap(120, 120), tap(300, 200), tap(160, 200); /* COLOUR */
    assert(cfg.palette == 1);
    frames(60);
    shot("5-hold-viridis");
    tap(160, 100), tap(120, 200); /* PAUSE */
    assert(ui_paused && view_mode == VIEW_LIVE);
    ui_button(true), ui_button(false);
    assert(!ui_paused);
    tap(160, 100), tap(300, 200); /* CLOSE */
    assert(view_mode == VIEW_LIVE);
    tap(160, 100);
    frames(500); /* idle menus close */
    assert(view_mode == VIEW_LIVE);
    puts("ok");
}

/* Standalone 2.4 GHz spectrum display for the ESP32-S3-BOX-3.
 * Core 0: radio snapshots and FFTs. Core 1: drawing, touch and the USB console. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "input.h"
#include "lcd.h"
#include "sdr.h"
#include "settings.h"
#include "ui.h"
#include "view.h"

#define SAVE_AFTER_MS 2000 /* write flash once the user stops changing things */

static volatile bool shot_wanted;

/* Re-renders the current view as hex so a PC can check the real output. */
static void send_screenshot(void) {
    static uint16_t buf[LCD_W * LCD_STRIP_H];
    static char line[LCD_W * 4 + 1];
    static const char hex[] = "0123456789abcdef";
    printf("SHOT %d %d\n", LCD_W, LCD_H);
    fflush(stdout);
    for (int y = 0; y < LCD_H; y += LCD_STRIP_H) {
        view_render(y, buf);
        const uint8_t *p = (const uint8_t *)buf;
        for (int r = 0; r < LCD_STRIP_H; r++) {
            for (int i = 0; i < LCD_W * 2; i++, p++) line[2 * i] = hex[*p >> 4], line[2 * i + 1] = hex[*p & 15];
            line[LCD_W * 4] = '\n';
            /* Bypass stdio: it drops characters when the PC reads slowly. */
            for (size_t sent = 0; sent < sizeof(line);) {
                int n = usb_serial_jtag_write_bytes(line + sent, sizeof(line) - sent, pdMS_TO_TICKS(500));
                if (n <= 0) return;
                sent += n;
            }
        }
    }
    puts("SHOTEND");
}

/* Passes changed settings on to the hardware and saves them once they settle. */
static void apply_settings(int64_t now) {
    static settings_t applied, saved;
    static int64_t changed;
    static bool started;
    if (!started) applied = saved = cfg, started = true;
    if (memcmp(&applied, &cfg, sizeof(cfg))) {
        if (applied.mhz != cfg.mhz || applied.span != cfg.span) sdr_tune(cfg.mhz, cfg.span);
        if (applied.gain != cfg.gain) sdr_set_gain(cfg.gain);
        if (applied.palette != cfg.palette) view_set_palette(cfg.palette);
        if (applied.brightness != cfg.brightness) lcd_brightness(cfg.brightness);
        applied = cfg;
        changed = now;
    } else if (memcmp(&saved, &cfg, sizeof(cfg)) && now - changed > SAVE_AFTER_MS) {
        settings_save();
        saved = cfg;
        printf("SAVED\n");
    }
}

static void display_task(void *arg) {
    (void)arg;
    const sdr_frame_t *f = NULL;
    float fps = 0;
    bool lit = false, button = false;
    unsigned frames = 0, ffts = 0, snaps = 0, clipped = 0, errors = 0;
    int64_t mark = esp_timer_get_time();
    for (;;) {
        f = sdr_next_frame(f);
        ffts += f->ffts, snaps += f->snapshots, clipped += f->clipped, errors += f->errors;
        int64_t ms = esp_timer_get_time() / 1000;
        input_event_t e;
        while (input_next(&e)) {
            ui_touch(e.down, e.x, e.y, ms);
            if (e.button != button) ui_button(button = e.button);
        }
        ui_tick(ms);
        apply_settings(ms);
        if (!ui_paused) view_update(f);
        ui_draw(fps);
        lcd_draw(view_render);
        if (!lit) lcd_brightness(cfg.brightness), lit = true;
        frames++;
        int64_t now = esp_timer_get_time();
        if (now - mark >= 1000000) {
            float s = (now - mark) / 1e6f, floor_db;
            fps = frames / s;
            const float *db = view_levels(&floor_db);
            printf("STAT fps=%.1f fft/s=%.0f snap/s=%.0f clip=%u err=%u gain=%d mhz=%u span=%u floor=%.1f heap=%u block=%u\n", fps,
                   ffts / s, snaps / s, clipped, errors, f->gain, f->mhz, f->span, floor_db,
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            printf("LEVELS");
            for (int x = 0; x < LCD_W; x += 8) printf(" %.0f", db[x]);
            printf("\n");
            frames = ffts = snaps = clipped = errors = 0;
            mark = now;
        }
        if (shot_wanted) {
            shot_wanted = false;
            send_screenshot();
        }
    }
}

/* Commands for testing over USB:
 *   s                     screenshot
 *   t <x> <y> [ms]        tap, or hold for ms
 *   d <x0> <x1> <y> [1]   drag; with 1, keep the finger down
 *   u                     lift the finger
 *   b                     press the red circle button */
static void run_command(const char *line) {
    static int x, y;
    int a, b, c, d = 0;
    if (line[0] == 's') {
        shot_wanted = true;
    } else if (line[0] == 't' && (c = 60, sscanf(line + 1, "%d %d %d", &a, &b, &c) >= 2)) {
        input_inject((input_event_t){.down = true, .x = a, .y = b});
        vTaskDelay(pdMS_TO_TICKS(c));
        input_inject((input_event_t){.x = a, .y = b});
    } else if (line[0] == 'd' && sscanf(line + 1, "%d %d %d %d", &a, &b, &c, &d) >= 3) {
        for (int i = 0; i <= 10; i++) {
            x = a + (b - a) * i / 10, y = c;
            input_inject((input_event_t){.down = true, .x = x, .y = y});
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (!d) input_inject((input_event_t){.x = x, .y = y});
    } else if (line[0] == 'u') {
        input_inject((input_event_t){.x = x, .y = y});
    } else if (line[0] == 'b') {
        input_inject((input_event_t){.button = true});
        input_inject((input_event_t){0});
    }
}

static void console_task(void *arg) {
    (void)arg;
    char line[40];
    unsigned n = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n' && c != '\r') {
            if (n < sizeof(line) - 1) line[n++] = c;
            continue;
        }
        line[n] = 0;
        if (n) run_command(line);
        n = 0;
    }
}

void app_main(void) {
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 4096, .rx_buffer_size = 256};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    settings_load();
    view_init();
    view_set_palette(cfg.palette);
    lcd_init(input_panel_is_st7789());
    input_start(1);
    sdr_start(cfg.mhz, cfg.span, cfg.gain, 0);
    xTaskCreatePinnedToCore(display_task, "display", 6144, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(console_task, "console", 4096, NULL, 2, NULL, 1);
}

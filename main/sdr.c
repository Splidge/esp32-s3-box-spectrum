/* ESP32-S3 snapshot receiver.
 *
 * The register sequence, tuning and gain handling are adapted from ESP-SDR
 * main/targets/esp32s3/receiver.c (https://github.com/ESPARGOS/esp-sdr,
 * GPL-3.0-or-later). ESP-SDR's continuous S3 mode needs a single-core RTOS and
 * masked interrupts on both cores, so this uses its one-shot capture instead:
 * the hardware fills one 64 KiB SRAM bank, stops, and an ordinary pinned task
 * computes the spectra while the other core keeps drawing. */
#include "sdr.h"

#include <math.h>
#include <string.h>
#include "dsps_fft2r.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "heap_memory_layout.h"
#include "soc/soc.h"

#include "rx_bandwidth.h"
#include "rx_lo.h"
#include "rx_recalibration.h"
#include "spectrum_dc.h"

static const char *TAG = "sdr";

#define IQ_BASE 0x3fcd0000
#define IQ_END  0x3fce0000
SOC_RESERVE_MEMORY_REGION(IQ_BASE, IQ_END, rf_capture);

#define IQ             ((volatile uint32_t *)IQ_BASE)
#define IQ_WORDS       16380u
#define BLOCKS         (IQ_WORDS / SDR_FFT)
#define MARKER         0xa5a0055au
#define SRAM_OWNER_REG 0x600c101cu
#define DUMP_CTRL_REG  0x60033d5cu
#define DUMP_LANE_REG  0x60033d90u
#define DUMP_DONE      (1u << 18)
#define DUMP_TRIGGER   (1u << 19)
#define GAIN_REG       0x6001c02cu

extern void stop_tx_tone(unsigned);
extern void rom_pbus_workmode(void);
extern void rom_pbus_xpd_rx_on(unsigned);
extern void rom_pbus_xpd_tx_off(void);
extern void rom_set_rxclk_en(unsigned);
extern void set_chanfreq(unsigned, unsigned);
extern void set_rf_freq_offset(unsigned, unsigned, int);
extern bool rx_gain_verified_apply(bool manual, unsigned index);
extern bool rx_gain_verified_check(unsigned index);
extern int s3_fft2r_sc16_rnd(int16_t *data, int n, int16_t *w);
extern void s3_unpack_iq10_win(const uint32_t *src, int16_t *dst, const int16_t *win2, unsigned groups8);

unsigned spectrum_dc_mode = 1;

/* Required by the RF test archive; no shell is exposed. */
int cmd_parse(char *cmd, char *name, int *argc, char **argv) {
    (void)cmd, (void)name, (void)argc, (void)argv;
    return -1;
}

static unsigned tuned_mhz;
static unsigned tuned_span;
static volatile uint32_t wanted_tuning; /* span << 16 | mhz, so both change together */
static volatile int wanted_gain;
static int applied_gain = SDR_GAIN_AGC;
static bool ready;
static int16_t *fft_buf, *window2;
static spectrum_dc_t dc;
static QueueHandle_t free_q, ready_q;

static void tune(unsigned mhz) {
    static unsigned calibrated;
    if (calibrated != mhz || rx_recalibration_stale()) {
        rx_recalibrate(mhz);
        calibrated = mhz;
    }
    rx_lo_plan_t plan = rx_lo_plan(mhz);
    bool channel = (mhz >= 2412 && mhz <= 2472 && (mhz - 2412) % 5 == 0) || mhz == 2484;
    rx_lo_select(false);
    set_chanfreq(channel ? mhz : 2412, 0);
    if (!channel) set_rf_freq_offset(0, plan.mhz, plan.offset_khz);
}

static void apply_gain(void) {
    int want = wanted_gain;
    int top = (REG_READ(GAIN_REG) >> 8) & 127; /* highest calibrated index */
    if (want > top) want = top;
    if (want >= 0 && rx_gain_verified_apply(true, want)) {
        applied_gain = want;
    } else {
        rx_gain_verified_apply(false, 0);
        applied_gain = SDR_GAIN_AGC;
    }
    ESP_LOGI(TAG, "gain requested %d, applied %d, max %d", wanted_gain, applied_gain, top);
}

static void prepare(void) {
    static int requested = -1000;
    if (ready && !rx_recalibration_stale()) {
        if (requested != wanted_gain) {
            requested = wanted_gain;
            apply_gain();
        } else if (applied_gain >= 0 && !rx_gain_verified_check(applied_gain)) {
            applied_gain = SDR_GAIN_AGC;
        }
        return;
    }
    tune(tuned_mhz);
    /* Transmit path off, receive path on. */
    stop_tx_tone(1);
    rom_pbus_workmode();
    rom_pbus_xpd_tx_off();
    rom_pbus_xpd_rx_on(1);
    rom_set_rxclk_en(1);
    rx_lo_select(rx_lo_plan(tuned_mhz).alternate);
    esp_rom_delay_us(3000);
    requested = wanted_gain;
    apply_gain();
    ready = true;
}

/* One burst into the reserved bank. The analog filter is opened to the span
 * (at most about 69 MHz); the lower rates only drop samples, so signals it lets
 * through beyond the edges fold back in. The calibrated filter is restored
 * before any retune. */
static bool capture(void) {
    unsigned filter[2];
    const unsigned width = tuned_span == 80 ? 0 : rx_bandwidth_dcap(tuned_span);
    const uint32_t rate = tuned_span == 40 ? 1u << 15 : tuned_span == 16 ? 1u << 16 : 0;
    for (unsigned b = 0; b < BLOCKS; b++) IQ[(b + 1) * SDR_FFT - 1] = MARKER;
    for (unsigned j = 0; j < 2; j++) {
        filter[j] = rom_chip_i2c_readReg(0x67, 0, 4 + j);
        rom_chip_i2c_writeReg(0x67, 0, 4 + j, (filter[j] & ~63u) | width);
    }
    uint32_t owner = REG_READ(SRAM_OWNER_REG);
    REG_WRITE(DUMP_CTRL_REG, 0);
    REG_WRITE(DUMP_LANE_REG, (0u << 0) | (1u << 6) | (2u << 12) | (3u << 18));
    REG_WRITE(SRAM_OWNER_REG, (owner & ~15u) | 4u);
    const uint32_t ctrl = 0x80000000u | rate | IQ_WORDS;
    REG_WRITE(DUMP_CTRL_REG, ctrl);
    REG_WRITE(DUMP_CTRL_REG, ctrl | DUMP_TRIGGER);
    REG_WRITE(DUMP_CTRL_REG, ctrl);
    int64_t start = esp_timer_get_time();
    while (!(REG_READ(DUMP_CTRL_REG) & DUMP_DONE) && esp_timer_get_time() - start < 20000) {}
    bool done = REG_READ(DUMP_CTRL_REG) & DUMP_DONE;
    REG_WRITE(DUMP_CTRL_REG, 0);
    REG_WRITE(SRAM_OWNER_REG, owner);
    for (unsigned j = 0; j < 2; j++) rom_chip_i2c_writeReg(0x67, 0, 4 + j, filter[j]);
    for (unsigned b = 0; b < BLOCKS && done; b++) done = IQ[(b + 1) * SDR_FFT - 1] != MARKER;
    return done;
}

static void accumulate(sdr_frame_t *f) {
    for (unsigned b = 0; b < BLOCKS; b++) {
        const uint32_t *src = (const uint32_t *)IQ_BASE + b * SDR_FFT;
        for (unsigned k = 0; k < SDR_FFT; k += 16) { /* sparse ADC clipping check */
            int32_t i = (int32_t)(src[k] << 22) >> 22, q = (int32_t)(src[k] << 12) >> 22;
            if (i >= 508 || i <= -508 || q >= 508 || q <= -508) f->clipped++;
        }
        s3_unpack_iq10_win(src, fft_buf, window2, SDR_FFT / 8);
        s3_fft2r_sc16_rnd(fft_buf, SDR_FFT, dsps_fft_w_table_sc16);
        spectrum_dc_apply(&dc, fft_buf, SDR_FFT);
        const int16_t *x = fft_buf;
        for (unsigned k = 0; k < SDR_FFT; k++, x += 2) {
            uint32_t p = (uint32_t)(x[0] * x[0]) + (uint32_t)(x[1] * x[1]);
            f->sum[k] += (float)p;
            if (p > f->max[k]) f->max[k] = p;
        }
        f->ffts++;
    }
    f->snapshots++;
}

static void swap_bins(sdr_frame_t *f, unsigned a, unsigned b) {
    float s = f->sum[a];
    f->sum[a] = f->sum[b], f->sum[b] = s;
    uint32_t m = f->max[a];
    f->max[a] = f->max[b], f->max[b] = m;
}

/* FFT output is bit-reversed; sort it once per published frame. */
static void unscramble(sdr_frame_t *f) {
    for (unsigned k = 0, r = 0; k < SDR_FFT; k++) {
        if (k < r) swap_bins(f, k, r);
        unsigned bit = SDR_FFT >> 1;
        while (r & bit) r ^= bit, bit >>= 1;
        r |= bit;
    }
    /* The captured I/Q is spectrally inverted: retuning down moves signals the
     * wrong way. Mirror around the centre so bins ascend with frequency. */
    for (unsigned k = 1; k < SDR_FFT / 2; k++) swap_bins(f, k, SDR_FFT - k);
    /* The receiver's own leakage leaves a spike at the exact centre that the DC
     * tracker cannot fully remove: fill those five bins from their neighbours. */
    const float sum = (f->sum[3] + f->sum[SDR_FFT - 3]) / 2;
    const uint32_t max = f->max[3] / 2 + f->max[SDR_FFT - 3] / 2;
    for (int k = -2; k <= 2; k++) f->sum[k & (SDR_FFT - 1)] = sum, f->max[k & (SDR_FFT - 1)] = max;
}

static void receiver_init(void) {
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    /* Null mode: no station, no access point, nothing to transmit. */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_NULL));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous(true));
    ESP_ERROR_CHECK(esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE));
}

static void sdr_task(void *arg) {
    (void)arg;
    receiver_init();
    sdr_frame_t *f;
    xQueueReceive(free_q, &f, portMAX_DELAY);
    memset(f, 0, sizeof(*f));
    int64_t rested = esp_timer_get_time();
    for (;;) {
        uint32_t tuning = wanted_tuning;
        if (tuning != (tuned_span << 16 | tuned_mhz)) { /* never mix two tunings in one frame */
            tuned_mhz = tuning & 0xffff;
            tuned_span = tuning >> 16;
            ready = false;
            memset(&dc, 0, sizeof(dc));
            memset(f, 0, sizeof(*f));
        }
        prepare();
        if (capture())
            accumulate(f);
        else
            f->errors++;
        sdr_frame_t *next;
        if ((f->ffts || f->errors) && xQueueReceive(free_q, &next, 0)) {
            unscramble(f);
            f->mhz = tuned_mhz;
            f->span = tuned_span;
            f->gain = applied_gain;
            xQueueSend(ready_q, &f, portMAX_DELAY);
            f = next;
            memset(f, 0, sizeof(*f));
        }
        if (esp_timer_get_time() - rested > 50000) { /* let the idle task feed its watchdog */
            vTaskDelay(1);
            rested = esp_timer_get_time();
        }
    }
}

void sdr_start(unsigned mhz, unsigned span, int gain, int core) {
    tuned_mhz = mhz;
    tuned_span = span;
    wanted_tuning = span << 16 | mhz;
    wanted_gain = gain;
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    fft_buf = heap_caps_aligned_alloc(16, 2 * SDR_FFT * sizeof(int16_t), caps);
    window2 = heap_caps_aligned_alloc(16, 2 * SDR_FFT * sizeof(int16_t), caps);
    int16_t *twiddles = heap_caps_aligned_alloc(16, SDR_FFT * sizeof(int16_t), caps);
    assert(fft_buf && window2 && twiddles);
    ESP_ERROR_CHECK(dsps_fft2r_init_sc16(twiddles, SDR_FFT));
    for (unsigned i = 0; i < SDR_FFT; i++)
        window2[2 * i] = window2[2 * i + 1] =
            (int16_t)lrintf(16383.5f * (1.0f - cosf(2.0f * (float)M_PI * i / SDR_FFT)));
    free_q = xQueueCreate(2, sizeof(sdr_frame_t *));
    ready_q = xQueueCreate(2, sizeof(sdr_frame_t *));
    for (int i = 0; i < 2; i++) {
        sdr_frame_t *f = heap_caps_calloc(1, sizeof(*f), caps);
        assert(f);
        xQueueSend(free_q, &f, 0);
    }
    xTaskCreatePinnedToCore(sdr_task, "sdr", 8192, NULL, 5, NULL, core);
}

void sdr_set_gain(int gain) {
    wanted_gain = gain;
}

void sdr_tune(unsigned mhz, unsigned span) {
    wanted_tuning = span << 16 | mhz;
}

const sdr_frame_t *sdr_next_frame(const sdr_frame_t *previous) {
    if (previous) xQueueSend(free_q, &previous, portMAX_DELAY);
    sdr_frame_t *f;
    xQueueReceive(ready_q, &f, portMAX_DELAY);
    return f;
}

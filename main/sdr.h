/* Receive-only snapshot spectra from the ESP32-S3 Wi-Fi receiver. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SDR_FFT      1024u
#define SDR_GAIN_AGC (-1)

/* Power per FFT bin in natural FFT order (bin 0 = centre frequency). */
typedef struct {
    float sum[SDR_FFT];     /* divide by ffts for the mean */
    uint32_t max[SDR_FFT];
    uint32_t ffts, snapshots, clipped, errors;
    unsigned mhz, span;     /* centre frequency and sample rate in MHz */
    int gain;               /* applied gain index, or SDR_GAIN_AGC */
} sdr_frame_t;

void sdr_start(unsigned mhz, unsigned span, int gain, int core);
void sdr_set_gain(int gain);
void sdr_tune(unsigned mhz, unsigned span); /* span: 80, 40 or 16 MHz */
/* Hand back the previous frame and wait for everything accumulated since the last call. */
const sdr_frame_t *sdr_next_frame(const sdr_frame_t *previous);

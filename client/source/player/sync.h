// Audio/video sync. Pure C, unit-tested on the laptop.
//
// The screen refreshes at 59.83 Hz, not 60. Following the audio clock would
// show one 30 fps frame for three refreshes (or one) every ~12 s: a visible
// hitch. Instead the media clock counts refreshes as exact 60ths of a second,
// so 30 fps frames always get two refreshes and 24 fps get 3:2; the audio is
// played 0.29% slow to match (inaudible), and a gentle servo trims the rate to
// keep the audio within a few ms of the picture.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DISPLAY_HZ 59.8261
#define MEDIA_HZ 60.0

typedef struct {
    double nominal;  // audio sample rate that matches the media clock
    double rate;     // what the DSP should play at now
    double err_ms;   // audio minus picture, last update
} AvSync;

void avsync_init(AvSync* s, double source_rate);
// audio_ms: media time of the sample playing now; media_ms: the picture's media time.
// Returns the rate to play at. Large errors (> AVSYNC_RESYNC_MS) need a resync instead.
double avsync_update(AvSync* s, double audio_ms, double media_ms);
#define AVSYNC_RESYNC_MS 250.0

// Refreshes since `start`, from CPU ticks (rounded: robust to a late frame).
int64_t refreshes_since(uint64_t start_ticks, uint64_t now_ticks, double ticks_per_second);

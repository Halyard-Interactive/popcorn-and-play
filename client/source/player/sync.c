#include "sync.h"

#include <math.h>

void avsync_init(AvSync* s, double source_rate) {
    s->nominal = source_rate * DISPLAY_HZ / MEDIA_HZ;
    s->rate = s->nominal;
    s->err_ms = 0;
}

double avsync_update(AvSync* s, double audio_ms, double media_ms) {
    double err = audio_ms - media_ms;
    s->err_ms = err;
    // Remove the error over about 1.5 s, never bending the pitch more than 0.5%.
    double c = -err / 1500.0;
    if (c > 0.005) c = 0.005;
    if (c < -0.005) c = -0.005;
    double target = s->nominal * (1.0 + c);
    s->rate += (target - s->rate) * 0.2;  // smooth: no audible steps
    return s->rate;
}

int64_t refreshes_since(uint64_t start_ticks, uint64_t now_ticks, double ticks_per_second) {
    if (now_ticks <= start_ticks) return 0;
    double secs = (double)(now_ticks - start_ticks) / ticks_per_second;
    return (int64_t)floor(secs * DISPLAY_HZ + 0.5);
}

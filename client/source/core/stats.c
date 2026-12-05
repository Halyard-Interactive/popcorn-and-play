#include "stats.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>

// Histogram of frame intervals, ms upper bounds. One vsync is 16.71 ms (59.83 Hz).
static const float BUCKETS[] = {17.5f, 20.0f, 25.0f, 34.0f, 50.0f};
#define NB (sizeof BUCKETS / sizeof BUCKETS[0] + 1)

typedef struct {
    int frames, late;
    int hist[NB];
    double interval_sum, work_sum;
    float interval_max, work_max;
} Window;

static Window s_report;  // since the last post
static Window s_meter;   // last second, for the on-screen meter
static StatsView s_view;

static void add(Window* w, float interval, float work) {
    w->frames++;
    w->interval_sum += interval;
    w->work_sum += work;
    if (interval > w->interval_max) w->interval_max = interval;
    if (work > w->work_max) w->work_max = work;
    if (interval > 20.0f) w->late++;
    size_t b = 0;
    while (b < NB - 1 && interval > BUCKETS[b]) b++;
    w->hist[b]++;
}

void stats_frame(float interval_ms, float work_ms) {
    add(&s_report, interval_ms, work_ms);
    add(&s_meter, interval_ms, work_ms);
    if (s_meter.interval_sum >= 1000.0) {
        s_view.frames = s_meter.frames;
        s_view.fps = (float)(s_meter.frames * 1000.0 / s_meter.interval_sum);
        s_view.interval_max = s_meter.interval_max;
        s_view.work_avg = (float)(s_meter.work_sum / s_meter.frames);
        s_view.work_max = s_meter.work_max;
        s_view.late = s_meter.late;
        memset(&s_meter, 0, sizeof s_meter);
    }
}

const StatsView* stats_view(void) { return &s_view; }

size_t stats_take_json(char* out, size_t cap, const char* extra) {
    Window w = s_report;
    memset(&s_report, 0, sizeof s_report);
    float fps = w.interval_sum > 0 ? (float)(w.frames * 1000.0 / w.interval_sum) : 0.0f;
    float work_avg = w.frames ? (float)(w.work_sum / w.frames) : 0.0f;
    int n = snprintf(out, cap,
                     "{\"fps\":%.2f,\"frames\":%d,\"late\":%d,\"frame_ms_max\":%.2f,\"work_ms_avg\":%.2f,"
                     "\"work_ms_max\":%.2f,\"hist\":[%d,%d,%d,%d,%d,%d],\"linear_free_kb\":%lu,\"wifi\":%u%s%s}",
                     fps, w.frames, w.late, w.interval_max, work_avg, w.work_max, w.hist[0], w.hist[1], w.hist[2],
                     w.hist[3], w.hist[4], w.hist[5], (unsigned long)(linearSpaceFree() / 1024),
                     (unsigned)osGetWifiStrength(), extra ? "," : "", extra ? extra : "");
    return n < 0 ? 0 : ((size_t)n < cap ? (size_t)n : cap - 1);
}

// Frame-time statistics, posted to the server every few seconds so stutter
// can be diagnosed from the laptop. Recording is a few adds per frame.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    float fps;           // shown frames per second over the window
    float interval_max;  // worst gap between frames, ms
    float work_avg;      // CPU time per frame, ms
    float work_max;
    int frames;
    int late;  // frames that missed vsync (gap > 20 ms)
} StatsView;

// interval: time since the previous frame started; work: CPU time this frame. Both ms.
void stats_frame(float interval_ms, float work_ms);
// Rolling numbers for the on-screen meter (last ~1 s).
const StatsView* stats_view(void);
// JSON snapshot of the window since the last call, then reset. `extra` is
// appended inside the object (may be NULL), e.g. "\"screen\":\"home\"".
size_t stats_take_json(char* out, size_t cap, const char* extra);

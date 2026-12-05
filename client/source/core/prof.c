#include "prof.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "log.h"

#define MAX_MARKS 48

static const char* s_name[MAX_MARKS];
static u64 s_tick[MAX_MARKS];
static int s_n;
static u64 s_start;
static const char* volatile s_last = "start";

void prof_frame_begin(void) {
    s_n = 0;
    s_start = svcGetSystemTick();
    s_last = "frame start";
}

const char* prof_last(void) { return s_last; }

void prof_mark(const char* what) {
    s_last = what;
    if (s_n >= MAX_MARKS) return;
    s_name[s_n] = what;
    s_tick[s_n] = svcGetSystemTick();
    s_n++;
}

void prof_report_if_slow(float min_ms) {
    if (s_n == 0) return;
    float total = (float)((s_tick[s_n - 1] - s_start) / CPU_TICKS_PER_MSEC);
    if (total < min_ms) return;
    // Sum the time per name (a mark can repeat, e.g. once per finished job), then the top four.
    const char* names[MAX_MARKS];
    float ms[MAX_MARKS];
    int k = 0;
    u64 prev = s_start;
    for (int i = 0; i < s_n; i++) {
        float d = (float)((s_tick[i] - prev) / CPU_TICKS_PER_MSEC);
        prev = s_tick[i];
        int j = 0;
        while (j < k && names[j] != s_name[i]) j++;
        if (j == k) {
            names[k] = s_name[i];
            ms[k++] = 0;
        }
        ms[j] += d;
    }
    char line[200];
    int o = snprintf(line, sizeof line, "slow frame parts (%.0f ms):", total);
    for (int shown = 0; shown < 4; shown++) {
        int best = -1;
        for (int j = 0; j < k; j++)
            if (ms[j] >= 0 && (best < 0 || ms[j] > ms[best])) best = j;
        if (best < 0 || ms[best] < 1.0f) break;
        o += snprintf(line + o, sizeof line - (size_t)o, " %s %.0f ms,", names[best], ms[best]);
        if (o >= (int)sizeof line) break;
        ms[best] = -1;
    }
    log_printf("%s", line);
}

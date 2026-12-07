#include "steps.h"

#include <string.h>

const char* const STEP_NAME[STEP_N] = {"low", "std", "high", "ultra", "ultraplus"};
static const float MOST[STEP_N] = {476, 828, 1560, 2360, 2760};  // kbps, picture and sound (transcode.py)

#define SEG_S 4.0f

int step_index(const char* name) {
    for (int i = 0; i < STEP_N; i++)
        if (strcmp(STEP_NAME[i], name) == 0) return i;
    return -1;
}

static float need(const Steps* s, int step) { return MOST[step] * s->share; }

float steps_kbps(const Steps* s) { return s->fast < s->slow ? s->fast : s->slow; }

bool steps_plenty(const Steps* s) { return steps_kbps(s) > need(s, s->cur) * 2.5f; }

// The highest step that leaves some room at this speed.
static int fits(const Steps* s, float kbps, int from) {
    int i = from;
    while (i > 0 && need(s, i) * 1.25f > kbps) i--;
    return i;
}

void steps_begin(Steps* s, int top, float known_kbps, bool careful, double now) {
    memset(s, 0, sizeof *s);
    s->top = s->cap = top < 0 ? 0 : top >= STEP_N ? STEP_N - 1 : top;
    s->share = 0.75f;
    s->fast = s->slow = known_kbps > 0 ? known_kbps : 0;
    s->cur = s->top;
    if (known_kbps > 0) s->cur = fits(s, known_kbps, s->top);
    else if (careful && s->cur > 2) s->cur = 2;
    s->changed = now;
    s->went_up = -1000;
}

void steps_got(Steps* s, int step, size_t bytes, float ms) {
    if (ms < 10) ms = 10;
    float kbps = (float)bytes * 8.0f / ms;
    s->fast = s->fast > 0 ? s->fast * 0.5f + kbps * 0.5f : kbps;
    s->slow = s->slow > 0 ? s->slow * 0.8f + kbps * 0.2f : kbps;
    if (step < 0 || step >= STEP_N) return;
    float share = (float)bytes * 8.0f / (SEG_S * 1000.0f) / MOST[step];
    share = share < 0.4f ? 0.4f : share > 1.0f ? 1.0f : share;
    s->share = share > s->share ? share * 0.5f + s->share * 0.5f : share * 0.2f + s->share * 0.8f;
}

static void go(Steps* s, int step, double now) {
    if (step == s->cur) return;
    if (step > s->cur) s->went_up = now;
    else if (now - s->went_up < 90) s->cap = step;  // the step up didn't hold
    s->cur = step;
    s->changed = now;
}

int steps_next(Steps* s, float ahead_s, float full_s, double now) {
    float kbps = steps_kbps(s);
    if (kbps <= 0) return s->cur;
    float n = need(s, s->cur);
    if ((ahead_s < 8 && kbps < n * 1.15f) || (ahead_s < full_s * 0.3f && kbps < n * 0.85f)) {
        go(s, fits(s, kbps, s->cur), now);
    } else if (s->cur < s->cap) {
        // Far more speed than it needs: straight up once a little is loaded. Else one at a time, with a lot loaded.
        if (kbps > need(s, s->cap) * 2.5f && ahead_s > 10 && now - s->changed > 6) go(s, s->cap, now);
        else if (kbps > need(s, s->cur + 1) * 1.6f && ahead_s > full_s * 0.6f && now - s->changed > 25) go(s, s->cur + 1, now);
    }
    return s->cur;
}

bool steps_give_up(Steps* s, int step, size_t got, size_t size, float ms, float ahead_s, double now) {
    if (step <= 0 || step >= STEP_N || got == 0 || size <= got || ms < 2500 || ahead_s > 10) return false;
    float kbps = (float)got * 8.0f / ms, left_s = (float)(size - got) * 8.0f / 1000.0f / kbps;
    if (left_s < ahead_s) return false;
    int other = fits(s, kbps, step - 1);
    if (need(s, other) * SEG_S / kbps > left_s * 0.6f) return false;
    s->fast = s->fast > 0 && s->fast < kbps ? s->fast : kbps;
    go(s, other, now);
    return true;
}

float steps_start_ms(const Steps* s, bool ran_out, float most_ms) {
    float kbps = steps_kbps(s), part = kbps > 0 ? need(s, s->cur) / kbps : 0.4f;  // of the speed, what the video takes
    float ms = part * SEG_S * 1000.0f * 1.3f + 500.0f;  // the next segment is here before this runs out
    if (part > 0.75f) ms = 8000;
    if (part > 1.0f) ms = 14000;
    if (ran_out) ms = (ms > 8000 ? ms : 8000) + 4000.0f * (float)(s->stalls > 1 ? s->stalls - 1 : 0);
    if (ms > 24000) ms = 24000;
    return ms < most_ms ? ms : most_ms;
}

#include "scroll.h"

#include <math.h>

// UIScrollView's "normal" deceleration: velocity keeps 99.8% per millisecond.
#define DECEL_PER_MS 0.998f
#define STOP_SPEED 12.0f
#define RUBBER 0.55f

static float rubber(float over, float dim) {
    // Apple's rubber band: resistance grows the further you pull.
    if (dim <= 0.0f) return 0.0f;
    float sign = over < 0.0f ? -1.0f : 1.0f;
    float x = fabsf(over);
    return sign * (1.0f - 1.0f / (x * RUBBER / dim + 1.0f)) * dim;
}

static float band(const Scroller* s, float raw) {
    if (raw < s->min) return s->min + rubber(raw - s->min, s->viewport);
    if (raw > s->max) return s->max + rubber(raw - s->max, s->viewport);
    return raw;
}

void scroller_init(Scroller* s, float viewport) {
    s->pos = s->vel = 0.0f;
    s->min = s->max = 0.0f;
    s->viewport = viewport;
    s->mode = SCROLL_IDLE;
    s->drag_raw = 0.0f;
    s->last_finger = 0.0f;
    spring_init(&s->spring, 0.0f, 0.40f, 1.0f);
}

void scroller_set_range(Scroller* s, float min, float max) {
    s->min = min;
    s->max = max < min ? min : max;
    if (s->mode == SCROLL_IDLE && (s->pos < s->min || s->pos > s->max)) {
        scroller_scroll_to(s, s->pos);
    }
}

void scroller_touch_begin(Scroller* s, float finger) {
    s->mode = SCROLL_DRAG;
    s->vel = 0.0f;
    s->last_finger = finger;
    // Invert the rubber band so grabbing mid-bounce doesn't jump.
    s->drag_raw = s->pos;
    if (s->pos < s->min || s->pos > s->max) {
        float bound = s->pos < s->min ? s->min : s->max;
        float shown = s->pos - bound;
        float frac = fabsf(shown) / s->viewport;
        if (frac > 0.99f) frac = 0.99f;
        float raw = (1.0f / (1.0f - frac) - 1.0f) * s->viewport / RUBBER;
        s->drag_raw = bound + (shown < 0.0f ? -raw : raw);
    }
}

void scroller_touch_move(Scroller* s, float finger, float dt) {
    if (s->mode != SCROLL_DRAG) return;
    float delta = s->last_finger - finger;  // finger up = content moves up = pos grows
    s->last_finger = finger;
    s->drag_raw += delta;
    s->pos = band(s, s->drag_raw);
    if (dt > 0.0f) {
        float inst = delta / dt;
        s->vel = s->vel * 0.6f + inst * 0.4f;  // smoothed finger speed
    }
}

void scroller_touch_end(Scroller* s) {
    if (s->mode != SCROLL_DRAG) return;
    if (s->pos < s->min || s->pos > s->max) {
        float target = s->pos < s->min ? s->min : s->max;
        spring_init(&s->spring, s->pos, 0.40f, 1.0f);
        s->spring.v = 0.0f;
        spring_to(&s->spring, target);
        s->mode = SCROLL_SPRING;
    } else if (fabsf(s->vel) > STOP_SPEED) {
        s->mode = SCROLL_FLING;
    } else {
        s->mode = SCROLL_IDLE;
        s->vel = 0.0f;
    }
}

void scroller_scroll_to(Scroller* s, float target) {
    if (target < s->min) target = s->min;
    if (target > s->max) target = s->max;
    float v = 0.0f;  // keep the current speed so a scroll can be redirected mid-flight
    if (s->mode == SCROLL_SPRING) v = s->spring.v;
    else if (s->mode == SCROLL_FLING) v = s->vel;
    spring_init(&s->spring, s->pos, 0.34f, 1.0f);
    s->spring.v = v;
    spring_to(&s->spring, target);
    s->mode = SCROLL_SPRING;
}

void scroller_step(Scroller* s, float dt) {
    switch (s->mode) {
        case SCROLL_FLING: {
            s->pos += s->vel * dt;
            s->vel *= powf(DECEL_PER_MS, dt * 1000.0f);
            if (s->pos < s->min || s->pos > s->max) {
                // Hit an end: bounce back on a spring, keeping the speed.
                float target = s->pos < s->min ? s->min : s->max;
                spring_init(&s->spring, s->pos, 0.40f, 1.0f);
                s->spring.v = s->vel;
                spring_to(&s->spring, target);
                s->mode = SCROLL_SPRING;
            } else if (fabsf(s->vel) < STOP_SPEED) {
                s->vel = 0.0f;
                s->mode = SCROLL_IDLE;
            }
            break;
        }
        case SCROLL_SPRING:
            spring_step(&s->spring, dt);
            s->pos = s->spring.x;
            if (spring_settled(&s->spring, 0.25f)) {
                s->pos = s->spring.target;
                s->mode = SCROLL_IDLE;
            }
            break;
        default:
            break;
    }
}

float scroller_overscroll_top(const Scroller* s) { return s->pos < s->min ? s->min - s->pos : 0.0f; }

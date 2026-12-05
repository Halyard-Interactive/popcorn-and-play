#include "anim.h"

#include <math.h>

#define TWO_PI 6.28318530718f
#define MAX_SUBSTEP (1.0f / 250.0f)

void spring_init(Spring* s, float value, float response, float damping) {
    s->x = s->target = value;
    s->v = 0.0f;
    spring_set(s, response, damping);
}

void spring_set(Spring* s, float response, float damping) {
    s->response = response > 0.01f ? response : 0.01f;
    s->damping = damping;
}

void spring_to(Spring* s, float target) { s->target = target; }

void spring_snap(Spring* s, float value) {
    s->x = s->target = value;
    s->v = 0.0f;
}

void spring_kick(Spring* s, float velocity) { s->v += velocity; }

void spring_step(Spring* s, float dt) {
    if (dt <= 0.0f) return;
    float w = TWO_PI / s->response;
    float k = w * w;
    float c = 2.0f * s->damping * w;
    // Semi-implicit Euler in small substeps: stable for every Refract spring
    // (stiffest is `follow`, w = 70 rad/s, w * h = 0.28 < 2).
    int n = (int)ceilf(dt / MAX_SUBSTEP);
    float h = dt / (float)n;
    for (int i = 0; i < n; i++) {
        float a = -k * (s->x - s->target) - c * s->v;
        s->v += a * h;
        s->x += s->v * h;
    }
}

bool spring_settled(const Spring* s, float eps) {
    return fabsf(s->x - s->target) < eps && fabsf(s->v) < eps * 10.0f;
}

static float bz_coord(float p1, float p2, float u) {
    // Cubic bezier with P0 = 0, P3 = 1.
    float iu = 1.0f - u;
    return 3.0f * iu * iu * u * p1 + 3.0f * iu * u * u * p2 + u * u * u;
}

static float bz_deriv(float p1, float p2, float u) {
    float iu = 1.0f - u;
    return 3.0f * iu * iu * p1 + 6.0f * iu * u * (p2 - p1) + 3.0f * u * u * (1.0f - p2);
}

float ease_bezier(float x1, float y1, float x2, float y2, float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    // Solve x(u) = t: Newton first, bisection if the slope is too flat.
    float u = t;
    for (int i = 0; i < 8; i++) {
        float err = bz_coord(x1, x2, u) - t;
        if (fabsf(err) < 1e-5f) return bz_coord(y1, y2, u);
        float d = bz_deriv(x1, x2, u);
        if (fabsf(d) < 1e-6f) break;
        u -= err / d;
        if (u < 0.0f || u > 1.0f) break;
    }
    float lo = 0.0f, hi = 1.0f;
    u = t;
    for (int i = 0; i < 30; i++) {
        float x = bz_coord(x1, x2, u);
        if (fabsf(x - t) < 1e-5f) break;
        if (x < t) lo = u; else hi = u;
        u = 0.5f * (lo + hi);
    }
    return bz_coord(y1, y2, u);
}

void tween_start(Tween* tw, float from, float to, float dur, const float bz[4]) {
    tw->from = from;
    tw->to = to;
    tw->t = 0.0f;
    tw->dur = dur > 0.0f ? dur : 0.001f;
    for (int i = 0; i < 4; i++) tw->bz[i] = bz[i];
}

void tween_step(Tween* tw, float dt) {
    tw->t += dt;
    if (tw->t > tw->dur) tw->t = tw->dur;
}

float tween_value(const Tween* tw) {
    float p = ease_bezier(tw->bz[0], tw->bz[1], tw->bz[2], tw->bz[3], tw->t / tw->dur);
    return tw->from + (tw->to - tw->from) * p;
}

bool tween_done(const Tween* tw) { return tw->t >= tw->dur; }

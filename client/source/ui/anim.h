// Springs and easing curves. Pure C (no 3DS headers) so it is unit-tested on the laptop.
#pragma once
#include <stdbool.h>

// A damped spring with unit mass, described the way Refract describes them:
// response = period of the undamped oscillation in seconds, damping = ratio
// (1 = critically damped, < 1 overshoots). Retargeting keeps the velocity, so
// motion is interruptible without jumps.
typedef struct {
    float x, v, target;
    float response, damping;
} Spring;

void spring_init(Spring* s, float value, float response, float damping);
void spring_set(Spring* s, float response, float damping);
void spring_to(Spring* s, float target);
void spring_snap(Spring* s, float value);
void spring_kick(Spring* s, float velocity);
void spring_step(Spring* s, float dt);
bool spring_settled(const Spring* s, float eps);

// CSS-style cubic-bezier(x1, y1, x2, y2) evaluated at progress t in [0, 1].
float ease_bezier(float x1, float y1, float x2, float y2, float t);

// A one-shot tween on a bezier curve, for fades.
typedef struct {
    float from, to, t, dur;
    float bz[4];
} Tween;

void tween_start(Tween* tw, float from, float to, float dur, const float bz[4]);
void tween_step(Tween* tw, float dt);
float tween_value(const Tween* tw);
bool tween_done(const Tween* tw);

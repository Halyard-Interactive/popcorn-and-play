// Touch scrolling with inertia and rubber-band ends. Pure C, unit-tested on the laptop.
#pragma once
#include <stdbool.h>

#include "anim.h"

typedef enum { SCROLL_IDLE, SCROLL_DRAG, SCROLL_FLING, SCROLL_SPRING } ScrollMode;

typedef struct {
    float pos;       // content offset shown at the top of the viewport
    float vel;       // px/s
    float min, max;  // valid range of pos
    float viewport;  // height used to scale the rubber band
    ScrollMode mode;
    float drag_raw;  // unclamped position while dragging
    float last_finger;
    Spring spring;
} Scroller;

void scroller_init(Scroller* s, float viewport);
void scroller_set_range(Scroller* s, float min, float max);
void scroller_touch_begin(Scroller* s, float finger);
void scroller_touch_move(Scroller* s, float finger, float dt);
void scroller_touch_end(Scroller* s);
// Animate to a target (clamped), e.g. to keep the highlighted row visible.
void scroller_scroll_to(Scroller* s, float target);
void scroller_step(Scroller* s, float dt);
// How far past the top the user has pulled (for pull to refresh), >= 0.
float scroller_overscroll_top(const Scroller* s);

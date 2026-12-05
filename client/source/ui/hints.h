// Button legend: a slim bar along the bottom of the top screen saying what the
// buttons do on this screen right now ("Ⓐ Play  Ⓧ Remove  L R Tabs").
// Buttons are drawn as small shapes with their letters, like on the console.
#pragma once
#include <stdbool.h>

typedef enum {
    BTN_NONE = -1,
    BTN_A, BTN_B, BTN_X, BTN_Y,
    BTN_L, BTN_R, BTN_ZL, BTN_ZR,
    BTN_SELECT, BTN_START,
    BTN_DPAD, BTN_DPAD_UD, BTN_DPAD_LR,
    BTN_COUNT
} HintButton;

typedef struct {
    HintButton b, b2;  // one or two buttons (b2 = BTN_NONE)
    const char* text;  // what they do
} Hint;

#define HINTS_H 22.0f

void hints_init(void);
// Draws the bar at the bottom of the top screen. on_media: over video (darker scrim, no panel).
// Labels are cached and only rebuilt when the hints change.
void hints_draw(const Hint* hints, int n, bool on_media);

// The highlight colour: what you're on turns this colour all over. Gold unless another is picked in
// Settings. It also colours what is played of a video.
//
// Themes change the room: each puts a background of its own behind the cards, and brings its own
// highlight colour.
#pragma once
#include <3ds/types.h>

typedef struct {
    const char* name;
    u32 fill;    // full strength: swatches, the part of a bar that's played
    u32 accent;  // lighter: symbols on dark
} AccentDef;

typedef struct {
    const char* name;
    const char* blurb;  // one line for Settings
    u32 accent, fill;
    u32 bg, raised;
} ThemeDef;

extern const AccentDef ACCENTS[];
extern const int ACCENT_COUNT;
extern const ThemeDef THEMES[];
extern const int THEME_COUNT;

void accent_set(int index);
int accent_index(void);
// 0 = the living room (the highlight colour above applies).
void theme_set(int index);
int theme_index(void);
u32 acc(void);
u32 acc_fill(void);
// The face of the thing you're on (see draw_row): soft enough for dark words on any colour.
u32 lit_top(void);
u32 lit_bottom(void);
u32 lit_edge(void);

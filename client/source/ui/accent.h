// The highlight colour: what you're on turns this colour all over. Gold unless another is picked in
// Settings. It also colours what is played of a video.
#pragma once
#include <3ds/types.h>

typedef struct {
    const char* name;
    u32 fill;    // full strength: swatches, the part of a bar that's played
    u32 accent;  // lighter: symbols on dark
} AccentDef;

extern const AccentDef ACCENTS[];
extern const int ACCENT_COUNT;

void accent_set(int index);
int accent_index(void);
u32 acc(void);
u32 acc_fill(void);
// The face of the thing you're on (see draw_row): soft enough for dark words on any colour.
u32 lit_top(void);
u32 lit_bottom(void);
u32 lit_edge(void);

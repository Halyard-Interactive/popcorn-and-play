// What's behind everything: the living room (top screen) and the walnut table (bottom screen), or a
// theme's own background (a gradient, an original pattern, a little motion), drawn into a texture per
// screen at the start of a frame. Screens draw it whole first, and parts of it again over what scrolls
// under their headers, so a pattern never meets a flat bar.
#pragma once
#include <stdbool.h>

bool backdrop_init(void);
void backdrop_exit(void);
// Once per frame, after C3D_FrameBegin and before the screens draw.
void backdrop_render(void);
// After the HOME menu (VRAM may have been used): draw it again next frame.
void backdrop_invalidate(void);

// The whole screen.
void backdrop_fill(bool top);
// A part of it: alpha a0 at the top edge to a1 at the bottom edge (1, 1 = solid).
void backdrop_part(bool top, float x, float y, float w, float h, float a0, float a1);
// The room with the wide television in it (its picture's place: TV_* in pics.h). `picture` draws what's on:
// it's called between the room and the set. A theme's background takes the room's place.
void backdrop_television(void (*picture)(void));

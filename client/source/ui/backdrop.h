// Theme backdrops: each theme has its own background (a gradient, an original pattern, a little
// motion), drawn into a texture per screen at the start of a frame. Screens draw it whole as their
// background, and parts of it again over what scrolls under their headers, so a pattern never meets
// a flat bar. With no theme it is the plain background colour, exactly as before.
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

#pragma once
// Ambient mode: a live, heavily blurred copy of the picture, made on the GPU every frame. The
// picture is halved step by step down to 32x16 (each step averages 2x2 pixels, so the result is a
// smooth box blur), then blended into the shown copy a little at a time, so a cut glides into the
// next colours instead of flashing.

#include <citro2d.h>
#include <stdbool.h>

bool ambient_init(void);
void ambient_exit(void);
// A new video, or back from the HOME menu: forget the old picture (the next one shows at once).
void ambient_reset(void);
// Once per frame, after C3D_FrameBegin and before the screens draw. src: the picture to follow;
// fresh: it changed since the last call (blur it again).
void ambient_update(const C2D_Image* src, bool fresh);
bool ambient_ready(void);
// Draws part of the blurred picture into the rect x,y,w,h. (u0,v0)-(u1,v1) is the part, in
// picture space: 0..1 from its top left corner; beyond 0..1 its edges carry on. bright scales the
// colours (0..1); a_top and a_bottom fade it down the rect. light: added like light (for dark
// backgrounds) instead of laid over.
void ambient_draw(float x, float y, float w, float h, float u0, float v0, float u1, float v1, float bright,
                  float a_top, float a_bottom, bool light);

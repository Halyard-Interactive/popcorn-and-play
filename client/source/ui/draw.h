// Drawing primitives for Refract on the 3DS GPU: anti-aliased rounded shapes
// from the alpha atlas, soft shadows, faked glass, icons, rounded images.
// Every colour passes through a global opacity so whole views can fade.
#pragma once
#include <citro2d.h>

#include "theme.h"

typedef enum {
    GLASS_REGULAR,  // bars and controls
    GLASS_THICK,    // sheets, menus, larger surfaces
    GLASS_TINTED,   // the one primary action
    GLASS_CLEAR,    // over media, always on a scrim
} GlassKind;

void draw_init(void);
void draw_exit(void);

void draw_set_alpha(float a);
float draw_alpha(void);
u32 col_fade(u32 c, float a);              // multiply alpha
u32 col_mix(u32 a, u32 b, float t);        // per-channel lerp, t=0 -> a
u32 col_over(u32 base, u32 top);           // composite top over an opaque base

void draw_rect(float x, float y, float w, float h, u32 c);
void draw_rect_vgrad(float x, float y, float w, float h, u32 top, u32 bottom);
void draw_rrect(float x, float y, float w, float h, float r, u32 c);
void draw_rrect_vgrad(float x, float y, float w, float h, float r, u32 top, u32 bottom);
// 1 px outline, colour fading from top to bottom (glass rims).
void draw_rring(float x, float y, float w, float h, float r, u32 top, u32 bottom);
// Soft shadow around a rounded rect; spread 1 = 16 px of blur.
void draw_shadow(float x, float y, float w, float h, float spread, u32 c);
void draw_glass(float x, float y, float w, float h, float r, GlassKind kind);
void draw_icon(int atlas_idx, float x, float y, float size, u32 c);
// An atlas mask with a colour per corner (the logo's gradient).
void draw_icon_grad(int atlas_idx, float x, float y, float size, u32 tl, u32 tr, u32 bl, u32 br);
void draw_circle(float cx, float cy, float r, u32 c);
// Image drawn into a rounded rect (corners masked by slicing, any background).
void draw_image(C2D_Image img, float x, float y, float w, float h, float alpha);
void draw_image_rounded(C2D_Image img, float x, float y, float w, float h, float r, float alpha);
// Ambient light: three soft pools in the given colours drifting slowly over an area (alpha 0..1).
void draw_ambient_light(float x, float y, float w, float h, const u32 pal[4], float alpha, float t);
// Loading placeholder with a moving shimmer; t is seconds since start.
void draw_skeleton(float x, float y, float w, float h, float r, float t);
// Activity spinner: 8 dots fading round a circle.
void draw_spinner(float cx, float cy, float r, float t, u32 c);

C2D_SpriteSheet draw_atlas(void);

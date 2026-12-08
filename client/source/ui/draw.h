// Drawing: anti-aliased rounded shapes and soft shadows from the alpha atlas, and the pieces every screen
// is made of (cards, buttons, rows, chips), in the look ui/theme.h describes.
// Every colour passes through a global opacity so whole views can fade.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

#include "theme.h"

typedef enum {
    FACE_CREAM,  // the ordinary one
    FACE_RED,    // the main thing to press
    FACE_GREEN,  // another good one
    FACE_DARK,   // not now
    FACE_LIT,    // the one you're on
} Face;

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
// 1 px outline, colour fading from top to bottom.
void draw_rring(float x, float y, float w, float h, float r, u32 top, u32 bottom);
// Soft shadow around a rounded rect; spread 1 = 16 px of blur.
void draw_shadow(float x, float y, float w, float h, float spread, u32 c);
// A cream card with a soft shadow (corner radius r).
void draw_card(float x, float y, float w, float h, float r);
// A glossy button standing on its lip; pressed, it sinks onto it. lit (0..1) turns it gold as the
// highlight arrives. Returns how far its words go down with it. Its face is h - 3 tall.
float draw_button(float x, float y, float w, float h, Face face, bool pressed, float lit);
// One of several tabs: cream, red and down as `on` goes to 1.
float draw_tab(float x, float y, float w, float h, float on, bool pressed);
// The same as draw_button, round.
float draw_round_button(float cx, float cy, float r, Face face, bool pressed);
// What to write on it: the ink, and the shadow under white words (0 on cream and gold).
u32 button_ink(Face face, float lit);
// A list row: cream, gold as lit goes to 1.
void draw_row(float x, float y, float w, float h, float lit);
// Smoked glass straight on the walnut or the room.
void draw_chip(float x, float y, float w, float h, float r);
// A sunken track; on cream or on the walnut. `k` (0..1) of it filled with c.
void draw_track(float x, float y, float w, float h, float k, u32 c, bool on_cream);
// On / off, 44 x 24 (k: 0 off .. 1 on).
#define TOGGLE_W 44.0f
#define TOGGLE_H 24.0f
void draw_toggle(float x, float y, float k);
// Where you are in a long list: a slim bar at x, for a window y0..y0+h on content that tall.
void draw_scrollbar(float x, float y0, float h, float content, float at);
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

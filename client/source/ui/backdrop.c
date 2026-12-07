#include "backdrop.h"

#include <citro2d.h>
#include <math.h>

#include "../app.h"
#include "../core/config.h"
#include "accent.h"
#include "draw.h"
#include "pics.h"
#include "theme.h"

#define BW 512
#define BH 256

static C3D_Tex s_tex[2];  // [0] top screen, [1] bottom
static C3D_RenderTarget* s_rt[2];
static bool s_ok;
static int s_drawn = -1;  // theme the textures hold
static unsigned s_frame;

// ---- colour helpers -------------------------------------------------------------------------------

static u32 rgba(int r, int g, int b, float a) {
    int ai = (int)(a * 255.0f);
    ai = ai < 0 ? 0 : (ai > 255 ? 255 : ai);
    return (u32)ai << 24 | (u32)(b & 255) << 16 | (u32)(g & 255) << 8 | (u32)(r & 255);
}
static u32 with_alpha(u32 c, float a) { return (c & 0x00FFFFFFu) | (u32)(fmaxf(0.0f, fminf(1.0f, a)) * 255.0f) << 24; }
static u32 scale(u32 c, float k) {
    int r = (int)fminf(255.0f, (c & 0xFF) * k), g = (int)fminf(255.0f, (c >> 8 & 0xFF) * k),
        b = (int)fminf(255.0f, (c >> 16 & 0xFF) * k);
    return 0xFF000000u | (u32)b << 16 | (u32)g << 8 | (u32)r;
}
static u32 mixc(u32 a, u32 b, float t) { return col_mix(a | 0xFF000000u, b | 0xFF000000u, t); }

static u32 s_seed;
static float rnd(void) {
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) / 16777216.0f;
}

static void line(float x0, float y0, float x1, float y1, u32 c, float w) { C2D_DrawLine(x0, y0, c, x1, y1, c, w, 0.5f); }
static void tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c) {
    C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, 0.5f);
}
// Soft round light: stacked ellipses, each a little brighter towards the middle (a radial gradient).
// w x h is roughly the lit area; spread widens it further; c's alpha is the brightness at the centre.
static void glow(float cx, float cy, float w, float h, float spread, u32 c) {
    const int n = 22;
    float rx = w * 0.5f + spread * 22.0f, ry = h * 0.5f + spread * 22.0f;
    float a = (float)(c >> 24) / 255.0f / n * 1.6f;
    u32 step = with_alpha(c, a);
    for (int i = 0; i < n; i++) {
        float k = 1.0f - (float)i / n;
        k = k * k * 0.85f + k * 0.15f;  // more steps near the middle: a smoother falloff
        C2D_DrawEllipseSolid(cx - rx * k, cy - ry * k, 0.5f, 2 * rx * k, 2 * ry * k, step);
    }
}

// ---- the patterns ---------------------------------------------------------------------------------
// Drawn at screen size W x 240; ox = how far right of the top screen's left edge this screen starts
// (the bottom screen sits under the middle of the top one), so patterns line up across the two.

typedef struct {
    float w, h, ox, t;
    bool top;
    u32 bg, accent, fill;
} P;

static void base_gradient(const P* p, u32 top, u32 bottom) { draw_rect_vgrad(0, 0, p->w, p->h, top, bottom); }

// Red Cap: a navy denim weave, a warm red glow low on the left, a cool blue one high on the right.
static void p_denim(const P* p) {
    base_gradient(p, scale(mixc(p->bg, rgba(40, 60, 140, 1), 0.25f), 1.15f), scale(p->bg, 0.85f));
    for (float k = -p->h - fmodf(p->ox, 6); k < p->w + p->h; k += 6) line(k, 0, k + p->h, p->h, rgba(255, 255, 255, 0.028f), 1);
    for (float k = -fmodf(p->ox, 9); k < p->w + p->h; k += 9) line(k, 0, k - p->h, p->h, rgba(255, 255, 255, 0.016f), 1);
    glow(40 - p->ox, p->h - 10, 170, 70, 3.2f, with_alpha(p->fill, 0.24f));
    glow(p->w + 10 - (p->top ? 0 : -40), 10, 180, 60, 3.2f, rgba(70, 120, 255, 0.20f));
}

// Forest Hero: gold light falling through leaves, small triangles of light drifting in it.
static void p_forest(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.20f), scale(p->bg, 0.9f));
    float cx = 200 - p->ox, sway = sinf(p->t * 0.3f) * 18;
    for (int i = -1; i <= 1; i++) {
        u32 c = with_alpha(p->accent, 0.05f);
        tri(cx + i * 40, -10, cx + i * 70 - 60 + sway, p->h + 20, cx + i * 70 + 10 + sway, p->h + 20, c);
    }
    glow(cx, -10, 200, 50, 3.0f, with_alpha(p->accent, 0.18f));
    s_seed = 0x5EED1u;
    for (int i = 0; i < 30; i++) {
        float x = rnd() * 400 - p->ox, y = rnd() * p->h, s = 3 + rnd() * 6, ph = rnd() * 6.28f;
        y = fmodf(y + p->t * (2 + rnd() * 3), p->h + 20) - 10;
        float a = 0.05f + 0.07f * (0.5f + 0.5f * sinf(p->t * 0.8f + ph));
        tri(x, y - s, x - s * 0.87f, y + s * 0.5f, x + s * 0.87f, y + s * 0.5f, with_alpha(p->accent, a));
    }
}

// Capture: deep red fading to charcoal, crossed by a soft band of light.
static void p_capture(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.26f), scale(p->bg, 0.85f));
    float y = p->h * 0.52f;
    draw_rect_vgrad(0, y - 16, p->w, 16, rgba(255, 240, 230, 0), rgba(255, 240, 230, 0.07f));
    draw_rect_vgrad(0, y, p->w, 16, rgba(255, 240, 230, 0.07f), rgba(255, 240, 230, 0));
    line(0, y, p->w, y, rgba(255, 245, 240, 0.10f), 1);
    glow(p->w * 0.5f, -20, p->w * 0.8f, 40, 3.0f, with_alpha(p->fill, 0.18f));
}

// Puffball: soft pink bubbles of light floating up.
static void p_bokeh(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.22f), scale(p->bg, 0.9f));
    s_seed = 0xB0C3u;
    for (int i = 0; i < 18; i++) {
        float x = rnd() * 400 - p->ox, y0 = rnd() * (p->h + 60), r = 6 + rnd() * 18, sp = 3 + rnd() * 6;
        float y = fmodf(y0 - p->t * sp + 600.0f, p->h + 60) - 30;
        draw_circle(x, y, r, with_alpha(p->fill, 0.07f));
        draw_circle(x - r * 0.25f, y - r * 0.25f, r * 0.45f, with_alpha(p->accent, 0.05f));
    }
    for (int i = 0; i < 10; i++) {
        float x = rnd() * 400 - p->ox, y = rnd() * p->h, ph = rnd() * 6.28f;
        draw_circle(x, y, 1.2f, rgba(255, 230, 245, 0.25f * (0.5f + 0.5f * sinf(p->t * 1.5f + ph))));
    }
}

// Bounty Hunter: a green visor tint with scanlines up top, a slow scan bar, warm orange below.
static void p_visor(const P* p) {
    base_gradient(p, mixc(p->bg, p->accent, 0.14f), scale(p->bg, 0.9f));
    if (p->top) glow(200, 30, 320, 70, 2.5f, with_alpha(p->accent, 0.20f));  // the visor
    glow(p->w * 0.5f, p->h + 10, p->w * 0.9f, 40, 2.5f, with_alpha(p->fill, 0.30f));
    for (float y = 0; y < p->h; y += 3) line(0, y, p->w, y, rgba(0, 0, 0, 0.10f), 1);
    float sy = fmodf(p->t * 22.0f + (p->top ? 0 : 240), 480.0f) - 0;
    if (sy < p->h + 20) {
        draw_rect_vgrad(0, sy - 24, p->w, 24, with_alpha(p->accent, 0), with_alpha(p->accent, 0.10f));
        line(0, sy, p->w, sy, with_alpha(p->accent, 0.16f), 1);
    }
}

// Turf Ink: splats of neon ink, with droplets and drips.
static void p_ink(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.16f), scale(p->bg, 0.9f));
    s_seed = 0x1A4Bu + (p->top ? 0 : 99);
    for (int i = 0; i < 9; i++) {
        float x = rnd() * p->w, y = rnd() * p->h, r = 12 + rnd() * 20;
        u32 c = with_alpha(i % 2 ? p->accent : p->fill, 0.12f);
        draw_circle(x, y, r, c);
        for (int k = 0; k < 6; k++) {
            float a = rnd() * 6.28f, d = r * (1.2f + rnd() * 0.8f);
            draw_circle(x + cosf(a) * d, y + sinf(a) * d, 1.5f + rnd() * 4, c);
        }
        if (i % 3 == 0) {  // now and then a drip
            float dx = x + (rnd() - 0.5f) * r, len = 10 + rnd() * 20;
            draw_rect(dx - 1.5f, y, 3, len, c);
            draw_circle(dx, y + len, 3, c);
        }
    }
}

// Island: sea above, sand below, waves drifting across, the sun warm in a corner.
static void p_island(const P* p) {
    u32 sea = mixc(p->bg, rgba(30, 130, 150, 1), 0.30f), sand = mixc(p->bg, rgba(210, 180, 120, 1), 0.20f);
    draw_rect_vgrad(0, 0, p->w, p->h * 0.55f, sea, p->bg);
    draw_rect_vgrad(0, p->h * 0.55f, p->w, p->h * 0.45f + 1, p->bg, sand);
    glow(400 - 70 - p->ox, -10, 120, 50, 3.2f, rgba(255, 210, 140, 0.22f));
    for (int k = 0; k < 4; k++) {
        float y0 = p->h * (0.40f + k * 0.05f), ph = p->t * (0.4f + k * 0.1f) + k;
        float px = 0, py = y0 + sinf((px + p->ox) * 0.05f + ph) * 3;
        for (float x = 10; x <= p->w + 10; x += 10) {
            float y = y0 + sinf((x + p->ox) * 0.05f + ph) * 3;
            line(px, py, x, y, rgba(255, 255, 255, 0.05f - k * 0.008f), 1);
            px = x;
            py = y;
        }
    }
}

// Dot Matrix: the pixel grid of a pocket screen, darker at the edges.
static void p_lcd(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.30f), mixc(p->bg, p->fill, 0.12f));
    for (float x = -fmodf(p->ox, 4); x < p->w; x += 4) line(x, 0, x, p->h, rgba(0, 0, 0, 0.18f), 1);
    for (float y = 0; y < p->h; y += 4) line(0, y, p->w, y, rgba(0, 0, 0, 0.18f), 1);
    glow(200 - p->ox, 110, 260, 140, 2.0f, rgba(200, 230, 120, 0.10f));  // the screen's own faint light
    draw_rect_vgrad(0, 0, p->w, 40, rgba(0, 0, 0, 0.25f), rgba(0, 0, 0, 0));
    draw_rect_vgrad(0, p->h - 40, p->w, 40, rgba(0, 0, 0, 0), rgba(0, 0, 0, 0.25f));
}

// Red Visor: a red grid rolling towards you to a glowing horizon.
static void p_grid(const P* p) {
    base_gradient(p, rgba(0, 0, 0, 1), mixc(p->bg, p->fill, 0.20f));
    float hy = p->top ? p->h * 0.62f : -40, vx = 200 - p->ox;
    draw_rect_vgrad(0, hy - 30, p->w, 30, with_alpha(p->fill, 0), with_alpha(p->fill, 0.20f));
    u32 c = with_alpha(p->fill, 0.16f);
    for (int i = -14; i <= 14; i++) line(vx + i * 6, hy, vx + i * 46, p->h + 40, c, 1);
    float ph = fmodf(p->t * 0.35f, 1.0f);
    for (int k = 0; k < 9; k++) {
        float f = (k + ph) / 9.0f, y = hy + (p->h + 40 - hy) * f * f;
        if (y > hy) line(0, y, p->w, y, with_alpha(p->fill, 0.06f + 0.12f * f), 1);
    }
    if (p->top)
        for (float y = 0; y < hy; y += 2) line(0, y, p->w, y, rgba(0, 0, 0, 0.12f), 1);
}

// Starfighter: deep space, a faint nebula, stars drifting past in three layers.
static void p_stars(const P* p) {
    base_gradient(p, mixc(p->bg, p->fill, 0.12f), scale(p->bg, 0.8f));
    glow(120 - p->ox, 80, 160, 80, 3.5f, rgba(110, 80, 220, 0.10f));
    glow(330 - p->ox, 170, 180, 70, 3.5f, with_alpha(p->fill, 0.10f));
    s_seed = 0x57A2u;
    for (int i = 0; i < 90; i++) {
        float x0 = rnd() * 480, y = rnd() * 480, layer = (float)(i % 3), ph = rnd() * 6.28f, b = 0.35f + rnd() * 0.6f;
        float x = fmodf(x0 - p->t * (2 + layer * 4) + 4800.0f, 480.0f) - 40 - p->ox;
        y -= p->top ? 0 : 240;
        if (y < -2 || y > p->h + 2 || x < -2 || x > p->w + 2) continue;
        float a = b * (0.6f + 0.4f * sinf(p->t * (1 + layer) + ph));
        if (layer == 2) draw_circle(x, y, 1.3f, rgba(220, 230, 255, a));
        else draw_rect(x, y, 1, 1, rgba(210, 220, 255, a));
    }
}

// Retro Red: the cream and red trim of a family computer, with faint CRT lines.
static void p_retro(const P* p) {
    base_gradient(p, mixc(p->bg, rgba(70, 45, 32, 1), 0.35f), scale(p->bg, 0.9f));
    for (float y = 0; y < p->h; y += 4) line(0, y, p->w, y, rgba(0, 0, 0, 0.06f), 1);
    float y = p->h - 34;
    draw_rect(0, y, p->w, 10, rgba(234, 216, 181, 0.10f));
    draw_rect(0, y + 13, p->w, 4, with_alpha(p->fill, 0.22f));
    draw_rect(0, y + 20, p->w, 2, rgba(234, 216, 181, 0.08f));
    glow(p->w * 0.5f, -10, p->w, 40, 3.0f, rgba(234, 216, 181, 0.06f));
}

typedef void (*PatternFn)(const P*);
static const struct {
    PatternFn fn;
    bool moves;
} PATTERNS[] = {
    {NULL, false},     {p_denim, false}, {p_forest, true}, {p_capture, false}, {p_bokeh, true}, {p_visor, true},
    {p_ink, false},    {p_island, true}, {p_lcd, false},   {p_grid, true},     {p_stars, true}, {p_retro, false},
};
#define PATTERN_COUNT ((int)(sizeof PATTERNS / sizeof PATTERNS[0]))

// ---- lifecycle -------------------------------------------------------------------------------------

bool backdrop_init(void) {
    for (int i = 0; i < 2; i++) {
        // Full colour (not 16-bit): soft glows and gradients would show bands in 16-bit.
        if (!C3D_TexInitVRAM(&s_tex[i], BW, BH, GPU_RGBA8) && !C3D_TexInit(&s_tex[i], BW, BH, GPU_RGBA8)) return false;
        C3D_TexSetFilter(&s_tex[i], GPU_LINEAR, GPU_LINEAR);
        s_rt[i] = C3D_RenderTargetCreateFromTex(&s_tex[i], GPU_TEXFACE_2D, 0, -1);
        if (!s_rt[i]) return false;
    }
    s_ok = true;
    return true;
}

void backdrop_exit(void) {
    for (int i = 0; i < 2; i++) {
        if (s_rt[i]) C3D_RenderTargetDelete(s_rt[i]);
        s_rt[i] = NULL;
        C3D_TexDelete(&s_tex[i]);
    }
    s_ok = false;
}

void backdrop_invalidate(void) { s_drawn = -1; }

static bool themed(void) {
    int th = theme_index();
    return s_ok && th > 0 && th < PATTERN_COUNT && PATTERNS[th].fn;
}

void backdrop_render(void) {
    s_frame++;
    if (!themed()) return;
    int th = theme_index();
    bool moves = PATTERNS[th].moves && !g_config.reduce_motion;
    // Moving ones every other frame (30 fps is plenty for slow drift), still ones when they change
    // (and once a second anyway, in case something else used the memory).
    if (th == s_drawn && !(moves && (s_frame & 1)) && s_frame % 60 != 0) return;
    float old = draw_alpha();
    draw_set_alpha(1.0f);
    for (int i = 0; i < 2; i++) {
        P p = {i == 0 ? (float)TOP_W : (float)BOT_W, 240.0f, i == 0 ? 0.0f : 40.0f, moves ? g_time : 0.0f, i == 0,
               TH_BG, acc(), acc_fill()};
        C2D_TargetClear(s_rt[i], p.bg);
        C2D_SceneBegin(s_rt[i]);
        PATTERNS[th].fn(&p);
    }
    draw_set_alpha(old);
    s_drawn = th;
}

// ---- drawing ---------------------------------------------------------------------------------------

void backdrop_part(bool top, float x, float y, float w, float h, float a0, float a1) {
    if (w <= 0 || h <= 0) return;
    if (!themed() && pic_ready(top ? PIC_ROOM : PIC_WOOD)) {
        pic_draw_part(top ? PIC_ROOM : PIC_WOOD, x, y, w, h, x, y, a0, a1);
        return;
    }
    if (!themed() || s_drawn != theme_index()) {
        draw_rect_vgrad(x, y, w, h, col_fade(TH_BG, a0), col_fade(TH_BG, a1));
        return;
    }
    // The texture was drawn the right way up: its first row is the top of the screen.
    Tex3DS_SubTexture sub = {(u16)w, (u16)h, x / BW, 1.0f - y / BH, (x + w) / BW, 1.0f - (y + h) / BH};
    C2D_Image img = {&s_tex[top ? 0 : 1], &sub};
    C2D_ImageTint tint;
    float a = draw_alpha();
    for (int i = 0; i < 4; i++) {
        float k = (i < 2 ? a0 : a1) * a;
        tint.corners[i].color = C2D_Color32f(1, 1, 1, k);
        tint.corners[i].blend = 0;
    }
    C2D_DrawImageAt(img, x, y, 0.5f, &tint, 1.0f, 1.0f);
}

void backdrop_fill(bool top) { backdrop_part(top, 0, 0, top ? TOP_W : BOT_W, 240, 1, 1); }

void backdrop_television(void (*picture)(void)) {
    if (!themed() && pic_ready(PIC_SET)) pic_draw(PIC_SET, 0, 0, 0, 1);
    else backdrop_fill(true);
    draw_rect(TV_X - 2, TV_Y - 2, TV_W + 4, TV_H + 4, 0xFF0A0806u);
    if (picture) picture();
    pic_draw(PIC_TV, 0, 0, 0, 1);
}

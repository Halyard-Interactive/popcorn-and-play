#include "draw.h"

#include <math.h>

#include "accent.h"
#include "atlas_map.h"

#define Z 0.5f

static C2D_SpriteSheet s_atlas;
static float s_alpha = 1.0f;

void draw_init(void) {
    s_atlas = C2D_SpriteSheetLoad("romfs:/gfx/ui.t3x");
    // Shapes and icons are snapped to whole pixels and drawn 1:1, but shadows
    // and animated sizes scale: filter smoothly instead of picking texels.
    if (s_atlas) C3D_TexSetFilter(C2D_SpriteSheetGetImage(s_atlas, 0).tex, GPU_LINEAR, GPU_LINEAR);
}

// Everything lands on whole pixels: corner sprites, edges and fills then line
// up exactly, and nothing shimmers or blurs as values settle.
static inline float snap(float v) { return floorf(v + 0.5f); }

#define SNAP_RECT(x, y, w, h)          \
    do {                               \
        float x1_ = snap((x) + (w));   \
        float y1_ = snap((y) + (h));   \
        (x) = snap(x);                 \
        (y) = snap(y);                 \
        (w) = x1_ - (x);               \
        (h) = y1_ - (y);               \
    } while (0)

void draw_exit(void) {
    if (s_atlas) C2D_SpriteSheetFree(s_atlas);
    s_atlas = NULL;
}

C2D_SpriteSheet draw_atlas(void) { return s_atlas; }

void draw_set_alpha(float a) { s_alpha = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a); }
float draw_alpha(void) { return s_alpha; }

u32 col_fade(u32 c, float a) {
    if (a >= 1.0f) return c;
    if (a <= 0.0f) return c & 0x00FFFFFFu;
    u32 al = (u32)((float)(c >> 24) * a + 0.5f);
    return (c & 0x00FFFFFFu) | (al << 24);
}

u32 col_mix(u32 a, u32 b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    u32 out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        float ca = (float)((a >> sh) & 0xFF), cb = (float)((b >> sh) & 0xFF);
        out |= ((u32)(ca + (cb - ca) * t + 0.5f) & 0xFF) << sh;
    }
    return out;
}

u32 col_over(u32 base, u32 top) {
    float a = (float)(top >> 24) / 255.0f;
    return (col_mix(base, top | 0xFF000000u, a) & 0x00FFFFFFu) | 0xFF000000u;
}

static inline u32 G(u32 c) { return col_fade(c, s_alpha); }

static C2D_Image sprite(size_t idx) { return C2D_SpriteSheetGetImage(s_atlas, idx); }

// Draw a whole atlas sprite into (x,y,w,h) with a vertical colour ramp.
// Never mirror by swapping texture coordinates: citro2d reads top < bottom as
// a rotated sprite. The atlas stores every orientation instead.
static void sprite_quad(size_t idx, float x, float y, float w, float h, u32 top, u32 bottom) {
    C2D_Image img = sprite(idx);
    C2D_ImageTint tint;
    C2D_SetImageTint(&tint, C2D_TopLeft, G(top), 1.0f);
    C2D_SetImageTint(&tint, C2D_TopRight, G(top), 1.0f);
    C2D_SetImageTint(&tint, C2D_BotLeft, G(bottom), 1.0f);
    C2D_SetImageTint(&tint, C2D_BotRight, G(bottom), 1.0f);
    C2D_DrawParams p = {{x, y, w, h}, {0, 0}, Z, 0};
    C2D_DrawImage(img, &p, &tint);
}

void draw_icon_grad(int atlas_idx, float x, float y, float size, u32 tl, u32 tr, u32 bl, u32 br) {
    C2D_Image img = sprite((size_t)atlas_idx);
    C2D_ImageTint tint;
    C2D_SetImageTint(&tint, C2D_TopLeft, G(tl), 1.0f);
    C2D_SetImageTint(&tint, C2D_TopRight, G(tr), 1.0f);
    C2D_SetImageTint(&tint, C2D_BotLeft, G(bl), 1.0f);
    C2D_SetImageTint(&tint, C2D_BotRight, G(br), 1.0f);
    C2D_DrawParams p = {{x, y, size, size}, {0, 0}, Z, 0};
    C2D_DrawImage(img, &p, &tint);
}

void draw_rect(float x, float y, float w, float h, u32 c) {
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectSolid(x, y, Z, w, h, G(c));
}

void draw_rect_vgrad(float x, float y, float w, float h, u32 top, u32 bottom) {
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectangle(x, y, Z, w, h, G(top), G(top), G(bottom), G(bottom));
}

static int radius_px(float r, float w, float h) {
    float m = fminf(w, h) * 0.5f;
    if (r > m) r = m;
    int ri = (int)(r + 0.5f);
    if (ri > ATLAS_MAX_RADIUS) ri = ATLAS_MAX_RADIUS;
    return ri;
}

void draw_rrect_vgrad(float x, float y, float w, float h, float r, u32 top, u32 bottom) {
    SNAP_RECT(x, y, w, h);
    if (w <= 0 || h <= 0) return;
    int ri = radius_px(r, w, h);
    if (ri < ATLAS_MIN_RADIUS) {
        draw_rect_vgrad(x, y, w, h, top, bottom);
        return;
    }
    float rr = (float)ri;
    const unsigned short* c = ATLAS_DISC[ri - ATLAS_MIN_RADIUS];
    u32 c_r = col_mix(top, bottom, rr / h);           // colour at the bottom of the top corners
    u32 c_hr = col_mix(top, bottom, (h - rr) / h);    // colour at the top of the bottom corners
    sprite_quad(c[0], x, y, rr, rr, top, c_r);
    sprite_quad(c[1], x + w - rr, y, rr, rr, top, c_r);
    sprite_quad(c[2], x, y + h - rr, rr, rr, c_hr, bottom);
    sprite_quad(c[3], x + w - rr, y + h - rr, rr, rr, c_hr, bottom);
    draw_rect_vgrad(x + rr, y, w - 2 * rr, rr, top, c_r);
    draw_rect_vgrad(x, y + rr, w, h - 2 * rr, c_r, c_hr);
    draw_rect_vgrad(x + rr, y + h - rr, w - 2 * rr, rr, c_hr, bottom);
}

void draw_rrect(float x, float y, float w, float h, float r, u32 c) { draw_rrect_vgrad(x, y, w, h, r, c, c); }

void draw_rring(float x, float y, float w, float h, float r, u32 top, u32 bottom) {
    SNAP_RECT(x, y, w, h);
    if (w <= 2 || h <= 2) return;
    int ri = radius_px(r, w, h);
    if (ri < ATLAS_MIN_RADIUS) ri = ATLAS_MIN_RADIUS;
    float rr = (float)ri;
    const unsigned short* c = ATLAS_RING[ri - ATLAS_MIN_RADIUS];
    u32 c_r = col_mix(top, bottom, rr / h);
    u32 c_hr = col_mix(top, bottom, (h - rr) / h);
    sprite_quad(c[0], x, y, rr, rr, top, c_r);
    sprite_quad(c[1], x + w - rr, y, rr, rr, top, c_r);
    sprite_quad(c[2], x, y + h - rr, rr, rr, c_hr, bottom);
    sprite_quad(c[3], x + w - rr, y + h - rr, rr, rr, c_hr, bottom);
    draw_rect(x + rr, y, w - 2 * rr, 1, top);
    draw_rect(x + rr, y + h - 1, w - 2 * rr, 1, bottom);
    draw_rect_vgrad(x, y + rr, 1, h - 2 * rr, c_r, c_hr);
    draw_rect_vgrad(x + w - 1, y + rr, 1, h - 2 * rr, c_r, c_hr);
}

void draw_shadow(float x, float y, float w, float h, float spread, u32 c) {
    SNAP_RECT(x, y, w, h);
    // Corner sprites are 48 px: 16 px of blur margin, then 32 px of shape.
    float s = spread;
    float lim = fminf(w, h) / 64.0f;
    if (s > lim) s = lim;
    if (s <= 0.05f) return;
    float m = 16.0f * s, q = 48.0f * s;
    float x0 = x - m, y0 = y - m, x1 = x + w + m, y1 = y + h + m;
    sprite_quad(ATLAS_SHADOW[0], x0, y0, q, q, c, c);
    sprite_quad(ATLAS_SHADOW[1], x1 - q, y0, q, q, c, c);
    sprite_quad(ATLAS_SHADOW[2], x0, y1 - q, q, q, c, c);
    sprite_quad(ATLAS_SHADOW[3], x1 - q, y1 - q, q, q, c, c);
    float mw = x1 - x0 - 2 * q, mh = y1 - y0 - 2 * q;
    if (mw > 0) {
        sprite_quad(ui_sh_t_idx, x0 + q, y0, mw, q, c, c);
        sprite_quad(ui_sh_b_idx, x0 + q, y1 - q, mw, q, c, c);
    }
    if (mh > 0) {
        sprite_quad(ui_sh_l_idx, x0, y0 + q, q, mh, c, c);
        sprite_quad(ui_sh_r_idx, x1 - q, y0 + q, q, mh, c, c);
    }
    if (mw > 0 && mh > 0) draw_rect(x0 + q, y0 + q, mw, mh, c);
}

static u32 darker(u32 c, float k) { return col_mix(0xFF000000u, c | 0xFF000000u, k); }

// A face: gradient, a sheen over its upper part, a hairline edge.
static void face_fill(float x, float y, float w, float h, float r, u32 top, u32 bottom, u32 edge, float sheen) {
    draw_rrect_vgrad(x, y, w, h, r, top, bottom);
    if (sheen > 0.0f)
        draw_rrect_vgrad(x + 2, y + 1, w - 4, h * 0.46f, r > 4 ? r - 2 : r, col_fade(0x60FFFFFFu, sheen), 0x08FFFFFFu);
    draw_rring(x, y, w, h, r, edge, edge);
}

void draw_card(float x, float y, float w, float h, float r) {
    draw_shadow(x + 1, y + 4, w - 2, h - 2, 0.55f, 0x90000000u);
    draw_rrect_vgrad(x, y, w, h, r, TH_CREAM_T, 0xFFE4F0F8u);
    draw_rring(x, y, w, h, r, 0xFFFFFFFFu, TH_CREAM_EDGE);
}

static void face_colours(Face face, u32* top, u32* bottom, u32* edge) {
    switch (face) {
        case FACE_RED: *top = TH_RED_T, *bottom = TH_RED_B, *edge = 0x50FFFFFFu; break;
        case FACE_GREEN: *top = TH_GREEN_T, *bottom = TH_GREEN_B, *edge = 0x50FFFFFFu; break;
        case FACE_DARK: *top = TH_DARK_T, *bottom = TH_DARK_B, *edge = 0x34FFFFFFu; break;
        case FACE_LIT: *top = lit_top(), *bottom = lit_bottom(), *edge = lit_edge(); break;
        default: *top = TH_CREAM_T, *bottom = TH_CREAM_B, *edge = TH_CREAM_EDGE; break;
    }
}

float draw_button(float x, float y, float w, float h, Face face, bool pressed, float lit) {
    u32 top, bottom, edge, t2, b2, e2;
    face_colours(face, &top, &bottom, &edge);
    if (lit > 0.0f && face != FACE_LIT) {
        face_colours(FACE_LIT, &t2, &b2, &e2);
        top = col_mix(top, t2, lit), bottom = col_mix(bottom, b2, lit), edge = col_mix(edge, e2, lit);
    }
    float r = fminf(TH_R_BUTTON, h * 0.30f), sink = pressed ? 2.0f : 0.0f;
    draw_shadow(x + 1, y + 4, w - 2, h - 2, 0.35f, pressed ? 0x60000000u : 0x90000000u);
    draw_rrect(x, y + 3, w, h - 3, r, darker(bottom, 0.52f));  // the lip
    if (pressed) top = darker(top, 0.92f), bottom = darker(bottom, 0.92f);
    face_fill(x, y + sink, w, h - 3, r, top, bottom, edge, 1.0f);
    return sink;
}

float draw_round_button(float cx, float cy, float r, Face face, bool pressed) {
    u32 top, bottom, edge;
    face_colours(face, &top, &bottom, &edge);
    float sink = pressed ? 2.0f : 0.0f;
    draw_shadow(cx - r + 1, cy - r + 5, 2 * r - 2, 2 * r - 2, 0.4f, 0x90000000u);
    draw_rrect(cx - r, cy - r + 3, 2 * r, 2 * r, r, darker(bottom, 0.52f));
    if (pressed) top = darker(top, 0.92f), bottom = darker(bottom, 0.92f);
    face_fill(cx - r, cy - r + sink, 2 * r, 2 * r, r, top, bottom, edge, 0.0f);
    draw_rrect_vgrad(cx - r * 0.72f, cy - r * 0.90f + sink, r * 1.44f, r * 0.72f, r * 0.36f, 0x60FFFFFFu, 0x08FFFFFFu);
    return sink;
}

u32 button_ink(Face face, float lit) {
    bool white = face == FACE_RED || face == FACE_GREEN || face == FACE_DARK;
    return white ? col_mix(0xFFFFFFFFu, TH_INK, lit) : TH_INK;
}

void draw_row(float x, float y, float w, float h, float lit) {
    u32 top = col_mix(0xFFFAFEFFu, lit_top(), lit), bottom = col_mix(0xFFE2EEF4u, lit_bottom(), lit),
        edge = col_mix(0xFFACC4D2u, lit_edge(), lit);
    draw_shadow(x + 1, y + 2, w - 2, h - 1, 0.25f, 0x80000000u);
    face_fill(x, y, w, h, TH_R_ROW, top, bottom, edge, lit * 0.9f);
}

void draw_chip(float x, float y, float w, float h, float r) {
    draw_rrect(x, y, w, h, r, TH_GLASS);
    draw_rring(x, y, w, h, r, TH_GLASS_RIM, 0x18FFFFFFu);
}

void draw_track(float x, float y, float w, float h, float k, u32 c, bool on_cream) {
    draw_rrect(x, y, w, h, h * 0.5f, on_cream ? TH_GROOVE_CREAM : TH_GROOVE);
    if (!on_cream) draw_rring(x, y, w, h, h * 0.5f, 0x50000000u, 0x24FFFFFFu);
    k = k < 0 ? 0 : (k > 1 ? 1 : k);
    if (k > 0) draw_rrect(x, y, fmaxf(h, w * k), h, h * 0.5f, c);
}

void draw_toggle(float x, float y, float k) {
    k = k < 0 ? 0 : (k > 1 ? 1 : k);
    draw_rrect_vgrad(x, y, TOGGLE_W, TOGGLE_H, TOGGLE_H * 0.5f, col_mix(0xFFB4C0C8u, TH_GREEN_T, k), col_mix(0xFF9CA8B0u, TH_GREEN_B, k));
    draw_rring(x, y, TOGGLE_W, TOGGLE_H, TOGGLE_H * 0.5f, 0x40000000u, 0x18000000u);
    float r = 9.0f, cx = x + 12.0f + k * (TOGGLE_W - 24.0f);
    draw_shadow(cx - r + 1, y + 4, 2 * r - 2, 2 * r - 1, 0.2f, 0x70000000u);
    draw_circle(cx, y + TOGGLE_H * 0.5f, r, 0xFFFFFFFFu);
}

void draw_scrollbar(float x, float y0, float h, float content, float at) {
    if (content <= h + 1.0f) return;
    float bar = fmaxf(18.0f, h * h / content), k = at / (content - h);
    k = k < 0 ? 0 : (k > 1 ? 1 : k);
    draw_rrect(x, y0, 4, h, 2, 0x28DCF0FFu);
    draw_rrect(x, y0 + (h - bar) * k, 4, bar, 2, 0xC8B8E4FFu);
}

void draw_icon(int atlas_idx, float x, float y, float size, u32 c) {
    sprite_quad((size_t)atlas_idx, snap(x), snap(y), size, size, c, c);
}

void draw_circle(float cx, float cy, float r, u32 c) {
    int ri = (int)(r + 0.5f);
    if (ri >= ATLAS_MIN_RADIUS && ri <= ATLAS_MAX_RADIUS) {
        draw_rrect(cx - r, cy - r, 2 * r, 2 * r, r, c);
    } else {
        C2D_DrawCircleSolid(cx, cy, Z, r, G(c));
    }
}

void draw_image(C2D_Image img, float x, float y, float w, float h, float alpha) {
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, col_fade(0xFFFFFFFFu, alpha * s_alpha), 0.0f);
    C2D_DrawParams p = {{x, y, w, h}, {0, 0}, Z, 0};
    C2D_DrawImage(img, &p, &tint);
}

void draw_image_rounded(C2D_Image img, float x, float y, float w, float h, float r, float alpha) {
    SNAP_RECT(x, y, w, h);
    int ri = radius_px(r, w, h);
    if (ri < 2) {
        draw_image(img, x, y, w, h, alpha);
        return;
    }
    const Tex3DS_SubTexture* st = img.subtex;
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, col_fade(0xFFFFFFFFu, alpha * s_alpha), 0.0f);
    float rr = (float)ri;
    // Rows near the top and bottom are inset to follow the corner curve. Each
    // row is one quad with matching texture coordinates; the middle is one quad.
    for (int i = 0; i < ri; i++) {
        float dy = rr - (float)i - 0.5f;
        float inset = rr - sqrtf(fmaxf(0.0f, rr * rr - dy * dy));
        float fx0 = inset / w, fx1 = 1.0f - inset / w;
        for (int half = 0; half < 2; half++) {
            float row_y = half ? (y + h - 1 - (float)i) : (y + (float)i);
            float fy0 = (row_y - y) / h, fy1 = (row_y + 1 - y) / h;
            Tex3DS_SubTexture sub = {
                (u16)(w - 2 * inset), 1,
                st->left + (st->right - st->left) * fx0, st->top + (st->bottom - st->top) * fy0,
                st->left + (st->right - st->left) * fx1, st->top + (st->bottom - st->top) * fy1,
            };
            C2D_Image part = {img.tex, &sub};
            C2D_DrawParams p = {{x + inset, row_y, w - 2 * inset, 1}, {0, 0}, Z, 0};
            C2D_DrawImage(part, &p, &tint);
        }
    }
    float fy0 = rr / h, fy1 = 1.0f - rr / h;
    Tex3DS_SubTexture mid = {
        (u16)w, (u16)(h - 2 * rr),
        st->left, st->top + (st->bottom - st->top) * fy0,
        st->right, st->top + (st->bottom - st->top) * fy1,
    };
    C2D_Image part = {img.tex, &mid};
    C2D_DrawParams p = {{x, y + rr, w, h - 2 * rr}, {0, 0}, Z, 0};
    C2D_DrawImage(part, &p, &tint);
}

void draw_skeleton(float x, float y, float w, float h, float r, float t) {
    u32 base = 0x38A0B4C4u;
    draw_rrect(x, y, w, h, r, base);
    // A soft band sweeping left to right every duration-shimmer.
    float period = TH_DURATION_SHIMMER;
    float p = fmodf(t, period) / period;
    float band = w * 0.6f;
    float bx = x - band + (w + band) * p;
    float x0 = fmaxf(bx, x + r), x1 = fminf(bx + band, x + w - r);
    if (x1 > x0) {
        float mid = (x0 + x1) * 0.5f;
        u32 hi = 0x14FFFFFFu;
        C2D_DrawRectangle(x0, y + 1, Z, mid - x0, h - 2, G(0x00FFFFFFu), G(hi), G(0x00FFFFFFu), G(hi));
        C2D_DrawRectangle(mid, y + 1, Z, x1 - mid, h - 2, G(hi), G(0x00FFFFFFu), G(hi), G(0x00FFFFFFu));
    }
}

void draw_spinner(float cx, float cy, float r, float t, u32 c) {
    const int n = 8;
    float head = fmodf(t * 1.25f, 1.0f) * (float)n;
    for (int i = 0; i < n; i++) {
        float a = (float)i / (float)n * 6.2831853f - 1.5707963f;
        float age = fmodf(head - (float)i + (float)n, (float)n) / (float)n;  // 0 = newest
        float alpha = 1.0f - 0.85f * age;
        float dot = r * 0.22f;
        C2D_DrawCircleSolid(cx + cosf(a) * r, cy + sinf(a) * r, Z, dot, G(col_fade(c, alpha)));
    }
}

void draw_ambient_light(float x, float y, float w, float h, const u32 pal[4], float alpha, float t) {
    if (alpha <= 0.01f) return;
    for (int i = 0; i < 3; i++) {
        float p = t * 0.06f + i * 2.1f;
        float cx = x + w * (0.22f + 0.56f * (0.5f + 0.5f * sinf(p * 1.3f + i)));
        float cy = y + h * (0.28f + 0.44f * (0.5f + 0.5f * cosf(p + i * 1.7f)));
        float bw = w * 0.26f, bh = h * 0.22f;
        draw_shadow(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh, 3.2f, col_fade(pal[i + 1 > 3 ? 3 : i + 1], 0.24f * alpha));
    }
}

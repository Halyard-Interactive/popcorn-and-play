#include "hints.h"

#include <string.h>

#include "../app.h"
#include "draw.h"
#include "text.h"

#define MAX_HINTS 8
#define GAP 14.0f      // between hints
#define INNER 5.0f     // between a button and its text
#define FACE_R 7.5f    // A B X Y
#define KEY_H 14.0f    // L R ZL ZR SELECT START

static C2D_TextBuf s_buf, s_glyph_buf;
static Label s_glyph[BTN_COUNT];
static Label s_text[MAX_HINTS];
static unsigned s_sig;
static int s_n;

static const char* GLYPH_TEXT[BTN_COUNT] = {
    [BTN_A] = "A", [BTN_B] = "B", [BTN_X] = "X", [BTN_Y] = "Y", [BTN_L] = "L", [BTN_R] = "R",
    [BTN_ZL] = "ZL", [BTN_ZR] = "ZR", [BTN_SELECT] = "SELECT", [BTN_START] = "START",
};

void hints_init(void) {
    if (s_buf) return;
    s_buf = C2D_TextBufNew(512);
    s_glyph_buf = C2D_TextBufNew(128);
    for (int i = 0; i < BTN_COUNT; i++)
        if (GLYPH_TEXT[i]) label_make(&s_glyph[i], s_glyph_buf, F_SMALL, GLYPH_TEXT[i], 60, 1);
}

static unsigned signature(const Hint* h, int n) {
    unsigned x = 2166136261u ^ (unsigned)n;
    for (int i = 0; i < n; i++) {
        x = (x ^ (unsigned)(h[i].b + 1)) * 16777619u;
        x = (x ^ (unsigned)(h[i].b2 + 1)) * 16777619u;
        for (const char* p = h[i].text; p && *p; p++) x = (x ^ (unsigned char)*p) * 16777619u;
    }
    return x;
}

static bool is_face(HintButton b) { return b >= BTN_A && b <= BTN_Y; }
static bool is_dpad(HintButton b) { return b == BTN_DPAD || b == BTN_DPAD_UD || b == BTN_DPAD_LR; }

static float glyph_w(HintButton b) {
    if (b == BTN_NONE) return 0;
    if (is_face(b)) return FACE_R * 2;
    if (is_dpad(b)) return 15;
    return s_glyph[b].w + (b == BTN_SELECT || b == BTN_START ? 10 : 9);
}

// Face buttons: a filled disc with the letter. Shoulders: a rounded key. D-pad: a cross,
// with the directions that apply drawn brighter.
static float draw_glyph(HintButton b, float x, float cy, u32 fill, u32 ink) {
    float w = glyph_w(b);
    if (is_face(b)) {
        draw_circle(x + FACE_R, cy, FACE_R, fill);
        label_draw_center(&s_glyph[b], x + FACE_R, cy - s_glyph[b].h * 0.5f, ink);
    } else if (is_dpad(b)) {
        float c = x + 7.5f, arm = 4.2f, len = 15;
        u32 dim = col_fade(fill, 0.55f);
        draw_rrect(c - arm * 0.5f, cy - len * 0.5f, arm, len, 1.2f, b == BTN_DPAD_LR ? dim : fill);
        draw_rrect(c - len * 0.5f, cy - arm * 0.5f, len, arm, 1.2f, b == BTN_DPAD_UD ? dim : fill);
    } else {
        draw_rrect(x, cy - KEY_H * 0.5f, w, KEY_H, b == BTN_SELECT || b == BTN_START ? KEY_H * 0.5f : 4, fill);
        label_draw_center(&s_glyph[b], x + w * 0.5f, cy - s_glyph[b].h * 0.5f, ink);
    }
    return w;
}

void hints_draw(const Hint* hints, int n, bool on_media) {
    if (!s_buf) hints_init();
    if (n > MAX_HINTS) n = MAX_HINTS;
    unsigned sig = signature(hints, n);
    if (sig != s_sig || n != s_n) {
        s_sig = sig;
        s_n = n;
        C2D_TextBufClear(s_buf);
        for (int i = 0; i < n; i++) label_make(&s_text[i], s_buf, F_SMALL, hints[i].text ? hints[i].text : "", 140, 1);
    }
    // Fit: drop hints from the end until the row fits the screen.
    float widths[MAX_HINTS], total = 0;
    int shown = 0;
    for (int i = 0; i < n; i++) {
        float w = glyph_w(hints[i].b) + (hints[i].b2 != BTN_NONE ? 3 + glyph_w(hints[i].b2) : 0) + INNER + s_text[i].w;
        if (total + w + (shown ? GAP : 0) > TOP_W - 24) break;
        widths[i] = w;
        total += w + (shown ? GAP : 0);
        shown++;
    }
    float y = TOP_H - HINTS_H;
    if (on_media) {
        draw_rect_vgrad(0, y - 14, TOP_W, HINTS_H + 14, 0x00000000u, 0xB0000000u);
    } else {
        draw_rect_vgrad(0, y - 10, TOP_W, 10, TH_BG & 0x00FFFFFFu, TH_BG);
        draw_rect(0, y, TOP_W, HINTS_H, TH_BG);
        draw_rect(12, y, TOP_W - 24, 1, TH_SEPARATOR);
    }
    u32 fill = on_media ? 0xE6FFFFFFu : TH_LABEL_SECONDARY;
    u32 ink = on_media ? 0xFF000000u : TH_BG | 0xFF000000u;
    u32 text = on_media ? 0xE6FFFFFFu : TH_LABEL_SECONDARY;
    float x = (TOP_W - total) * 0.5f, cy = y + HINTS_H * 0.5f + 1;
    for (int i = 0; i < shown; i++) {
        x += draw_glyph(hints[i].b, x, cy, fill, ink);
        if (hints[i].b2 != BTN_NONE) x += 3 + draw_glyph(hints[i].b2, x + 3, cy, fill, ink);
        x += INNER;
        label_draw(&s_text[i], x, cy - s_text[i].h * 0.5f, text);
        x += s_text[i].w + GAP;
        (void)widths;
    }
}

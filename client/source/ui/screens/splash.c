// Start-up screen: the Popcorn & Play mark (a graphite squircle, a white play shape)
// grows in on a spring, with a glow in your accent colour, the name fades up under it, then Home (or
// Setup) takes over. The feed loads meanwhile, so Home opens filled. Any button
// skips it.
#include <math.h>

#include "../../core/config.h"
#include "../../core/sfx.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../backdrop.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define DURATION 1.35f
// The mark's gradient (ABGR): light graphite at the top left to dark at the bottom right.
#define BRAND_TL 0xFF8B7F7Au
#define BRAND_BR 0xFF463E3Bu
#define BRAND_MID 0xFF685E5Au  // the other two corners, halfway

static float s_t;
static Spring s_scale, s_glyph;
static C2D_TextBuf s_buf;
static Label s_soft, s_tube, s_tag;
static bool s_left;

static float ramp(float t, float a, float b) {
    float k = (t - a) / (b - a);
    k = k < 0 ? 0 : (k > 1 ? 1 : k);
    return ease_bezier(TH_EASE_STANDARD, k);
}

static void enter(void) {
    if (!s_buf) s_buf = C2D_TextBufNew(128);
    C2D_TextBufClear(s_buf);
    label_make(&s_soft, s_buf, F_LARGE, "Soft", 120, 1);
    label_make(&s_tube, s_buf, F_LARGE, "Tube", 120, 1);
    label_make(&s_tag, s_buf, F_META, "YouTube for New 3DS", 220, 1);
    spring_init(&s_scale, 0.0f, TH_SPRING_BOUNCY);
    spring_to(&s_scale, 1.0f);
    spring_init(&s_glyph, 0.0f, TH_SPRING_BOUNCY);
    s_t = 0;
    s_left = false;
    sfx_play(SFX_INTRO);
    if (config_has_server() && config_is_paired()) home_prepare();
}

static void leave(void) {}

static void go_on(void) {
    if (s_left) return;
    s_left = true;
    app_set_screen(config_has_server() && config_is_paired() ? &SCREEN_HOME : &SCREEN_SETUP);
}

static void update(const Input* in, float dt) {
    s_t += dt;
    if (s_t > 0.08f) spring_step(&s_scale, dt);
    if (s_t > 0.22f) {
        if (s_glyph.target < 0.5f) spring_to(&s_glyph, 1.0f);
        spring_step(&s_glyph, dt);
    }
    if (s_t >= DURATION || (s_t > 0.25f && (in->down || in->touch_began))) go_on();
}

static void draw_top(void) {
    backdrop_fill(true);
    float cx = TOP_W * 0.5f, cy = 96.0f;
    float k = s_scale.x;
    float glow = ramp(s_t, 0.05f, 0.6f);
    draw_shadow(cx - 80, cy - 64, 160, 128, 2.2f, col_fade(acc_fill(), 0.30f * glow));
    if (k > 0.02f) {
        float size = 64.0f * k;
        float old = draw_alpha();
        draw_set_alpha(old * fminf(1.0f, k * 1.6f));
        draw_shadow(cx - size * 0.45f, cy - size * 0.38f, size * 0.9f, size * 0.9f, 0.5f * k, 0x66000000u);
        draw_icon_grad(ui_logo_mark_idx, cx - size * 0.5f, cy - size * 0.5f, size, BRAND_TL, BRAND_MID, BRAND_MID, BRAND_BR);
        // The play shape arrives a beat later, with its own little bounce.
        float g = size * fmaxf(0.0f, s_glyph.x);
        if (g > 1.0f) draw_icon(ui_logo_play_idx, cx - g * 0.5f, cy - g * 0.5f, g, 0xFFFFFFFFu);
        draw_set_alpha(old);
    }
    // "Soft" lighter, "Tube" full white: the Soft apps' wordmark.
    float a = ramp(s_t, 0.30f, 0.65f);
    float old = draw_alpha();
    draw_set_alpha(old * a);
    float w = s_soft.w + s_tube.w, x = cx - w * 0.5f, y = 146 + (1.0f - a) * 8.0f;
    label_draw(&s_soft, x, y, TH_LABEL_SECONDARY);
    label_draw(&s_tube, x + s_soft.w, y, TH_LABEL);
    draw_set_alpha(old * ramp(s_t, 0.45f, 0.85f));
    label_draw_center(&s_tag, cx, 176, TH_LABEL_TERTIARY);
    draw_set_alpha(old);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    draw_shadow(BOT_W * 0.5f - 60, -80, 120, 80, 1.5f, col_fade(acc_fill(), 0.12f * ramp(s_t, 0.2f, 0.8f)));
}

const Screen SCREEN_SPLASH = {enter, leave, update, draw_top, draw_bottom};

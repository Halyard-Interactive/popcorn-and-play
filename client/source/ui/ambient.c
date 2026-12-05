#include "ambient.h"

#include <math.h>

#include "draw.h"

#define NLVL 4
static const u16 LW[NLVL] = {256, 128, 64, 32}, LH[NLVL] = {128, 64, 32, 16};
#define AW 32
#define AH 16
// How much of the new blur goes in each frame: about half a second to settle after a cut.
#define FOLLOW 0.085f

static C3D_Tex s_lvl[NLVL], s_acc;
static C3D_RenderTarget *s_lrt[NLVL], *s_acc_rt;
static bool s_ok, s_have, s_blank = true;
static int s_age;  // frames since the picture was last blurred

static bool make(C3D_Tex* t, C3D_RenderTarget** rt, u16 w, u16 h) {
    // Full colour: in 16-bit the slow blend would stall short of the colour it heads for.
    if (!C3D_TexInitVRAM(t, w, h, GPU_RGBA8) && !C3D_TexInit(t, w, h, GPU_RGBA8)) return false;
    C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(t, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    *rt = C3D_RenderTargetCreateFromTex(t, GPU_TEXFACE_2D, 0, -1);
    return *rt != NULL;
}

bool ambient_init(void) {
    for (int i = 0; i < NLVL; i++)
        if (!make(&s_lvl[i], &s_lrt[i], LW[i], LH[i])) return false;
    if (!make(&s_acc, &s_acc_rt, AW, AH)) return false;
    s_ok = true;
    return true;
}

void ambient_exit(void) {
    for (int i = 0; i < NLVL; i++) {
        if (s_lrt[i]) C3D_RenderTargetDelete(s_lrt[i]);
        s_lrt[i] = NULL;
        C3D_TexDelete(&s_lvl[i]);
    }
    if (s_acc_rt) C3D_RenderTargetDelete(s_acc_rt);
    s_acc_rt = NULL;
    C3D_TexDelete(&s_acc);
    s_ok = s_have = false;
}

void ambient_reset(void) {
    s_have = false;
    s_blank = true;
}

bool ambient_ready(void) { return s_ok && s_have; }

// citro3d's own blend (what citro2d draws with everywhere else).
static void blend_default(void) {
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                   GPU_ONE_MINUS_SRC_ALPHA);
}

// A whole render texture drawn at dw x dh from the target's corner (upright: its first row on top).
static void blit(C3D_Tex* t, u16 tw, u16 th, float dw, float dh, float alpha) {
    Tex3DS_SubTexture sub = {tw, th, 0.0f, 1.0f, 1.0f, 0.0f};
    C2D_Image img = {t, &sub};
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, alpha);
    C2D_DrawImageAt(img, 0, 0, 0.5f, &tint, dw / tw, dh / th);
}

void ambient_update(const C2D_Image* src, bool fresh) {
    if (!s_ok || !src || !src->subtex || src->subtex->width == 0 || src->subtex->height == 0) return;
    if (++s_age >= 30) fresh = true;  // now and then anyway (cheap), in case the memory was reused
    if (fresh || !s_have) {
        s_age = 0;
        // The picture (any shape) squeezed into 256x128, then halved three times.
        C2D_SceneBegin(s_lrt[0]);
        C2D_ImageTint tint;
        C2D_AlphaImageTint(&tint, 1.0f);
        C2D_DrawImageAt(*src, 0, 0, 0.5f, &tint, (float)LW[0] / src->subtex->width, (float)LH[0] / src->subtex->height);
        for (int i = 1; i < NLVL; i++) {
            C2D_SceneBegin(s_lrt[i]);
            blit(&s_lvl[i - 1], LW[i - 1], LH[i - 1], LW[i], LH[i], 1.0f);
        }
        s_have = true;
    }
    // The shown copy follows a little each frame. Its alpha stays 1: only the colour blends.
    if (s_blank) C2D_TargetClear(s_acc_rt, 0xFF000000u);
    C2D_SceneBegin(s_acc_rt);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
    blit(&s_lvl[NLVL - 1], AW, AH, AW, AH, s_blank ? 1.0f : FOLLOW);
    C2D_Flush();
    blend_default();
    s_blank = false;
}

void ambient_draw(float x, float y, float w, float h, float u0, float v0, float u1, float v1, float bright,
                  float a_top, float a_bottom, bool light) {
    if (!s_ok || !s_have || w <= 0 || h <= 0) return;
    Tex3DS_SubTexture sub = {AW, AH, u0, 1.0f - v0, u1, 1.0f - v1};
    C2D_Image img = {&s_acc, &sub};
    C2D_ImageTint tint;
    float a = draw_alpha(), k = fmaxf(0.0f, fminf(1.0f, bright));
    for (int i = 0; i < 4; i++) {  // top left, top right, bottom left, bottom right
        float al = fmaxf(0.0f, fminf(1.0f, (i < 2 ? a_top : a_bottom) * a));
        tint.corners[i].color = C2D_Color32f(0, 0, 0, al);  // towards black by 1 - bright
        tint.corners[i].blend = 1.0f - k;
    }
    if (light) {
        C2D_Flush();
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ZERO, GPU_ONE);
    }
    C2D_DrawImageAt(img, x, y, 0.5f, &tint, w / AW, h / AH);
    if (light) {
        C2D_Flush();
        blend_default();
    }
}

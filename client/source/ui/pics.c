#include "pics.h"

#include "../core/log.h"
#include "draw.h"

static const char* const FILES[PIC_COUNT] = {"dark", "wood", "bits", "lamp", "on", "room", "set", "tv", "curtain"};
static C2D_SpriteSheet s_sheet[PIC_COUNT];
static int s_next;

bool pics_load_next(void) {
    if (s_next >= PIC_COUNT) return false;
    char path[48];
    snprintf(path, sizeof path, "romfs:/gfx/pic_%s.t3x", FILES[s_next]);
    s_sheet[s_next] = C2D_SpriteSheetLoad(path);
    if (s_sheet[s_next]) C3D_TexSetFilter(C2D_SpriteSheetGetImage(s_sheet[s_next], 0).tex, GPU_LINEAR, GPU_LINEAR);
    else log_printf("picture missing: %s", path);
    s_next++;
    return s_next < PIC_COUNT;
}

bool pics_done(void) { return s_next >= PIC_COUNT; }
bool pic_ready(Pic p) { return s_sheet[p] != NULL; }

void pics_exit(void) {
    for (int i = 0; i < PIC_COUNT; i++) {
        if (s_sheet[i]) C2D_SpriteSheetFree(s_sheet[i]);
        s_sheet[i] = NULL;
    }
}

C2D_Image pic_image(Pic p, int index) { return C2D_SpriteSheetGetImage(s_sheet[p], (size_t)index); }

void pic_draw(Pic p, int index, float x, float y, float alpha) {
    if (!s_sheet[p] || alpha <= 0.0f) return;
    C2D_Image img = pic_image(p, index);
    draw_image(img, x, y, img.subtex->width, img.subtex->height, alpha);
}

void pic_draw_part(Pic p, float sx, float sy, float w, float h, float x, float y, float a0, float a1) {
    if (!s_sheet[p] || w <= 0 || h <= 0) return;
    C2D_Image img = pic_image(p, 0);
    const Tex3DS_SubTexture* st = img.subtex;
    float ux = (st->right - st->left) / st->width, uy = (st->bottom - st->top) / st->height;
    Tex3DS_SubTexture sub = {(u16)w, (u16)h, st->left + sx * ux, st->top + sy * uy, st->left + (sx + w) * ux, st->top + (sy + h) * uy};
    img.subtex = &sub;
    C2D_ImageTint tint;
    float a = draw_alpha();
    for (int i = 0; i < 4; i++) {
        tint.corners[i].color = C2D_Color32f(1, 1, 1, (i < 2 ? a0 : a1) * a);
        tint.corners[i].blend = 0;
    }
    C2D_DrawParams q = {{x, y, w, h}, {0, 0}, 0.5f, 0};
    C2D_DrawImage(img, &q, &tint);
}

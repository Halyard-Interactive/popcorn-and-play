#include "pics.h"

#include "../core/log.h"
#include "draw.h"

static const char* const FILES[PIC_COUNT] = {"bits", "curtain"};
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

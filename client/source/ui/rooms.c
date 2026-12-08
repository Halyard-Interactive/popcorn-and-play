#include "rooms.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/worker.h"
#include "draw.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ASSERT(x)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wshift-negative-value"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../core/stb_image.h"
#pragma GCC diagnostic pop

// In the order they're offered. Saved by id, so the order can change.
const RoomDef ROOMS[] = {
    {"movie_night", "Movie Night", "The lamp low, the popcorn full and nowhere to be.", 120, 84, 160, 90},
    {"sunday", "Sunday Morning", "Cereal, coffee and sun through the blinds.", 120, 84, 160, 90},
    {"loft", "City Loft", "Noodles on the forty-second floor.", 120, 84, 160, 90},
    {"palace", "Movie Palace", "Red velvet, gold cord and the best seat in the house.", 96, 62, 208, 117},
    {"snowed_in", "Snowed In", "A cabin, a stove and nobody getting out today.", 120, 84, 160, 90},
    {"basement", "Basement '86", "Wood panelling, a lava lamp and a stack of tapes.", 120, 84, 160, 90},
    {"drive_in", "Drive-In", "Front row, under the stars.", 104, 64, 192, 108},
    {"beach", "Beach House", "The sun's going down and the doors are open.", 120, 84, 160, 90},
    {"diner", "Corner Diner", "A milkshake, a burger and the set over the counter.", 120, 84, 160, 90},
    {"game_night", "Game Night", "The pieces are out. It's your turn after this one.", 120, 84, 160, 90},
    {"orbit", "Orbit", "Popcorn floats. Hold on to yours.", 120, 84, 160, 90},
};
const int ROOM_COUNT = sizeof ROOMS / sizeof ROOMS[0];

enum { T_TITLE, T_TITLE_GLOW, T_TABLE, T_SOFT, T_SET, T_SET_GLOW, T_COUNT };
static const struct {
    const char* suffix;
    short w, h, tw, th;  // the picture, and its texture
} FILES[T_COUNT] = {
    {"title", 400, 240, 512, 256}, {"title_glow", 400, 240, 512, 256}, {"table", 320, 240, 512, 256},
    {"soft", 100, 60, 128, 64},    {"set", 400, 240, 512, 256},        {"set_glow", 400, 240, 512, 256},
};

static C3D_Tex s_tex[T_COUNT];
static bool s_made[T_COUNT], s_in[T_COUNT];
static int s_room = -1, s_want = -1;
static unsigned s_gen;
static u8* s_new[T_COUNT];  // the next room's pictures, as they come in
static int s_new_n;
static float s_dip = 1.0f;  // a new room comes up out of the dark

int room_find(const char* id) {
    for (int i = 0; i < ROOM_COUNT; i++)
        if (id && strcmp(ROOMS[i].id, id) == 0) return i;
    return -1;
}

// ---- reading ----------------------------------------------------------------------------------------

// A picture in the GPU's order: tiles of 8 x 8, inside them along a Z, blue first.
static u8* read_picture(int room, int which) {
    char path[64];
    snprintf(path, sizeof path, "romfs:/rooms/%s_%s.jpg", ROOMS[room].id, FILES[which].suffix);
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8* jpg = n > 0 ? malloc((size_t)n) : NULL;
    bool ok = jpg && fread(jpg, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    int w = 0, h = 0, comps;
    u8* rgb = ok ? stbi_load_from_memory(jpg, (int)n, &w, &h, &comps, 3) : NULL;
    free(jpg);
    int tw = FILES[which].tw, th = FILES[which].th;
    u8* out = rgb && w == FILES[which].w && h == FILES[which].h ? calloc((size_t)(tw * th), 3) : NULL;
    if (out) {
        static const u8 Z[8] = {0, 1, 4, 5, 16, 17, 20, 21};
        for (int y = 0; y < h; y++) {
            const u8* s = rgb + y * w * 3;
            u8* row = out + (size_t)((y >> 3) * (tw >> 3) * 64 + Z[y & 7] * 2) * 3;
            for (int x = 0; x < w; x++, s += 3) {
                u8* d = row + ((x >> 3) * 64 + Z[x & 7]) * 3;
                d[0] = s[2], d[1] = s[1], d[2] = s[0];
            }
            // the first pixel beyond the edge repeats it, so filtering never blends in black
            if (w < tw) {
                u8 *a = row + (((w - 1) >> 3) * 64 + Z[(w - 1) & 7]) * 3, *b = row + ((w >> 3) * 64 + Z[w & 7]) * 3;
                memcpy(b, a, 3);
            }
        }
        if (h < th)
            for (int x = 0; x < tw; x++) {
                u8* a = out + (size_t)(((h - 1) >> 3) * (tw >> 3) * 64 + (x >> 3) * 64 + Z[(h - 1) & 7] * 2 + Z[x & 7]) * 3;
                u8* b = out + (size_t)((h >> 3) * (tw >> 3) * 64 + (x >> 3) * 64 + Z[h & 7] * 2 + Z[x & 7]) * 3;
                memcpy(b, a, 3);
            }
    }
    stbi_image_free(rgb);
    return out;
}

static void upload(int which, const u8* texels) {
    if (!s_made[which] || !texels) return;
    memcpy(s_tex[which].data, texels, s_tex[which].size);
    C3D_TexFlush(&s_tex[which]);
    s_in[which] = true;
}

typedef struct {
    int room, which;
    unsigned gen;
    u8* texels;
} ReadJob;

static void read_run(void* arg, NetCtx* net) {
    (void)net;
    ReadJob* j = arg;
    if (j->gen == s_gen) j->texels = read_picture(j->room, j->which);
}

static void read_done(void* arg) {
    ReadJob* j = arg;
    if (j->gen == s_gen) {
        if (!j->texels) log_printf("room: no %s for %s", FILES[j->which].suffix, ROOMS[j->room].id);
        s_new[j->which] = j->texels;
        s_new_n++;
        j->texels = NULL;
    }
    free(j->texels);
    free(j);
}

static void ask(int room, int from) {
    for (int i = from; i < T_COUNT; i++) {
        ReadJob* j = calloc(1, sizeof *j);
        if (!j) continue;
        *j = (ReadJob){room, i, s_gen, NULL};
        if (!job_submit(Q_HERO, read_run, read_done, j)) free(j);
    }
}

static void drop_new(void) {
    for (int i = 0; i < T_COUNT; i++) {
        free(s_new[i]);
        s_new[i] = NULL;
    }
    s_new_n = 0;
}

void rooms_init(int room) {
    for (int i = 0; i < T_COUNT; i++) {
        s_made[i] = C3D_TexInit(&s_tex[i], (u16)FILES[i].tw, (u16)FILES[i].th, GPU_RGB8);
        if (!s_made[i]) {
            log_printf("room: no memory for %s", FILES[i].suffix);
            continue;
        }
        C3D_TexSetFilter(&s_tex[i], GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&s_tex[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    }
    if (room < 0 || room >= ROOM_COUNT) room = 0;
    s_room = s_want = room;
    for (int i = T_TITLE; i <= T_TABLE; i++) {  // what the first pictures on both screens are made of
        u8* t = read_picture(room, i);
        upload(i, t);
        free(t);
    }
    s_gen++;
    s_new_n = T_SOFT;
    ask(room, T_SOFT);
}

void rooms_exit(void) {
    s_gen++;
    drop_new();
    for (int i = 0; i < T_COUNT; i++) {
        if (s_made[i]) C3D_TexDelete(&s_tex[i]);
        s_made[i] = s_in[i] = false;
    }
}

void room_show(int room) {
    if (room < 0 || room >= ROOM_COUNT || room == s_want) return;
    s_want = room;
    s_gen++;  // what's still coming in for another is dropped
    drop_new();
    if (room == s_room && s_in[T_SET_GLOW]) return;  // back to the one that's up
    ask(room, 0);
}

int room_shown(void) { return s_want; }
bool room_changing(void) { return s_want != s_room; }

// ---- the screen's light ----------------------------------------------------------------------------

static float s_rgb[3] = {0.80f, 0.90f, 1.0f}, s_goal[3] = {0.80f, 0.90f, 1.0f};
static float s_flick = 1.0f, s_flick_goal = 1.0f, s_cut_at;

void room_light(const u32 pal[4]) {
    if (!pal) {
        s_goal[0] = 0.80f, s_goal[1] = 0.90f, s_goal[2] = 1.0f;
        return;
    }
    float c[3] = {0, 0, 0};
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 3; k++) c[k] += (float)((pal[i] >> (8 * k)) & 0xFF) / (4 * 255.0f);
    float top = fmaxf(c[0], fmaxf(c[1], c[2]));
    if (top < 0.02f) {
        room_light(NULL);
        return;
    }
    // The picture's own colour, not too strong, and a dark picture gives less light.
    float give = 0.62f + 0.38f * sqrtf(fminf(1.0f, top * 1.15f));
    for (int k = 0; k < 3; k++) s_goal[k] = (0.30f + 0.70f * c[k] / top) * give;
}

static float rnd01(void) { return (float)(rand() % 1000) / 1000.0f; }

void rooms_frame(float dt) {
    // A whole new room is in: change to it now, while the GPU reads nothing.
    if (s_new_n >= T_COUNT) {
        bool change = s_room != s_want;
        for (int i = 0; i < T_COUNT; i++) upload(i, s_new[i]);
        drop_new();
        s_room = s_want;
        if (change) s_dip = 0.0f;
    }
    s_dip = fminf(1.0f, s_dip + dt * 4.0f);
    float k = 1.0f - expf(-dt * 5.0f);
    for (int i = 0; i < 3; i++) s_rgb[i] += (s_goal[i] - s_rgb[i]) * k;
    if (g_config.reduce_motion) {
        s_flick = 1.0f;
        return;
    }
    if (g_time >= s_cut_at) {  // a cut in the film: a little lighter or darker from here on
        s_cut_at = g_time + 0.7f + 3.2f * rnd01();
        s_flick_goal = 0.80f + 0.24f * rnd01();
    }
    s_flick += (s_flick_goal - s_flick) * (1.0f - expf(-dt * 9.0f));
}

// ---- drawing ---------------------------------------------------------------------------------------

static void part(int t, float sx, float sy, float sw, float sh, float x, float y, float w, float h, float a0, float a1, const float rgb[3]) {
    float tw = FILES[t].tw, th = FILES[t].th, a = draw_alpha();
    Tex3DS_SubTexture sub = {(u16)ceilf(w), (u16)ceilf(h), sx / tw, 1.0f - sy / th, (sx + sw) / tw, 1.0f - (sy + sh) / th};
    C2D_Image img = {&s_tex[t], &sub};
    C2D_ImageTint tint;
    for (int i = 0; i < 4; i++) {
        tint.corners[i].color = rgb ? C2D_Color32f(rgb[0], rgb[1], rgb[2], (i < 2 ? a0 : a1) * a) : C2D_Color32f(1, 1, 1, (i < 2 ? a0 : a1) * a);
        tint.corners[i].blend = rgb ? 1.0f : 0.0f;
    }
    C2D_DrawParams p = {{x, y, w, h}, {0, 0}, 0.5f, 0};
    C2D_DrawImage(img, &p, &tint);
}

// What the screen's light adds to the picture under it.
static void glow(int t, float k) {
    if (!s_in[t] || k <= 0.01f) return;
    k *= s_flick;
    float rgb[3] = {fminf(1, s_rgb[0] * k), fminf(1, s_rgb[1] * k), fminf(1, s_rgb[2] * k)};
    C2D_Flush();
    C2D_SetTintMode(C2D_TintMult);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ZERO, GPU_ONE);
    part(t, 0, 0, TOP_W, TOP_H, 0, 0, TOP_W, TOP_H, 1, 1, rgb);
    C2D_Flush();
    C2D_SetTintMode(C2D_TintSolid);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
}

void room_draw_title(float lamps, float screen, void (*picture)(float, float, float, float)) {
    const RoomDef* r = &ROOMS[s_room];
    draw_rect(0, 0, TOP_W, TOP_H, 0xFF000000u);
    if (!s_in[T_TITLE]) return;
    part(T_TITLE, 0, 0, TOP_W, TOP_H, 0, 0, TOP_W, TOP_H, lamps * s_dip, lamps * s_dip, NULL);
    glow(T_TITLE_GLOW, screen * s_dip);
    draw_rect(r->x - 1, r->y - 1, r->w + 2, r->h + 2, 0xFF050505u);
    if (picture && screen > 0) picture(r->x, r->y, r->w, r->h);
}

void room_draw_set(void (*picture)(void)) {
    draw_rect(0, 0, TOP_W, TOP_H, 0xFF000000u);
    if (s_in[T_SET]) {
        part(T_SET, 0, 0, TOP_W, TOP_H, 0, 0, TOP_W, TOP_H, s_dip, s_dip, NULL);
        glow(T_SET_GLOW, s_dip);
    }
    draw_rect(TV_X - 1, TV_Y - 1, TV_W + 2, TV_H + 2, 0xFF050505u);
    if (picture) picture();
}

void room_draw_soft(float x, float y, float w, float h, float a0, float a1) {
    if (w <= 0 || h <= 0) return;
    if (s_in[T_SOFT]) part(T_SOFT, x * 0.25f, y * 0.25f, w * 0.25f, h * 0.25f, x, y, w, h, a0, a1, NULL);
    else draw_rect_vgrad(x, y, w, h, col_fade(TH_BG, a0), col_fade(TH_BG, a1));
}

void room_draw_table(float x, float y, float w, float h, float a0, float a1) {
    if (w <= 0 || h <= 0) return;
    if (s_in[T_TABLE]) part(T_TABLE, x, y, w, h, x, y, w, h, a0, a1, NULL);
    else draw_rect_vgrad(x, y, w, h, col_fade(TH_BG, a0), col_fade(TH_BG, a1));
}

// Thumbnails: textures the server already baked in the GPU's layout (.ctx),
// fetched in the background (many per request) and cached on the SD card.
#pragma once
#include <citro2d.h>
#include <stdbool.h>
#include <stddef.h>

#include "../core/worker.h"

typedef enum { THUMB_EMPTY, THUMB_LOADING, THUMB_READY, THUMB_FAILED } ThumbState;

typedef struct {
    ThumbState state;
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    int w, h;
    float shown_at;  // app time when it became ready (for the fade-in)
    u32 pal[4];      // four colours of the picture (the middle of each quarter), for ambient light
} Thumb;

// One thumbnail to fetch. `target` must stay valid until the result lands;
// `gen` points at a counter the owner bumps when it reuses the Thumb for
// another video, so late results for the old video are dropped.
typedef struct {
    Thumb* target;
    const unsigned* gen;
    char id[16];
    short w, h;
    bool blur;
} ThumbReq;

#define THUMB_BATCH_MAX 16

void tex_init(void);
// Upload a .ctx blob (CTX1 or CTX2) into t (UI thread).
bool thumb_upload(Thumb* t, const void* blob, size_t len, float now);
C2D_Image thumb_image(const Thumb* t);
// Release the texture once the GPU can no longer be reading it.
void thumb_release(Thumb* t);
// Call once per frame after C3D_FrameEnd: frees textures released 2+ frames ago.
void tex_gc(void);
// Call once per frame before drawing: uploads waiting results within a byte budget.
void tex_frame_begin(void);

// Fetch up to THUMB_BATCH_MAX thumbnails: SD cache first, then one server
// request for the rest. Marks each target THUMB_LOADING.
void thumb_fetch_batch(const ThumbReq* reqs, int n, JobQueue q);

// Running averages for the stats posts.
typedef struct {
    int batches, items, from_sd;
    float ms_avg;  // server round trip per batch
    unsigned kb;   // bytes downloaded
} ThumbStats;
ThumbStats thumb_stats_take(void);

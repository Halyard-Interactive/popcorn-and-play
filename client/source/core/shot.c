#include "shot.h"

#include <3ds.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "worker.h"

static volatile bool s_wanted;

void shot_request(void) { s_wanted = true; }

typedef struct {
    size_t len;
    u8 data[];
} ShotJob;

static void post_run(void* arg, NetCtx* net) {
    ShotJob* j = arg;
    HttpResp r;
    if (!net_post(net, "/debug/shot", "application/octet-stream", j->data, j->len, &r, 20000))
        log_printf("shot: upload failed (%s)", net_error_text(&r));
    http_resp_free(&r);
}

static void free_job(void* arg) { free(arg); }

// Render target (tiled, in VRAM) -> linear RGBA8 in `out`, via the GPU.
static bool read_target(C3D_RenderTarget* t, u8* out) {
    C3D_FrameBuf* fb = &t->frameBuf;
    size_t n = (size_t)fb->width * fb->height * 4;
    u32* tmp = linearAlloc(n);
    if (!tmp) return false;
    C3D_SyncDisplayTransfer((u32*)fb->colorBuf, GX_BUFFER_DIM(fb->width, fb->height), tmp,
                            GX_BUFFER_DIM(fb->width, fb->height),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    GSPGPU_InvalidateDataCache(tmp, n);
    memcpy(out, tmp, n);
    linearFree(tmp);
    return true;
}

void shot_capture_if_requested(C3D_RenderTarget* top, C3D_RenderTarget* bottom) {
    if (!s_wanted) return;
    s_wanted = false;
    C3D_FrameSync();  // the frame just submitted is fully drawn
    size_t tn = (size_t)top->frameBuf.width * top->frameBuf.height * 4;
    size_t bn = (size_t)bottom->frameBuf.width * bottom->frameBuf.height * 4;
    ShotJob* j = malloc(sizeof *j + 12 + tn + bn);
    if (!j) return;
    j->len = 12 + tn + bn;
    memcpy(j->data, "SHT1", 4);
    u16 dims[4] = {top->frameBuf.width, top->frameBuf.height, bottom->frameBuf.width, bottom->frameBuf.height};
    memcpy(j->data + 4, dims, sizeof dims);  // little-endian, like the 3DS
    if (!read_target(top, j->data + 12) || !read_target(bottom, j->data + 12 + tn)) {
        free(j);
        return;
    }
    log_printf("shot: captured");
    if (!job_submit(Q_BULK, post_run, free_job, j)) free(j);
}

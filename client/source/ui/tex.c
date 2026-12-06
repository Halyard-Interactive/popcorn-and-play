#include "tex.h"

#include "../core/offline.h"

#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../app.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/net.h"

#define CTX_HEADER 16
#define GC_SLOTS 512
#define GC_DELAY 2                    // frames before a released texture is freed
#define UPLOAD_BUDGET (192 * 1024)    // bytes copied into textures per frame
#define THUMB_DIR CACHE_DIR "/thumbs"
#define CACHE_TAG "v2"                // matches the server's thumbnail cache version

typedef struct {
    C3D_Tex tex;
    int frames_left;
    bool used;
} Pending;

static Pending s_gc[GC_SLOTS];

// Results waiting for their upload, oldest first.
typedef struct {
    Thumb* target;
    const unsigned* gen_ptr;
    unsigned gen;
    void* blob;
    size_t len;
} Upload;

#define UPLOAD_CAP 128
static Upload s_uploads[UPLOAD_CAP];
static int s_upload_count;

static LightLock s_stats_lock;
static ThumbStats s_stats;

// Thumbnails cached by older builds use another format: delete them.
static void drop_old_cache(void) {
    DIR* d = opendir(THUMB_DIR);
    if (!d) return;
    char path[300];
    int removed = 0;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || strstr(e->d_name, "_" CACHE_TAG ".ctx")) continue;
        snprintf(path, sizeof path, THUMB_DIR "/%s", e->d_name);
        if (remove(path) == 0) removed++;
    }
    closedir(d);
    if (removed) log_printf("thumbs: removed %d old cache files", removed);
}

void tex_init(void) {
    mkdir(THUMB_DIR, 0777);
    drop_old_cache();
    memset(s_gc, 0, sizeof s_gc);
    LightLock_Init(&s_stats_lock);
}

static u16 rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }

bool thumb_upload(Thumb* t, const void* blob, size_t len, float now) {
    const u8* b = blob;
    if (len < CTX_HEADER || b[12] != 1) return false;
    bool v2 = memcmp(b, "CTX2", 4) == 0;
    if (!v2 && memcmp(b, "CTX1", 4) != 0) return false;
    int w = rd16(b + 4), h = rd16(b + 6), tw = rd16(b + 8), th = rd16(b + 10);
    if (tw < 8 || th < 8 || tw > 1024 || th > 1024 || (tw & (tw - 1)) || (th & (th - 1)) || w > tw || h > th) return false;
    int tiles_w = v2 ? b[13] : tw / 8, tiles_h = v2 ? b[14] : th / 8;
    if (tiles_w < 1 || tiles_h < 1 || tiles_w > tw / 8 || tiles_h > th / 8) return false;
    size_t row_bytes = (size_t)tiles_w * 128;
    if (len < CTX_HEADER + row_bytes * tiles_h) return false;

    if (t->state == THUMB_READY) thumb_release(t);
    if (!C3D_TexInit(&t->tex, (u16)tw, (u16)th, GPU_RGB565)) return false;
    u8* dst = t->tex.data;
    size_t tex_row = (size_t)(tw / 8) * 128;  // one row of 8x8 tiles in the texture
    const u8* src = b + CTX_HEADER;
    if (tiles_w == tw / 8) {
        memcpy(dst, src, row_bytes * tiles_h);
    } else {
        for (int ty = 0; ty < tiles_h; ty++) memcpy(dst + ty * tex_row, src + ty * row_bytes, row_bytes);
    }
    // Tiles nobody sent are never sampled (the image is inset by one pixel
    // of edge repeat), but keep them deterministic.
    if (tiles_w < tw / 8) {
        for (int ty = 0; ty < tiles_h; ty++) memset(dst + ty * tex_row + row_bytes, 0, tex_row - row_bytes);
    }
    if (tiles_h < th / 8) memset(dst + tiles_h * tex_row, 0, tex_row * (th / 8 - tiles_h));
    // Four colours of the picture, for ambient light: the middle of each quarter (tiled layout).
    const u16* px = (const u16*)t->tex.data;
    for (int k = 0; k < 4; k++) {
        int x = (k & 1 ? 3 : 1) * w / 4, y = (k & 2 ? 3 : 1) * h / 4;
        int m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
        u16 c = px[((y >> 3) * (tw >> 3) + (x >> 3)) * 64 + m];
        u32 r = (c >> 11) * 255u / 31u, g = ((c >> 5) & 63) * 255u / 63u, b = (c & 31) * 255u / 31u;
        t->pal[k] = 0xFF000000u | b << 16 | g << 8 | r;
    }
    C3D_TexFlush(&t->tex);
    C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    // Image sits at the top-left of the texture; v = 1 is its first row.
    t->sub = (Tex3DS_SubTexture){(u16)w, (u16)h, 0.0f, 1.0f, (float)w / tw, 1.0f - (float)h / th};
    t->w = w;
    t->h = h;
    t->state = THUMB_READY;
    t->shown_at = now;
    return true;
}

C2D_Image thumb_image(const Thumb* t) { return (C2D_Image){(C3D_Tex*)&t->tex, &t->sub}; }

void thumb_release(Thumb* t) {
    if (t->state == THUMB_READY) {
        int slot = -1;
        for (int i = 0; i < GC_SLOTS; i++) {
            if (!s_gc[i].used) {
                slot = i;
                break;
            }
        }
        if (slot >= 0) {
            s_gc[slot] = (Pending){t->tex, GC_DELAY, true};
        } else {
            C3D_FrameSync();  // no slot: wait for the GPU, then free now
            C3D_TexDelete(&t->tex);
        }
    }
    t->state = THUMB_EMPTY;
}

void tex_gc(void) {
    for (int i = 0; i < GC_SLOTS; i++) {
        if (s_gc[i].used && --s_gc[i].frames_left <= 0) {
            C3D_TexDelete(&s_gc[i].tex);
            s_gc[i].used = false;
        }
    }
}

void tex_frame_begin(void) {
    size_t spent = 0;
    int done = 0;
    while (done < s_upload_count && (spent < UPLOAD_BUDGET || done == 0)) {
        Upload* u = &s_uploads[done++];
        if (*u->gen_ptr == u->gen) {
            if (u->blob && thumb_upload(u->target, u->blob, u->len, g_time)) spent += u->len;
            else if (u->target->state == THUMB_LOADING) u->target->state = THUMB_FAILED;
        }
        free(u->blob);
    }
    if (done) {
        memmove(s_uploads, s_uploads + done, (size_t)(s_upload_count - done) * sizeof s_uploads[0]);
        s_upload_count -= done;
    }
}

static void queue_upload(const ThumbReq* r, unsigned gen, void* blob, size_t len) {
    if (s_upload_count == UPLOAD_CAP) {  // full: upload the oldest now
        tex_frame_begin();
    }
    s_uploads[s_upload_count++] = (Upload){r->target, r->gen, gen, blob, len};
}

// ---- batch job -------------------------------------------------------------------------

typedef struct {
    int n;
    ThumbReq req[THUMB_BATCH_MAX];
    unsigned gen[THUMB_BATCH_MAX];
    void* blob[THUMB_BATCH_MAX];
    size_t len[THUMB_BATCH_MAX];
    bool stopped;  // stopped for the HOME menu: ask again later, not a failure
} BatchJob;

static void cache_file(const ThumbReq* r, char* out, size_t cap) {
    snprintf(out, cap, THUMB_DIR "/%s_%dx%d%s_" CACHE_TAG ".ctx", r->id, r->w, r->h, r->blur ? "b" : "");
}

static bool read_file(const char* path, void** blob, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = false;
    if (n > CTX_HEADER && n < 1024 * 1024) {
        *blob = malloc((size_t)n);
        if (*blob && fread(*blob, 1, (size_t)n, f) == (size_t)n) {
            *len = (size_t)n;
            ok = true;
        } else {
            free(*blob);
            *blob = NULL;
        }
    }
    fclose(f);
    return ok;
}

static void batch_run(void* arg, NetCtx* net) {
    BatchJob* j = arg;
    char path[128];
    char url[48 + THUMB_BATCH_MAX * 26] = "/thumbs?items=";
    size_t at = strlen(url);
    int want = 0, from_sd = 0;
    bool asked[THUMB_BATCH_MAX] = {false};
    for (int i = 0; i < j->n; i++) {
        const ThumbReq* r = &j->req[i];
        if (*r->gen != j->gen[i]) continue;  // stale already
        cache_file(r, path, sizeof path);
        if (read_file(path, &j->blob[i], &j->len[i])) {
            from_sd++;
            continue;
        }
        // A download keeps its own pictures (so lists and the player show them with no connection).
        char q[8];
        if (offline_find(r->id, q, sizeof q)) {
            snprintf(path, sizeof path, OFFLINE_DIR "/%s_%s/%s_%dx%d%s_" CACHE_TAG ".ctx", r->id, q, r->id, r->w, r->h,
                     r->blur ? "b" : "");
            if (read_file(path, &j->blob[i], &j->len[i])) {
                from_sd++;
                continue;
            }
        }
        at += (size_t)snprintf(url + at, sizeof url - at, "%s%s.%d.%d.%d", want ? "," : "", r->id, r->w, r->h,
                               r->blur ? 1 : 0);
        asked[i] = true;
        want++;
    }
    HttpResp resp = {0};
    bool ok = true;
    if (want) {
        ok = net_get(net, url, &resp, 15000);
        if (ok) {
            // Response: per requested item, in order: u8 status, 11-byte id, u32 len, data.
            size_t pos = 0;
            // Entries come back for exactly the items asked for, in order.
            for (int i = 0; i < j->n && pos + 16 <= resp.len; i++) {
                if (!asked[i]) continue;
                const u8* p = (const u8*)resp.data + pos;
                u32 n = (u32)p[12] | (u32)p[13] << 8 | (u32)p[14] << 16 | (u32)p[15] << 24;
                if (pos + 16 + n > resp.len) break;
                bool fresh = *j->req[i].gen == j->gen[i];
                if (fresh && p[0] == 0 && n > CTX_HEADER && memcmp(p + 1, j->req[i].id, strnlen(j->req[i].id, 11)) == 0) {
                    j->blob[i] = malloc(n);
                    if (j->blob[i]) {
                        memcpy(j->blob[i], p + 16, n);
                        j->len[i] = n;
                        cache_file(&j->req[i], path, sizeof path);
                        FILE* f = fopen(path, "wb");
                        if (f) {
                            fwrite(j->blob[i], 1, n, f);
                            fclose(f);
                        }
                    }
                }
                pos += 16 + n;
            }
        } else if (net_stopped(&resp)) {
            j->stopped = true;
        } else {
            log_printf("thumbs: %s (HTTP %ld)", net_error_text(&resp), resp.status);
        }
    }
    LightLock_Lock(&s_stats_lock);
    s_stats.from_sd += from_sd;
    if (want && ok) {
        s_stats.ms_avg = (s_stats.ms_avg * s_stats.batches + resp.ms) / (float)(s_stats.batches + 1);
        s_stats.batches++;
        s_stats.items += want;
        s_stats.kb += (unsigned)(resp.len / 1024);
    }
    LightLock_Unlock(&s_stats_lock);
    http_resp_free(&resp);
}

static void batch_done(void* arg) {
    BatchJob* j = arg;
    for (int i = 0; i < j->n; i++) {
        if (j->blob[i]) {
            queue_upload(&j->req[i], j->gen[i], j->blob[i], j->len[i]);  // takes ownership
        } else if (*j->req[i].gen == j->gen[i] && j->req[i].target->state == THUMB_LOADING) {
            j->req[i].target->state = j->stopped ? THUMB_EMPTY : THUMB_FAILED;
        }
    }
    free(j);
}

void thumb_fetch_batch(const ThumbReq* reqs, int n, JobQueue q) {
    if (n <= 0) return;
    if (n > THUMB_BATCH_MAX) n = THUMB_BATCH_MAX;
    BatchJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->n = n;
    for (int i = 0; i < n; i++) {
        j->req[i] = reqs[i];
        j->gen[i] = *reqs[i].gen;
        reqs[i].target->state = THUMB_LOADING;
    }
    if (!job_submit(q, batch_run, batch_done, j)) {
        for (int i = 0; i < n; i++) reqs[i].target->state = THUMB_EMPTY;  // try again next frame
        free(j);
    }
}

ThumbStats thumb_stats_take(void) {
    LightLock_Lock(&s_stats_lock);
    ThumbStats s = s_stats;
    memset(&s_stats, 0, sizeof s_stats);
    LightLock_Unlock(&s_stats_lock);
    return s;
}

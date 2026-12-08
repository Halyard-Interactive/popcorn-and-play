#include "player.h"

#include <3ds.h>
#include <math.h>
#include <mpg123.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.h"
#include "../core/cJSON.h"
#include "../core/crumbs.h"
#include "../core/config.h"
#include "../core/cts.h"
#include "../core/log.h"
#include "../core/net.h"
#include "../core/offline.h"
#include "../core/sfx.h"
#include "../core/worker.h"
#include "steps.h"
#include "sync.h"

#define NSEG 24           // segments held in memory, at most (Playback+; 7 without)
#define NSEG_BASIC 7
#define SEG_BYTES (30 * 1024 * 1024)  // ...and at most this much
#define AHEAD_MS 20000    // load this far ahead of the playhead
#define AHEAD_PLUS_MS 60000  // ...with Playback+: Wi-Fi can be gone for a quarter of a minute and nobody notices
#define KEEP_BEHIND 3     // Playback+: segments already played that stay, so skipping back is instant
#define AHEAD_AUDIO_MS 16000  // sound only: segments are small, keep more in hand
#define NFRAMES 8         // decoded frames in flight
#define FRAME_W 512
#define FRAME_H 256
#define FRAME_BYTES (FRAME_W * FRAME_H * 2)
#define NAL_MAX (512 * 1024)
#define AUDIO_CH 0
#define NWAVE 16
#define WAVE_SAMPLES 2304  // two MP3 frames: 72 ms at 32 kHz
#define AUDIO_TARGET_MS 480
#define START_FRAMES 4
#define START_AUDIO_MS 300
#define START_FRAMES_PLUS 2      // Playback+: starts as soon as a couple of pictures are ready
#define START_AUDIO_PLUS_MS 200
#define START_AUDIO_ONLY_MS 160  // sound alone: no picture to line up, start sooner
#define WAIT_MOST_S 25.0         // loading for this long with a segment in hand: play what there is
#define FIRST_BYTE_MS 25000.0f   // a segment the PC may have to make first...
#define NEXT_BYTE_MS 8000.0f     // ...and one it should have ready
#define LOST_AFTER_S 45.0        // no answer at all for this long: say so
#define PROGRESS_EVERY 15.0f

#define TRANSFER_FLAGS                                                                                    \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |                       \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) |      \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

bool g_hw_video;

typedef enum { F_FREE, F_DECODING, F_READY, F_SHOWN, F_RELEASING } FrameState;

typedef struct {
    u16* buf;  // linear memory, FRAME_W x FRAME_H RGB565
    int32_t pts;
    FrameState st;
    unsigned gen;
    unsigned release_at;  // draw count after which a released frame is free again
} Frame;

typedef struct {
    void* data;
    size_t len;
    CtsSegment cts;
    CtsCursor vcur, acur;
    bool vdone, adone;
    int step;  // the quality it came in (steps.h), -1: the session's only one
} Seg;

typedef struct {
    ndspWaveBuf wb;
    s16* pcm;
    int32_t pts;
    unsigned gen;
} Wave;

static struct {
    LightLock mx;
    volatile bool quit;
    Thread loader, video, audio;
    unsigned gen;   // the stream: a new video, another quality, a seek outside what's loaded
    unsigned dgen;  // the decoders: any seek (frames, sound buffers and decoders start again)
    PlayerState state;
    char error[96];
    PlayerInfo info;
    char sid[24];

    bool open_pending;
    bool switch_pending;  // the pending open is a quality switch
    bool switching;       // ...and its first picture hasn't arrived yet
    volatile bool mvd_reset;  // after sleep: shut the decoder down and start it again before decoding
    volatile bool park;       // HOME menu or sleep: the video thread stays off the decoder...
    volatile bool parked;     // ...and says so (with the hardware decoder shut down)
    volatile bool audio_parked;  // the sound thread too (it stops feeding the DSP)
    volatile bool suspended;       // away (HOME menu, sleep, an applet): pause and restart on return
    bool rebuffer;                 // ran out: goes on only with a good part loaded ahead (steps_start_ms)
    u64 wait_from;                 // since when it's loading
    bool has_steps;                // the PC makes a video in several qualities at once
    Steps steps;
    size_t seg_bytes;              // held in seg[]
    volatile bool resume_pending;  // back: player_update does the pause and restart
    bool reseek;              // ...and on resume, start again from a keyframe at the same point
    char open_id[16];
    char quality[16];
    float open_t;
    bool stop_pending;
    bool extras_pending;  // Play didn't wait for the account's view and SponsorBlock: fetch them after
    // Playback+: what was got ready before Play (the server's answer, its first segment), for the
    // loader to start from instead of asking again.
    char* prep_json;
    size_t prep_json_len;
    void* prep_seg;
    size_t prep_seg_len;
    int prep_seg_n;
    int prep_step;
    float prep_seg_ms;
    bool prep_wait;  // ...or it's still on its way: the loader waits for it rather than asking again
    bool local;           // a download from the SD card: segments come from local_dir, no server
    char local_dir[96];
    char stop_sid[24];
    float stop_pos;

    Seg seg[NSEG];
    int seg_head, seg_count;
    int next_seg, start_seg;
    bool eof;
    int32_t loaded_until;  // media ms
    int32_t audio_start;   // drop audio before this (ms) in this generation

    Frame frames[NFRAMES];
    int shown, pending;
    int32_t shown_pts;
    unsigned draws;

    bool clock;  // running
    u64 t0;
    double media0, media_now, resume_media;
    int servo_tick;
    AvSync sync;
    volatile double audio_rate;
    bool audio_on;

    Wave waves[NWAVE];
    int qhead, qcount;

    PlayerStats st;
    u64 st_win_start;
} P;

// Playback+ (see "getting a video ready before Play" below).
enum { PREP_TAKE_NONE, PREP_TAKE_GOT, PREP_TAKE_WAIT };
static int prep_take(const char* id, const char* quality, char** json, size_t* json_len, void** seg, size_t* seg_len,
                     int* seg_n, int* step, float* seg_ms);

// The speed of the connection, as the last videos found it (0: not known), at home and away. It's kept on the card
// (core/record.c), so the first video of the day starts in a quality that fits too.
static volatile float s_known[2];

void player_speeds(float out[2]) { out[0] = s_known[0], out[1] = s_known[1]; }
void player_set_speeds(const float in[2]) { s_known[0] = in[0], s_known[1] = in[1]; }

static double now_s(void) { return (double)svcGetSystemTick() / SYSCLOCK_ARM11; }

static float known_kbps(void) { return s_known[net_using_remote() ? 1 : 0]; }
static void learn_kbps(float kbps) { s_known[net_using_remote() ? 1 : 0] = kbps; }

static void steps_for(Steps* s, const char* quality) { steps_begin(s, step_index(quality), known_kbps(), net_using_remote(), now_s()); }

// The quality may follow the connection: with Playback+, or on Auto.
static bool may_step(void) { return g_config.playback_plus || g_config.quality == QUALITY_AUTO; }

static C3D_Tex s_tex;
static Tex3DS_SubTexture s_sub;
static bool s_tex_ok, s_picture;
static bool s_first_picture;  // set under the lock, logged after it
static float s_upload_time = -1.0f;  // g_time of the frame that last ran player_upload
// How long each step of starting a video took (ticks): Play pressed, the server's answer,
// the first segment, sound or picture under way.
static u64 s_t_open, s_t_answer, s_t_segment;
static bool s_timing_logged;

// ---- helpers (caller holds P.mx) -------------------------------------------------------------

static Seg* seg_at(int k) { return &P.seg[(P.seg_head + k) % NSEG]; }

static void seg_free(Seg* s) {
    P.seg_bytes -= s->len;
    free(s->data);
    memset(s, 0, sizeof *s);
}

static void segs_flush(void) {
    for (int k = 0; k < P.seg_count; k++) seg_free(seg_at(k));
    P.seg_head = P.seg_count = 0;
}

static bool seg_played(const Seg* s) { return s->vdone && (s->adone || !P.audio_on); }

static int seg_cap(void) { return g_config.playback_plus ? NSEG : NSEG_BASIC; }

// Segments played through go, except (with Playback+) the last few, for skipping back.
static void segs_trim(void) {
    int keep = g_config.playback_plus ? KEEP_BEHIND : 0;
    int played = 0;
    while (played < P.seg_count && seg_played(seg_at(played))) played++;
    while (played > keep) {
        seg_free(seg_at(0));
        P.seg_head = (P.seg_head + 1) % NSEG;
        P.seg_count--;
        played--;
    }
}

static void frames_flush(void) {
    for (int i = 0; i < NFRAMES; i++)
        if (P.frames[i].st == F_READY) P.frames[i].st = F_FREE;
}

static double audio_ms_locked(bool* valid, double* queued_ms) {
    *valid = false;
    double queued = 0, now = 0;
    for (int k = 0; k < P.qcount; k++) {
        Wave* w = &P.waves[(P.qhead + k) % NWAVE];
        if (w->gen != P.dgen || w->wb.status == NDSP_WBUF_DONE) continue;
        double len = w->wb.nsamples * 1000.0 / 32000.0;
        if (!*valid) {
            double pos = 0;
            if (w->wb.status == NDSP_WBUF_PLAYING) pos = ndspChnGetSamplePos(AUDIO_CH) * 1000.0 / 32000.0;
            now = w->pts + pos;
            queued += len - pos;
            *valid = true;
        } else {
            queued += len;
        }
    }
    if (queued_ms) *queued_ms = queued;
    return now;
}

static void set_error(const char* msg) {
    snprintf(P.error, sizeof P.error, "%s", msg);
    P.state = PL_ERROR;
    P.clock = false;
    log_printf("player: error: %s", msg);
}

// ---- loader thread --------------------------------------------------------------------------

static void copy_str(char* dst, size_t cap, const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    snprintf(dst, cap, "%s", cJSON_IsString(v) && v->valuestring ? v->valuestring : "");
}

static double num(const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : 0;
}

static void server_detail(const HttpResp* r, char* out, size_t cap) {
    cJSON* root = r->data && r->len ? cJSON_ParseWithLength(r->data, r->len) : NULL;
    const cJSON* d = cJSON_GetObjectItemCaseSensitive(root, "detail");
    if (cJSON_IsString(d) && r->status >= 400 && r->status < 500) snprintf(out, cap, "%s", d->valuestring);
    else snprintf(out, cap, "%s", net_error_text(r));
    cJSON_Delete(root);
}

// POST /play; fills info and the session. Returns false (with P.error set) on failure.
static void parse_extras(const cJSON* root, PlayerInfo* in) {
    copy_str(in->like, sizeof in->like, root, "like");
    copy_str(in->description, sizeof in->description, root, "description");
    in->subscribers = (int64_t)num(root, "subscribers");
    in->account = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "account"));
    copy_str(in->audio_lang, sizeof in->audio_lang, cJSON_GetObjectItemCaseSensitive(root, "audio"), "lang");
    in->nchapters = 0;
    const cJSON* c;
    cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(root, "chapters")) {
        if (in->nchapters >= (int)(sizeof in->chapters / sizeof in->chapters[0])) break;
        in->chapters[in->nchapters].t = (float)num(c, "t");
        copy_str(in->chapters[in->nchapters].title, sizeof in->chapters[0].title, c, "title");
        in->nchapters++;
    }
    in->nskips = 0;
    cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(root, "skips")) {
        if (in->nskips >= (int)(sizeof in->skips / sizeof in->skips[0])) break;
        const cJSON* a = cJSON_GetArrayItem(c, 0);
        const cJSON* b = cJSON_GetArrayItem(c, 1);
        const cJSON* cat = cJSON_GetArrayItem(c, 2);
        if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b)) continue;
        in->skips[in->nskips].a = (float)a->valuedouble;
        in->skips[in->nskips].b = (float)b->valuedouble;
        snprintf(in->skips[in->nskips].cat, sizeof in->skips[0].cat, "%s",
                 cJSON_IsString(cat) && cat->valuestring ? cat->valuestring : "sponsor");
        in->nskips++;
    }
}

enum { OPEN_NEW, OPEN_SWITCH, OPEN_RESUME };  // a new video; another quality; a lost session

// ready: the server's answer got ahead of Play (Playback+), used instead of asking now.
static bool do_open(NetCtx* net, const char* id, const char* quality, float t, unsigned gen, int mode,
                    const char* ready, size_t ready_len) {
    HttpResp r;
    memset(&r, 0, sizeof r);
    bool ok = true;
    if (!ready) {
        char path[160];
        LightLock_Lock(&P.mx);
        int first = may_step() && step_index(quality) >= 0 ? P.steps.cur : -1;
        LightLock_Unlock(&P.mx);
        snprintf(path, sizeof path, "/play/%s?quality=%s&t=%.0f&lang=%s&sb=%d&first=%s", id, quality, t, config_audio_lang(),
                 g_config.sb_mode != SB_OFF ? 1 : 0, first >= 0 ? STEP_NAME[first] : "");
        ok = net_post(net, path, "application/json", "", 0, &r, 30000);
        if (!ok && net_stopped(&r)) {  // stopped for the HOME menu: ask again once the app is back
            http_resp_free(&r);
            ok = net_post(net, path, "application/json", "", 0, &r, 30000);
        }
    }
    cJSON* root = ok ? (ready ? cJSON_ParseWithLength(ready, ready_len) : cJSON_ParseWithLength(r.data, r.len)) : NULL;
    LightLock_Lock(&P.mx);
    if (gen != P.gen) {
        LightLock_Unlock(&P.mx);
        cJSON_Delete(root);
        http_resp_free(&r);
        return false;
    }
    if (!root) {
        char msg[96];
        server_detail(&r, msg, sizeof msg);
        set_error(msg);
        LightLock_Unlock(&P.mx);
        http_resp_free(&r);
        return false;
    }
    copy_str(P.sid, sizeof P.sid, root, "session");
    P.has_steps = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "steps")) > 1;
    if (mode == OPEN_SWITCH) {
        // Same video, another quality: what's on screen stays; only how it's coded changes.
        PlayerInfo* in = &P.info;
        copy_str(in->quality, sizeof in->quality, root, "quality");
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, "video");
        in->vis_w = (int)num(v, "vis_w");
        in->vis_h = (int)num(v, "vis_h");
        in->fps = (int)num(v, "fps");
        in->video_kbps = (int)num(v, "kbps");
        in->audio_kbps = (int)num(cJSON_GetObjectItemCaseSensitive(root, "audio"), "kbps");
        in->audio_only = in->vis_w <= 0 || strcmp(in->quality, "audio") == 0;
        if (in->audio_only && P.audio_on) P.audio_rate = P.sync.nominal;
        P.start_seg = P.next_seg = (int)(t / 4.0f);
        P.audio_start = (int32_t)(t * 1000.0f);
        P.resume_media = P.audio_start;
        P.loaded_until = P.start_seg * 4000;
        P.state = PL_BUFFERING;
        s_sub.width = in->vis_w;
        s_sub.height = in->vis_h;
        s_sub.right = in->vis_w / (float)FRAME_W;
        s_sub.bottom = 1.0f - in->vis_h / (float)FRAME_H;
        log_printf("player: switched to %s at %.1f s (%d fps)", in->quality, t, in->fps);
    } else if (mode == OPEN_NEW) {
        PlayerInfo* in = &P.info;
        copy_str(in->title, sizeof in->title, root, "title");
        copy_str(in->channel, sizeof in->channel, root, "channel");
        copy_str(in->channel_id, sizeof in->channel_id, root, "channel_id");
        copy_str(in->quality, sizeof in->quality, root, "quality");
        in->duration = (float)num(root, "duration");
        in->views = (int64_t)num(root, "views");
        in->likes = (int64_t)num(root, "likes");
        in->published = (int64_t)num(root, "published");
        in->saved = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "saved"));
        in->subscribed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "subscribed"));
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, "video");
        in->vis_w = (int)num(v, "vis_w");
        in->vis_h = (int)num(v, "vis_h");
        in->fps = (int)num(v, "fps");
        in->video_kbps = (int)num(v, "kbps");
        in->audio_kbps = (int)num(cJSON_GetObjectItemCaseSensitive(root, "audio"), "kbps");
        in->audio_only = in->vis_w <= 0 || strcmp(in->quality, "audio") == 0;
        if (in->audio_only && P.audio_on) P.audio_rate = P.sync.nominal;  // no picture to keep pace with
        in->offline = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "offline"));
        parse_extras(root, in);
        P.extras_pending = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "extras_pending"));
        s_t_answer = svcGetSystemTick();
        in->ready = true;
        float start = t >= 0 ? t : (float)num(root, "resume");
        // Exactly there: the segment from its keyframe, with the picture and sound before
        // `start` decoded but not shown (see the video and audio threads).
        P.start_seg = P.next_seg = (int)(start / 4.0f);
        P.audio_start = (int32_t)(start * 1000.0f);
        P.resume_media = P.audio_start;
        P.loaded_until = P.start_seg * 4000;
        P.state = PL_BUFFERING;
        s_sub.width = in->vis_w;
        s_sub.height = in->vis_h;
        s_sub.left = 0.0f;
        s_sub.top = 1.0f;
        s_sub.right = in->vis_w / (float)FRAME_W;
        s_sub.bottom = 1.0f - in->vis_h / (float)FRAME_H;
        log_printf("player: %s, %dx%d %d fps, %.0f s, start segment %d", in->title, in->vis_w, in->vis_h, in->fps,
                   in->duration, P.start_seg);
    }
    int start_seg = P.start_seg;
    LightLock_Unlock(&P.mx);
    if (mode == OPEN_NEW) crumb("play: %s %s, segment %d", id, quality, start_seg);
    cJSON_Delete(root);
    http_resp_free(&r);
    return true;
}

// Small things for the PC that the video never waits for: they go over the workers' connection.
typedef struct {
    char path[96];
    char id[16];
    unsigned gen;
} SmallJob;

static void small_run(void* arg, NetCtx* net) {
    HttpResp r;
    net_post(net, ((SmallJob*)arg)->path, "text/plain", "", 0, &r, 6000);
    http_resp_free(&r);
}

static void small_post(const char* sid, const char* what, float position) {
    SmallJob* j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->path, sizeof j->path, "/play/%s/%s?position=%.0f", sid, what, position);
    if (!job_submit(Q_API, small_run, free, j)) free(j);
}

// What Play didn't wait for (see the server's /video/{id}/extras): like, saved, subscribed,
// SponsorBlock parts. Asked for once the first segment is in. The PC may take seconds to find them out.
static void extras_run(void* arg, NetCtx* net) {
    const char* id = ((SmallJob*)arg)->id;
    unsigned gen = ((SmallJob*)arg)->gen;
    char path[96];
    snprintf(path, sizeof path, "/video/%s/extras?sb=%d", id, g_config.sb_mode != SB_OFF ? 1 : 0);
    HttpResp r;
    bool ok = net_get(net, path, &r, 15000);
    cJSON* root = ok ? cJSON_ParseWithLength(r.data, r.len) : NULL;
    if (root) {
        LightLock_Lock(&P.mx);
        if (gen == P.gen) {
            PlayerInfo* in = &P.info;
            copy_str(in->like, sizeof in->like, root, "like");
            in->saved = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "saved"));
            in->subscribed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "subscribed"));
            in->nskips = 0;
            const cJSON* c;
            cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(root, "skips")) {
                if (in->nskips >= (int)(sizeof in->skips / sizeof in->skips[0])) break;
                const cJSON* a = cJSON_GetArrayItem(c, 0);
                const cJSON* b = cJSON_GetArrayItem(c, 1);
                const cJSON* cat = cJSON_GetArrayItem(c, 2);
                if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b)) continue;
                in->skips[in->nskips].a = (float)a->valuedouble;
                in->skips[in->nskips].b = (float)b->valuedouble;
                snprintf(in->skips[in->nskips].cat, sizeof in->skips[0].cat, "%s",
                         cJSON_IsString(cat) && cat->valuestring ? cat->valuestring : "sponsor");
                in->nskips++;
            }
            in->rev++;
        }
        LightLock_Unlock(&P.mx);
    }
    cJSON_Delete(root);
    http_resp_free(&r);
}

// A downloaded segment into the queue. True: kept (data now belongs to the player). broken: unreadable.
static bool seg_keep(void* data, size_t len, int n, int step, unsigned gen, float ms, bool* broken) {
    Seg s;
    memset(&s, 0, sizeof s);
    *broken = !cts_parse(data, len, &s.cts);
    if (*broken) return false;
    if (P.st.segment == 0 && P.seg_count == 0)
        crumb("play: segment %d, %u bytes, %lu frames", n, (unsigned)len, (unsigned long)s.cts.nvideo);
    s.data = data;  // frames are read in place
    s.len = len;
    s.step = step;
    cts_cursor_video(&s.cts, &s.vcur);
    cts_cursor_audio(&s.cts, &s.acur);
    bool kept = false;
    LightLock_Lock(&P.mx);
    if (gen == P.gen && P.seg_count < seg_cap() && n == P.next_seg) {
        if (!s_t_segment) s_t_segment = svcGetSystemTick();
        *seg_at(P.seg_count) = s;
        P.seg_count++;
        P.seg_bytes += len;
        P.next_seg = n + 1;
        P.loaded_until = s.cts.start_ms + 4000;
        if (s.cts.flags & CTS_LAST) P.eof = true;
        P.st.fetch_ms = ms;
        if (!P.local) {
            steps_got(&P.steps, step >= 0 ? step : step_index(P.info.quality), len, ms);
            learn_kbps(steps_kbps(&P.steps));
        }
        P.st.net_kbps = P.local ? 0 : steps_kbps(&P.steps);
        P.st.media_kbps = P.st.media_kbps * 0.6f + (len * 8.0f / 4000.0f) * 0.4f;
        P.st.epoch = (int)s.cts.epoch;
        P.st.segment = n;
        kept = true;
    }
    LightLock_Unlock(&P.mx);
    return kept;
}

// Downloads: the pack and its index, open on the loader thread for the download playing.
static FILE* s_lfile;
static char s_ldir[96];
static u32* s_lindex;  // offset, length per segment
static int s_lcount;

static void local_close(void) {
    if (s_lfile) fclose(s_lfile);
    s_lfile = NULL;
    free(s_lindex);
    s_lindex = NULL;
    s_lcount = 0;
    s_ldir[0] = 0;
}

static bool local_open(const char* dir) {
    if (s_lfile && strcmp(dir, s_ldir) == 0) return true;
    local_close();
    char path[128];
    snprintf(path, sizeof path, "%s/index.bin", dir);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n >= 8 && n < 4 * 1024 * 1024 && (s_lindex = malloc((size_t)n)) != NULL && fread(s_lindex, 1, (size_t)n, f) == (size_t)n)
        s_lcount = (int)(n / 8);
    fclose(f);
    snprintf(path, sizeof path, "%s/video.ctp", dir);
    s_lfile = s_lcount ? fopen(path, "rb") : NULL;
    if (!s_lfile) {
        local_close();
        return false;
    }
    snprintf(s_ldir, sizeof s_ldir, "%s", dir);
    return true;
}

static void local_segment(const char* dir, int n, unsigned gen, int* fails) {
    if (!local_open(dir)) {
        LightLock_Lock(&P.mx);
        if (gen == P.gen) set_error("This download is damaged. Delete it and download it again");
        LightLock_Unlock(&P.mx);
        return;
    }
    if (n < 0 || n >= s_lcount) {  // past the end
        LightLock_Lock(&P.mx);
        if (gen == P.gen) P.eof = true;
        LightLock_Unlock(&P.mx);
        return;
    }
    u32 off = s_lindex[n * 2], len = s_lindex[n * 2 + 1];
    void* data = len > 0 && len < 8 * 1024 * 1024 ? malloc(len) : NULL;
    u64 t0 = svcGetSystemTick();
    bool ok = data && fseek(s_lfile, (long)off, SEEK_SET) == 0 && fread(data, 1, len, s_lfile) == len;
    float ms = (float)((svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC);
    bool broken = !ok;
    if (ok && seg_keep(data, len, n, -1, gen, ms, &broken)) data = NULL;
    free(data);
    if (broken && ++*fails > 3) {
        LightLock_Lock(&P.mx);
        if (gen == P.gen) set_error("This download is damaged. Delete it and download it again");
        LightLock_Unlock(&P.mx);
    }
}

// The connection is good again (caller holds P.mx): what's loaded well ahead in a lower quality is fetched
// again in the better one, so the picture doesn't stay soft for as long as that lasts.
static bool drop_lower(int step) {
    double soon = (P.clock ? P.media_now : P.resume_media) + 12000;
    int k = 0;
    while (k < P.seg_count && (seg_at(k)->cts.start_ms < soon || seg_at(k)->step >= step)) k++;
    if (k == 0 || k == P.seg_count) return false;
    P.next_seg = (int)seg_at(k)->cts.segment;
    P.loaded_until = seg_at(k)->cts.start_ms;
    for (int i = k; i < P.seg_count; i++) seg_free(seg_at(i));
    P.seg_count = k;
    return true;
}

// While a segment comes in: is it still the right one to wait for?
typedef struct {
    unsigned gen;
    int step;
} Coming;

static bool keep_coming(const NetPiece* p, void* user) {
    const Coming* c = user;
    LightLock_Lock(&P.mx);
    bool keep = c->gen == P.gen;  // another video or a seek: not this one any more
    if (keep && c->step >= 0 && p->first) {
        float ms = (float)((svcGetSystemTick() - p->first) / CPU_TICKS_PER_MSEC);
        float ahead = (float)((P.loaded_until - (P.clock ? P.media_now : P.resume_media)) / 1000.0);
        if (P.state != PL_PAUSED) keep = !steps_give_up(&P.steps, c->step, p->len, p->size, ms, ahead, now_s());
    }
    LightLock_Unlock(&P.mx);
    return keep;
}

static void loader_thread(void* arg) {
    (void)arg;
    NetCtx* net = net_ctx_new();
    NetPiece piece;  // the segment on its way
    memset(&piece, 0, sizeof piece);
    unsigned piece_gen = 0;
    int piece_n = -1, piece_step = -1, last_step = -2;
    double failing = 0;  // since when nothing gets through
    int fails = 0;
    float next_progress = 0;
    u64 start_tick = svcGetSystemTick();
    while (!P.quit) {
        float clock_s = (float)((svcGetSystemTick() - start_tick) / (double)SYSCLOCK_ARM11);
        LightLock_Lock(&P.mx);
        unsigned gen = P.gen;
        bool stop = P.stop_pending;
        char stop_sid[24];
        float stop_pos = P.stop_pos;
        snprintf(stop_sid, sizeof stop_sid, "%s", P.stop_sid);
        P.stop_pending = false;
        bool open = P.open_pending;
        int open_mode = P.switch_pending ? OPEN_SWITCH : OPEN_NEW;
        P.switch_pending = false;
        char id[16], quality[16], sid[24];
        snprintf(id, sizeof id, "%s", P.open_id);
        snprintf(quality, sizeof quality, "%s", P.quality);
        snprintf(sid, sizeof sid, "%s", P.sid);
        float open_t = P.open_t;
        char* prep_json = NULL;
        size_t prep_json_len = 0, prep_seg_len = 0;
        void* prep_seg = NULL;
        int prep_seg_n = 0, prep_step = -1;
        float prep_seg_ms = 0;
        if (open) {  // taken with the open it belongs to
            prep_step = P.prep_step;
            prep_json = P.prep_json;
            prep_json_len = P.prep_json_len;
            prep_seg = P.prep_seg;
            prep_seg_len = P.prep_seg_len;
            prep_seg_n = P.prep_seg_n;
            prep_seg_ms = P.prep_seg_ms;
            P.prep_json = NULL;
            P.prep_seg = NULL;
        }
        bool prep_wait = open && P.prep_wait;
        if (open) P.prep_wait = false;
        bool local = P.local;
        char local_dir[96];
        snprintf(local_dir, sizeof local_dir, "%s", P.local_dir);
        if (!local && s_lfile && !open) {  // not playing a download: let go of its file (it may be deleted)
            LightLock_Unlock(&P.mx);
            local_close();
            LightLock_Lock(&P.mx);
        }
        P.open_pending = false;
        PlayerState state = P.state;
        int ahead = P.info.audio_only ? AHEAD_AUDIO_MS : g_config.playback_plus ? AHEAD_PLUS_MS : AHEAD_MS;
        if (P.info.audio_only && g_config.playback_plus) ahead = AHEAD_AUDIO_MS * 2;
        double loaded = P.loaded_until - (P.clock ? P.media_now : P.resume_media);
        bool want = (sid[0] || P.local) && !P.eof && P.seg_count < seg_cap() && (P.seg_bytes < SEG_BYTES || P.seg_count < 3) &&
                    state >= PL_BUFFERING && state <= PL_PAUSED && loaded < ahead;
        int n = P.next_seg, step = -1;
        if (want && !P.local && P.has_steps && may_step() && !P.info.audio_only)
            step = steps_next(&P.steps, (float)(loaded / 1000.0), ahead / 1000.0f, now_s());
        if (step >= 0 && steps_plenty(&P.steps) && drop_lower(step)) n = P.next_seg;
        float pos = (float)((P.clock ? P.media_now : P.resume_media) / 1000.0);
        LightLock_Unlock(&P.mx);

        if (stop && stop_sid[0]) {
            char path[96];
            snprintf(path, sizeof path, "/play/%s/stop?position=%.0f", stop_sid, stop_pos);
            HttpResp r;
            net_post(net, path, "text/plain", "", 0, &r, 4000);
            http_resp_free(&r);
        }
        if (open && prep_wait) {
            // Play came while this video was being got ready: that answer is on its way (the server
            // is already converting), so wait for it rather than open a second session.
            for (int i = 0; i < 2000 && !P.quit; i++) {
                int k = prep_take(id, quality, &prep_json, &prep_json_len, &prep_seg, &prep_seg_len, &prep_seg_n,
                                  &prep_step, &prep_seg_ms);
                if (k != PREP_TAKE_WAIT) break;
                LightLock_Lock(&P.mx);
                bool moved = gen != P.gen;
                LightLock_Unlock(&P.mx);
                if (moved) break;
                svcSleepThread(20 * 1000 * 1000);
            }
            if (prep_seg && open_t >= 0) {
                free(prep_seg);
                prep_seg = NULL;
            }
        }
        if (open) {
            fails = 0;
            failing = 0;
            last_step = -2;
            bool opened = do_open(net, id, quality, open_t, gen, open_mode, prep_json, prep_json_len);
            if (opened && prep_json && local) {
                log_printf("play: %s from the SD card", id);
            } else if (opened && prep_json) {
                // Started from what was got ready: the first segment is already here, so the
                // decoders start now. Then the server counts the play (history, YouTube).
                bool broken = false;
                if (prep_seg && seg_keep(prep_seg, prep_seg_len, prep_seg_n, prep_step, gen, prep_seg_ms, &broken)) {
                    prep_seg = NULL;
                    last_step = prep_step;
                }
                LightLock_Lock(&P.mx);
                char psid[24];
                snprintf(psid, sizeof psid, "%s", P.sid);
                float at = (float)(P.resume_media / 1000.0);
                LightLock_Unlock(&P.mx);
                log_printf("play: %s started from the copy got ready ahead%s", id, prep_seg ? " (segment not used)" : "");
                small_post(psid, "start", at);
            }
            free(prep_seg);
            free(prep_json);
            next_progress = clock_s + PROGRESS_EVERY;
            continue;
        }
        if (local && state == PL_PLAYING && clock_s >= next_progress) {  // a download: where you are, on the card
            next_progress = clock_s + PROGRESS_EVERY;
            offline_save_position(id[0] ? id : P.info.id, quality, pos);
        }
        if (sid[0] && state == PL_PLAYING && clock_s >= next_progress) {
            next_progress = clock_s + PROGRESS_EVERY;
            small_post(sid, "progress", pos);
        }
        if (!want) {
            svcSleepThread(20 * 1000 * 1000);
            continue;
        }

        if (local) {  // a download: the segment from the card
            local_segment(local_dir, n, gen, &fails);
            continue;
        }
        if (piece.data && (piece_gen != gen || piece_n != n || (piece_step != step && piece.len < piece.size / 2)))
            net_piece_free(&piece);  // not the one wanted any more (one that's half here is finished first)
        if (!piece.data) {
            net_piece_free(&piece);
            piece_gen = gen;
            piece_n = n;
            piece_step = step;
        }
        char path[96];
        snprintf(path, sizeof path, "/stream/%s/%d?q=%s", sid, n, piece_step >= 0 ? STEP_NAME[piece_step] : "");
        Coming coming = {gen, piece_step};
        size_t had = piece.len;
        bool fresh = piece_step != last_step || n == P.start_seg;  // the PC may have to start making it
        if (net_get_piece(net, path, &piece, fresh ? FIRST_BYTE_MS : NEXT_BYTE_MS, keep_coming, &coming)) {
            bool broken = false;
            size_t len = piece.len;
            if (seg_keep(piece.data, len, n, piece_step, gen, piece.ms, &broken)) piece.data = NULL;  // kept: read in place
            net_piece_free(&piece);
            if (broken) {
                log_printf("player: segment %d unreadable (%u bytes)", n, (unsigned)len);
                if (++fails > 3) {
                    LightLock_Lock(&P.mx);
                    if (gen == P.gen) set_error("The server sent a broken video segment");
                    LightLock_Unlock(&P.mx);
                }
                continue;
            }
            fails = 0;
            failing = 0;
            LightLock_Lock(&P.mx);
            bool extras = P.extras_pending && gen == P.gen;
            P.extras_pending = false;
            if (last_step >= 0 && piece_step >= 0 && piece_step != last_step) {
                P.st.steps++;
                log_printf("player: %s from %d s on (%.0f kbps, %.0f s loaded)", STEP_NAME[piece_step], n * 4,
                           steps_kbps(&P.steps), (P.loaded_until - (P.clock ? P.media_now : P.resume_media)) / 1000.0);
            }
            LightLock_Unlock(&P.mx);
            last_step = piece_step;
            if (extras) {
                SmallJob* j = calloc(1, sizeof *j);
                if (j) {
                    snprintf(j->id, sizeof j->id, "%s", id[0] ? id : P.info.id);
                    j->gen = gen;
                    if (!job_submit(Q_API, extras_run, free, j)) free(j);
                }
            }
            continue;
        }
        long status = piece.status;
        bool moved = piece.len > had;
        if (piece.given_up || (status >= 400 && status != 503)) {
            if (piece.given_up && gen == P.gen) log_printf("player: segment %d in %s was too slow, %u of %u bytes", n, piece_step >= 0 ? STEP_NAME[piece_step] : "-",
                                           (unsigned)piece.len, (unsigned)piece.size);
            net_piece_free(&piece);
            if (!status || status == 200 || status == 206) continue;
        }
        if (status == 404) {
            LightLock_Lock(&P.mx);
            if (gen == P.gen) P.eof = true;
            LightLock_Unlock(&P.mx);
        } else if (status == 410) {
            log_printf("player: session expired, reopening at segment %d", n);
            do_open(net, id[0] ? id : P.info.id, quality[0] ? quality : "std", n * 4.0f, gen, OPEN_RESUME, NULL, 0);
        } else if (status == 503) {
            svcSleepThread(300 * 1000 * 1000);
        } else if (piece.held) {
            // Stopped for the HOME menu: the same segment again once the app is back.
        } else {
            // The connection broke off or went quiet: what's here stays, the rest comes over a new one.
            log_printf("player: segment %d %s at %u of %u bytes (HTTP %ld, curl %d)", n, piece.quiet ? "went quiet" : "broke off", (unsigned)piece.len,
                       (unsigned)piece.size, status, piece.curl_code);
            if (moved) failing = 0;
            else if (failing == 0) failing = now_s();
            bool lost = failing > 0 && now_s() - failing > LOST_AFTER_S;
            LightLock_Lock(&P.mx);
            P.st.resumed++;
            if (gen == P.gen && P.state == PL_BUFFERING && (lost || (status >= 500 && ++fails > 5)))
                set_error(status >= 500 ? "The server couldn't prepare this video" : "Lost the connection to the server");
            LightLock_Unlock(&P.mx);
            if (!piece.quiet) svcSleepThread(500 * 1000 * 1000);
        }
    }
    net_piece_free(&piece);
    net_ctx_free(net);
}

// ---- video thread ---------------------------------------------------------------------------

static MVDSTD_Config s_cfg;
static u8* s_nalbuf;
static u8* s_vcopy;
static bool s_mvd;

static int s_frames_logged;  // first frames get breadcrumbs (see core/crumbs.h)

static bool mvd_start(void) {
    // The work buffer size the console's own browser uses. (A size worked out
    // with mvdstdCalculateBufferSize came to only 2.7 MB; if the decoder needs
    // more than it got, it writes past the end.)
    u32 size = MVD_DEFAULT_WORKBUF_SIZE;
    crumb("mvd: init, work buffer %lu KB, linear free %lu KB, heap at %p", (unsigned long)(size / 1024),
          (unsigned long)(linearSpaceFree() / 1024), (void*)s_nalbuf);
    Result rc = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_BGR565, size, NULL);
    crumb("mvd: init 0x%08lX, input buffer %p -> %p", (unsigned long)rc, (void*)s_nalbuf,
          osConvertOldLINEARMemToNew(s_nalbuf));
    log_printf("player: mvdstdInit 0x%08lX (work buffer %lu KB)", (unsigned long)rc, (unsigned long)(size / 1024));
    if (R_FAILED(rc)) return false;
    mvdstdGenerateDefaultConfig(&s_cfg, FRAME_W, FRAME_H, FRAME_W, FRAME_H, NULL, (u32*)P.frames[0].buf,
                                (u32*)P.frames[0].buf);
    s_frames_logged = 0;
    return true;
}

// Render the decoded picture into out, polling gently instead of spinning:
// a busy loop here would starve the other threads on this core.
static Result mvd_render(Frame* out) {
    // libctru's own wait: it sets the config once, then asks until the frame is done.
    // (Asking again with a NULL config isn't "still busy?", it's an error.)
    s_cfg.physaddr_outdata0 = osConvertVirtToPhys(out->buf);
    return mvdstdRenderVideoFrame(&s_cfg, true);
}

static bool mvd_decode(const CtsVideoFrame* f, Frame* out) {
    const u8* p = f->nals;
    const u8* nal;
    u32 len;
    bool rendered = false;
    bool detail = false;
    while (cts_next_nal(f, &p, &nal, &len)) {
        if (len > NAL_MAX || len < 4) continue;
        int type = nal[3] & 0x1F;
        memcpy(s_nalbuf, nal, len);
        GSPGPU_FlushDataCache(s_nalbuf, len);
        MVDSTD_ProcessNALUnitOut nout;
        memset(&nout, 0, sizeof nout);
        // The decoder service reads the NAL through its own view of memory,
        // which only has the New 3DS linear mapping (0x30000000). Our heap may
        // sit at the old address (0x14000000, from the kernel version in the
        // .cia), and handing that over crashes the service ("mvd" data abort).
        Result r = mvdstdProcessVideoFrame(osConvertOldLINEARMemToNew(s_nalbuf), len, 0, &nout);
        P.st.mvd_status = (unsigned)r;
        if (!MVD_CHECKNALUPROC_SUCCESS(r)) {
            if (P.st.mvd_errors++ < 20) log_printf("player: NAL type %d: 0x%08lX", type, (unsigned long)r);
            continue;
        }
        if ((type == 1 || type == 5) && r != MVD_STATUS_PARAMSET) {
            Result rr = mvd_render(out);
            if (rr == MVD_STATUS_OK) {
                rendered = true;
            } else {
                P.st.mvd_status = (unsigned)rr;
                if (P.st.mvd_errors++ < 20) log_printf("player: render 0x%08lX", (unsigned long)rr);
            }
        }
    }
    (void)detail;
    return rendered;
}

// Without the hardware decoder (emulators): a test card that moves with the
// timestamps, so the rest of the player can still be checked. White marks the
// top-left corner, red the top-right (orientation and colour order).
static void test_card(const CtsVideoFrame* f, Frame* out, int vw, int vh) {
    u16* px = out->buf;
    int bar = (int)((f->pts_ms / 10) % (vw > 0 ? vw : 400));
    for (int y = 0; y < FRAME_H; y++) {
        u16* row = px + y * FRAME_W;
        for (int x = 0; x < FRAME_W; x++) {
            u16 c = (u16)(((y * 31 / FRAME_H) << 11) | ((x * 20 / FRAME_W) << 5) | 6);
            if (x >= vw || y >= vh) c = 0;
            else if (x < 24 && y < 24) c = 0xFFFF;
            else if (x >= vw - 24 && y < 24) c = 0xF800;
            else if (x >= bar && x < bar + 6) c = 0x07E0;
            row[x] = c;
        }
    }
    GSPGPU_FlushDataCache(px, FRAME_BYTES);
}

static void video_thread(void* arg) {
    (void)arg;
    bool tried = false;
    while (!P.quit) {
        if (P.park) {
            // The decoder is handed back before the HOME menu (or sleep) takes over, not left open
            // mid-stream; it starts again afterwards, from a keyframe (see player_before_sleep).
            if (s_mvd) {
                mvdstdExit();
                s_mvd = false;
                tried = false;
            }
            P.parked = true;
            svcSleepThread(10 * 1000 * 1000);
            continue;
        }
        P.parked = false;
        if (P.mvd_reset) {  // woke from sleep: the hardware decoder may have lost its state
            if (s_mvd) mvdstdExit();
            s_mvd = false;
            tried = false;
            P.mvd_reset = false;
        }
        LightLock_Lock(&P.mx);
        bool active = P.state >= PL_BUFFERING && P.state <= PL_PAUSED;
        Seg* s = NULL;
        for (int k = 0; k < P.seg_count && active; k++) {
            if (!seg_at(k)->vdone) {
                s = seg_at(k);
                break;
            }
        }
        int fi = -1;
        for (int i = 0; i < NFRAMES && s; i++) {
            if (P.frames[i].st == F_FREE) {
                fi = i;
                break;
            }
        }
        if (!s || fi < 0) {
            LightLock_Unlock(&P.mx);
            svcSleepThread(3 * 1000 * 1000);
            continue;
        }
        CtsVideoFrame f;
        if (s->vcur.index == 0 && s->cts.fps_den > 0 && s->cts.nvideo > 0) {  // it may come in another step
            P.info.fps = s->cts.fps_num / s->cts.fps_den;
            snprintf(P.info.step, sizeof P.info.step, "%s", s->step >= 0 ? STEP_NAME[s->step] : P.info.quality);
        }
        if (!cts_next_video(&s->cts, &s->vcur, &f)) {
            s->vdone = true;
            segs_trim();
            LightLock_Unlock(&P.mx);
            continue;
        }
        // Copy the frame out: a seek may free the segment while we decode.
        size_t n = (size_t)(f.end - f.nals);
        if (n > NAL_MAX) n = NAL_MAX;
        memcpy(s_vcopy, f.nals, n);
        f.nals = s_vcopy;
        f.end = s_vcopy + n;
        unsigned gen = P.dgen;
        int vw = P.info.vis_w, vh = P.info.vis_h;
        P.frames[fi].st = F_DECODING;
        LightLock_Unlock(&P.mx);

        if (!tried && g_hw_video) {
            tried = true;
            s_mvd = mvd_start();
        }
        u64 t0 = svcGetSystemTick();
        bool ok = true;
        if (s_mvd) ok = mvd_decode(&f, &P.frames[fi]);
        else test_card(&f, &P.frames[fi], vw, vh);
        float ms = (float)((svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC);

        LightLock_Lock(&P.mx);
        Frame* fr = &P.frames[fi];
        int frame_ms = P.info.fps > 0 ? 1000 / P.info.fps : 33;
        if (gen == P.dgen && ok && f.pts_ms + frame_ms <= P.audio_start) {
            fr->st = F_FREE;  // before the point we seeked to: needed to decode what follows, not shown
        } else if (gen == P.dgen && ok) {
            fr->pts = f.pts_ms;
            fr->gen = gen;
            fr->st = F_READY;
            P.st.decoded++;
            P.st.decode_ms = P.st.decode_ms * 0.9f + ms * 0.1f;
            if (ms > P.st.decode_ms_max) P.st.decode_ms_max = ms;
        } else {
            fr->st = F_FREE;
        }
        LightLock_Unlock(&P.mx);
    }
    if (s_mvd) mvdstdExit();
    s_mvd = false;
}

// ---- audio thread ---------------------------------------------------------------------------

static void audio_thread(void* arg) {
    (void)arg;
    int err = 0;
    mpg123_handle* mh = mpg123_new(NULL, &err);
    if (!mh) {
        log_printf("player: mpg123_new failed (%d)", err);
        return;
    }
    mpg123_param(mh, MPG123_ADD_FLAGS, MPG123_QUIET, 0);
    mpg123_format_none(mh);
    mpg123_format(mh, 32000, MPG123_STEREO, MPG123_ENC_SIGNED_16);
    mpg123_open_feed(mh);

    static s16 dec[1152 * 2 * 4];
    static u8 mp3[2048];
    int dec_len = 0, dec_off = 0;  // decoded stereo samples waiting
    double dec_pts = 0;            // media ms of dec[dec_off]
    double expect_pts = -1e9;      // where the next MP3 frame should start
    double heard_to = -1e9;        // another step's sound begins a little before this: skip to here
    int from_run = -1, run = -1;   // the conversion the sound so far came from, and this frame's
    int fill = 0;                  // samples in the wave being filled
    double fill_pts = 0;
    unsigned gen = ~0u;
    double applied_rate = 0;
    bool eof_flushed = false;

    while (!P.quit) {
        if (P.park) {  // HOME menu or sleep: no DSP calls while it's handed over
            P.audio_parked = true;
            svcSleepThread(10 * 1000 * 1000);
            continue;
        }
        P.audio_parked = false;
        LightLock_Lock(&P.mx);
        if (gen != P.dgen) {
            gen = P.dgen;
            ndspChnWaveBufClear(AUDIO_CH);
            P.qhead = P.qcount = 0;
            dec_len = dec_off = fill = 0;
            expect_pts = heard_to = -1e9;
            from_run = -1;
            eof_flushed = false;
            mpg123_close(mh);
            mpg123_open_feed(mh);
        }
        while (P.qcount > 0 && P.waves[P.qhead].wb.status == NDSP_WBUF_DONE) {
            P.qhead = (P.qhead + 1) % NWAVE;
            P.qcount--;
        }
        bool active = P.audio_on && P.state >= PL_BUFFERING && P.state <= PL_PAUSED;
        bool valid;
        double queued = 0;
        audio_ms_locked(&valid, &queued);
        P.st.audio_queued_ms = (float)queued;
        double rate = P.audio_rate;
        LightLock_Unlock(&P.mx);

        if (fabs(rate - applied_rate) > 0.25 && rate > 1000) {
            ndspChnSetRate(AUDIO_CH, (float)rate);
            applied_rate = rate;
        }
        if (!active || P.qcount >= NWAVE - 1 || queued >= AUDIO_TARGET_MS) {
            svcSleepThread(6 * 1000 * 1000);
            continue;
        }

        // Fill one wave buffer.
        Wave* w = &P.waves[(P.qhead + P.qcount) % NWAVE];
        bool starved = false;
        while (fill < WAVE_SAMPLES) {
            if (dec_off < dec_len) {
                int take = dec_len - dec_off;
                if (take > WAVE_SAMPLES - fill) take = WAVE_SAMPLES - fill;
                if (fill == 0) fill_pts = dec_pts;
                memcpy(w->pcm + fill * 2, dec + dec_off * 2, (size_t)take * 4);
                fill += take;
                dec_off += take;
                dec_pts += take * 1000.0 / 32000.0;
                continue;
            }
            // Next MP3 frame, copied out under the lock.
            LightLock_Lock(&P.mx);
            if (gen != P.dgen) {
                LightLock_Unlock(&P.mx);
                starved = true;
                break;
            }
            Seg* s = NULL;
            for (int k = 0; k < P.seg_count; k++) {
                if (!seg_at(k)->adone) {
                    s = seg_at(k);
                    break;
                }
            }
            CtsAudioFrame a;
            bool got = false;
            if (s) {
                if (cts_next_audio(&s->cts, &s->acur, &a)) {
                    if (a.len <= sizeof mp3) {
                        memcpy(mp3, a.data, a.len);
                        run = (s->step + 1) * 4096 + (int)(s->cts.epoch & 4095);
                        got = true;
                    }
                } else {
                    s->adone = true;  // end of the segment (or a damaged record: skip the rest)
                    segs_trim();
                }
            }
            bool eof = P.eof && !s;
            int32_t start = P.audio_start;
            LightLock_Unlock(&P.mx);
            if (!got) {
                if (s) continue;  // finished a segment, try the next
                starved = true;
                if (eof && fill > 0 && !eof_flushed) {
                    memset(w->pcm + fill * 2, 0, (size_t)(WAVE_SAMPLES - fill) * 4);
                    fill = WAVE_SAMPLES;
                    eof_flushed = true;
                }
                break;
            }
            if (a.pts_ms + 36 <= start) continue;  // before the start point (seek)
            if (fabs(a.pts_ms - expect_pts) > 100) {
                // A new ffmpeg run (seek) or a gap: restart the decoder here.
                mpg123_close(mh);
                mpg123_open_feed(mh);
                dec_pts = a.pts_ms;
                dec_len = dec_off = 0;
                heard_to = -1e9;
            } else if (run != from_run && fabs(a.pts_ms - expect_pts) > 2) {
                // Another conversion of the same sound (the quality changed): its frames sit a little
                // differently and begin a little earlier. Decoded afresh, and heard from where we are.
                mpg123_close(mh);
                mpg123_open_feed(mh);
                heard_to = dec_pts;
                dec_pts = a.pts_ms;
                dec_len = dec_off = 0;
            }
            from_run = run;
            expect_pts = a.pts_ms + 1152 * 1000.0 / 32000.0;
            size_t total = 0, got_b = 0;
            int rc = mpg123_decode(mh, mp3, a.len, (unsigned char*)dec, sizeof dec, &got_b);
            total += got_b;
            while ((rc == MPG123_NEW_FORMAT || rc == MPG123_OK) && total < sizeof dec) {
                rc = mpg123_decode(mh, NULL, 0, (unsigned char*)dec + total, sizeof dec - total, &got_b);
                total += got_b;
                if (got_b == 0 && rc != MPG123_NEW_FORMAT) break;
            }
            dec_len = (int)(total / 4);
            dec_off = 0;
            double from = start > heard_to ? start : heard_to;
            if (dec_len > 0 && dec_pts < from) {
                int skip = (int)((from - dec_pts) * 32.0);
                if (skip > dec_len) skip = dec_len;
                dec_off = skip;
                dec_pts += skip / 32.0;
            }
        }
        if (fill < WAVE_SAMPLES) {
            if (starved) svcSleepThread(5 * 1000 * 1000);
            continue;
        }
        w->wb.data_vaddr = w->pcm;
        w->wb.nsamples = WAVE_SAMPLES;
        w->wb.looping = false;
        if (w->gen == gen && (w->wb.status == NDSP_WBUF_QUEUED || w->wb.status == NDSP_WBUF_PLAYING)) {
            // Still in the channel's list: adding it again would loop the DSP's list forever.
            fill = 0;
            svcSleepThread(2 * 1000 * 1000);
            continue;
        }
        w->wb.status = NDSP_WBUF_FREE;
        w->pts = (int32_t)fill_pts;
        DSP_FlushDataCache(w->pcm, WAVE_SAMPLES * 4);
        LightLock_Lock(&P.mx);
        if (gen == P.dgen) {
            w->gen = gen;
            ndspChnWaveBufAdd(AUDIO_CH, &w->wb);
            P.qcount++;
        }
        LightLock_Unlock(&P.mx);
        fill = 0;
    }
    mpg123_delete(mh);
}

// ---- public: lifecycle ----------------------------------------------------------------------

// ---- Playback+: getting a video ready before Play -------------------------------------------------
// When a list rests on a video, a thread of its own asks the server for it (prepare=1: nothing is
// counted as watched yet) and downloads its first segment. Play then starts from memory, and the
// loader tells the server it really began (/play/{session}/start).

#define PREP_TTL_S 100.0  // older than this, the server may have moved on: ask again
enum { PREP_IDLE, PREP_WANTED, PREP_ASKING, PREP_FETCHING, PREP_READY };
static struct {
    LightLock mx;
    Thread thread;
    int state;
    bool awaited;     // Play has been pressed and waits for it
    unsigned ticket;  // changes whenever the slot is given up: a late answer for an old ticket is stopped
    char id[16], quality[16], lang[16], next[16];
    int sb;
    int step;  // the quality its first segment comes in
    char sid[24];
    char* json;
    size_t json_len;
    void* seg;
    size_t seg_len;
    int seg_n;
    float seg_ms;
    u64 at;            // when the answer arrived
    char drop[4][24];  // got ready but never played: stopped on the server
    int ndrop;
} PR;

static void prep_drop_locked(const char* sid) {
    if (sid[0] && PR.ndrop < 4) snprintf(PR.drop[PR.ndrop++], sizeof PR.drop[0], "%s", sid);
}

static void prep_clear_locked(void) {
    if (PR.state >= PREP_FETCHING) prep_drop_locked(PR.sid);
    free(PR.json);
    free(PR.seg);
    PR.json = NULL;
    PR.seg = NULL;
    PR.json_len = PR.seg_len = 0;
    PR.awaited = false;
    PR.state = PREP_IDLE;
    PR.id[0] = PR.sid[0] = 0;
    PR.at = 0;
    PR.ticket++;
}

static void prep_stop(NetCtx* net, const char* sid) {
    char path[64];
    snprintf(path, sizeof path, "/play/%s/stop", sid);
    HttpResp r;
    net_post(net, path, "text/plain", "", 0, &r, 4000);
    http_resp_free(&r);
}

// Still wanted? Once Play waits for it, only if it's nearly there: on a slow connection the player has a smaller one
// sooner than the rest of this one.
static bool prep_wanted(const NetPiece* p, void* user) {
    if (*(unsigned*)user != PR.ticket) return false;
    if (!PR.awaited || PR.step <= 0 || !p->first || p->size == 0) return true;
    float ms = (float)((svcGetSystemTick() - p->first) / CPU_TICKS_PER_MSEC);
    if (ms < 300 || p->len <= p->from) return true;
    float kbps = (float)(p->len - p->from) * 8.0f / ms;
    if ((float)(p->size - p->len) * 8.0f / kbps < 2500.0f) return true;
    learn_kbps(kbps);
    return false;
}

static void prep_thread(void* arg) {
    (void)arg;
    NetCtx* net = net_ctx_new();
    while (!P.quit) {
        char drop[4][24];
        LightLock_Lock(&PR.mx);
        if (PR.state >= PREP_FETCHING && (svcGetSystemTick() - PR.at) / (double)SYSCLOCK_ARM11 > PREP_TTL_S)
            prep_clear_locked();
        int ndrop = PR.ndrop;
        memcpy(drop, PR.drop, sizeof drop);
        PR.ndrop = 0;
        bool go = PR.state == PREP_WANTED;
        unsigned ticket = PR.ticket;
        char id[16], quality[16], lang[16], next[16];
        snprintf(id, sizeof id, "%s", PR.id);
        snprintf(next, sizeof next, "%s", PR.next);
        snprintf(quality, sizeof quality, "%s", PR.quality);
        snprintf(lang, sizeof lang, "%s", PR.lang);
        int sb = PR.sb;
        if (go) PR.state = PREP_ASKING;
        LightLock_Unlock(&PR.mx);
        for (int i = 0; i < ndrop; i++) prep_stop(net, drop[i]);
        if (!go) {
            svcSleepThread(50 * 1000 * 1000);
            continue;
        }
        // 1. The server's answer (it also starts converting).
        char path[192];
        Steps steps;
        steps_for(&steps, quality);
        int step = may_step() && step_index(quality) >= 0 ? steps.cur : -1;
        snprintf(path, sizeof path, "/play/%s?quality=%s&t=-1&lang=%s&sb=%d&prepare=1&first=%s&next=%s", id, quality, lang, sb,
                 step >= 0 ? STEP_NAME[step] : "", next);
        HttpResp r;
        bool ok = net_post(net, path, "application/json", "", 0, &r, 30000);
        cJSON* root = ok ? cJSON_ParseWithLength(r.data, r.len) : NULL;
        char sid[24] = "";
        int seg_n = 0;
        if (root) {
            copy_str(sid, sizeof sid, root, "session");
            seg_n = (int)(num(root, "resume") / 4.0);
            if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, "steps")) <= 1) step = -1;
        }
        cJSON_Delete(root);
        bool keep = false;
        LightLock_Lock(&PR.mx);
        if (ticket == PR.ticket && PR.state == PREP_ASKING) {
            if (sid[0]) {
                PR.json = r.data;
                PR.json_len = r.len;
                r.data = NULL;
                snprintf(PR.sid, sizeof PR.sid, "%s", sid);
                PR.seg_n = seg_n;
                PR.step = step;
                PR.at = svcGetSystemTick();
                PR.state = PREP_FETCHING;
                keep = true;
            } else {
                PR.state = PREP_IDLE;  // couldn't: Play asks the usual way (and shows why)
                PR.id[0] = 0;
            }
        }
        LightLock_Unlock(&PR.mx);
        http_resp_free(&r);
        if (!keep) {
            if (sid[0]) prep_stop(net, sid);  // given up meanwhile
            continue;
        }
        // 2. Its first segment (the server may still be making it: a few tries).
        snprintf(path, sizeof path, "/stream/%s/%d?q=%s", sid, seg_n, step >= 0 ? STEP_NAME[step] : "");
        NetPiece piece;
        memset(&piece, 0, sizeof piece);
        for (int attempt = 0; attempt < 6 && !P.quit; attempt++) {
            bool got = net_get_piece(net, path, &piece, FIRST_BYTE_MS, prep_wanted, &ticket);
            if (got || piece.given_up || (piece.status >= 400 && piece.status != 503)) break;
            svcSleepThread(400 * 1000 * 1000);
        }
        bool whole = piece.data && piece.len > 0 && piece.len == piece.size;
        if (whole) {
            float was = known_kbps(), kbps = (float)piece.len * 8.0f / fmaxf(piece.ms, 10.0f);
            learn_kbps(was > 0 ? was * 0.5f + kbps * 0.5f : kbps);
        }
        LightLock_Lock(&PR.mx);
        if (ticket == PR.ticket && PR.state == PREP_FETCHING) {
            if (whole) {
                PR.seg = piece.data;
                PR.seg_len = piece.len;
                PR.seg_ms = piece.ms;
                piece.data = NULL;
            }
            PR.state = PREP_READY;  // without the segment too: the answer alone saves time
            log_printf("play: %s (%s) ready ahead of Play%s", id, step >= 0 ? STEP_NAME[step] : quality, whole ? "" : ", without its first segment");
        }
        LightLock_Unlock(&PR.mx);
        net_piece_free(&piece);
    }
    net_ctx_free(net);
}

bool player_prepare(const char* video_id, const char* quality, const char* next) {
    if (!g_config.playback_plus || !video_id || !video_id[0] || !quality || !PR.thread) return false;
    // Not while a video still needs the connection (it would compete for it).
    PlayerState st = P.state;
    if (st != PL_IDLE && st != PL_ENDED && st != PL_ERROR && !P.eof) return false;
    const char* lang = config_audio_lang();
    int sb = g_config.sb_mode != SB_OFF ? 1 : 0;
    LightLock_Lock(&PR.mx);
    bool same = PR.state != PREP_IDLE && strcmp(PR.id, video_id) == 0 && strcmp(PR.quality, quality) == 0 &&
                strcmp(PR.lang, lang) == 0 && PR.sb == sb;
    if (!same) {
        prep_clear_locked();
        snprintf(PR.id, sizeof PR.id, "%s", video_id);
        snprintf(PR.quality, sizeof PR.quality, "%s", quality);
        snprintf(PR.lang, sizeof PR.lang, "%s", lang);
        PR.sb = sb;
        snprintf(PR.next, sizeof PR.next, "%s", next ? next : "");
        PR.state = PREP_WANTED;
    }
    LightLock_Unlock(&PR.mx);
    return true;
}

// Play pressed: the copy got ready for this video and quality, if there is one (it becomes the
// player's: PREP_TAKE_GOT). PREP_TAKE_WAIT: it's still being asked for. Anything else got ready is
// given up (PREP_TAKE_NONE), so its session doesn't linger on the server.
static int prep_take(const char* id, const char* quality, char** json, size_t* json_len, void** seg, size_t* seg_len,
                     int* seg_n, int* step, float* seg_ms) {
    if (!PR.thread) return PREP_TAKE_NONE;
    const char* lang = config_audio_lang();
    int sb = g_config.sb_mode != SB_OFF ? 1 : 0;
    LightLock_Lock(&PR.mx);
    bool same = strcmp(PR.id, id) == 0 && strcmp(PR.quality, quality) == 0 && strcmp(PR.lang, lang) == 0 && PR.sb == sb;
    bool match = same && PR.state == PREP_READY && PR.json;
    if (same && PR.state != PREP_IDLE && PR.state != PREP_READY) {  // (asking twice would only slow it down)
        PR.awaited = true;
        LightLock_Unlock(&PR.mx);
        return PREP_TAKE_WAIT;
    }
    if (match) {
        *json = PR.json;
        *json_len = PR.json_len;
        *seg = PR.seg;
        *seg_len = PR.seg_len;
        *seg_n = PR.seg_n;
        *step = PR.step;
        *seg_ms = PR.seg_ms;
        PR.json = NULL;
        PR.seg = NULL;
        PR.awaited = false;
        PR.state = PREP_IDLE;  // the session is the player's now: not dropped
        PR.id[0] = PR.sid[0] = 0;
        PR.ticket++;
    } else if (PR.state != PREP_IDLE) {
        prep_clear_locked();
    }
    LightLock_Unlock(&PR.mx);
    return match ? PREP_TAKE_GOT : PREP_TAKE_NONE;
}

bool player_init(void) {
    LightLock_Init(&P.mx);
    P.shown = P.pending = -1;
    for (int i = 0; i < NFRAMES; i++) {
        P.frames[i].buf = linearAlloc(FRAME_BYTES);
        if (!P.frames[i].buf) {
            log_printf("player: out of linear memory for frames");
            return false;
        }
        memset(P.frames[i].buf, 0, FRAME_BYTES);
    }
    for (int i = 0; i < NWAVE; i++) {
        P.waves[i].pcm = linearAlloc(WAVE_SAMPLES * 4);
        if (!P.waves[i].pcm) return false;
    }
    s_nalbuf = linearAlloc(NAL_MAX);
    s_vcopy = malloc(NAL_MAX);
    s_tex_ok = C3D_TexInitVRAM(&s_tex, FRAME_W, FRAME_H, GPU_RGB565) || C3D_TexInit(&s_tex, FRAME_W, FRAME_H, GPU_RGB565);
    if (s_tex_ok) C3D_TexSetFilter(&s_tex, GPU_LINEAR, GPU_LINEAR);
    mpg123_init();
    P.audio_on = sfx_dsp_ready();
    if (P.audio_on) {
        ndspChnReset(AUDIO_CH);
        ndspChnSetInterp(AUDIO_CH, NDSP_INTERP_POLYPHASE);
        ndspChnSetFormat(AUDIO_CH, NDSP_FORMAT_STEREO_PCM16);
        float mix[12] = {1.0f, 1.0f};
        ndspChnSetMix(AUDIO_CH, mix);
        avsync_init(&P.sync, 32000);
        P.audio_rate = P.sync.nominal;
        ndspChnSetRate(AUDIO_CH, (float)P.audio_rate);
    }
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    // Audio above the UI (never starve the DSP), video right below it on core 2.
    P.audio = threadCreate(audio_thread, NULL, 64 * 1024, prio - 2, 1, false);
    if (!P.audio) P.audio = threadCreate(audio_thread, NULL, 64 * 1024, prio - 2, -2, false);
    P.video = threadCreate(video_thread, NULL, 32 * 1024, prio - 1, 2, false);
    if (!P.video) P.video = threadCreate(video_thread, NULL, 32 * 1024, prio - 1, -2, false);
    P.loader = threadCreate(loader_thread, NULL, 64 * 1024, prio + 1, 2, false);
    if (!P.loader) P.loader = threadCreate(loader_thread, NULL, 64 * 1024, prio + 1, -2, false);
    LightLock_Init(&PR.mx);
    PR.thread = threadCreate(prep_thread, NULL, 32 * 1024, prio + 2, 2, false);
    if (!PR.thread) PR.thread = threadCreate(prep_thread, NULL, 32 * 1024, prio + 2, -2, false);
    log_printf("player: threads audio=%d video=%d loader=%d, hw video %d, audio %d", P.audio != NULL,
               P.video != NULL, P.loader != NULL, g_hw_video, P.audio_on);
    return P.audio && P.video && P.loader && s_tex_ok && s_nalbuf && s_vcopy;
}

void player_exit(void) {
    player_close();
    P.quit = true;
    Thread ts[4] = {P.loader, P.video, P.audio, PR.thread};
    for (int i = 0; i < 4; i++) {
        if (!ts[i]) continue;
        // One still stuck in a network call is left alone: freeing a running thread would crash.
        if (R_SUCCEEDED(threadJoin(ts[i], 3ULL * 1000 * 1000 * 1000))) threadFree(ts[i]);
    }
    PR.thread = NULL;
    free(PR.json);
    free(PR.seg);
    free(P.prep_json);
    free(P.prep_seg);
    if (P.audio_on) ndspChnWaveBufClear(AUDIO_CH);
    LightLock_Lock(&P.mx);
    segs_flush();
    LightLock_Unlock(&P.mx);
    for (int i = 0; i < NFRAMES; i++) linearFree(P.frames[i].buf);
    for (int i = 0; i < NWAVE; i++) linearFree(P.waves[i].pcm);
    linearFree(s_nalbuf);
    free(s_vcopy);
    if (s_tex_ok) C3D_TexDelete(&s_tex);
    mpg123_exit();
}

static void reset_playback_locked(void) {
    P.gen++;
    P.dgen++;
    segs_flush();
    frames_flush();
    P.eof = false;
    P.rebuffer = false;
    P.wait_from = 0;
    P.clock = false;
    P.qhead = P.qcount = 0;
    if (P.audio_on) ndspChnSetPaused(AUDIO_CH, true);
}

static void leave_local(void) {  // UI thread: a download being left keeps its place
    if (!P.local || !P.info.id[0]) return;
    double ms = P.clock ? P.media_now : P.resume_media;
    float pos = (float)(ms / 1000.0);
    if (P.info.duration > 0 && pos > P.info.duration - 10) pos = 0;  // finished: from the start next time
    offline_save_position(P.info.id, P.info.quality, pos);
}

static void open_any(const char* video_id, const char* title, const char* channel, const char* quality, float start_s,
                     const char* local_dir, char* local_json, size_t local_len);

void player_open(const char* video_id, const char* title, const char* channel, const char* quality, float start_s) {
    open_any(video_id, title, channel, quality, start_s, NULL, NULL, 0);
}

bool player_open_offline(const char* dir, const char* video_id, const char* title, const char* channel,
                         const char* quality) {
    char path[128];
    snprintf(path, sizeof path, "%s/info.json", dir);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* json = n > 0 && n < 256 * 1024 ? malloc((size_t)n + 1) : NULL;
    bool ok = json && fread(json, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!ok) {
        free(json);
        return false;
    }
    json[n] = 0;
    float at = offline_position(video_id, quality);
    open_any(video_id, title, channel, quality, at > 0 ? at : -1, dir, json, (size_t)n);
    return true;
}

static void open_any(const char* video_id, const char* title, const char* channel, const char* quality, float start_s,
                     const char* local_dir, char* local_json, size_t local_len) {
    crumb("play: open %s (%s)%s", video_id, quality ? quality : "std", local_dir ? " from the card" : "");
    leave_local();
    s_t_open = svcGetSystemTick();
    s_t_answer = s_t_segment = 0;
    s_timing_logged = false;
    char* pj = NULL;
    void* ps = NULL;
    size_t pjl = 0, psl = 0;
    int psn = 0, pst = -1;
    float pms = 0;
    int took = local_dir ? PREP_TAKE_NONE : prep_take(video_id, quality ? quality : "std", &pj, &pjl, &ps, &psl, &psn, &pst, &pms);
    if (local_dir) {  // a download: its info.json stands in for the server's answer
        pj = local_json;
        pjl = local_len;
    }
    if (took == PREP_TAKE_GOT && start_s >= 0) {  // asked to start somewhere else: its first segment is no use
        free(ps);
        ps = NULL;
    }
    LightLock_Lock(&P.mx);
    free(P.prep_json);  // an earlier open's, never picked up
    free(P.prep_seg);
    P.prep_json = pj;
    P.prep_json_len = pjl;
    P.prep_seg = ps;
    P.prep_seg_len = psl;
    P.prep_seg_n = psn;
    P.prep_step = pst;
    P.prep_seg_ms = pms;
    P.prep_wait = took == PREP_TAKE_WAIT;
    P.local = local_dir != NULL;
    snprintf(P.local_dir, sizeof P.local_dir, "%s", local_dir ? local_dir : "");
    if (P.sid[0]) {
        P.stop_pending = true;
        snprintf(P.stop_sid, sizeof P.stop_sid, "%s", P.sid);
        P.stop_pos = (float)(P.media_now / 1000.0);
    }
    reset_playback_locked();
    // A new video starts clean: the last video's picture isn't drawn again or counted as shown.
    if (P.shown >= 0) {
        P.frames[P.shown].st = F_RELEASING;
        P.frames[P.shown].release_at = P.draws + 2;
    }
    P.shown = P.pending = -1;
    memset(&P.info, 0, sizeof P.info);
    snprintf(P.info.id, sizeof P.info.id, "%s", video_id);
    snprintf(P.info.title, sizeof P.info.title, "%s", title ? title : "");
    snprintf(P.info.channel, sizeof P.info.channel, "%s", channel ? channel : "");
    snprintf(P.open_id, sizeof P.open_id, "%s", video_id);
    snprintf(P.quality, sizeof P.quality, "%s", quality ? quality : "std");
    steps_for(&P.steps, P.quality);
    P.has_steps = false;
    P.open_t = start_s;
    P.open_pending = true;
    P.switch_pending = false;
    P.switching = false;
    P.sid[0] = 0;
    P.error[0] = 0;
    P.state = PL_OPENING;
    P.media_now = 0;
    memset(&P.st, 0, sizeof P.st);
    s_picture = false;
    LightLock_Unlock(&P.mx);
}

void player_switch_quality(const char* quality) {
    if (P.local) return;  // a download comes in the quality it was saved in
    LightLock_Lock(&P.mx);
    if ((!P.sid[0] && !P.open_pending) || !P.info.ready || P.state == PL_ERROR) {
        LightLock_Unlock(&P.mx);
        return;
    }
    double pos = P.clock ? P.media_now : P.resume_media;
    if (P.state == PL_ENDED) pos = 0;
    if (P.sid[0]) {
        P.stop_pending = true;
        snprintf(P.stop_sid, sizeof P.stop_sid, "%s", P.sid);
        P.stop_pos = (float)(pos / 1000.0);
    }
    reset_playback_locked();  // the shown frame and the picture stay
    snprintf(P.quality, sizeof P.quality, "%s", quality);
    steps_for(&P.steps, P.quality);
    P.open_t = (float)(pos / 1000.0);
    P.open_pending = true;
    P.switch_pending = true;
    P.switching = true;
    P.sid[0] = 0;
    P.resume_media = pos;
    P.media_now = pos;
    P.state = PL_BUFFERING;
    LightLock_Unlock(&P.mx);
}

bool player_switching(void) { return P.switching; }

void player_close(void) {
    leave_local();
    LightLock_Lock(&P.mx);
    if (P.sid[0]) {
        P.stop_pending = true;
        snprintf(P.stop_sid, sizeof P.stop_sid, "%s", P.sid);
        P.stop_pos = (float)((P.clock ? P.media_now : P.resume_media) / 1000.0);
    }
    reset_playback_locked();
    P.sid[0] = 0;
    P.open_pending = false;
    P.state = PL_IDLE;
    LightLock_Unlock(&P.mx);
}

void player_set_paused(bool paused) {
    LightLock_Lock(&P.mx);
    if (paused && (P.state == PL_PLAYING || P.state == PL_BUFFERING)) {
        P.resume_media = P.clock ? P.media_now : P.resume_media;
        P.clock = false;
        P.state = PL_PAUSED;
        if (P.audio_on) ndspChnSetPaused(AUDIO_CH, true);
    } else if (!paused && P.state == PL_PAUSED && P.reseek) {
        P.reseek = false;
        float t = (float)(P.resume_media / 1000.0);
        LightLock_Unlock(&P.mx);
        player_seek(t);  // after sleep: from the keyframe before this point, with a fresh decoder
        return;
    } else if (!paused && P.state == PL_PAUSED) {
        P.state = PL_BUFFERING;  // starts again as soon as enough is ready (usually at once)
    } else if (!paused && P.state == PL_ENDED) {
        LightLock_Unlock(&P.mx);
        player_seek(0);
        return;
    }
    LightLock_Unlock(&P.mx);
}

// Paused or finished: play (a finished video starts again from the beginning).
void player_before_sleep(void) {
    player_set_paused(true);
    LightLock_Lock(&P.mx);
    if (!P.info.audio_only && P.state == PL_PAUSED) P.reseek = true;
    P.mvd_reset = true;
    LightLock_Unlock(&P.mx);
}

void player_toggle_pause(void) {
    PlayerState s = player_state();
    player_set_paused(!(s == PL_PAUSED || s == PL_ENDED));
}

void player_seek(float t) {
    LightLock_Lock(&P.mx);
    bool opened = P.sid[0] || (P.local && P.info.ready && !P.open_pending);  // a download has no session with the PC
    if (!opened || P.state == PL_ERROR) {
        LightLock_Unlock(&P.mx);
        return;
    }
    if (t < 0) t = 0;
    if (P.info.duration > 0 && t > P.info.duration - 1) t = P.info.duration - 1;
    // Already loaded (ahead, or just played with Playback+)? Then start again from there at once:
    // keep what's loaded, restart only the decoders. Otherwise ask the server from that point.
    int want_seg = (int)(t / 4.0f), at = -1;
    for (int k = 0; k < P.seg_count; k++)
        if ((int)seg_at(k)->cts.segment == want_seg) at = k;
    if (at >= 0) {
        P.dgen++;
        for (int k = 0; k < at; k++) seg_free(seg_at(k));
        P.seg_head = (P.seg_head + at) % NSEG;
        P.seg_count -= at;
        for (int k = 0; k < P.seg_count; k++) {
            Seg* g = seg_at(k);
            cts_cursor_video(&g->cts, &g->vcur);
            cts_cursor_audio(&g->cts, &g->acur);
            g->vdone = g->adone = false;
        }
        frames_flush();
        P.clock = false;
        P.qhead = P.qcount = 0;
        if (P.audio_on) ndspChnSetPaused(AUDIO_CH, true);
        P.start_seg = want_seg;
        P.audio_start = (int32_t)(t * 1000.0f);
        P.resume_media = P.audio_start;
        P.media_now = P.audio_start;
        P.state = PL_BUFFERING;
        LightLock_Unlock(&P.mx);
        return;
    }
    reset_playback_locked();
    P.start_seg = P.next_seg = (int)(t / 4.0f);
    P.audio_start = (int32_t)(t * 1000.0f);
    P.resume_media = P.audio_start;
    P.media_now = P.audio_start;
    P.loaded_until = P.start_seg * 4000;
    P.state = PL_BUFFERING;
    LightLock_Unlock(&P.mx);
}

// ---- public: per frame ----------------------------------------------------------------------

// Loading (caller holds P.mx): is there enough ahead to play without running out again at once?
static bool enough_ahead(void) {
    u64 now = svcGetSystemTick();
    if (!P.wait_from) P.wait_from = now;
    double waited = (double)(now - P.wait_from) / SYSCLOCK_ARM11, loaded = P.loaded_until - P.resume_media;
    if (P.local || P.eof || P.seg_count >= seg_cap()) return true;
    if (loaded >= 4000 && waited > WAIT_MOST_S) return true;
    if (P.info.audio_only) return !P.rebuffer || loaded >= 8000;  // sound is light: only after it ran out
    return loaded >= steps_start_ms(&P.steps, P.rebuffer, (g_config.playback_plus ? AHEAD_PLUS_MS : AHEAD_MS) - 8000.0f);
}

static void ran_out(void) {
    P.st.stalls++;
    P.steps.stalls++;
    P.rebuffer = true;
    P.wait_from = 0;
}

// Audio only (caller holds P.mx): starts once enough sound is queued; the clock is moved to the
// sound every few frames instead of the sound's rate to the screen; ends when the sound runs out.
static void audio_only_update(void) {
    bool valid;
    double aq = 0;
    double a = audio_ms_locked(&valid, &aq);
    bool adone_all = P.eof;
    for (int k = 0; k < P.seg_count; k++) adone_all = adone_all && seg_at(k)->adone;
    if (P.state == PL_BUFFERING) {
        bool enough = P.audio_on ? (aq >= START_AUDIO_ONLY_MS || (adone_all && valid)) : (P.seg_count > 0 || P.eof);
        if (P.audio_on && adone_all && !valid && P.st.shown > 0) {
            P.state = PL_ENDED;
        } else if (enough && enough_ahead()) {
            P.rebuffer = false;
            P.wait_from = 0;
            P.clock = true;
            P.t0 = svcGetSystemTick();
            P.media0 = P.resume_media;
            P.media_now = P.media0;
            P.servo_tick = 0;
            if (P.audio_on) ndspChnSetPaused(AUDIO_CH, false);
            P.state = PL_PLAYING;
            P.switching = false;
            P.st.shown = 1;  // "started": an end can only follow a start
        }
        return;
    }
    if (P.state != PL_PLAYING) return;
    double m = P.media0 + refreshes_since(P.t0, svcGetSystemTick(), SYSCLOCK_ARM11) * 1000.0 / MEDIA_HZ;
    P.media_now = m;
    if (!P.audio_on) {
        if (P.eof && m >= P.loaded_until) {
            P.state = PL_ENDED;
            P.clock = false;
            P.resume_media = m;
        }
        return;
    }
    if (!valid && adone_all) {
        P.state = PL_ENDED;
        P.clock = false;
        P.resume_media = P.info.duration > 0 ? P.info.duration * 1000.0 : m;  // the time shows the end
        ndspChnSetPaused(AUDIO_CH, true);
    } else if (!valid) {
        P.st.underruns++;
        ran_out();
        P.resume_media = m;
        P.clock = false;
        P.state = PL_BUFFERING;
        ndspChnSetPaused(AUDIO_CH, true);
        log_printf("player: sound ran out at %.1f s (audio only)", m / 1000.0);
    } else if (++P.servo_tick >= 6) {
        P.servo_tick = 0;
        P.media0 += a - m;  // the position is wherever the sound is
        P.media_now = a;
        P.st.av_ms = 0;
        P.st.audio_rate = (float)P.audio_rate;
    }
}

// Every frame from the main loop, whatever the screen: back from the HOME menu (or sleep), pause and
// have the decoder restart from a keyframe, then let the threads go on.
void player_after_resume(void) {
    if (!P.resume_pending) return;
    P.resume_pending = false;
    P.suspended = false;
    player_before_sleep();
    P.park = false;
}

void player_update(void) {
    LightLock_Lock(&P.mx);
    for (int i = 0; i < NFRAMES; i++) {
        Frame* f = &P.frames[i];
        if (f->st == F_RELEASING && P.draws >= f->release_at) f->st = F_FREE;
        if (f->st == F_READY && f->gen != P.dgen) f->st = F_FREE;
    }
    int ready = 0;
    for (int i = 0; i < NFRAMES; i++) ready += P.frames[i].st == F_READY;
    P.st.frames_ready = ready;
    bool vdone_all = P.eof;
    for (int k = 0; k < P.seg_count; k++) vdone_all = vdone_all && seg_at(k)->vdone;
    double fps = P.info.fps > 0 ? P.info.fps : 30;
    double frame_ms = 1000.0 / fps;

    if (P.info.audio_only) {
        s_picture = false;  // nothing to show (a switch from a video keeps no stale frame)
        audio_only_update();
        LightLock_Unlock(&P.mx);
        return;
    }

    if (P.state == PL_BUFFERING) {
        bool valid;
        double aq = 0;
        audio_ms_locked(&valid, &aq);
        int start_frames = g_config.playback_plus ? START_FRAMES_PLUS : START_FRAMES;
        bool enough_v = ready >= start_frames || (vdone_all && ready > 0) || (ready > 0 && ready == NFRAMES - 1);
        bool adone_all = P.eof;
        for (int k = 0; k < P.seg_count; k++) adone_all = adone_all && seg_at(k)->adone;
        bool enough_a = !P.audio_on || aq >= (g_config.playback_plus ? START_AUDIO_PLUS_MS : START_AUDIO_MS) || adone_all;
        if (vdone_all && ready == 0 && P.shown >= 0) {
            P.state = PL_ENDED;
        } else if (enough_v && enough_a && enough_ahead()) {
            P.rebuffer = false;
            P.wait_from = 0;
            P.clock = true;
            P.t0 = svcGetSystemTick();
            P.media0 = P.resume_media;
            P.media_now = P.media0;
            P.servo_tick = 0;
            if (P.audio_on) ndspChnSetPaused(AUDIO_CH, false);
            P.state = PL_PLAYING;
        }
    }

    if (P.state == PL_PLAYING) {
        u64 now = svcGetSystemTick();
        double m = P.media0 + refreshes_since(P.t0, now, SYSCLOCK_ARM11) * 1000.0 / MEDIA_HZ;
        P.media_now = m;
        int best = -1;
        for (int i = 0; i < NFRAMES; i++) {
            Frame* f = &P.frames[i];
            if (f->st == F_READY && f->pts <= m + 4 && (best < 0 || f->pts > P.frames[best].pts)) best = i;
        }
        for (int i = 0; i < NFRAMES; i++) {
            Frame* f = &P.frames[i];
            if (f->st == F_READY && i != best && best >= 0 && f->pts < P.frames[best].pts) {
                f->st = F_FREE;  // decoded too late to be shown
                P.st.dropped++;
            }
        }
        if (best >= 0) {
            if (P.shown >= 0 && P.shown != best) {
                P.frames[P.shown].st = F_RELEASING;
                P.frames[P.shown].release_at = P.draws + 2;
            }
            P.frames[best].st = F_SHOWN;
            P.shown = best;
            P.shown_pts = P.frames[best].pts;
            P.pending = best;
            P.st.shown++;
            if (P.st.shown == 1) s_first_picture = true;
            P.switching = false;
        }
        bool next_ready = false;
        for (int i = 0; i < NFRAMES; i++) next_ready |= P.frames[i].st == F_READY;
        bool valid;
        double aq = 0;
        double a = audio_ms_locked(&valid, &aq);
        bool adone_all = P.eof;
        for (int k = 0; k < P.seg_count; k++) adone_all = adone_all && seg_at(k)->adone;
        if (!next_ready && vdone_all && m >= P.shown_pts + frame_ms) {
            P.state = PL_ENDED;
            P.clock = false;
            if (P.audio_on) ndspChnSetPaused(AUDIO_CH, true);
        } else if ((!next_ready && !vdone_all && m > P.shown_pts + 2 * frame_ms + 80) ||
                   (P.audio_on && !valid && !adone_all)) {
            if (P.audio_on && !valid && !adone_all) P.st.underruns++;
            ran_out();
            P.resume_media = P.shown >= 0 ? P.shown_pts + frame_ms : m;
            P.clock = false;
            P.state = PL_BUFFERING;
            if (P.audio_on) ndspChnSetPaused(AUDIO_CH, true);
            log_printf("player: stall at %.1f s (frames %d, audio %.0f ms)", m / 1000.0, ready, aq);
        } else if (P.audio_on && valid && ++P.servo_tick >= 6) {
            P.servo_tick = 0;
            if (fabs(a - m) > AVSYNC_RESYNC_MS) {
                P.media0 += a - m;  // far off: move the picture to the sound
                log_printf("player: resync by %.0f ms", a - m);
            } else {
                P.audio_rate = avsync_update(&P.sync, a, m);
            }
            P.st.av_ms = (float)(a - m);
            P.st.audio_rate = (float)P.audio_rate;
        }
    }
    bool log_timing = P.state == PL_PLAYING && !s_timing_logged && s_t_open && s_t_answer && s_t_segment;
    if (log_timing) s_timing_logged = true;
    bool first_picture = s_first_picture;
    s_first_picture = false;
    char quality[16];
    snprintf(quality, sizeof quality, "%s", P.info.quality);
    LightLock_Unlock(&P.mx);
    if (first_picture) crumb("play: first picture on screen");
    if (log_timing) {
        u64 now = svcGetSystemTick();
        log_printf("play: %s started %.0f ms after Play (server answered %.0f ms, first segment +%.0f ms, buffer +%.0f ms)",
                   quality, (now - s_t_open) / CPU_TICKS_PER_MSEC, (s_t_answer - s_t_open) / CPU_TICKS_PER_MSEC,
                   (s_t_segment - s_t_answer) / CPU_TICKS_PER_MSEC, (now - s_t_segment) / CPU_TICKS_PER_MSEC);
    }
}

bool player_upload(void) {
    if (g_time == s_upload_time) return false;  // once a frame, however many places draw the picture
    s_upload_time = g_time;
    LightLock_Lock(&P.mx);
    int pend = P.pending;
    P.pending = -1;
    u16* src = pend >= 0 ? P.frames[pend].buf : NULL;
    bool audio_only = P.info.audio_only;
    P.draws++;
    LightLock_Unlock(&P.mx);
    if (!s_tex_ok || audio_only || !src) return false;
    static bool first = true;
    if (first) crumb("draw: first frame to the GPU (hw %d)", s_mvd);
    first = false;
    // Queued in this frame's GPU work, ahead of every draw that reads it.
    GX_DisplayTransfer((u32*)src, GX_BUFFER_DIM(FRAME_W, FRAME_H), (u32*)s_tex.data, GX_BUFFER_DIM(FRAME_W, FRAME_H),
                       TRANSFER_FLAGS);
    s_picture = true;
    return true;
}

bool player_image(C2D_Image* out) {
    if (!s_tex_ok || !s_picture || P.info.audio_only || P.info.vis_w <= 0 || P.info.vis_h <= 0) return false;
    *out = (C2D_Image){&s_tex, &s_sub};
    return true;
}

void player_draw(float x, float y, float w, float h, float alpha) {
    player_upload();
    int vw = P.info.vis_w, vh = P.info.vis_h;
    if (!s_tex_ok || P.info.audio_only || !s_picture || vw <= 0 || vh <= 0) return;
    float s = fminf(w / vw, h / vh);
    float dw = vw * s, dh = vh * s;
    C2D_Image img = {&s_tex, &s_sub};
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, alpha);
    C2D_DrawImageAt(img, floorf(x + (w - dw) * 0.5f), floorf(y + (h - dh) * 0.5f), 0.5f, &tint, s, s);
}

// ---- public: queries ------------------------------------------------------------------------

PlayerState player_state(void) { return P.state; }

bool player_hungry(void) {
    if (P.local || P.eof) return false;
    if (P.state == PL_OPENING || P.state == PL_BUFFERING) return true;
    return P.state == PL_PLAYING && P.loaded_until - P.media_now < 8000;
}
const char* player_error(void) { return P.error; }

float player_position(void) {
    LightLock_Lock(&P.mx);
    double ms = P.clock ? P.media_now : P.resume_media;
    LightLock_Unlock(&P.mx);
    return (float)(ms / 1000.0);
}

float player_loaded_until(void) { return P.loaded_until / 1000.0f; }
const PlayerInfo* player_info(void) { return &P.info; }
bool player_has_picture(void) { return s_picture && !P.info.audio_only; }
bool player_started(void) { return P.st.shown > 0; }

// Called from the system's hook on the UI thread as the app is put on hold. The system may already
// have frozen our other threads there (one could be holding the player's lock or the sound
// library's), so this only raises flags: the threads stop at their next step (the video thread
// shuts the decoder down), and the pause itself happens after the return (player_resume).
void player_suspend(void) {
    P.suspended = true;
    P.park = true;
}

bool player_parked(void) { return (P.parked || !P.video) && (P.audio_parked || !P.audio); }

// The system's hook as the app comes back: still no waiting on the other threads. If the sound
// thread is out of the sound library, the channel is held paused right away (else the sound
// queued before HOME would play for a moment); player_update does the rest.
void player_resume(void) {
    if (!P.suspended) {
        P.park = false;
        return;
    }
    if (P.audio_on && (P.audio_parked || !P.audio)) ndspChnSetPaused(AUDIO_CH, true);
    P.resume_pending = true;
}

void player_stats(PlayerStats* out) {
    LightLock_Lock(&P.mx);
    *out = P.st;
    out->buffer_s = (float)((P.loaded_until - (P.clock ? P.media_now : P.resume_media)) / 1000.0);
    out->hw_video = s_mvd;
    out->audio_on = P.audio_on;
    if (!out->audio_rate) out->audio_rate = (float)P.audio_rate;
    LightLock_Unlock(&P.mx);
}

void player_set_saved(bool saved) { P.info.saved = saved; }
void player_set_subscribed(bool subscribed) { P.info.subscribed = subscribed; }
void player_set_like(const char* like) { snprintf(P.info.like, sizeof P.info.like, "%s", like); }

int player_chapter_at(float t) {
    int found = -1;
    for (int i = 0; i < P.info.nchapters; i++)
        if (P.info.chapters[i].t <= t + 0.5f) found = i;
    return found;
}

int player_stats_json(char* out, int cap) {
    if (P.state == PL_IDLE) return 0;
    PlayerStats st;
    player_stats(&st);
    static const char* names[] = {"idle", "opening", "buffering", "playing", "paused", "ended", "error"};
    return snprintf(out, (size_t)cap,
                    ",\"pl\":{\"state\":\"%s\",\"id\":\"%s\",\"q\":\"%s\",\"pos\":%.1f,\"hw\":%d,\"dec\":%d,"
                    "\"shown\":%d,\"drop\":%d,\"dec_ms\":%.1f,\"dec_max\":%.1f,\"mvd\":\"0x%X\",\"mvd_err\":%d,"
                    "\"buf_s\":%.1f,\"net_kbps\":%.0f,\"media_kbps\":%.0f,\"av_ms\":%.0f,\"rate\":%.0f,"
                    "\"aq_ms\":%.0f,\"stalls\":%d,\"under\":%d,\"ready\":%d,\"seg\":%d,\"step\":\"%s\",\"steps\":%d,"
                    "\"resumed\":%d,\"held_mb\":%.1f,\"err\":\"%s\"}",
                    names[P.state], P.info.id, P.info.quality, player_position(), st.hw_video, st.decoded, st.shown,
                    st.dropped, st.decode_ms, st.decode_ms_max, st.mvd_status, st.mvd_errors, st.buffer_s,
                    st.net_kbps, st.media_kbps, st.av_ms, st.audio_rate, st.audio_queued_ms, st.stalls,
                    st.underruns, st.frames_ready, st.segment, P.info.step, st.steps, st.resumed, P.seg_bytes / 1048576.0,
                    P.state == PL_ERROR ? "error" : "");
}

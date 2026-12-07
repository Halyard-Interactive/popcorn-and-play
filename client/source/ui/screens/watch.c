// Player: the video alone on the top screen (with a button legend after a
// press); three tabs below:
//   Playing   title, channel and Subscribe, seek bar, transport, Like / Later / Quality
//   Details   views and date, chapters (tap to jump), soundtrack, description, debug overlay
//   Up next   what YouTube suggests next; Autoplay plays the first when a video ends
// Buttons: A play/pause (Up next: play the highlighted video)   B back
//   ZL/ZR and Left/Right: short skip   L/R: long skip (both set in Settings)
//   Up/Down: chapters (Playing), scroll (Details), move (Up next)   Circle Pad left/right: tabs   X debug overlay
//   Y Watch Later   SELECT quality (a list)   START skip a SponsorBlock part (when it asks)
// B leaves the video playing (a small picture on the top screen, a Now playing bar on Home);
// stop it from that bar.
// Audio only (a quality): no video; the top screen shows the video's picture over a soft blur of it.
// The bottom screen dims after a while without a press (Settings: Dim bottom screen); the touch
// that wakes it does nothing else.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../core/config.h"
#include "../../core/feed.h"
#include "../../core/log.h"
#include "../../core/prof.h"
#include "../../core/quality.h"
#include "../../core/sfx.h"
#include "../../core/worker.h"
#include "../../player/player.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../ambient.h"
#include "../../core/offline.h"
#include "../backdrop.h"
#include "../hints.h"
#include "../scroll.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define TABS_X 52.0f
#define TABS_W (BOT_W - TABS_X - 8.0f)
#define TABS_Y 8.0f
#define TABS_H 28.0f
#define CONTENT_Y 42.0f
#define BAR_X 16.0f
#define BAR_W (BOT_W - 32.0f)
#define BAR_Y 120.0f
#define CTRL_Y 140.0f
#define ACT_Y 196.0f
#define ACT_H 38.0f
#define SUB_W 84.0f
#define CHROME_SECS 3.0f
#define NEXT_MAX 20
#define NEXT_ROW 62.0f
#define NEXT_TOP 78.0f
#define NEXT_THUMB_W 96
#define NEXT_THUMB_H 54
#define AUTOPLAY_SECS 6.0f
#define QROW 26.0f  // a row of the quality sheet

enum { TAB_PLAYING, TAB_DETAILS, TAB_NEXT, TAB_N };
enum { ACT_LIKE, ACT_LATER, ACT_DOWNLOAD, ACT_QUALITY, ACT_N };
enum { C_BACK = 100, C_PLAY, C_REW, C_FWD, C_SUB, C_TAB0 = 200, C_DEBUG = 300, C_AUTOPLAY, C_CHAPTER0 = 400, C_NEXT0 = 500 };

// SponsorBlock's own colours (ABGR), per category in config.h order.
static const u32 SB_COLOR[SB_CAT_COUNT] = {0xFF00D400u, 0xFF00FFFFu, 0xFFFF00CCu, 0xFFFFFF00u,
                                           0xFFED0202u, 0xFFD68F00u, 0xFF0099FFu, 0xFFFF0073u};
static const char* SB_SKIPPED[SB_CAT_COUNT] = {"Skipped sponsor", "Skipped self-promotion", "Skipped a subscribe reminder",
                                               "Skipped the intro", "Skipped the outro", "Skipped a recap",
                                               "Skipped a non-music part", "Skipped a tangent"};
static const char* SB_ASK_TEXT[SB_CAT_COUNT] = {"Skip sponsor", "Skip self-promotion", "Skip reminder", "Skip intro",
                                           "Skip outro", "Skip recap", "Skip non-music", "Skip tangent"};

static C2D_TextBuf s_buf, s_dyn, s_stats_buf, s_det_buf, s_next_buf;
static Label s_title, s_meta, s_chan, s_time_l, s_time_r, s_state, s_err, s_err_hint, s_chapter;
static Label s_act[ACT_N], s_rew, s_fwd, s_sub, s_tab_label[TAB_N], s_ask, s_start;
static Label s_stats[11];
static Label s_det_title, s_det_meta, s_det_audio, s_det_desc, s_det_ch_head, s_det_debug, s_det_desc_head;
static Label s_ch_time[24], s_ch_name[24];
static Label s_next_head, s_next_auto, s_next_empty, s_up_title, s_up_label;
static bool s_labels_for_info, s_det_built;
static int s_last_secs = -1, s_last_chapter = -2;
static float s_stats_next;
static float s_chrome_until;
static float s_idle_since;
static bool s_backlight_off;
static bool s_scrubbing;
static float s_scrub_t;
// Skips pressed in quick succession add up: the time shows the target at once, and one seek goes
// out a moment after the last press (a seek inside what's loaded is then almost instant).
static float s_seek_target = -1, s_seek_at;
static Spring s_play_pop, s_act_pop[ACT_N], s_sub_pop, s_tab_lens, s_tab_fade;
static int s_tab;
static int s_press = -1;  // touched control, for the pressed look
static VideoItem s_item;
static int s_stalls_seen;
static float s_stall_window;
static float s_auto_kbps;   // last measured download speed (auto quality)
static unsigned s_skipped;  // SponsorBlock parts already skipped (bit per part)
static int s_ask_seg = -1;  // the part the player is offering to skip (ask mode)
static Scroller s_det_scroll, s_next_scroll;
static float s_det_h;
static bool s_dragging;
static unsigned s_rev_seen;  // player_info()->rev the labels were made for

// Up next
static struct {
    VideoItem items[NEXT_MAX];
    Thumb thumb[NEXT_MAX];
    unsigned gen[NEXT_MAX];
    Label title[NEXT_MAX], meta[NEXT_MAX];
    int count, sel;
    bool loading, loaded;
    unsigned req;
    Spring hl;
    float born;
} N;
static float s_autoplay_at = -1;  // when the next video starts (after one ends), or -1

// Audio only: the video's picture instead of the video.
#define ART_W 320
#define ART_H 180
#define ART_X ((TOP_W - ART_W) * 0.5f)
#define ART_Y 16.0f
static Thumb s_art, s_art_back;  // the picture, and a small blurred copy for the background
static unsigned s_art_gen;
static char s_art_id[16];
static Label s_art_label;

// Dimming the bottom screen.
#define DIM_ALPHA 200.0f  // how dark it gets (of 255)
static float s_dim;         // 0 bright .. 1 dimmed
static bool s_wake_touch;   // the touch that woke it: ignored until it lifts

// The quality sheet: SELECT or the Quality button opens it; A picks, B closes.
static bool s_qsheet;
// The Download sheet: which quality to save the video in (its size), and the card's space.
#define DL_N 5
static const char* DL_KEYS[DL_N] = {"ultra", "high", "std", "low", "audio"};
static bool s_dsheet;
static int s_dpick;
static Spring s_dshow, s_dhl;
static Label s_dname[DL_N], s_dnote[DL_N], s_dtitle, s_dspace;
static C2D_TextBuf s_dbuf;
static unsigned s_dl_rev_seen = ~0u;
static int s_qpick;
static Spring s_qshow, s_qhl;
static Label s_qname[QUALITY_COUNT], s_qnote[QUALITY_COUNT], s_qtitle, s_switching;
static char s_switch_text[48];

// Playing on after B (picture-in-picture and the Now playing bar).
static bool s_minimized;
static Label s_mini_title, s_mini_sub;
static C2D_TextBuf s_mini_buf;

static const char* pick_quality(void) {
    if (g_config.quality != QUALITY_AUTO) return QUALITY[g_config.quality].key;
    if (s_auto_kbps <= 0) return "std";
    if (s_auto_kbps > 3500) return "high";
    if (s_auto_kbps > 1300) return "std";
    return "low";
}

const char* player_pick_quality(void) { return pick_quality(); }

// Playback+: a pause to load, on a connection slower than the video needs, steps the quality down
// one notch for this video (the next one starts at the setting again). Not more than every 20 s.
static float s_step_down_at = -100;
static char s_next_ready_for[16];  // the video whose Up next was got ready ahead

static void step_down_after_stall(const PlayerStats* ps) {
    static const char* LADDER[] = {"ultraplus", "ultra", "high", "std", "low"};
    if (player_switching() || g_time - s_step_down_at < 20.0f) return;
    if (ps->net_kbps <= 0 || ps->net_kbps > ps->media_kbps * 1.15f) return;  // the connection keeps up: not it
    const char* cur = player_info()->quality;
    for (int i = 0; i < 4; i++) {
        if (strcmp(cur, LADDER[i]) != 0) continue;
        const char* key = LADDER[i + 1];
        const char* name = key;
        for (int q = 1; q < QUALITY_COUNT; q++)
            if (strcmp(QUALITY[q].key, key) == 0) name = QUALITY[q].name;
        char msg[96];
        snprintf(msg, sizeof msg, "Switched to %s so the video stops pausing", name);
        app_toast(msg, ui_ic_settings_idx, TH_CAUTION);
        snprintf(s_switch_text, sizeof s_switch_text, "Switching to %s", name);
        player_switch_quality(key);
        s_step_down_at = g_time;
        return;
    }
}

// Sound only, or about to be (the picture shows while it opens).
static void amb_restart(void);

static bool audio_mode(void) {
    const PlayerInfo* in = player_info();
    return in->audio_only || (!in->ready && strcmp(pick_quality(), "audio") == 0);
}

static void art_release(void) {
    s_art_gen++;
    thumb_release(&s_art);
    thumb_release(&s_art_back);
    s_art_id[0] = 0;
}

// Fetch the picture for the video playing (once per video, only in Audio only).
static void art_tick(void) {
    if (!audio_mode() || !s_item.id[0] || strcmp(s_art_id, s_item.id) == 0) return;
    art_release();
    snprintf(s_art_id, sizeof s_art_id, "%s", s_item.id);
    ThumbReq req[2] = {{&s_art, &s_art_gen, "", ART_W, ART_H, false}, {&s_art_back, &s_art_gen, "", 80, 45, true}};
    memcpy(req[0].id, s_art_id, sizeof req[0].id);
    memcpy(req[1].id, s_art_id, sizeof req[1].id);
    thumb_fetch_batch(req, 2, Q_HERO);
}

static float art_fade(const Thumb* t) {
    float a = (g_time - t->shown_at) / TH_DURATION_FAST;
    return a < 0 ? 0 : (a > 1 ? 1 : a);
}

static int visible_actions(void) { return player_info()->account ? ACT_N : ACT_N - 1; }
static int action_at_slot(int slot) { return player_info()->account ? slot : slot + 1; }

// Is SponsorBlock part i one this 3DS looks for?
static int seg_cat(int i) { return sb_category(player_info()->skips[i].cat); }
static bool seg_wanted(int i) {
    int c = seg_cat(i);
    return g_config.sb_mode != SB_OFF && c >= 0 && (g_config.sb_cats & (1 << c));
}

// ---- server actions (Watch Later, subscribe, like) ------------------------------------------------

typedef struct {
    char path[128];
    bool del, ok;
    int what;  // ACT_LIKE / ACT_LATER / C_SUB
    char like_before[12];
    char detail[96];
} ActJob;

static void act_run(void* arg, NetCtx* net) {
    ActJob* j = arg;
    HttpResp r;
    if (j->del) {
        // libcurl here only does GET/POST; the server takes POST .../remove as DELETE.
        char p[140];
        snprintf(p, sizeof p, "%s/remove", j->path);
        j->ok = net_post(net, p, "text/plain", "", 0, &r, 8000);
    } else {
        j->ok = net_post(net, j->path, "text/plain", "", 0, &r, 15000);
    }
    if (!j->ok && r.data && r.status >= 400 && r.status < 500) {
        const char* d = strstr(r.data, "\"detail\":\"");
        if (d) {
            d += 10;
            const char* e = strchr(d, '"');
            snprintf(j->detail, sizeof j->detail, "%.*s", e ? (int)(e - d) : 0, d);
        }
    }
    http_resp_free(&r);
}

static void act_done(void* arg) {
    ActJob* j = arg;
    if (!j->ok) {
        // Undo the optimistic change.
        if (j->what == ACT_LATER) player_set_saved(j->del);
        else if (j->what == C_SUB) player_set_subscribed(j->del);
        else player_set_like(j->like_before);
        app_toast(j->detail[0] ? j->detail : "Couldn't reach the server", ui_ic_alert_idx, TH_CAUTION);
        sfx_play(SFX_ERROR);
        s_labels_for_info = false;
    }
    free(j);
}

static void submit(ActJob* j) {
    s_labels_for_info = false;
    if (!job_submit(Q_API, act_run, act_done, j)) free(j);
}

static void toggle_later(void) {
    const PlayerInfo* in = player_info();
    if (!in->ready) return;
    ActJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->what = ACT_LATER;
    j->del = in->saved;
    snprintf(j->path, sizeof j->path, "/later/%s", in->id);
    player_set_saved(!in->saved);
    spring_kick(&s_act_pop[ACT_LATER], 7.0f);
    sfx_play(in->saved ? SFX_ON : SFX_OFF);
    app_toast(in->saved ? "Saved to Watch Later" : "Removed from Watch Later", ui_ic_later_idx, acc());
    submit(j);
}

static void url_name(char* out, size_t cap, const char* in) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)in; *p && o + 4 < cap; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_') {
            out[o++] = (char)*p;
        } else {
            out[o++] = '%';
            out[o++] = hex[*p >> 4];
            out[o++] = hex[*p & 15];
        }
    }
    out[o] = 0;
}

static void toggle_sub(void) {
    const PlayerInfo* in = player_info();
    if (!in->ready || !in->channel_id[0]) return;
    ActJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->what = C_SUB;
    j->del = in->subscribed;
    char name[48];
    url_name(name, sizeof name, in->channel);
    if (in->subscribed) snprintf(j->path, sizeof j->path, "/subscriptions/%s", in->channel_id);
    else snprintf(j->path, sizeof j->path, "/subscriptions/%s?name=%s", in->channel_id, name);
    player_set_subscribed(!in->subscribed);
    spring_kick(&s_sub_pop, 8.0f);
    sfx_play(in->subscribed ? SFX_ON : SFX_OFF);
    app_toast(in->subscribed ? "Subscribed" : "Unsubscribed", ui_ic_subs_idx, acc());
    submit(j);
}

static void toggle_like(void) {
    const PlayerInfo* in = player_info();
    if (!in->ready || !in->account) return;
    ActJob* j = calloc(1, sizeof *j);
    if (!j) return;
    bool liked = strcmp(in->like, "LIKE") == 0;
    j->what = ACT_LIKE;
    snprintf(j->like_before, sizeof j->like_before, "%s", in->like);
    snprintf(j->path, sizeof j->path, "/video/%s/like?status=%s", in->id, liked ? "INDIFFERENT" : "LIKE");
    player_set_like(liked ? "INDIFFERENT" : "LIKE");
    spring_kick(&s_act_pop[ACT_LIKE], 9.0f);
    sfx_play(liked ? SFX_OFF : SFX_ON);
    app_toast(liked ? "Like removed" : "Liked", ui_ic_like_on_idx, acc());
    submit(j);
}

static void qsheet_open(void) {
    if (!player_info()->ready) return;
    s_qsheet = true;
    s_qpick = quality_position(g_config.quality);  // s_qpick: a row of the sheet (QUALITY_ORDER)
    spring_init(&s_qhl, (float)s_qpick, TH_SPRING_SNAPPY);
    spring_init(&s_qshow, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_qshow, 1.0f);
    spring_kick(&s_act_pop[ACT_QUALITY], 7.0f);
    sfx_play(SFX_OPEN);
}

static void set_quality(int q) {
    s_qsheet = false;
    if (q == g_config.quality) {
        sfx_play(SFX_CLOSE);
        return;
    }
    g_config.quality = q;
    config_save_async();
    sfx_play(SFX_SELECT);
    const char* key = pick_quality();
    // Auto picking the quality that's already playing: nothing to switch.
    if (strcmp(key, player_info()->quality) == 0) {
        s_labels_for_info = false;
        return;
    }
    snprintf(s_switch_text, sizeof s_switch_text, "Switching to %s", QUALITY[q].name);
    player_switch_quality(key);
    s_labels_for_info = false;
    s_last_secs = -1;
}

static void cycle_quality(void) {
    if (player_info()->offline) {  // a download comes in the quality it was saved in
        sfx_play(SFX_ERROR);
        app_toast("Downloads play in the quality they were saved in", ui_ic_download_idx, acc());
        return;
    }
    qsheet_open();
}

static void dsheet_build(void) {
    if (!s_dbuf) s_dbuf = C2D_TextBufNew(640);
    C2D_TextBufClear(s_dbuf);
    float dur = player_info()->duration > 0 ? player_info()->duration : (float)s_item.duration;
    for (int i = 0; i < DL_N; i++) {
        u64 b = offline_estimate(dur, DL_KEYS[i]);
        char note[40];
        if (dur <= 0) snprintf(note, sizeof note, "%s", "");
        else if (b >= 1000ull * 1024 * 1024) snprintf(note, sizeof note, "about %.1f GB", (double)b / (1024.0 * 1024 * 1024));
        else snprintf(note, sizeof note, "about %llu MB", (unsigned long long)((b + (1 << 19)) >> 20));
        label_make(&s_dname[i], s_dbuf, F_BODY, offline_quality_name(DL_KEYS[i]), 140, 1);
        label_make(&s_dnote[i], s_dbuf, F_META, note, 130, 1);
    }
    label_make(&s_dtitle, s_dbuf, F_HEAD, "Download to watch with no internet", 280, 1);
    u64 freeb, total, used;
    offline_storage(&freeb, &total, &used);
    char space[64];
    if (freeb >= 1000ull * 1024 * 1024) snprintf(space, sizeof space, "%.1f GB free on the SD card", (double)freeb / (1024.0 * 1024 * 1024));
    else snprintf(space, sizeof space, "%llu MB free on the SD card", (unsigned long long)(freeb >> 20));
    label_make(&s_dspace, s_dbuf, F_META, space, 280, 1);
}

static void dsheet_open(void) {
    const PlayerInfo* in = player_info();
    if (!in->ready) return;
    if (in->offline) {
        sfx_play(SFX_ERROR);
        app_toast("This is the download: it plays with no internet", ui_ic_download_idx, acc());
        return;
    }
    OffState ds;
    float dp;
    char dq[8];
    if (offline_state(in->id, &ds, &dp, dq, sizeof dq) && ds != OFF_FAILED) {
        sfx_play(SFX_SELECT);
        app_toast(ds == OFF_SAVED ? "Already downloaded: find it in Downloads" : "Downloading: follow it in Downloads",
                  ui_ic_download_idx, acc());
        return;
    }
    dsheet_build();
    // Start on the quality closest to the one being watched (Ultra+ downloads as Ultra).
    const char* now = in->quality;
    s_dpick = 2;
    for (int i = 0; i < DL_N; i++)
        if (strcmp(now, DL_KEYS[i]) == 0) s_dpick = i;
    if (strcmp(now, "ultraplus") == 0) s_dpick = 0;
    s_dsheet = true;
    spring_init(&s_dhl, (float)s_dpick, TH_SPRING_SNAPPY);
    spring_init(&s_dshow, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_dshow, 1.0f);
    spring_kick(&s_act_pop[ACT_DOWNLOAD], 7.0f);
    sfx_play(SFX_OPEN);
}

static void dsheet_pick(int i) {
    s_dsheet = false;
    const PlayerInfo* in = player_info();
    VideoItem v = s_item;
    snprintf(v.id, sizeof v.id, "%s", in->id[0] ? in->id : s_item.id);
    if (in->title[0]) snprintf(v.title, sizeof v.title, "%s", in->title);
    if (in->channel[0]) snprintf(v.channel, sizeof v.channel, "%s", in->channel);
    if (in->duration > 0) v.duration = (int)in->duration;
    offline_request(&v, DL_KEYS[i]);
    sfx_play(SFX_SELECT);
    char msg[96];
    snprintf(msg, sizeof msg, "Downloading in %s: it shows in Downloads", offline_quality_name(DL_KEYS[i]));
    app_toast(msg, ui_ic_download_idx, TH_POSITIVE);
    s_labels_for_info = false;
}

static void toggle_debug(void) {
    g_config.stats_nerds = !g_config.stats_nerds;
    config_save_async();
    sfx_play(g_config.stats_nerds ? SFX_ON : SFX_OFF);
    s_det_built = false;
}

// ---- Up next --------------------------------------------------------------------------------------

typedef struct {
    char path[64];
    unsigned req;
    bool ok;
    FeedPage page;
} NextJob;

static void next_run(void* arg, NetCtx* net) {
    NextJob* j = arg;
    HttpResp r;
    j->ok = net_get(net, j->path, &r, 15000) && feed_parse(r.data, r.len, &j->page);
    http_resp_free(&r);
}

static void next_done(void* arg) {
    NextJob* j = arg;
    if (j->req == N.req) {
        N.loading = false;
        N.loaded = true;
        if (j->ok) {
            N.count = j->page.count < NEXT_MAX ? j->page.count : NEXT_MAX;
            C2D_TextBufClear(s_next_buf);
            for (int i = 0; i < N.count; i++) {
                N.items[i] = j->page.items[i];
                char meta[160], views[32];
                format_views(N.items[i].views, views, sizeof views);
                snprintf(meta, sizeof meta, "%s%s%s", N.items[i].channel, N.items[i].views ? " \xC2\xB7 " : "",
                         N.items[i].views ? views : "");
                label_make(&N.title[i], s_next_buf, F_BODY, N.items[i].title, BOT_W - 136, 2);
                label_make(&N.meta[i], s_next_buf, F_META, meta, BOT_W - 136, 1);
            }
            N.born = g_time;
            scroller_set_range(&s_next_scroll, 0, fmaxf(0, NEXT_TOP + N.count * NEXT_ROW + 12 - BOT_H));
        }
    }
    if (j->ok) feed_page_free(&j->page);
    free(j);
}

static void next_reset(void) {
    for (int i = 0; i < NEXT_MAX; i++) {
        N.gen[i]++;
        thumb_release(&N.thumb[i]);
    }
    N.count = N.sel = 0;
    N.loaded = N.loading = false;
    N.req++;
    spring_snap(&N.hl, 0);
    scroller_init(&s_next_scroll, BOT_H);
    s_autoplay_at = -1;
}

static void next_load(void) {
    if (N.loading || N.loaded || !s_item.id[0]) return;
    NextJob* j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->path, sizeof j->path, "/video/%s/next", s_item.id);
    j->req = N.req;
    N.loading = true;
    if (!job_submit(Q_API, next_run, next_done, j)) {
        N.loading = false;
        free(j);
    }
}

static void next_thumbs(void) {
    ThumbReq reqs[THUMB_BATCH_MAX];
    int nr = 0;
    int first = (int)floorf((s_next_scroll.pos - NEXT_TOP) / NEXT_ROW);
    if (first < 0) first = 0;
    for (int i = first; i < N.count && i < first + 6 && nr < THUMB_BATCH_MAX; i++) {
        if (N.thumb[i].state != THUMB_EMPTY) continue;
        reqs[nr] = (ThumbReq){&N.thumb[i], &N.gen[i], "", NEXT_THUMB_W, NEXT_THUMB_H, false};
        memcpy(reqs[nr].id, N.items[i].id, sizeof reqs[nr].id);
        nr++;
    }
    thumb_fetch_batch(reqs, nr, Q_BULK);
}

// ---- labels ---------------------------------------------------------------------------------------

static void fmt_time(float t, char* out, size_t cap) {
    if (t < 0) t = 0;
    format_duration((int)t, out, cap);
    if (!out[0]) snprintf(out, cap, "0:00");
}

static void format_count(int64_t n, const char* unit, char* out, size_t cap) {
    if (n >= 1000000) snprintf(out, cap, "%.1fM %s", n / 1e6, unit);
    else if (n >= 1000) snprintf(out, cap, "%.*fK %s", n < 10000 ? 1 : 0, n / 1e3, unit);
    else snprintf(out, cap, "%lld %s", (long long)n, unit);
}

static void build_labels(void) {
    const PlayerInfo* in = player_info();
    C2D_TextBufClear(s_buf);
    const char* title = in->title[0] ? in->title : s_item.title;
    const char* channel = in->channel[0] ? in->channel : s_item.channel;
    label_make(&s_title, s_buf, F_HEAD, title, BOT_W - 28, 2);
    char meta[160], subs[32] = "";
    if (in->subscribers > 0) format_count(in->subscribers, "subscribers", subs, sizeof subs);
    label_make(&s_chan, s_buf, F_BODY, channel, BOT_W - 40 - SUB_W, 1);
    snprintf(meta, sizeof meta, "%s", subs);
    if (!label_make(&s_meta, s_buf, F_META, meta, BOT_W - 40 - SUB_W, 1)) s_meta.valid = false;
    float aw = (BOT_W - 16 - (visible_actions() - 1) * 6) / (float)visible_actions() - 6;
    label_make(&s_act[ACT_LATER], s_buf, F_SMALL, in->saved ? "Saved" : "Later", aw, 1);
    label_make(&s_act[ACT_LIKE], s_buf, F_SMALL, strcmp(in->like, "LIKE") == 0 ? "Liked" : "Like", aw, 1);
    label_make(&s_act[ACT_QUALITY], s_buf, F_SMALL, in->offline ? offline_quality_name(in->quality) : QUALITY[g_config.quality].name,
               aw, 1);
    {
        OffState ds;
        float dp = 0;
        char dq[8], dl[24] = "Download";
        if (in->offline) snprintf(dl, sizeof dl, "On the card");
        else if (offline_state(in->id[0] ? in->id : s_item.id, &ds, &dp, dq, sizeof dq)) {
            if (ds == OFF_SAVED) snprintf(dl, sizeof dl, "Downloaded");
            else if (ds == OFF_COPYING || ds == OFF_CONVERTING) snprintf(dl, sizeof dl, "Saving %d%%", (int)(dp * 100.0f + 0.5f));
            else if (ds == OFF_QUEUED || ds == OFF_READY) snprintf(dl, sizeof dl, "Saving");
        }
        label_make(&s_act[ACT_DOWNLOAD], s_buf, F_SMALL, dl, aw, 1);
    }
    label_make(&s_sub, s_buf, F_SMALL, in->subscribed ? "Subscribed" : "Subscribe", SUB_W - 10, 1);
    char t[16];
    snprintf(t, sizeof t, "%d", g_config.skip_short);
    label_make(&s_rew, s_buf, F_SMALL, t, 30, 1);
    label_make(&s_fwd, s_buf, F_SMALL, t, 30, 1);
    static const char* tabs[TAB_N] = {"Playing", "Details", "Up next"};
    for (int i = 0; i < TAB_N; i++) label_make(&s_tab_label[i], s_buf, F_SMALL, tabs[i], TABS_W / TAB_N - 8, 1);
    label_make(&s_err_hint, s_buf, F_META, "Press A to try again, B to go back.", 260, 1);
    label_make(&s_start, s_buf, F_SMALL, "START", 60, 1);
    label_make(&s_art_label, s_buf, F_SMALL, "Audio only", 120, 1);
    label_make(&s_qtitle, s_buf, F_HEAD, "Quality", 200, 1);
    for (int pos = 0; pos < QUALITY_COUNT; pos++) {
        int q = QUALITY_ORDER[pos];
        char note[48];
        if (q == QUALITY_AUTO) snprintf(note, sizeof note, "picks for your Wi-Fi");
        else if (q == QUALITY_AUDIO) snprintf(note, sizeof note, "just the sound");
        else snprintf(note, sizeof note, "%d fps \xC2\xB7 from %dp", QUALITY[q].fps, QUALITY[q].source);
        label_make(&s_qname[pos], s_buf, F_BODY, QUALITY[q].name, 120, 1);
        label_make(&s_qnote[pos], s_buf, F_META, note, 150, 1);
    }
    label_make(&s_next_head, s_buf, F_BODY, "Autoplay", 140, 1);
    label_make(&s_next_auto, s_buf, F_META, "Plays the first one when this ends", 200, 1);
    label_make(&s_next_empty, s_buf, F_META, in->account || !in->ready ? "Looking for videos..." :
               "Sign in to YouTube in Settings to see what's next.", 280, 2);
    s_labels_for_info = in->ready;
    s_last_chapter = -2;
}

// The Details tab: built once per video (and when the debug switch changes).
static void build_details(void) {
    const PlayerInfo* in = player_info();
    C2D_TextBufClear(s_det_buf);
    char line[200], views[32], age[32], likes[32] = "";
    format_views(in->views, views, sizeof views);
    format_age((int64_t)time(NULL), in->published, age, sizeof age);
    if (in->likes > 0) format_count(in->likes, "likes", likes, sizeof likes);
    snprintf(line, sizeof line, "%s%s%s%s%s", in->views ? views : "", age[0] && in->views ? " \xC2\xB7 " : "", age,
             likes[0] ? " \xC2\xB7 " : "", likes);
    label_make(&s_det_title, s_det_buf, F_HEAD, in->title[0] ? in->title : s_item.title, BOT_W - 28, 3);
    label_make(&s_det_meta, s_det_buf, F_META, line, BOT_W - 28, 1);
    snprintf(line, sizeof line, "Soundtrack: %s", in->audio_lang[0] ? in->audio_lang : "the video's own");
    label_make(&s_det_audio, s_det_buf, F_META, line, BOT_W - 28, 1);
    label_make(&s_det_ch_head, s_det_buf, F_SMALL, "CHAPTERS", 200, 1);
    label_make(&s_det_desc_head, s_det_buf, F_SMALL, "DESCRIPTION", 200, 1);
    for (int i = 0; i < in->nchapters && i < 24; i++) {
        fmt_time(in->chapters[i].t, line, sizeof line);
        label_make(&s_ch_time[i], s_det_buf, F_META, line, 60, 1);
        label_make(&s_ch_name[i], s_det_buf, F_BODY, in->chapters[i].title, BOT_W - 96, 1);
    }
    // At most ~700 characters: laying out a long one (often in the system font, for emoji) is slow.
    char desc[720];
    size_t n = strlen(in->description);
    if (n > 700) {
        size_t cut = 700;
        while (cut > 0 && ((unsigned char)in->description[cut] & 0xC0) == 0x80) cut--;  // not inside a character
        memcpy(desc, in->description, cut);
        memcpy(desc + cut, "...", 4);
    } else {
        memcpy(desc, in->description, n + 1);
    }
    if (!desc[0] || !label_make(&s_det_desc, s_det_buf, F_META, desc, BOT_W - 32, 24)) s_det_desc.valid = false;
    label_make(&s_det_debug, s_det_buf, F_BODY, "Debug overlay (X)", 200, 1);
    // Height of everything, for scrolling.
    float y = CONTENT_Y + 4 + s_det_title.h + 4 + 18 + 18 + 12;
    if (in->nchapters > 1) y += 20 + (in->nchapters < 24 ? in->nchapters : 24) * 28 + 10;
    if (s_det_desc.valid) y += 20 + s_det_desc.h + 10;
    y += 40;
    s_det_h = y;
    scroller_set_range(&s_det_scroll, 0, fmaxf(0, s_det_h - BOT_H));
    s_det_built = in->ready;
}

static void build_time_labels(void) {
    float pos = s_scrubbing ? s_scrub_t : s_seek_target >= 0 ? s_seek_target : player_position();
    float dur = player_info()->duration;
    int secs = (int)pos;
    PlayerState st = player_state();
    static PlayerState last_state = PL_IDLE;
    int chapter = player_chapter_at(pos);
    static int last_ask = -2, last_count = -2;
    static bool last_switching;
    int count = s_autoplay_at > 0 ? (int)ceilf(s_autoplay_at - g_time) : -1;
    if (secs == s_last_secs && st == last_state && chapter == s_last_chapter && last_ask == s_ask_seg && last_count == count &&
        last_switching == player_switching())
        return;
    last_switching = player_switching();
    last_ask = s_ask_seg;
    last_count = count;
    s_last_secs = secs;
    last_state = st;
    s_last_chapter = chapter;
    C2D_TextBufClear(s_dyn);
    char a[16], b[16];
    fmt_time(pos, a, sizeof a);
    fmt_time(dur, b, sizeof b);
    label_make(&s_time_l, s_dyn, F_SMALL, a, 80, 1);
    label_make(&s_time_r, s_dyn, F_SMALL, dur > 0 ? b : "--:--", 80, 1);
    label_make(&s_chapter, s_dyn, F_SMALL, chapter >= 0 ? player_info()->chapters[chapter].title : "", 170, 1);
    const char* msg = st == PL_OPENING ? "Getting the video ready" : st == PL_BUFFERING ? "Loading" : "";
    label_make(&s_state, s_dyn, F_META, msg, 200, 1);
    if (player_switching()) label_make(&s_switching, s_dyn, F_SMALL, s_switch_text[0] ? s_switch_text : "Switching quality", 200, 1);
    if (st == PL_ERROR) label_make(&s_err, s_dyn, F_HEAD, player_error(), 300, 2);
    if (s_ask_seg >= 0) {
        int c = seg_cat(s_ask_seg);
        label_make(&s_ask, s_dyn, F_SMALL, c >= 0 ? SB_ASK_TEXT[c] : "Skip", 140, 1);
    }
    if (s_autoplay_at > 0 && N.count > 0) {
        char t[48];
        snprintf(t, sizeof t, "Up next in %d", count > 0 ? count : 0);
        label_make(&s_up_label, s_dyn, F_SMALL, t, 200, 1);
        label_make(&s_up_title, s_dyn, F_HEAD, N.items[0].title, 300, 2);
    }
}

static void build_stats(void) {
    if (g_time < s_stats_next) return;
    s_stats_next = g_time + 0.5f;
    PlayerStats st;
    player_stats(&st);
    const PlayerInfo* in = player_info();
    char line[11][96];
    snprintf(line[0], 96, "Video ID / quality  %s / %s", in->id, in->quality[0] ? in->quality : "-");
    if (in->audio_only) snprintf(line[1], 96, "Picture  none (audio only)");
    else snprintf(line[1], 96, "Picture  %dx%d @ %d fps  shown %d  dropped %d", in->vis_w, in->vis_h, in->fps, st.shown,
                  st.dropped);
    snprintf(line[2], 96, "Decoder  %s  %.1f ms/frame (max %.1f)  ready %d", st.hw_video ? "MVD hardware" : "test card",
             st.decode_ms, st.decode_ms_max, st.frames_ready);
    snprintf(line[3], 96, "Decoder status  0x%05X  errors %d", st.mvd_status, st.mvd_errors);
    snprintf(line[4], 96, "Connection speed  %.0f Kbps  (last segment %.0f ms)", st.net_kbps, st.fetch_ms);
    snprintf(line[5], 96, "Video needs  %.0f Kbps  (%s%d kbps)", st.media_kbps, in->audio_only ? "MP3 " : "H.264 + MP3 ",
             in->audio_kbps);
    snprintf(line[6], 96, "Buffer health  %.1f s  segment %d  run %d", st.buffer_s, st.segment, st.epoch);
    if (st.audio_on)
        snprintf(line[7], 96, "A/V sync  %+.0f ms  audio %.0f Hz  queued %.0f ms", st.av_ms, st.audio_rate,
                 st.audio_queued_ms);
    else snprintf(line[7], 96, "Audio  off (no DSP firmware)");
    snprintf(line[8], 96, "Soundtrack  %s  (asked for %s)", in->audio_lang[0] ? in->audio_lang : "original",
             config_audio_lang()[0] ? config_audio_lang() : "original");
    snprintf(line[9], 96, "Stalls %d  underruns %d  chapters %d  SponsorBlock parts %d", st.stalls, st.underruns,
             in->nchapters, in->nskips);
    snprintf(line[10], 96, "Server %s  battery saver %s", g_server.version, g_config.battery_saver ? "on" : "off");
    C2D_TextBufClear(s_stats_buf);
    for (int i = 0; i < 11; i++) label_make(&s_stats[i], s_stats_buf, F_SMALL, line[i], 372, 1);
    if (st.net_kbps > 0) s_auto_kbps = st.net_kbps;
}

// ---- backlight (battery saver) -------------------------------------------------------------------

// gsp::Lcd takes very few users at a time, and the HOME menu is one of them: when an app keeps it open,
// the HOME menu waits for it for ever and the console looks frozen (every HOME press, 0.9.0 to 0.12.2).
// So it's opened for the one call and closed again, and never waited for.
static bool backlight_call(bool on) {
    srvSetBlockingPolicy(true);  // for this thread: busy means an error, not a wait
    Result rc = gspLcdInit();
    srvSetBlockingPolicy(false);
    if (R_FAILED(rc)) return false;
    rc = on ? GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM) : GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
    gspLcdExit();
    return R_SUCCEEDED(rc);
}

static void backlight(bool on) {
    if (on == !s_backlight_off) return;
    if (backlight_call(on)) s_backlight_off = !on;  // busy: the next frame asks again
}

// The HOME menu or sleep: light the bottom screen again (the HOME menu needs it) and pause.
// From the system's hook: light (a system call) and flags only, nothing that waits on our threads.
// The pause and the decoder restart happen after the return (player_resume, player_update).
void player_screen_suspend(bool sleeping) {
    (void)sleeping;
    for (int i = 0; i < 10 && s_backlight_off; i++) {  // no next frame here: a few tries, 50 ms at most
        if (i) svcSleepThread(5 * 1000 * 1000);
        backlight(true);
    }
    player_suspend();
}

void player_screen_resume(void) { player_resume(); }

static void woke(void) {
    s_idle_since = g_time;
    s_chrome_until = g_time + CHROME_SECS;
    backlight(true);
}

// ---- input ------------------------------------------------------------------------------------------

static void seek_by(float d) {
    float base = s_seek_target >= 0 ? s_seek_target : player_position();
    float dur = player_info()->duration;
    float t = base + d;
    if (t < 0) t = 0;
    if (dur > 0 && t > dur - 1) t = dur - 1;
    s_seek_target = t;
    s_seek_at = g_time + 0.22f;
    sfx_play(SFX_MOVE);
    s_last_secs = -1;
}

static void seek_now(float t) {  // a jump to an exact point (chapter, SponsorBlock, the seek bar)
    s_seek_target = -1;
    player_seek(t);
}

static void seek_tick(void) {
    if (s_seek_target < 0 || g_time < s_seek_at) return;
    player_seek(s_seek_target);
    s_seek_target = -1;
    s_last_secs = -1;
}

static void chapter_step(int dir) {
    const PlayerInfo* in = player_info();
    if (in->nchapters < 2) return;
    float pos = player_position();
    int cur = player_chapter_at(pos);
    int to = cur + dir;
    // Back within the first few seconds of a chapter goes to the one before; later, to its start.
    if (dir < 0 && cur >= 0 && pos - in->chapters[cur].t > 3) to = cur;
    if (to < 0 || to >= in->nchapters) {
        sfx_play(SFX_ERROR);
        return;
    }
    seek_now(in->chapters[to].t);
    sfx_play(SFX_MOVE);
    app_toast(in->chapters[to].title, ui_ic_skip_idx, acc());
    s_last_secs = -1;
}

static void go_back(void) {
    sfx_play(SFX_BACK);
    backlight(true);
    PlayerState st = player_state();
    // Still going (or loading): keep playing, small, while the user looks around.
    s_minimized = st == PL_PLAYING || st == PL_BUFFERING || st == PL_PAUSED || st == PL_OPENING;
    if (!s_minimized) player_close();
    s_autoplay_at = -1;
    app_set_screen(&SCREEN_HOME);
}

static void set_tab(int t) {
    if (t < 0 || t >= TAB_N || t == s_tab) return;
    s_tab = t;
    spring_to(&s_tab_lens, (float)t);
    spring_init(&s_tab_fade, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_tab_fade, 1.0f);
    sfx_play(SFX_TAB);
    if (t == TAB_NEXT) next_load();
}

static void play_next(int i) {
    if (i < 0 || i >= N.count) return;
    VideoItem v = N.items[i];
    sfx_play(SFX_SELECT);
    player_screen_open(&v);
}

// Hit boxes on the bottom screen
static bool in_rect(float x, float y, float rx, float ry, float rw, float rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void act_box(int slot, float* x, float* w) {
    int n = visible_actions();
    *w = (BOT_W - 16 - (n - 1) * 6) / (float)n;
    *x = 8 + slot * (*w + 6);
}

static float chan_y(void) { return CONTENT_Y + 4 + (s_title.valid ? s_title.h : 18) + 6; }

static int control_at(float x, float y) {
    if (in_rect(x, y, 4, 4, 44, 36)) return C_BACK;
    if (in_rect(x, y, TABS_X, TABS_Y - 2, TABS_W, TABS_H + 4)) return C_TAB0 + (int)((x - TABS_X) / (TABS_W / TAB_N));
    if (s_tab == TAB_PLAYING) {
        if (in_rect(x, y, BOT_W - 8 - SUB_W, chan_y() - 2, SUB_W, 28)) return C_SUB;
        if (in_rect(x, y, BOT_W * 0.5f - 30, CTRL_Y, 60, 52)) return C_PLAY;
        if (in_rect(x, y, BOT_W * 0.5f - 112, CTRL_Y + 6, 68, 40)) return C_REW;
        if (in_rect(x, y, BOT_W * 0.5f + 44, CTRL_Y + 6, 68, 40)) return C_FWD;
        for (int slot = 0; slot < visible_actions(); slot++) {
            float ax, aw;
            act_box(slot, &ax, &aw);
            if (in_rect(x, y, ax, ACT_Y, aw, ACT_H)) return action_at_slot(slot);
        }
    } else if (s_tab == TAB_DETAILS) {
        float cy = y + s_det_scroll.pos;
        float base = CONTENT_Y + 4 + s_det_title.h + 4 + 18 + 18 + 12;
        const PlayerInfo* in = player_info();
        if (in->nchapters > 1) {
            float top = base + 20;
            int n = in->nchapters < 24 ? in->nchapters : 24;
            if (cy >= top && cy < top + n * 28) return C_CHAPTER0 + (int)((cy - top) / 28);
        }
        if (cy >= s_det_h - 40 && cy < s_det_h - 6) return C_DEBUG;
    } else {
        if (in_rect(x, y, 8, CONTENT_Y, BOT_W - 16, 32)) return C_AUTOPLAY;
        float cy = y + s_next_scroll.pos - NEXT_TOP;
        int i = (int)floorf(cy / NEXT_ROW);
        if (y > CONTENT_Y + 34 && cy >= 0 && i >= 0 && i < N.count) return C_NEXT0 + i;
    }
    return -1;
}

static void press(int c) {
    if (c >= C_TAB0 && c < C_TAB0 + TAB_N) {
        set_tab(c - C_TAB0);
        return;
    }
    if (c >= C_CHAPTER0 && c < C_CHAPTER0 + 24) {
        const PlayerInfo* in = player_info();
        int i = c - C_CHAPTER0;
        seek_now(in->chapters[i].t);
        sfx_play(SFX_SELECT);
        s_last_secs = -1;
        return;
    }
    if (c >= C_NEXT0 && c < C_NEXT0 + NEXT_MAX) {
        int i = c - C_NEXT0;
        if (i == N.sel) play_next(i);
        else {
            N.sel = i;
            spring_to(&N.hl, (float)i * NEXT_ROW);
            sfx_play(SFX_MOVE);
        }
        return;
    }
    switch (c) {
        case C_BACK: go_back(); break;
        case C_PLAY:
            // A double press on a video in a list: the second press lands here while the video is
            // still starting. Pausing then would leave a black screen; ignore it until it plays.
            if (!player_started() && (player_state() == PL_OPENING || player_state() == PL_BUFFERING)) break;
            player_toggle_pause();
            spring_kick(&s_play_pop, 6.0f);
            sfx_play(player_state() == PL_PAUSED ? SFX_SELECT : SFX_BACK);
            break;
        case C_REW: seek_by((float)-g_config.skip_short); break;
        case C_FWD: seek_by((float)g_config.skip_short); break;
        case C_SUB: toggle_sub(); break;
        case C_DEBUG: toggle_debug(); break;
        case C_AUTOPLAY:
            g_config.autoplay = !g_config.autoplay;
            config_save_async();
            sfx_play(g_config.autoplay ? SFX_ON : SFX_OFF);
            if (!g_config.autoplay) s_autoplay_at = -1;
            break;
        case ACT_LIKE: toggle_like(); break;
        case ACT_LATER: toggle_later(); break;
        case ACT_QUALITY: cycle_quality(); break;
        case ACT_DOWNLOAD: dsheet_open(); break;
        default: break;
    }
}

// SponsorBlock: skip a marked part once when playback reaches it (a seek back into it plays it),
// or offer to (START), or just show it, as Settings says.
static void sponsor_tick(PlayerState st) {
    s_ask_seg = -1;
    if (g_config.sb_mode == SB_OFF || g_config.sb_mode == SB_MARK || st != PL_PLAYING) return;
    const PlayerInfo* in = player_info();
    float pos = player_position();
    for (int i = 0; i < in->nskips && i < 32; i++) {
        if (!seg_wanted(i)) continue;
        if (pos >= in->skips[i].b) {
            s_skipped |= 1u << i;  // already past (resumed or seeked beyond)
            continue;
        }
        if (pos < in->skips[i].a || pos >= in->skips[i].b - 1.0f) continue;
        if (g_config.sb_mode == SB_ASK) {
            s_ask_seg = i;
            return;
        }
        if (s_skipped & (1u << i) || pos >= in->skips[i].a + 1.5f) continue;
        s_skipped |= 1u << i;
        seek_now(in->skips[i].b);
        int c = seg_cat(i);
        app_toast(c >= 0 ? SB_SKIPPED[c] : "Skipped", ui_ic_skip_idx, c >= 0 ? SB_COLOR[c] : acc());
        sfx_play(SFX_MOVE);
        return;
    }
}

static void autoplay_tick(PlayerState st) {
    if (st != PL_ENDED || !g_config.autoplay) {
        if (st != PL_ENDED) s_autoplay_at = -1;
        return;
    }
    if (N.count == 0) {
        next_load();
        return;
    }
    if (s_autoplay_at < 0) {
        s_autoplay_at = g_time + AUTOPLAY_SECS;
        s_last_secs = -1;
        sfx_play(SFX_TOAST);
    }
    if (g_time >= s_autoplay_at) play_next(0);
}

static int dir_from_input(const Input* in) {
    int dir = 0;
    if (in->down & KEY_DUP) dir = -1;
    if (in->down & KEY_DDOWN) dir = 1;
    return dir;
}

static void update(const Input* in, float dt) {
    spring_step(&s_play_pop, dt);
    spring_step(&s_sub_pop, dt);
    spring_step(&s_tab_lens, dt);
    spring_step(&s_tab_fade, dt);
    spring_step(&N.hl, dt);
    for (int i = 0; i < ACT_N; i++) spring_step(&s_act_pop[i], dt);
    scroller_step(&s_det_scroll, dt);
    scroller_step(&s_next_scroll, dt);
    player_update();
    prof_mark("player");
    PlayerState st = player_state();
    bool was_dim = s_dim > 0.3f || s_backlight_off;
    if (in->down || in->touch_began) woke();
    if (was_dim && in->touch_began) s_wake_touch = true;  // this touch only wakes the screen
    {
        bool want = g_config.dim_secs > 0 && !s_qsheet && st != PL_ERROR && g_time - s_idle_since > g_config.dim_secs;
        float step = want ? dt / 0.9f : dt / 0.15f;  // dims slowly, wakes at once
        s_dim += fmaxf(-step, fminf(step, (want ? 1.0f : 0.0f) - s_dim));
    }
    art_tick();
    prof_mark("player screen: picture");

    spring_step(&s_dshow, dt);
    spring_step(&s_dhl, dt);
    if (offline_rev() != s_dl_rev_seen) {  // the Download button says how far it is
        s_dl_rev_seen = offline_rev();
        s_labels_for_info = false;
    }
    if (s_dsheet) {
        int dir = (in->down & (KEY_DUP | KEY_CPAD_UP)) ? -1 : (in->down & (KEY_DDOWN | KEY_CPAD_DOWN)) ? 1 : 0;
        if (dir && s_dpick + dir >= 0 && s_dpick + dir < DL_N) {
            s_dpick += dir;
            spring_to(&s_dhl, (float)s_dpick);
            sfx_play(SFX_MOVE);
        }
        if (in->down & KEY_A) dsheet_pick(s_dpick);
        else if (in->down & KEY_B) {
            s_dsheet = false;
            sfx_play(SFX_CLOSE);
        } else if (in->touch_ended && in->moved < 10) {
            float top = BOT_H - 30 - DL_N * QROW;
            int i = (int)((in->ty - top) / QROW);
            if (in->ty >= top && i >= 0 && i < DL_N) {
                if (i == s_dpick) dsheet_pick(i);
                else {
                    s_dpick = i;
                    spring_to(&s_dhl, (float)i);
                    sfx_play(SFX_MOVE);
                }
            } else if (in->ty < top - 40) {
                s_dsheet = false;
                sfx_play(SFX_CLOSE);
            }
        }
        if (!s_labels_for_info && player_info()->ready) build_labels();
        build_time_labels();
        return;
    }
    spring_step(&s_qshow, dt);
    spring_step(&s_qhl, dt);
    if (s_qsheet) {
        int dir = (in->down & (KEY_DUP | KEY_CPAD_UP)) ? -1 : (in->down & (KEY_DDOWN | KEY_CPAD_DOWN)) ? 1 : 0;
        if (dir && s_qpick + dir >= 0 && s_qpick + dir < QUALITY_COUNT) {
            s_qpick += dir;
            spring_to(&s_qhl, (float)s_qpick);
            sfx_play(SFX_MOVE);
        }
        if (in->down & (KEY_A | KEY_SELECT)) set_quality(QUALITY_ORDER[s_qpick]);
        else if (in->down & KEY_B) {
            s_qsheet = false;
            sfx_play(SFX_CLOSE);
        } else if (in->touch_ended && in->moved < 10) {
            float top = BOT_H - 16 - QUALITY_COUNT * QROW;
            int i = (int)((in->ty - top) / QROW);
            if (in->ty >= top && i >= 0 && i < QUALITY_COUNT) {
                if (i == s_qpick) set_quality(QUALITY_ORDER[i]);
                else {
                    s_qpick = i;
                    spring_to(&s_qhl, (float)i);
                    sfx_play(SFX_MOVE);
                }
            } else if (in->ty < top - 40) {
                s_qsheet = false;
                sfx_play(SFX_CLOSE);
            }
        }
        if (!s_labels_for_info && player_info()->ready) build_labels();
        build_time_labels();
        return;
    }
    if (st == PL_ERROR) {
        if (in->down & KEY_A) {
            sfx_play(SFX_SELECT);
            amb_restart();
            player_open(s_item.id, s_item.title, s_item.channel, pick_quality(), -1);
        }
        if (in->down & KEY_B) go_back();
        return;
    }
    if (in->down & KEY_B) {
        if (s_autoplay_at > 0) {  // B first cancels the countdown
            s_autoplay_at = -1;
            g_config.autoplay = false;
            sfx_play(SFX_CLOSE);
            app_toast("Autoplay off for now", ui_ic_close_idx, acc());
            return;
        }
        go_back();
        return;
    }
    float short_s = (float)g_config.skip_short, long_s = (float)g_config.skip_long;
    if (in->down & KEY_A) {
        if (s_autoplay_at > 0) play_next(0);
        else if (s_tab == TAB_NEXT && N.count > 0) play_next(N.sel);
        else press(C_PLAY);
    }
    if (in->down & (KEY_DLEFT | KEY_ZL)) seek_by(-short_s);
    if (in->down & (KEY_DRIGHT | KEY_ZR)) seek_by(short_s);
    if (in->down & KEY_L) seek_by(-long_s);
    if (in->down & KEY_R) seek_by(long_s);
    if (in->down & KEY_X) toggle_debug();
    if (in->down & KEY_Y) toggle_later();
    if (in->down & KEY_SELECT) cycle_quality();
    if ((in->down & KEY_START) && s_ask_seg >= 0) {
        s_skipped |= 1u << s_ask_seg;
        seek_now(player_info()->skips[s_ask_seg].b);
        sfx_play(SFX_SELECT);
        s_ask_seg = -1;
    }
    if (in->down & KEY_CPAD_RIGHT) set_tab(s_tab + 1);
    if (in->down & KEY_CPAD_LEFT) set_tab(s_tab - 1);
    int dir = dir_from_input(in);
    if (in->down & KEY_CPAD_UP) dir = -1;
    if (in->down & KEY_CPAD_DOWN) dir = 1;
    if (dir) {
        if (s_tab == TAB_PLAYING) chapter_step(dir);
        else if (s_tab == TAB_DETAILS) scroller_scroll_to(&s_det_scroll, s_det_scroll.pos + dir * 60);
        else if (N.count > 0) {
            int i = N.sel + dir;
            if (i >= 0 && i < N.count) {
                N.sel = i;
                spring_to(&N.hl, i * NEXT_ROW);
                sfx_play(SFX_MOVE);
                float row = NEXT_TOP + i * NEXT_ROW;
                if (row - s_next_scroll.pos < NEXT_TOP) scroller_scroll_to(&s_next_scroll, row - NEXT_TOP);
                else if (row + NEXT_ROW - s_next_scroll.pos > BOT_H - 6) scroller_scroll_to(&s_next_scroll, row + NEXT_ROW - BOT_H + 6);
            }
        }
    }

    // Touch: scrub bar, lists (drag to scroll), or a control.
    float dur = player_info()->duration;
    Scroller* sc = s_tab == TAB_DETAILS ? &s_det_scroll : s_tab == TAB_NEXT ? &s_next_scroll : NULL;
    if (s_wake_touch) {
        if (in->touch_ended || !in->touching) s_wake_touch = false;
    } else if (in->touch_began) {
        s_scrubbing = s_tab == TAB_PLAYING && dur > 0 && in_rect(in->tx, in->ty, BAR_X - 8, BAR_Y - 14, BAR_W + 16, 30);
        s_press = s_scrubbing ? -1 : control_at(in->tx, in->ty);
        s_dragging = sc && in->ty > CONTENT_Y;
        if (s_dragging) scroller_touch_begin(sc, in->ty);
    }
    if (s_dragging && in->touching && in->moved > 5) {
        scroller_touch_move(sc, in->ty, dt);
        s_press = -1;
    }
    if (s_scrubbing && in->touching) {
        float k = (in->tx - BAR_X) / BAR_W;
        s_scrub_t = fmaxf(0, fminf(1, k)) * dur;
        s_last_secs = -1;
    }
    if (in->touch_ended) {
        if (s_dragging) scroller_touch_end(sc);
        if (s_scrubbing) {
            seek_now(s_scrub_t);
            sfx_play(SFX_TICK);
        } else if (s_press >= 0 && control_at(in->tx, in->ty) == s_press && in->moved < 12) {
            press(s_press);
        }
        s_scrubbing = s_dragging = false;
        s_press = -1;
    }

    seek_tick();
    sponsor_tick(st);
    autoplay_tick(st);

    // Auto quality: two stalls within a minute steps down for the rest of the video.
    PlayerStats ps;
    player_stats(&ps);
    if (ps.stalls > s_stalls_seen) {
        if (g_config.quality == QUALITY_AUTO) {
            if (g_time - s_stall_window > 60) s_stall_window = g_time;
            else if (strcmp(player_info()->quality, "low") != 0) {
                s_auto_kbps = 1000;  // remembered for the next video too
                app_toast("Switched to Data saver for smoother playback", ui_ic_settings_idx, TH_CAUTION);
                snprintf(s_switch_text, sizeof s_switch_text, "Switching to Data saver");
                player_switch_quality("low");
            }
        } else if (g_config.playback_plus && !player_info()->audio_only) {
            step_down_after_stall(&ps);
        }
        s_stalls_seen = ps.stalls;
    }

    // Playback+ with Autoplay: near the end (everything loaded), the next video gets ready, so it
    // starts the moment this one ends.
    if (g_config.playback_plus && g_config.autoplay && N.count > 0 && player_info()->ready &&
        strcmp(s_next_ready_for, player_info()->id) != 0 && player_info()->duration > 0 &&
        player_position() > player_info()->duration - 30.0f && player_prepare(N.items[0].id, pick_quality()))
        snprintf(s_next_ready_for, sizeof s_next_ready_for, "%s", player_info()->id);

    // Battery saver: at the Dim bottom screen time the bottom screen turns off instead of dimming
    // (Never keeps it on).
    bool quiet = g_config.dim_secs > 0 && g_time - s_idle_since > g_config.dim_secs && !s_qsheet;
    bool going = st == PL_PLAYING || st == PL_BUFFERING;  // a short wait for data keeps it dark
    if (g_config.battery_saver && going && quiet) backlight(false);
    if (!going || !quiet) backlight(true);

    if (player_info()->rev != s_rev_seen) {  // the like, saved or SponsorBlock parts arrived
        s_rev_seen = player_info()->rev;
        s_labels_for_info = false;
    }
    if (!s_labels_for_info && player_info()->ready) build_labels();
    prof_mark("player screen: labels");
    // The Details tab (a long description to lay out) waits until it's opened, so it never holds up
    // the start of a video or a picture while it plays.
    if (!s_det_built && player_info()->ready && s_tab == TAB_DETAILS) build_details();
    prof_mark("player screen: details");
    if (player_info()->ready && !N.loaded && !N.loading && g_time - s_idle_since > 1.5f) next_load();
    if (s_tab == TAB_NEXT || s_autoplay_at > 0) next_thumbs();
    build_time_labels();
    if (g_config.stats_nerds) build_stats();
    prof_mark("player screen: the rest");
}

// ---- drawing ----------------------------------------------------------------------------------------

static void draw_hints(void) {
    char s1[16], s2[16];
    snprintf(s1, sizeof s1, "%d s", g_config.skip_short);
    snprintf(s2, sizeof s2, "%d s", g_config.skip_long);
    bool paused = player_state() == PL_PAUSED || player_state() == PL_ENDED;
    Hint h[8];
    int n = 0;
    h[n++] = (Hint){BTN_A, BTN_NONE, paused ? "Play" : "Pause"};
    h[n++] = (Hint){BTN_ZL, BTN_ZR, s1};
    h[n++] = (Hint){BTN_L, BTN_R, s2};
    if (player_info()->nchapters > 1 && s_tab == TAB_PLAYING) h[n++] = (Hint){BTN_DPAD_UD, BTN_NONE, "Chapters"};
    h[n++] = (Hint){BTN_Y, BTN_NONE, player_info()->saved ? "Unsave" : "Later"};
    h[n++] = (Hint){BTN_SELECT, BTN_NONE, "Quality"};
    h[n++] = (Hint){BTN_X, BTN_NONE, "Debug"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Home (keeps playing)"};
    hints_draw(h, n, true);
}

// Audio only: the picture, over a blurred copy of itself, with a small sound meter under it.
static void draw_art(PlayerState st, float caption_a) {
    float old = draw_alpha();
    float bw = TOP_H * 16.0f / 9.0f, bx = (TOP_W - bw) * 0.5f;
    if (s_art_back.state == THUMB_READY) {
        draw_set_alpha(old * art_fade(&s_art_back));
        draw_image(thumb_image(&s_art_back), bx, 0, bw, TOP_H, 1.0f);
        draw_ambient_light(0, 0, TOP_W, TOP_H, s_art_back.pal, 1.0f, g_config.reduce_motion ? 0.0f : g_time);
        draw_set_alpha(old);
    }
    draw_shadow(ART_X + 4, ART_Y + 8, ART_W - 8, ART_H - 6, 1.0f, 0x99000000u);
    draw_rrect(ART_X, ART_Y, ART_W, ART_H, TH_RADIUS_LG, TH_BG_RAISED);
    if (s_art.state == THUMB_READY) draw_image_rounded(thumb_image(&s_art), ART_X, ART_Y, ART_W, ART_H, TH_RADIUS_LG, art_fade(&s_art));
    else if (s_art.state != THUMB_FAILED) draw_skeleton(ART_X, ART_Y, ART_W, ART_H, TH_RADIUS_LG, g_time);
    draw_rring(ART_X, ART_Y, ART_W, ART_H, TH_RADIUS_LG, 0x33FFFFFFu, 0x0DFFFFFFu);
    // Three bars that move while the sound plays, then "Audio only".
    float total = 3 * 4 + 2 * 3 + 8 + s_art_label.w;
    float x = floorf(TOP_W * 0.5f - total * 0.5f), cy = ART_Y + ART_H + (TOP_H - ART_Y - ART_H) * 0.5f;
    bool moving = st == PL_PLAYING && !g_config.reduce_motion;
    if (caption_a <= 0.01f) return;  // the button legend is in its place
    draw_set_alpha(old * caption_a);
    for (int i = 0; i < 3; i++) {
        float h = moving ? 4 + 9 * (0.5f + 0.5f * sinf(g_time * (6.0f + i * 2.3f) + i * 1.9f)) : (st == PL_PLAYING ? 9 : 4);
        draw_rrect(x + i * 7, cy - h * 0.5f, 4, h, 2, acc());
    }
    label_draw(&s_art_label, x + 3 * 4 + 2 * 3 + 8, cy - s_art_label.h * 0.5f, TH_MEDIA_LABEL_SECONDARY);
    draw_set_alpha(old);
}

// Ambient mode: a blurred, live copy of the picture lights the space around it on the top screen
// and spills onto the bottom screen, like a TV's light falling on the wall under it.
static float s_amb_a;            // fades in when there's a picture to follow, out when there isn't
static const Thumb* s_amb_src;   // Audio only: the cover picture being followed
#define SPILL_H 176.0f           // how far down the bottom screen the light reaches
#define SPILL_REACH 0.6f         // how much of the picture (up from its lower edge) the spill mirrors

// A new video: the light starts from nothing and fades in with the first picture.
static void amb_restart(void) {
    ambient_reset();
    s_amb_a = 0.0f;
    s_amb_src = NULL;
}

// Where the picture is on the top screen (Audio only: the blurred cover behind the card).
static void amb_rect(float* px, float* py, float* pw, float* ph) {
    if (audio_mode()) {
        *pw = TOP_H * 16.0f / 9.0f;
        *ph = TOP_H;
        *px = (TOP_W - *pw) * 0.5f;
        *py = 0.0f;
        return;
    }
    const PlayerInfo* in = player_info();
    int vw = in->vis_w > 0 ? in->vis_w : 400, vh = in->vis_h > 0 ? in->vis_h : 225;
    float sc = fminf((float)TOP_W / vw, (float)TOP_H / vh);
    *pw = vw * sc;
    *ph = vh * sc;
    *px = (TOP_W - *pw) * 0.5f;
    *py = (TOP_H - *ph) * 0.5f;
}

// Once a frame before the screens draw (app_prerender): the newest frame to the GPU, and its blur.
void player_screen_prerender(void) {
    bool fresh = player_upload();
    bool have = false;
    if (g_config.ambient) {
        C2D_Image img;
        if (audio_mode()) {
            const Thumb* t = s_art.state == THUMB_READY ? &s_art : s_art_back.state == THUMB_READY ? &s_art_back : NULL;
            if (t) {
                img = thumb_image(t);
                ambient_update(&img, t != s_amb_src);
                s_amb_src = t;
                have = true;
            }
        } else if (player_image(&img)) {
            ambient_update(&img, fresh);
            have = true;
        }
    }
    float goal = have && ambient_ready() ? 1.0f : 0.0f;
    s_amb_a += (goal - s_amb_a) * (goal > s_amb_a ? 0.045f : 0.12f);  // in gently, out quickly
    if (s_amb_a < 0.004f) s_amb_a = 0.0f;
}

static bool bg_dark(void) {
    u32 c = TH_BG;
    return (c & 0xFF) * 3 + (c >> 8 & 0xFF) * 6 + (c >> 16 & 0xFF) < 1200;  // luminance under ~120
}

// Top screen, before the picture: the blur fills the screen behind it, and past its edges the
// picture's colours carry on, darkening towards the screen's sides.
static void draw_ambient_top(void) {
    if (s_amb_a <= 0.0f) return;
    float px, py, pw, ph;
    amb_rect(&px, &py, &pw, &ph);
    float a = s_amb_a;
    ambient_draw(0, 0, TOP_W, TOP_H, -px / pw, -py / ph, (TOP_W - px) / pw, (TOP_H - py) / ph, 0.72f, a, a, false);
    u32 k = col_fade(0xFF000000u, 0.6f * a * draw_alpha()), z = 0x00000000u;
    if (px > 2.0f) {
        C2D_DrawRectangle(0, 0, 0.5f, px, TOP_H, k, z, k, z);
        C2D_DrawRectangle(px + pw, 0, 0.5f, TOP_W - px - pw, TOP_H, z, k, z, k);
    }
    if (py > 2.0f) {
        C2D_DrawRectangle(0, 0, 0.5f, TOP_W, py, k, k, z, z);
        C2D_DrawRectangle(0, py + ph, 0.5f, TOP_W, TOP_H - py - ph, z, z, k, k);
    }
}

// Bottom screen, rows y0..y1: the light from the picture's lower part, mirrored down the screen
// and fading out by SPILL_H. Added as light on dark themes, laid over on light ones.
static void draw_spill(float y0, float y1) {
    if (s_amb_a <= 0.0f) return;
    float px, py, pw, ph;
    amb_rect(&px, &py, &pw, &ph);
    float ox = (TOP_W - BOT_W) * 0.5f;  // the bottom screen sits under the middle of the top one
    float u0 = (ox - px) / pw, u1 = (ox + BOT_W - px) / pw;
    float vb = (TOP_H - py) / ph;  // the top screen's lower edge, in picture space
    bool light = bg_dark();
    float peak = (light ? 0.8f : 0.42f) * s_amb_a;
    if (y1 > SPILL_H) y1 = SPILL_H;
    const int n = 4;  // the fade is a curve, drawn in straight pieces
    for (int i = 0; i < n; i++) {
        float s0 = fmaxf(SPILL_H * i / n, y0), s1 = fminf(SPILL_H * (i + 1) / n, y1);
        if (s1 <= s0) continue;
        float t0 = s0 / SPILL_H, t1 = s1 / SPILL_H;
        float f0 = (1.0f - t0) * (1.0f - t0), f1 = (1.0f - t1) * (1.0f - t1);
        ambient_draw(0, s0, BOT_W, s1 - s0, u0, vb - t0 * SPILL_REACH, u1, vb - t1 * SPILL_REACH, 1.0f, peak * f0,
                     peak * f1, light);
    }
}

static void draw_switching_pill(void) {
    float w = s_switching.w + 40;
    draw_rrect(TOP_W * 0.5f - w * 0.5f, 12, w, 26, 13, 0xB0000000u);
    draw_spinner(TOP_W * 0.5f - w * 0.5f + 16, 25, 5, g_time, TH_MEDIA_LABEL);
    label_draw(&s_switching, TOP_W * 0.5f - w * 0.5f + 28, 12 + (26 - s_switching.h) * 0.5f, TH_MEDIA_LABEL);
}

static void draw_top(void) {
    draw_rect(0, 0, TOP_W, TOP_H, 0xFF000000u);
    PlayerState st = player_state();
    bool art = audio_mode();
    if (!art) draw_ambient_top();
    bool legend = (st == PL_PAUSED || st == PL_ENDED || g_time < s_chrome_until) && !g_config.stats_nerds;
    float legend_a = !legend ? 0.0f : (st == PL_PAUSED || st == PL_ENDED) ? 1.0f : fminf(1.0f, (s_chrome_until - g_time) / 0.4f);
    if (art) draw_art(st, 1.0f - legend_a);
    else player_draw(0, 0, TOP_W, TOP_H, draw_alpha());
    bool picture = player_has_picture();
    float mid_y = art ? ART_Y + ART_H * 0.5f : TOP_H * 0.5f;
    if (art) {
        if (st == PL_BUFFERING && player_switching()) {
            draw_switching_pill();
        } else if (st == PL_OPENING || st == PL_BUFFERING) {
            draw_circle(TOP_W * 0.5f, mid_y, 22, 0x88000000u);
            draw_spinner(TOP_W * 0.5f, mid_y, 9, g_time, TH_MEDIA_LABEL);
        }
    } else if (st == PL_OPENING || (st == PL_BUFFERING && !picture)) {
        draw_spinner(TOP_W * 0.5f, TOP_H * 0.5f - 8, 9, g_time, TH_MEDIA_LABEL_SECONDARY);
        label_draw_center(&s_state, TOP_W * 0.5f, TOP_H * 0.5f + 12, TH_MEDIA_LABEL_SECONDARY);
    } else if (st == PL_BUFFERING && player_switching()) {
        draw_switching_pill();
    } else if (st == PL_BUFFERING) {
        draw_circle(TOP_W * 0.5f, TOP_H * 0.5f, 22, 0x88000000u);
        draw_spinner(TOP_W * 0.5f, TOP_H * 0.5f, 9, g_time, TH_MEDIA_LABEL);
    }
    if (st == PL_ERROR) {
        draw_rect(0, 0, TOP_W, TOP_H, TH_SCRIM);
        draw_icon(ui_ic_alert_idx, TOP_W * 0.5f - 14, 70, 28, TH_CAUTION);
        label_draw_center(&s_err, TOP_W * 0.5f, 108, TH_MEDIA_LABEL);
        label_draw_center(&s_err_hint, TOP_W * 0.5f, 150, TH_MEDIA_LABEL_SECONDARY);
        return;
    }
    // A SponsorBlock part this 3DS asks about: a pill in the corner, START skips it.
    if (s_ask_seg >= 0 && s_ask.valid) {
        int c = seg_cat(s_ask_seg);
        float w = s_ask.w + 70, x = TOP_W - w - 10;
        draw_rrect(x, 10, w, 26, 13, 0xC0000000u);
        draw_circle(x + 14, 23, 4, c >= 0 ? SB_COLOR[c] : acc());
        label_draw(&s_ask, x + 24, 10 + (26 - s_ask.h) * 0.5f, TH_MEDIA_LABEL);
        draw_rrect(x + w - 44, 15, 38, 16, 8, 0xE6FFFFFFu);
        label_draw_center(&s_start, x + w - 25, 15 + (16 - s_start.h) * 0.5f, 0xFF000000u);
    }
    // Up next countdown when a video ends.
    if (s_autoplay_at > 0 && N.count > 0) {
        draw_rect(0, 0, TOP_W, TOP_H, 0xA6000000u);
        float k = fminf(1.0f, fmaxf(0.0f, 1.0f - (s_autoplay_at - g_time) / AUTOPLAY_SECS));
        label_draw_center(&s_up_label, TOP_W * 0.5f, 70, TH_MEDIA_LABEL_SECONDARY);
        label_draw_center(&s_up_title, TOP_W * 0.5f, 92, TH_MEDIA_LABEL);
        draw_rrect(TOP_W * 0.5f - 80, 150, 160, 4, 2, 0x40FFFFFFu);
        draw_rrect(TOP_W * 0.5f - 80, 150, 160 * k, 4, 2, acc());
        static const Hint h[] = {{BTN_A, BTN_NONE, "Play now"}, {BTN_B, BTN_NONE, "Cancel"}};
        hints_draw(h, 2, true);
        return;
    }
    // Over the picture after a press, or while paused: the button legend (the title and the
    // seek bar are on the bottom screen).
    bool chrome = st == PL_PAUSED || st == PL_ENDED || g_time < s_chrome_until;
    if (chrome && !g_config.stats_nerds) {
        float fade = st == PL_PAUSED || st == PL_ENDED ? 1.0f : fminf(1.0f, (s_chrome_until - g_time) / 0.4f);
        float old = draw_alpha();
        draw_set_alpha(old * fade);
        if ((picture || art || st == PL_PAUSED) && (st == PL_PAUSED || st == PL_ENDED)) {
            float cy = art ? mid_y : TOP_H * 0.5f - 8;
            draw_circle(TOP_W * 0.5f, cy, 26, art ? 0x88000000u : 0x66000000u);
            draw_icon(st == PL_ENDED ? ui_ic_refresh_idx : ui_ic_play_idx, TOP_W * 0.5f - 12, cy - 12, 24, TH_MEDIA_LABEL);
        }
        draw_hints();
        draw_set_alpha(old);
    }
    if (g_config.stats_nerds && st != PL_IDLE) {
        float h = 11 * 14 + 12;
        draw_rrect(8, 8, TOP_W - 16, h, TH_RADIUS_MD, 0xB8000000u);
        for (int i = 0; i < 11; i++) label_draw(&s_stats[i], 16, 14 + i * 14, TH_MEDIA_LABEL_SECONDARY);
    }
}

// A round glass button: icon (and a small number beside it, for the skip buttons).
static void draw_round(float x, float y, float w, float h, int icon, const Label* l, bool pressed, bool icon_first) {
    draw_glass(x, y, w, h, h * 0.5f, GLASS_REGULAR);
    if (pressed) draw_rrect(x, y, w, h, h * 0.5f, 0x22FFFFFFu);
    float total = 18 + (l && l->valid ? 4 + l->w : 0);
    float ix = x + (w - total) * 0.5f;
    if (l && l->valid && !icon_first) {
        label_draw(l, ix, y + (h - l->h) * 0.5f, TH_GLASS_LABEL_SECONDARY);
        draw_icon(icon, ix + l->w + 4, y + (h - 18) * 0.5f, 18, TH_GLASS_LABEL);
    } else {
        draw_icon(icon, ix, y + (h - 18) * 0.5f, 18, TH_GLASS_LABEL);
        if (l && l->valid) label_draw(l, ix + 22, y + (h - l->h) * 0.5f, TH_GLASS_LABEL_SECONDARY);
    }
}

// An action: icon and label side by side; tinted when on. Pops when pressed.
static void draw_action(float x, float y, float w, float h, int icon, const Label* l, bool on, bool pressed, float pop) {
    float s = 1.0f + fmaxf(-0.06f, fminf(0.1f, pop * 0.015f));
    float sw = w * s, sh = h * s, sx = x - (sw - w) * 0.5f, sy = y - (sh - h) * 0.5f;
    draw_glass(sx, sy, sw, sh, sh * 0.5f, on ? GLASS_TINTED : GLASS_REGULAR);
    if (pressed) draw_rrect(sx, sy, sw, sh, sh * 0.5f, 0x22FFFFFFu);
    u32 c = on ? TH_ON_ACCENT : TH_GLASS_LABEL;
    float total = 18 + (l && l->valid ? 6 + l->w : 0);
    float ix = x + (w - total) * 0.5f;
    draw_icon(icon, ix, y + (h - 18) * 0.5f, 18, c);
    if (l && l->valid) label_draw(l, ix + 24, y + (h - l->h) * 0.5f, on ? TH_ON_ACCENT : TH_GLASS_LABEL_SECONDARY);
}

static void draw_bar(const PlayerInfo* in, float pos) {
    float dur = in->duration;
    float k = dur > 0 ? fminf(1, fmaxf(0, pos / dur)) : 0;
    float lk = dur > 0 ? fminf(1, fmaxf(0, player_loaded_until() / dur)) : 0;
    float bh = s_scrubbing ? 6 : 4;
    float y = BAR_Y - bh * 0.5f;
    draw_rrect(BAR_X, y, BAR_W, bh, bh * 0.5f, TH_FILL_2);
    if (lk > k) draw_rrect(BAR_X, y, BAR_W * lk, bh, bh * 0.5f, TH_FILL_1);
    if (k > 0) draw_rrect(BAR_X, y, fmaxf(bh, BAR_W * k), bh, bh * 0.5f, acc());
    if (dur > 0) {
        // SponsorBlock parts this 3DS looks for, in their colours; then a gap where each chapter starts.
        for (int i = 0; i < in->nskips; i++) {
            if (!seg_wanted(i)) continue;
            float a = BAR_X + BAR_W * fminf(1, in->skips[i].a / dur), b = BAR_X + BAR_W * fminf(1, in->skips[i].b / dur);
            if (b - a < 2) b = a + 2;
            int c = seg_cat(i);
            draw_rect(a, y, b - a, bh, c >= 0 ? SB_COLOR[c] : acc());
        }
        for (int i = 1; i < in->nchapters; i++) {
            float cx = BAR_X + BAR_W * fminf(1, in->chapters[i].t / dur);
            draw_rect(cx - 1, y - 1, 2, bh + 2, TH_BG);
        }
    }
    float kr = s_scrubbing ? 8 : 6;
    draw_shadow(BAR_X + BAR_W * k - kr, BAR_Y - kr + 1, 2 * kr, 2 * kr, 0.2f, 0x55000000u);
    draw_circle(BAR_X + BAR_W * k, BAR_Y, kr, TH_KNOB);
    label_draw(&s_time_l, BAR_X, BAR_Y + 9, TH_LABEL_SECONDARY);
    label_draw_right(&s_time_r, BAR_X + BAR_W, BAR_Y + 9, TH_LABEL_SECONDARY);
    if (s_chapter.valid && s_chapter.w > 0) label_draw_center(&s_chapter, BOT_W * 0.5f, BAR_Y + 9, acc());
}

static void draw_playing(float ox) {
    const PlayerInfo* in = player_info();
    PlayerState st = player_state();
    label_draw(&s_title, 14 + ox, CONTENT_Y + 4, TH_LABEL);
    // The channel, and Subscribe beside it.
    float cy = chan_y();
    label_draw(&s_chan, 14 + ox, cy, TH_LABEL_SECONDARY);
    if (s_meta.valid) label_draw(&s_meta, 14 + ox, cy + s_chan.h, TH_LABEL_TERTIARY);
    float pop = 1.0f + fmaxf(-0.06f, fminf(0.12f, s_sub_pop.x * 0.015f));
    float sw = SUB_W * pop, shh = 26 * pop, sx = BOT_W - 8 - SUB_W - (sw - SUB_W) * 0.5f, sy = cy - 1 - (shh - 26) * 0.5f;
    if (in->subscribed) draw_glass(sx, sy, sw, shh, shh * 0.5f, GLASS_REGULAR);
    else draw_rrect(sx, sy, sw, shh, shh * 0.5f, acc_fill());
    if (s_press == C_SUB) draw_rrect(sx, sy, sw, shh, shh * 0.5f, 0x22FFFFFFu);
    label_draw_center(&s_sub, BOT_W - 8 - SUB_W * 0.5f + ox, cy - 1 + (26 - s_sub.h) * 0.5f,
                      in->subscribed ? TH_GLASS_LABEL_SECONDARY : TH_ON_ACCENT);

    draw_bar(in, s_scrubbing ? s_scrub_t : s_seek_target >= 0 ? s_seek_target : player_position());

    // Transport
    float cx = BOT_W * 0.5f + ox;
    float pp = 1.0f + fmaxf(-0.1f, fminf(0.15f, s_play_pop.x * 0.02f));
    float r = 24 * pp;
    draw_shadow(cx - r, CTRL_Y + 26 - r, 2 * r, 2 * r, 0.6f, 0x66000000u);
    draw_glass(cx - r, CTRL_Y + 26 - r, 2 * r, 2 * r, r, GLASS_TINTED);
    bool playing = st == PL_PLAYING || st == PL_BUFFERING || st == PL_OPENING;
    int icon = st == PL_ENDED ? ui_ic_refresh_idx : playing ? ui_ic_pause_idx : ui_ic_play_idx;
    draw_icon(icon, cx - 12, CTRL_Y + 14, 24, TH_ON_ACCENT);
    draw_round(cx - 112, CTRL_Y + 8, 68, 36, ui_ic_rewind_idx, &s_rew, s_press == C_REW, true);
    draw_round(cx + 44, CTRL_Y + 8, 68, 36, ui_ic_forward_idx, &s_fwd, s_press == C_FWD, false);

    // Actions
    bool liked = strcmp(in->like, "LIKE") == 0;
    char dq[8];
    bool downloaded = in->offline || offline_find(in->id, dq, sizeof dq);
    const int icons[ACT_N] = {liked ? ui_ic_like_on_idx : ui_ic_like_idx,
                              in->saved ? ui_ic_bookmark_on_idx : ui_ic_bookmark_idx,
                              downloaded ? ui_ic_check_idx : ui_ic_download_idx, ui_ic_settings_idx};
    const bool on[ACT_N] = {liked, in->saved, downloaded, false};
    for (int slot = 0; slot < visible_actions(); slot++) {
        int a = action_at_slot(slot);
        float ax, aw;
        act_box(slot, &ax, &aw);
        draw_action(ax + ox, ACT_Y, aw, ACT_H, icons[a], &s_act[a], on[a], s_press == a, s_act_pop[a].x);
    }
}

static void draw_switch(float x, float y, bool on) {
    draw_rrect(x, y, 36, 22, 11, on ? TH_TOGGLE_ON : TH_FILL_1);
    draw_circle(on ? x + 25 : x + 11, y + 11, 9, TH_KNOB);
}

static void draw_details(float ox) {
    const PlayerInfo* in = player_info();
    float y = CONTENT_Y + 4 - s_det_scroll.pos;
    label_draw(&s_det_title, 14 + ox, y, TH_LABEL);
    y += s_det_title.h + 4;
    label_draw(&s_det_meta, 14 + ox, y, TH_LABEL_SECONDARY);
    y += 18;
    label_draw(&s_det_audio, 14 + ox, y, TH_LABEL_TERTIARY);
    y += 18 + 12;
    if (in->nchapters > 1) {
        label_draw(&s_det_ch_head, 14 + ox, y, TH_LABEL_TERTIARY);
        y += 20;
        int cur = player_chapter_at(player_position());
        int n = in->nchapters < 24 ? in->nchapters : 24;
        for (int i = 0; i < n; i++, y += 28) {
            if (y < CONTENT_Y - 28 || y > BOT_H) continue;
            if (i == cur) draw_rrect(8 + ox, y, BOT_W - 16, 26, 9, TH_FILL_SELECTED);
            if (s_press == C_CHAPTER0 + i) draw_rrect(8 + ox, y, BOT_W - 16, 26, 9, 0x22FFFFFFu);
            label_draw(&s_ch_time[i], 16 + ox, y + (26 - s_ch_time[i].h) * 0.5f, i == cur ? acc() : TH_LABEL_TERTIARY);
            label_draw(&s_ch_name[i], 70 + ox, y + (26 - s_ch_name[i].h) * 0.5f, TH_LABEL);
        }
        y += 10;
    }
    if (s_det_desc.valid) {
        label_draw(&s_det_desc_head, 14 + ox, y, TH_LABEL_TERTIARY);
        y += 20;
        label_draw(&s_det_desc, 16 + ox, y, TH_LABEL_SECONDARY);
        y += s_det_desc.h + 10;
    }
    draw_rrect(8 + ox, y, BOT_W - 16, 34, 12, TH_BG_RAISED);
    label_draw(&s_det_debug, 18 + ox, y + (34 - s_det_debug.h) * 0.5f, TH_LABEL);
    draw_switch(BOT_W - 52 + ox, y + 6, g_config.stats_nerds);
}

static void draw_autoplay_row(float ox) {
    // A solid band behind it, with a soft edge: the list scrolls underneath.
    backdrop_part(false, 0, CONTENT_Y - 6, BOT_W, 32 + 10, 1, 1);
    backdrop_part(false, 0, CONTENT_Y + 36, BOT_W, 8, 1, 0);
    draw_rrect(8 + ox, CONTENT_Y, BOT_W - 16, 32, 12, TH_BG_RAISED);
    label_draw(&s_next_head, 18 + ox, CONTENT_Y + 3, TH_LABEL);
    label_draw(&s_next_auto, 18 + ox, CONTENT_Y + 3 + s_next_head.h - 2, TH_LABEL_TERTIARY);
    draw_switch(BOT_W - 52 + ox, CONTENT_Y + 5, g_config.autoplay);
}

static void draw_next(float ox) {
    if (N.count == 0) {
        draw_autoplay_row(ox);
        if (N.loading || !N.loaded) {
            for (int i = 0; i < 2; i++) {
                float ry = NEXT_TOP + i * NEXT_ROW;
                draw_skeleton(12 + ox, ry + 4, NEXT_THUMB_W, NEXT_THUMB_H, TH_RADIUS_SM, g_time);
                draw_skeleton(118 + ox, ry + 8, 170, 10, 5, g_time + 0.1f);
                draw_skeleton(118 + ox, ry + 26, 110, 8, 4, g_time + 0.2f);
            }
        } else {
            label_draw_center(&s_next_empty, BOT_W * 0.5f + ox, 130, TH_LABEL_SECONDARY);
        }
        return;
    }
    float base = NEXT_TOP - s_next_scroll.pos;
    float old = draw_alpha();
    draw_rrect(6 + ox, base + N.hl.x, BOT_W - 12, NEXT_ROW - 2, TH_RADIUS_MD + 2, TH_FILL_SELECTED);
    for (int i = 0; i < N.count; i++) {
        float y = base + i * NEXT_ROW;
        if (y + NEXT_ROW < CONTENT_Y + 34 || y > BOT_H) continue;
        float a = fminf(1.0f, fmaxf(0.0f, (g_time - N.born - i * 0.035f) / 0.24f));
        draw_set_alpha(old * a);
        float ry = g_config.reduce_motion ? y : y + (1 - ease_bezier(TH_EASE_ENTER, a)) * 10;
        const Thumb* t = &N.thumb[i];
        if (t->state == THUMB_READY) draw_image_rounded(thumb_image(t), 12 + ox, ry + 4, NEXT_THUMB_W, NEXT_THUMB_H, TH_RADIUS_SM, 1);
        else draw_skeleton(12 + ox, ry + 4, NEXT_THUMB_W, NEXT_THUMB_H, TH_RADIUS_SM, g_time);
        label_draw(&N.title[i], 118 + ox, ry + 4, TH_LABEL);
        label_draw(&N.meta[i], 118 + ox, ry + 6 + N.title[i].h, TH_LABEL_SECONDARY);
    }
    draw_set_alpha(old);
    draw_autoplay_row(ox);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    draw_shadow(-40, -60, 220, 140, 2.0f, col_fade(acc_fill(), 0.16f));  // a soft glow, like Settings
    draw_spill(0, BOT_H);
    // The tab's content slides in a little from the side it came from.
    float f = fminf(1.0f, fmaxf(0.0f, s_tab_fade.x));
    float ox = g_config.reduce_motion ? 0 : (1.0f - f) * 14.0f * (s_tab_lens.v >= 0 ? 1 : -1);
    float old = draw_alpha();
    draw_set_alpha(old * (0.35f + 0.65f * f));
    if (s_tab == TAB_PLAYING) draw_playing(ox);
    else if (s_tab == TAB_DETAILS) draw_details(ox);
    else draw_next(ox);
    draw_set_alpha(old);

    // Header over the content: back, and the tabs with a lens that travels between them.
    backdrop_part(false, 0, 0, BOT_W, CONTENT_Y - 6, 1, 1);
    backdrop_part(false, 0, CONTENT_Y - 6, BOT_W, 8, 1, 0);
    draw_spill(0, CONTENT_Y - 6);  // the same light again over the header band (it covers what scrolls under it)
    draw_glass(8, 8, 36, 28, 14, GLASS_REGULAR);
    draw_icon(ui_ic_back_idx, 16, 12, 20, TH_GLASS_LABEL);
    if (s_press == C_BACK) draw_rrect(8, 8, 36, 28, 14, 0x22FFFFFFu);
    draw_glass(TABS_X, TABS_Y, TABS_W, TABS_H, TABS_H * 0.5f, GLASS_REGULAR);
    float tw = TABS_W / TAB_N;
    float lx = TABS_X + 2 + s_tab_lens.x * tw;
    draw_rrect_vgrad(lx, TABS_Y + 2, tw - 4, TABS_H - 4, (TABS_H - 4) * 0.5f, 0x30FFFFFFu, 0x18FFFFFFu);
    draw_rring(lx, TABS_Y + 2, tw - 4, TABS_H - 4, (TABS_H - 4) * 0.5f, 0x55FFFFFFu, 0x14FFFFFFu);
    for (int i = 0; i < TAB_N; i++) {
        float near = 1.0f - fminf(fabsf(s_tab_lens.x - i), 1.0f);
        label_draw_center(&s_tab_label[i], TABS_X + tw * (i + 0.5f), TABS_Y + (TABS_H - s_tab_label[i].h) * 0.5f,
                          col_mix(TH_GLASS_LABEL_SECONDARY, TH_GLASS_LABEL, near));
    }
    if (s_qsheet || s_qshow.x > 0.02f) {
        float a = fminf(1.0f, fmaxf(0.0f, s_qshow.x));
        if (!s_qsheet) a = 0;  // closed: gone at once
        if (a > 0.01f) {
            float old2 = draw_alpha();
            draw_set_alpha(old2 * a);
            draw_rect(0, 0, BOT_W, BOT_H, TH_SCRIM);
            float top = BOT_H - 16 - QUALITY_COUNT * QROW;
            float sy = (1.0f - a) * 20.0f;
            draw_glass(10, top - 34 + sy, BOT_W - 20, QUALITY_COUNT * QROW + 42, TH_RADIUS_LG, GLASS_THICK);
            label_draw(&s_qtitle, 24, top - 28 + sy, TH_GLASS_LABEL);
            draw_rrect(16, top + s_qhl.x * QROW + sy, BOT_W - 32, QROW - 2, 10, TH_FILL_SELECTED);
            for (int q = 0; q < QUALITY_COUNT; q++) {  // q: a row (QUALITY_ORDER)
                float y = top + q * QROW + sy;
                label_draw(&s_qname[q], 28, y + (QROW - 2 - s_qname[q].h) * 0.5f, TH_GLASS_LABEL);
                label_draw_right(&s_qnote[q], BOT_W - 50, y + (QROW - 2 - s_qnote[q].h) * 0.5f, TH_GLASS_LABEL_SECONDARY);
                if (QUALITY_ORDER[q] == g_config.quality) draw_icon(ui_ic_check_idx, BOT_W - 44, y + (QROW - 18) * 0.5f, 16, acc());
            }
            draw_set_alpha(old2);
        }
    }
    if (s_dsheet || s_dshow.x > 0.02f) {
        float a = fminf(1.0f, fmaxf(0.0f, s_dshow.x));
        if (!s_dsheet) a = 0;
        if (a > 0.01f) {
            float old2 = draw_alpha();
            draw_set_alpha(old2 * a);
            draw_rect(0, 0, BOT_W, BOT_H, TH_SCRIM);
            float top = BOT_H - 30 - DL_N * QROW;
            float sy = (1.0f - a) * 20.0f;
            draw_glass(10, top - 34 + sy, BOT_W - 20, DL_N * QROW + 58, TH_RADIUS_LG, GLASS_THICK);
            label_draw(&s_dtitle, 24, top - 28 + sy, TH_GLASS_LABEL);
            draw_rrect(16, top + s_dhl.x * QROW + sy, BOT_W - 32, QROW - 2, 10, TH_FILL_SELECTED);
            for (int i = 0; i < DL_N; i++) {
                float y = top + i * QROW + sy;
                label_draw(&s_dname[i], 28, y + (QROW - 2 - s_dname[i].h) * 0.5f, TH_GLASS_LABEL);
                label_draw_right(&s_dnote[i], BOT_W - 28, y + (QROW - 2 - s_dnote[i].h) * 0.5f, TH_GLASS_LABEL_SECONDARY);
            }
            label_draw(&s_dspace, 28, top + DL_N * QROW + 4 + sy, TH_GLASS_LABEL_SECONDARY);
            draw_set_alpha(old2);
        }
    }
    if (N.count > 0 && s_tab != TAB_NEXT) draw_circle(TABS_X + tw * 2.5f + s_tab_label[2].w * 0.5f + 6, TABS_Y + 8, 2.5f, acc());
    if (s_dim > 0.004f) draw_rect(0, 0, BOT_W, BOT_H, (u32)(s_dim * DIM_ALPHA) << 24);
}

// ---- playing on after B: picture-in-picture and the Now playing bar ------------------------------

bool player_mini_active(void) {
    if (!s_minimized) return false;
    PlayerState st = player_state();
    if (st == PL_IDLE || st == PL_ERROR) {
        s_minimized = false;
        return false;
    }
    return true;
}

void player_mini_open(void) {
    if (!player_mini_active()) return;
    s_minimized = false;
    sfx_play(SFX_OPEN);
    app_set_screen(&SCREEN_PLAYER);
}

void player_mini_stop(void) {
    if (!s_minimized) return;
    s_minimized = false;
    player_close();
    art_release();
    sfx_play(SFX_CLOSE);
}

void player_mini_toggle(void) {
    if (!player_mini_active()) return;
    player_toggle_pause();
    sfx_play(player_state() == PL_PAUSED ? SFX_OFF : SFX_ON);
}

// The video in a corner of the top screen (drawing it every frame also keeps the decoder going).
void player_mini_draw_top(void) {
    if (!player_mini_active()) return;
    float w = 128, h = 72, x = TOP_W - w - 10, y = 10;
    draw_shadow(x, y + 3, w, h, 0.5f, 0xA0000000u);
    draw_rect(x, y, w, h, 0xFF000000u);
    if (audio_mode()) {
        if (s_art.state == THUMB_READY) draw_image(thumb_image(&s_art), x, y, w, h, 1.0f);
    } else {
        player_draw(x, y, w, h, draw_alpha());
    }
    draw_rring(x - 1, y - 1, w + 2, h + 2, 6, 0x66FFFFFFu, 0x22FFFFFFu);
    if (player_state() == PL_PAUSED) {
        draw_circle(x + w * 0.5f, y + h * 0.5f, 13, 0x88000000u);
        draw_icon(ui_ic_pause_idx, x + w * 0.5f - 8, y + h * 0.5f - 8, 16, TH_MEDIA_LABEL);
    }
    float dur = player_info()->duration;
    if (dur > 0) draw_rect(x, y + h - 2, w * fminf(1.0f, player_position() / dur), 2, acc());
}

#define MINI_H 40.0f

// The Now playing bar at y on the bottom screen: play/pause, the title (tap to open), stop.
void player_mini_draw_bottom(float y) {
    if (!player_mini_active()) return;
    if (!s_mini_buf) s_mini_buf = C2D_TextBufNew(256);
    static char shown[16];
    if (strcmp(shown, s_item.id) != 0) {
        snprintf(shown, sizeof shown, "%s", s_item.id);
        C2D_TextBufClear(s_mini_buf);
        const PlayerInfo* in = player_info();
        label_make(&s_mini_title, s_mini_buf, F_BODY, in->title[0] ? in->title : s_item.title, BOT_W - 120, 1);
        label_make(&s_mini_sub, s_mini_buf, F_SMALL, "Now playing \xC2\xB7 tap to open", BOT_W - 120, 1);
    }
    draw_shadow(8, y + 2, BOT_W - 16, MINI_H, 0.4f, 0x80000000u);
    draw_glass(8, y, BOT_W - 16, MINI_H, MINI_H * 0.5f, GLASS_THICK);
    bool paused = player_state() == PL_PAUSED;
    draw_circle(30, y + MINI_H * 0.5f, 14, acc_fill());
    draw_icon(paused ? ui_ic_play_idx : ui_ic_pause_idx, 22, y + MINI_H * 0.5f - 8, 16, TH_ON_ACCENT);
    label_draw(&s_mini_title, 52, y + 4, TH_GLASS_LABEL);
    label_draw(&s_mini_sub, 52, y + 6 + s_mini_title.h, TH_GLASS_LABEL_SECONDARY);
    draw_circle(BOT_W - 30, y + MINI_H * 0.5f, 13, TH_FILL_2);
    draw_icon(ui_ic_close_idx, BOT_W - 38, y + MINI_H * 0.5f - 8, 16, TH_GLASS_LABEL);
    float dur = player_info()->duration;
    if (dur > 0) draw_rect(26, y + MINI_H - 3, (BOT_W - 52) * fminf(1.0f, player_position() / dur), 2, acc());
}

// Touch on the bar: true if it was used.
bool player_mini_touch(const Input* in, float y) {
    if (!player_mini_active() || !in->touch_ended || in->moved > 10) return false;
    if (in->ty < y || in->ty > y + MINI_H || in->tx < 8 || in->tx > BOT_W - 8) return false;
    if (in->tx < 50) player_mini_toggle();
    else if (in->tx > BOT_W - 50) player_mini_stop();
    else player_mini_open();
    return true;
}

void player_mini_tick(void) {
    if (!player_mini_active()) return;
    player_update();
    art_tick();
    sponsor_tick(player_state());  // SponsorBlock keeps skipping in the background
}

bool player_mini_hit(float x, float y, float bar_y) {
    return player_mini_active() && y >= bar_y && y <= bar_y + MINI_H && x >= 8 && x <= BOT_W - 8;
}

// ---- lifecycle -------------------------------------------------------------------------------------

static void screen_reset_for(const VideoItem* v);

void player_screen_open_offline(const VideoItem* v, const char* quality) {
    char dir[128];
    offline_dir(v->id, quality, dir, sizeof dir);
    screen_reset_for(v);
    if (!player_open_offline(dir, v->id, v->title, v->channel, quality)) {
        app_toast("This download is damaged: delete it and download it again", ui_ic_alert_idx, TH_CAUTION);
        return;
    }
    if (app_current_screen() == &SCREEN_PLAYER) {
        build_labels();
        woke();
    } else {
        app_set_screen(&SCREEN_PLAYER);
    }
}

void player_screen_open(const VideoItem* v) {
    screen_reset_for(v);
    player_open(v->id, v->title, v->channel, pick_quality(), -1);
    prof_mark("opening a video: player");
    if (app_current_screen() == &SCREEN_PLAYER) {  // from Up next: same screen, new video
        build_labels();
        woke();
    } else {
        app_set_screen(&SCREEN_PLAYER);
    }
}

static void screen_reset_for(const VideoItem* v) {
    s_minimized = false;
    s_dsheet = false;
    s_qsheet = false;
    s_switch_text[0] = 0;
    s_item = *v;
    s_labels_for_info = false;
    s_det_built = false;
    s_last_secs = -1;
    s_stalls_seen = 0;
    s_stall_window = -100;
    s_step_down_at = -100;
    s_skipped = 0;
    s_ask_seg = -1;
    s_dim = 0;
    s_wake_touch = false;
    s_seek_target = -1;
    art_release();
    s_tab = TAB_PLAYING;
    spring_init(&s_tab_lens, 0, TH_SPRING_SNAPPY);
    spring_init(&s_tab_fade, 1, TH_SPRING_SMOOTH);
    scroller_init(&s_det_scroll, BOT_H);
    if (s_next_buf) next_reset();
    prof_mark("opening a video: reset");
    amb_restart();
}

static void enter(void) {
    if (!s_buf) {
        s_buf = C2D_TextBufNew(1536);
        s_dyn = C2D_TextBufNew(512);
        s_stats_buf = C2D_TextBufNew(1280);
        s_det_buf = C2D_TextBufNew(4096);
        s_next_buf = C2D_TextBufNew(4096);
        spring_init(&s_play_pop, 0, TH_SPRING_BOUNCY);
        spring_init(&s_sub_pop, 0, TH_SPRING_BOUNCY);
        for (int i = 0; i < ACT_N; i++) spring_init(&s_act_pop[i], 0, TH_SPRING_BOUNCY);
        spring_init(&N.hl, 0, TH_SPRING_SNAPPY);
        next_reset();
    }
    build_labels();
    s_dim = 0;
    s_wake_touch = false;
    woke();
}

static void leave(void) {
    backlight(true);
    if (!s_minimized) art_release();  // playing on after B keeps it for the corner
    for (int i = 0; i < NEXT_MAX; i++) {
        N.gen[i]++;
        thumb_release(&N.thumb[i]);
    }
    N.loaded = false;
}

const Screen SCREEN_PLAYER = {enter, leave, update, draw_top, draw_bottom};

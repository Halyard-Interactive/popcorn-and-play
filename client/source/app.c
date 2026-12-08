#include "app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/cJSON.h"
#include "core/config.h"
#include "core/crumbs.h"
#include "core/devsync.h"
#include "core/log.h"
#include "core/net.h"
#include "core/prof.h"
#include "core/record.h"
#include "core/offline.h"
#include "core/sfx.h"
#include "core/watchdog.h"
#include "ui/ambient.h"
#include "ui/rooms.h"
#include "core/shot.h"
#include "core/stats.h"
#include "core/update.h"
#include "core/worker.h"
#include "player/player.h"
#include "ui/accent.h"
#include "ui/anim.h"
#include "ui/draw.h"
#include "ui/hints.h"
#include "ui/pics.h"
#include "pic_bits.h"
#include "ui/screens/screens.h"
#include "ui/tex.h"
#include "ui/text.h"
#include "ui/theme.h"
#include "ui.h"

#define STATS_PERIOD 5.0f
#define HEALTH_PERIOD 30.0f

float g_time;
ServerInfo g_server;

// ---- screens ---------------------------------------------------------------

static const Screen* s_screen;
static const Screen* s_prev;
static Spring s_switch;  // 0 -> 1 while a screen change plays

void app_set_screen(const Screen* s) {
    if (s == s_screen) return;
    if (s_prev && s_prev->leave) s_prev->leave();  // a change was still playing
    s_prev = s_screen;
    s_screen = s;
    spring_init(&s_switch, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_switch, 1.0f);
    prof_mark("leaving a screen");
    if (s_screen->enter) s_screen->enter();
    prof_mark("opening a screen");
}

const Screen* app_current_screen(void) { return s_screen; }

// ---- the curtain ---------------------------------------------------------------

#define CLOSE 0.30f
#define SHUT 0.06f
#define OPEN 0.36f

static struct {
    bool on, changed;
    const Screen* to;
    void (*then)(void);
    float t;
} s_curtain;

void app_curtain(const Screen* s, void (*then)(void)) {
    if (g_config.reduce_motion || !pic_ready(PIC_CURTAIN)) {
        app_set_screen(s);
        if (then) then();
        return;
    }
    if (s_curtain.on) return;
    s_curtain.on = true;
    s_curtain.changed = false;
    s_curtain.to = s;
    s_curtain.then = then;
    s_curtain.t = 0;
    sfx_play(SFX_CURTAIN);
}

static void curtain_step(float dt) {
    if (!s_curtain.on) return;
    s_curtain.t += dt;
    if (!s_curtain.changed && s_curtain.t >= CLOSE) {
        s_curtain.changed = true;
        s_curtain.t = CLOSE;  // opening a screen may take a moment: don't jump past it
        app_set_screen(s_curtain.to);
        if (s_prev && s_prev->leave) s_prev->leave();
        s_prev = NULL;
        spring_snap(&s_switch, 1.0f);
    }
    if (s_curtain.t >= CLOSE + SHUT + OPEN) {
        s_curtain.on = false;
        if (s_curtain.then) s_curtain.then();
    }
}

// Two halves from the sides, their folds gathering as they open. Drawn over everything.
static void curtain_draw(bool top) {
    if (!s_curtain.on) return;
    float k = s_curtain.t < CLOSE ? s_curtain.t / CLOSE : s_curtain.t < CLOSE + SHUT ? 1.0f : 1.0f - (s_curtain.t - CLOSE - SHUT) / OPEN;
    k = k * k * (3.0f - 2.0f * k);
    float w = top ? TOP_W : BOT_W, half = w * 0.5f + 2, cw = half * (0.50f + 0.50f * k), out = -(1.0f - k) * half * 0.62f;
    draw_rect(0, 0, w, 240, col_fade(0xFF000000u, 0.45f * k));
    C2D_Image img = pic_image(PIC_CURTAIN, 0);
    const Tex3DS_SubTexture* st = img.subtex;
    float mid = (st->top + st->bottom) * 0.5f;
    for (int side = 0; side < 2; side++) {
        Tex3DS_SubTexture sub = {(u16)(st->width), 240, side ? st->right : st->left, top ? st->top : mid, side ? st->left : st->right, top ? mid : st->bottom};
        C2D_Image part = {img.tex, &sub};
        float x = side ? w - out - cw : out, edge = side ? x : x + cw;
        u32 sh = col_fade(0xFF000000u, 0.5f);
        if (side) C2D_DrawRectangle(edge - 12, 0, 0.5f, 12, 240, 0, sh, 0, sh);
        else C2D_DrawRectangle(edge, 0, 0.5f, 12, 240, sh, 0, sh, 0);
        draw_image(part, x, 0, cw, 240, 1.0f);
    }
}

// ---- toast -------------------------------------------------------------------

static struct {
    char msg[96];
    int icon;
    u32 tint;
    float until;
    Spring show;  // 0 hidden .. 1 shown
    Label label;
    C2D_TextBuf buf;
} s_toast;

void app_toast(const char* msg, int icon, u32 tint) {
    snprintf(s_toast.msg, sizeof s_toast.msg, "%s", msg);
    s_toast.icon = icon;
    s_toast.tint = tint;
    s_toast.until = g_time + 2.6f;
    C2D_TextBufClear(s_toast.buf);
    label_make(&s_toast.label, s_toast.buf, F_HEAD, msg, 238.0f, 2);
    if (s_toast.show.x < 0.05f) s_toast.show.x = 0.0f;
    spring_set(&s_toast.show, TH_SPRING_BOUNCY);
    spring_to(&s_toast.show, 1.0f);
}

static void toast_update(float dt) {
    if (s_toast.show.target > 0.5f && g_time > s_toast.until) {
        spring_set(&s_toast.show, TH_SPRING_SMOOTH);
        spring_to(&s_toast.show, 0.0f);
    }
    spring_step(&s_toast.show, dt);
}

static void toast_draw(void) {
    float k = s_toast.show.x;
    if (k < 0.01f || !s_toast.label.valid) return;
    float a = k > 1.0f ? 1.0f : k;
    float icon_w = s_toast.icon >= 0 ? 28.0f : 0.0f;
    float w = s_toast.label.w + icon_w + 26.0f, h = 16.0f + s_toast.label.h;
    float x = (BOT_W - w) * 0.5f, y = 8.0f - (1.0f - k) * (h + 14.0f);  // drops in from the top edge
    float old = draw_alpha();
    draw_set_alpha(old * a);
    draw_card(x, y, w, h, 10);
    float tx = x + 13;
    if (s_toast.icon >= 0) {
        draw_circle(tx + 10, y + h * 0.5f, 11, s_toast.tint);
        draw_icon(s_toast.icon, tx + 3, y + h * 0.5f - 7, 14, 0xFFFFFFFFu);
        tx += icon_w;
    }
    label_draw(&s_toast.label, tx, y + (h - s_toast.label.h) * 0.5f, TH_INK);
    draw_set_alpha(old);
}

// ---- an achievement ------------------------------------------------------------
// A card comes down over the bottom screen with the reel, its name and the room it opens. One at a time, and
// never during a video: they wait until you're back in the menus.

static struct {
    int award;
    float t;  // since it came, < 0: none
    Label name, what;
    C2D_TextBuf buf;
} s_earned = {.t = -1};
#define EARNED_FOR 4.2f

static void earned_update(const Input* in, float dt) {
    if (s_earned.t >= 0) {
        s_earned.t += dt;
        if (in->touch_began && in->ty < 76 && s_earned.t < EARNED_FOR - 0.3f) s_earned.t = EARNED_FOR - 0.3f;
        if (s_earned.t > EARNED_FOR) s_earned.t = -1;
        return;
    }
    if (s_screen == &SCREEN_PLAYER || s_curtain.on || g_time < 4.0f || (s_screen == &SCREEN_TITLE && !title_ready())) return;
    int i = record_take_new();
    if (i < 0) return;
    if (record_waiting() >= 2) {  // a whole lot at once (the first time, or after a long while): one card for all
        int n = 1;
        for (int k; (k = record_take_new()) >= 0; n++)
            if (AWARDS[k].metal > AWARDS[i].metal) i = k;
        s_earned.award = i;
        s_earned.t = 0;
        if (!s_earned.buf) s_earned.buf = C2D_TextBufNew(160);
        C2D_TextBufClear(s_earned.buf);
        char t[64];
        snprintf(t, sizeof t, "%d achievements earned!", n);
        label_make(&s_earned.name, s_earned.buf, F_TITLE, t, 220, 1);
        label_make(&s_earned.what, s_earned.buf, F_META, "See them on the title screen", 222, 1);
        sfx_play(SFX_AWARD);
        return;
    }
    s_earned.award = i;
    s_earned.t = 0;
    if (!s_earned.buf) s_earned.buf = C2D_TextBufNew(160);
    C2D_TextBufClear(s_earned.buf);
    char t[96];
    label_make(&s_earned.name, s_earned.buf, F_TITLE, AWARDS[i].name, 220, 1);
    if (AWARDS[i].room) snprintf(t, sizeof t, "Earned! It opens %s", ROOMS[room_find(AWARDS[i].room)].name);
    else snprintf(t, sizeof t, "Earned! %s", AWARDS[i].goal);
    label_make(&s_earned.what, s_earned.buf, F_META, t, 222, 1);
    sfx_play(SFX_AWARD);
}

static void earned_draw(void) {
    if (s_earned.t < 0 || !pic_ready(PIC_BITS)) return;
    float k = fminf(1.0f, s_earned.t / 0.35f), out = fmaxf(0.0f, (s_earned.t - (EARNED_FOR - 0.3f)) / 0.3f);
    k = 1 - (1 - k) * (1 - k) * (1 - k);
    float y = -72 + 80 * k - 80 * out * out;
    draw_card(8, y, BOT_W - 16, 60, TH_R_CARD);
    C2D_Image img = pic_image(PIC_BITS, pic_bits_reel0_idx + AWARDS[s_earned.award].metal);
    float turn = g_config.reduce_motion ? 0 : (1 - k) * 6.0f;  // it rolls in
    C2D_DrawImageAtRotated(img, 40, y + 30, 0.5f, turn, NULL, 0.5f, 0.5f);
    label_draw(&s_earned.name, 72, y + 9, TH_INK);
    label_draw(&s_earned.what, 72, y + 33, TH_INK_VALUE);
}

// ---- server status, stats, self-report ---------------------------------------

typedef struct {
    bool ok;
    bool stopped;       // the HOME menu came up in the middle: it says nothing about the PC
    bool via_remote;    // the address that answered
    char remote[136];   // the server's internet address, as it reports it
    char beacon[200];   // where it writes that address
    char look_up[200];  // asked: the gist to read when neither address answers
    char found[136];    // ...and the new address it gave, if that answered
    bool paired;
    ServerInfo info;
} HealthJob;

#ifndef BEACON_URL
#define BEACON_URL ""
#endif
static float s_next_lookup;  // the gist is read at most once a minute

static bool s_health_busy;
static float s_next_health;
static float s_next_stats = STATS_PERIOD;
static char* s_report_json;  // posted once the server answers
static bool s_report_sent;

static void copy_field(char* dst, size_t cap, const cJSON* root, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsString(v) && v->valuestring) snprintf(dst, cap, "%s", v->valuestring);
    else snprintf(dst, cap, "missing");
}

// Home first (faster, and it's how the internet address is learned), then the
// internet address if there is one: the 3DS moves between them by itself.
static void health_run(void* arg, NetCtx* net) {
    HealthJob* j = arg;
    HttpResp r;
    bool was_remote = net_using_remote();
    j->via_remote = false;
    j->ok = net_get_at(net, false, "/health", &r, was_remote ? 2500 : 4000);
    if (!j->ok && net_has_remote()) {
        http_resp_free(&r);
        j->ok = net_get_at(net, true, "/health", &r, 9000);
        j->via_remote = true;
    }
    // Away from home and the internet address changed (the PC's tunnel restarted): the PC writes the
    // new one into a gist; read it, and try there.
    if (!j->ok && j->look_up[0]) {
        HttpResp g;
        if (net_get_public(net, j->look_up, &g, 10000)) {
            cJSON* gj = cJSON_ParseWithLength(g.data, g.len);
            const cJSON* a = cJSON_GetObjectItemCaseSensitive(gj, "softtube");
            if (cJSON_IsString(a) && strncmp(a->valuestring, "https://", 8) == 0 && strlen(a->valuestring) < sizeof j->found) {
                net_set_remote(a->valuestring);
                http_resp_free(&r);
                j->ok = net_get_at(net, true, "/health", &r, 9000);
                j->via_remote = true;
                if (j->ok) snprintf(j->found, sizeof j->found, "%s", a->valuestring);
                log_printf("health: the address gist points at the PC's tunnel; %s", j->ok ? "it answered" : "no answer there yet");
            }
            cJSON_Delete(gj);
        }
        http_resp_free(&g);
    }
    if (j->ok) {
        cJSON* root = cJSON_ParseWithLength(r.data, r.len);
        const cJSON* name = cJSON_GetObjectItemCaseSensitive(root, "name");
        if (root && cJSON_IsString(name) && strcmp(name->valuestring, "ctrtube") == 0) {
            copy_field(j->info.version, sizeof j->info.version, root, "version");
            copy_field(j->info.ytdlp, sizeof j->info.ytdlp, root, "ytdlp");
            copy_field(j->info.ffmpeg, sizeof j->info.ffmpeg, root, "ffmpeg");
            copy_field(j->info.deno, sizeof j->info.deno, root, "deno");
            j->info.paired = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "paired"));
            j->paired = j->info.paired;
            j->info.steps = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "steps"));
            const cJSON* rem = cJSON_GetObjectItemCaseSensitive(root, "remote");
            if (cJSON_IsString(rem) && rem->valuestring) snprintf(j->remote, sizeof j->remote, "%s", rem->valuestring);
            const cJSON* bc = cJSON_GetObjectItemCaseSensitive(root, "beacon");
            if (cJSON_IsString(bc) && bc->valuestring) snprintf(j->beacon, sizeof j->beacon, "%s", bc->valuestring);
            const cJSON* k = cJSON_GetObjectItemCaseSensitive(root, "remote_kind");
            if (cJSON_IsString(k) && k->valuestring) snprintf(j->info.remote_kind, sizeof j->info.remote_kind, "%s", k->valuestring);
            k = cJSON_GetObjectItemCaseSensitive(root, "remote_state");
            if (cJSON_IsString(k) && k->valuestring) snprintf(j->info.remote_state, sizeof j->info.remote_state, "%s", k->valuestring);
            k = cJSON_GetObjectItemCaseSensitive(root, "remote_error");
            if (cJSON_IsString(k) && k->valuestring) snprintf(j->info.remote_error, sizeof j->info.remote_error, "%s", k->valuestring);
        } else {
            j->ok = false;
            snprintf(j->info.error, sizeof j->info.error, "That address isn't a Popcorn & Play PC");
        }
        cJSON_Delete(root);
    } else {
        j->stopped = net_stopped(&r);
        snprintf(j->info.error, sizeof j->info.error, "%s", net_error_text(&r));
    }
    http_resp_free(&r);
}

// After a crash: the last run's breadcrumbs, then any Luma crash dumps (a few).
static void post_crash_info_run(void* arg, NetCtx* net) {
    HttpResp r;
    if (arg) {
        char* text = arg;
        // Tagged so they read as the previous run in the server's log.
        size_t cap = strlen(text) * 2 + 64;
        char* out = malloc(cap);
        if (out) {
            size_t o = 0;
            const char* line = text;
            while (*line && o + 220 < cap) {
                const char* nl = strchr(line, '\n');
                size_t n = nl ? (size_t)(nl - line) : strlen(line);
                o += (size_t)snprintf(out + o, cap - o, "[previous run] %.*s\n", (int)n, line);
                line = nl ? nl + 1 : line + n;
            }
            net_post(net, "/debug/log", "text/plain", out, o, &r, 5000);
            http_resp_free(&r);
            free(out);
        }
    }
    for (int i = 0; i < 3; i++) {
        char path[160];
        if (!crumbs_next_dump(path, sizeof path)) break;
        FILE* f = fopen(path, "rb");
        if (!f) break;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        char* buf = n > 0 && n < 1024 * 1024 ? malloc((size_t)n) : NULL;
        bool ok = buf && fread(buf, 1, (size_t)n, f) == (size_t)n;
        fclose(f);
        const char* name = strrchr(path, '/') + 1;
        char url[96];
        snprintf(url, sizeof url, "/debug/crash?name=%s&build=%u", name, g_app_build);
        if (ok && net_post(net, url, "application/octet-stream", buf, (size_t)n, &r, 10000)) crumbs_dump_sent(path);
        else ok = false;
        http_resp_free(&r);
        free(buf);
        if (!ok) break;
    }
}

static void post_crash_info_done(void* arg) { (void)arg; crumbs_forget(); }

static void post_report_run(void* arg, NetCtx* net) {
    HttpResp r;
    net_post(net, "/debug/report", "application/json", arg, strlen(arg), &r, 5000);
    http_resp_free(&r);
}

static void free_done(void* arg) { free(arg); }

static void health_done(void* arg) {
    HealthJob* j = arg;
    bool was_online = g_server.online;
    if (j->stopped) {
        s_health_busy = false;
        s_next_health = g_time;
        free(j);
        return;
    }
    if (j->ok) {
        bool switched = j->via_remote != net_using_remote();
        net_use_remote(j->via_remote);
        if (j->found[0] && strcmp(j->found, g_config.remote) != 0) {  // found again through the gist
            snprintf(g_config.remote, sizeof g_config.remote, "%s", j->found);
            config_save_async();
            app_toast("Found your PC over the internet", ui_ic_server_idx, TH_INK_GOOD);
        }
        if (j->paired && j->beacon[0] && strcmp(j->beacon, g_config.beacon) != 0) {
            snprintf(g_config.beacon, sizeof g_config.beacon, "%s", j->beacon);
            config_save_async();
        }
        // At home the server tells a paired 3DS its internet address (or that it has none).
        if (!j->via_remote && j->paired &&
            (strcmp(j->remote, g_config.remote) != 0 || strcmp(j->info.remote_kind, g_config.remote_kind) != 0)) {
            bool was_ready = g_config.remote[0] != 0;
            snprintf(g_config.remote, sizeof g_config.remote, "%s", j->remote);
            snprintf(g_config.remote_kind, sizeof g_config.remote_kind, "%s", j->remote[0] ? j->info.remote_kind : "");
            net_set_remote(g_config.remote);
            config_save_async();
            if (!was_ready && g_config.remote[0])
                app_toast("Away from home is ready: this works outside your Wi-Fi too", ui_ic_server_idx, TH_INK_GOOD);
        }
        g_server = j->info;
        g_server.online = true;
        if (switched && g_server.checked)
            app_toast(j->via_remote ? "Connected over the internet" : "Back on home Wi-Fi", ui_ic_server_idx, acc_fill());
        else if (!was_online && g_server.checked) app_toast("Back online", ui_ic_check_idx, TH_INK_GOOD);
        static bool crash_info_sent;
        if (!crash_info_sent) {
            crash_info_sent = true;
            job_submit(Q_BULK, post_crash_info_run, post_crash_info_done, (void*)crumbs_previous());
        }
        if (s_report_json && !s_report_sent) {
            s_report_sent = true;
            if (!job_submit(Q_API, post_report_run, free_done, s_report_json)) free(s_report_json);
            s_report_json = NULL;
        }
    } else {
        g_server.online = false;
        snprintf(g_server.error, sizeof g_server.error, "%s", j->info.error);
    }
    g_server.checked = true;
    s_health_busy = false;
    free(j);
}

void app_check_server(void) {
    if (s_health_busy || !config_has_server()) return;
    HealthJob* j = calloc(1, sizeof *j);
    if (!j) return;
    s_health_busy = true;
    // Not answering lately: this check may read the address gist too (at most once a minute).
    if (g_server.checked && !g_server.online && g_time >= s_next_lookup) {
        snprintf(j->look_up, sizeof j->look_up, "%s", g_config.beacon[0] ? g_config.beacon : BEACON_URL);
        s_next_lookup = g_time + 60.0f;
    }
    if (!job_submit(Q_API, health_run, health_done, j)) {
        s_health_busy = false;
        free(j);
    }
    // Lost the server: look again soon, so the 3DS is back the moment it is (a restart takes seconds).
    s_next_health = g_time + (g_server.checked && !g_server.online ? 5.0f : HEALTH_PERIOD);
}

void app_post_selfreport_when_online(const char* json) {
    free(s_report_json);
    s_report_json = strdup(json);
    s_report_sent = false;
}

typedef struct {
    char stats[1700];
} StatsJob;

static void stats_run(void* arg, NetCtx* net) {
    StatsJob* j = arg;
    HttpResp r;
    if (net_post(net, "/debug/stats", "application/json", j->stats, strlen(j->stats), &r, 3000)) {
        // The reply can carry a command from the laptop (remote debugging).
        if (r.data && strstr(r.data, "\"cmd\":\"shot\"")) shot_request();
        http_resp_free(&r);
        char logs[4096];
        size_t n = log_drain(logs, sizeof logs);
        if (n) net_post(net, "/debug/log", "text/plain", logs, n, &r, 3000);
    }
    http_resp_free(&r);
}

static void stats_tick(void) {
    if (g_time < s_next_stats) return;
    s_next_stats = g_time + STATS_PERIOD;
    if (!config_has_server() || !g_server.online) return;
    StatsJob* j = malloc(sizeof *j);
    if (!j) return;
    char extra[1000];
    ThumbStats ts = thumb_stats_take();
    int n = snprintf(extra, sizeof extra,
             "\"t\":%.1f,\"net_core\":%d,\"build\":%u,\"thumb_batches\":%d,\"thumb_items\":%d,"
             "\"thumb_sd\":%d,\"thumb_ms\":%.0f,\"thumb_kb\":%u",
             g_time, workers_net_core(), g_app_build, ts.batches, ts.items, ts.from_sd, ts.ms_avg, ts.kb);
    if (n > 0 && n < (int)sizeof extra) player_stats_json(extra + n, (int)sizeof extra - n);
    stats_take_json(j->stats, sizeof j->stats, extra);
    if (!job_submit(Q_API, stats_run, free_done, j)) free(j);
}

// ---- frame-time meter (top screen corner) --------------------------------------

static C2D_TextBuf s_meter_buf;
static Label s_meter;
static float s_meter_next;

static void meter_draw(void) {
    if (!g_config.show_stats) return;
    if (g_time >= s_meter_next) {
        s_meter_next = g_time + 0.5f;
        const StatsView* v = stats_view();
        char t[48];
        snprintf(t, sizeof t, "%.0f fps  %.1f ms  late %d", v->fps, v->work_avg, v->late);
        C2D_TextBufClear(s_meter_buf);
        label_make(&s_meter, s_meter_buf, F_SMALL, t, 200.0f, 1);
    }
    if (!s_meter.valid) return;
    float w = s_meter.w + 12.0f;
    draw_rrect(TOP_W - w - 4, 4, w, 15, 7, 0x99000000u);
    label_draw(&s_meter, TOP_W - w + 2, 6, stats_view()->late ? TH_WARN : TH_LIGHT_SOFT);
}

// ---- main hooks ----------------------------------------------------------------

// HOME menu, applets and sleep: the app is put on hold. Before that the bottom screen gets its light
// back and playback pauses; the watchdog knows the wait is on purpose.
static aptHookCookie s_apt_cookie, s_apt_last;
static dspHookCookie s_dsp_before, s_dsp_after;
static u64 s_home_left, s_home_back;  // the last HOME trip, told to the PC once it's over

static void apt_hook(APT_HookType hook, void* param) {
    (void)param;
    switch (hook) {
        case APTHOOK_ONSUSPEND:
        case APTHOOK_ONSLEEP: {
            // The keyboard is an applet too (it pauses the watchdog before it opens): no DSP steps then.
            bool keyboard = watchdog_paused();
            watchdog_home_begin(hook == APTHOOK_ONSUSPEND && !keyboard && sfx_ready());
            watchdog_pause(true);
            watchdog_home(HOME_SUSPEND, hook == APTHOOK_ONSLEEP ? "going to sleep" : keyboard ? "opening the keyboard"
                                                                                               : "going to the HOME menu");
            // The HOME menu (or another system applet) gets the console to itself: our transfers stop
            // and wait (a flag; nothing waits here). Sleep and the keyboard keep them.
            if (hook == APTHOOK_ONSUSPEND && !keyboard) {
                net_hold(true);
                s_home_left = osGetTime();
                // They leave the socket service within a few milliseconds (core/sockets.c), so it's free for the HOME menu.
                u64 t0 = svcGetSystemTick();
                while (net_active() > 0 && (svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC < 200) svcSleepThread(2 * 1000 * 1000);
            }
            // Only flags and system calls from here on: the system may already have frozen our other
            // threads (one could be holding a lock), so nothing waits on them but a short look at
            // whether they stepped away from the hardware. The pause happens after the return.
            player_screen_suspend(hook == APTHOOK_ONSLEEP);
            watchdog_home(HOME_PAUSED, "player told to stop");
            u64 t0 = svcGetSystemTick();
            while (!player_parked() && (svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC < 300) svcSleepThread(5 * 1000 * 1000);
            bool parked = player_parked();
            static char parked_text[96];
            snprintf(parked_text, sizeof parked_text, "%s (%.0f ms)",
                     parked ? "video and sound threads stopped, decoder off" : "player threads still busy (frozen by the system?)",
                     (svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC);
            watchdog_home(HOME_PARKED, parked_text);
            watchdog_home(HOME_OURS_DONE, "app ready, the libraries hand over next");
            break;
        }
        case APTHOOK_ONRESTORE:
        case APTHOOK_ONWAKEUP:
            watchdog_home(HOME_NONE, hook == APTHOOK_ONWAKEUP ? "awake again" : "back in the app");
            net_hold(false);
            if (s_home_left) s_home_back = osGetTime();
            ambient_reset();
            player_screen_resume();
            watchdog_pause(false);
            break;
        case APTHOOK_ONEXIT:
            net_closing();  // closed from the HOME menu: the threads finish at once
            net_hold(false);
            break;
        default: break;
    }
}

// Registered before the graphics library's own hook, so it runs after it: by then the GPU is idle.
static void apt_last(APT_HookType hook, void* param) {
    (void)param;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP) watchdog_home(HOME_GPU_IDLE, "graphics handed over");
}

// Around the sound library's own DSP hook: one runs just before it, one just after.
static void dsp_before(DSP_HookType hook) {
    if (hook == DSPHOOK_ONSLEEP) watchdog_home(HOME_SOUND_GOING, "handing the sound over");
    else if (hook == DSPHOOK_ONWAKEUP) crumbs_home("taking the sound back");
}
static void dsp_after(DSP_HookType hook) {
    if (hook == DSPHOOK_ONSLEEP) watchdog_home(HOME_SOUND_GONE, "sound handed over, the HOME menu is next");
    else if (hook == DSPHOOK_ONWAKEUP) crumbs_home("sound back");
}

// Dev only (autopilot): run the app's side of going to the HOME menu and coming back, as libctru
// would call the hooks (newest first), for emulators that have no HOME menu.
// The sound library's own hook isn't run (it would really hand the DSP over); ours are, around it.
void app_simulate_home(bool going) {
    apt_hook(going ? APTHOOK_ONSUSPEND : APTHOOK_ONRESTORE, NULL);
    apt_last(going ? APTHOOK_ONSUSPEND : APTHOOK_ONRESTORE, NULL);
    dsp_before(going ? DSPHOOK_ONSLEEP : DSPHOOK_ONWAKEUP);
    dsp_after(going ? DSPHOOK_ONSLEEP : DSPHOOK_ONWAKEUP);
}

void app_early_hooks(void) {
    aptHook(&s_apt_last, apt_last, NULL);
    dspHook(&s_dsp_after, dsp_after);
}

// A video that's full size and short of data: the pictures of lists wait for it.
static bool video_first(void) { return player_hungry() && !player_mini_active(); }

void app_init(void) {
    workers_wait_while(video_first);
    aptHook(&s_apt_cookie, apt_hook, NULL);
    dspHook(&s_dsp_before, dsp_before);  // after the sound library started (sfx_init): runs before its hook
    s_toast.buf = C2D_TextBufNew(128);
    s_meter_buf = C2D_TextBufNew(64);
    hints_init();
    spring_init(&s_toast.show, 0.0f, TH_SPRING_BOUNCY);
    spring_init(&s_switch, 1.0f, TH_SPRING_SMOOTH);
    s_next_health = 0.0f;
}

void app_update(const Input* in, float dt) {
    char dl_msg[96];
    if (offline_take_toast(dl_msg, sizeof dl_msg)) app_toast(dl_msg, ui_ic_download_idx, TH_INK_GOOD);
    curtain_step(dt);
    static Input none;  // nothing is pressed while the curtain moves
    if (s_curtain.on) in = &none;
    spring_step(&s_switch, dt);
    if (s_prev && s_switch.x > 0.98f && spring_settled(&s_switch, 0.01f)) {
        if (s_prev->leave) s_prev->leave();
        s_prev = NULL;
    }
    if (g_time >= s_next_health) app_check_server();
    prof_mark("asking for the PC");
    if (s_home_back) {
        log_printf("home: went to the HOME menu and came back after %.1f s; transfers stopped after %.0f ms", (double)(s_home_back - s_home_left) / 1000.0, (double)net_let_go_ms());
        s_home_left = s_home_back = 0;
    }
    stats_tick();
    prof_mark("stats");
    devsync_tick(g_server.online, s_screen == &SCREEN_HOME && player_state() == PL_IDLE);
    prof_mark("settings sync");
    if (s_screen != &SCREEN_PLAYER) player_mini_tick();
    prof_mark("playing on (mini)");
    update_tick(g_time);
    // Tell the user when an update starts and when it's ready.
    static UpdateState last = UPD_IDLE;
    UpdateState now = update_info()->state;
    if (now != last) {
        if (now == UPD_DOWNLOADING && s_screen != &SCREEN_TITLE) app_toast("Getting a new version", ui_ic_refresh_idx, acc_fill());
        if (now == UPD_READY && s_screen != &SCREEN_TITLE) app_toast("New version ready. START restarts", ui_ic_check_idx, TH_INK_GOOD);
        last = now;
    }
    if (aptCheckHomePressRejected()) app_toast("Installing the new version. HOME works again in a moment", ui_ic_refresh_idx, acc_fill());
    toast_update(dt);
    record_tick();
    earned_update(in, dt);
    prof_mark("updates and toasts");
    if (s_screen && s_screen->update) s_screen->update(in, dt);
    prof_mark("screen");
}

// The old screen fades out, then the new one fades in rising a few pixels:
// two screens of text never overlap. Rides spring-smooth (about 0.45 s).
static void draw_both(bool top) {
    float p = s_switch.x;
    if (p > 1.0f) p = 1.0f;
    if (p < 0.0f) p = 0.0f;
    float out = s_prev ? fmaxf(0.0f, 1.0f - p * 2.2f) : 0.0f;
    float in = s_prev ? fminf(1.0f, fmaxf(0.0f, (p - 0.35f) / 0.65f)) : 1.0f;
    if (s_prev && out > 0.0f) {
        draw_set_alpha(out);
        if (top && s_prev->draw_top) s_prev->draw_top();
        if (!top && s_prev->draw_bottom) s_prev->draw_bottom();
    }
    if (s_screen && in > 0.0f) {
        draw_set_alpha(in);
        float rise = floorf((1.0f - ease_bezier(TH_EASE_ENTER, in)) * 8.0f);
        if (rise > 0) C2D_ViewTranslate(0, rise);
        if (top && s_screen->draw_top) s_screen->draw_top();
        if (!top && s_screen->draw_bottom) s_screen->draw_bottom();
        if (rise > 0) C2D_ViewReset();
    }
    draw_set_alpha(1.0f);
}

void app_prerender(void) {
    if (s_screen == &SCREEN_PLAYER) player_screen_prerender();
}

void app_draw_top(void) {
    draw_both(true);
    if (s_screen != &SCREEN_PLAYER) player_mini_draw_top();
    curtain_draw(true);
    meter_draw();
}

void app_draw_bottom(void) {
    draw_both(false);
    curtain_draw(false);
    earned_draw();
    toast_draw();
}

void app_exit(void) {
    if (s_screen && s_screen->leave) s_screen->leave();
    aptUnhook(&s_apt_cookie);
    C2D_TextBufDelete(s_toast.buf);
    C2D_TextBufDelete(s_meter_buf);
    free(s_report_json);
}

// Popcorn & Play: YouTube on the New 3DS, with the heavy lifting done by a home server.
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "app.h"
#include "core/config.h"
#include "core/crumbs.h"
#include "core/log.h"
#include "core/prof.h"
#include "core/watchdog.h"
#include "ui/ambient.h"
#include "ui/backdrop.h"
#include "core/net.h"
#include "core/selfreport.h"
#include "core/sfx.h"
#include "core/shot.h"
#include "core/stats.h"
#include "core/update.h"
#include "core/worker.h"
#include "core/offline.h"
#include "player/player.h"
#include "ui/accent.h"
#include "ui/draw.h"
#include "ui/screens/screens.h"
#include "ui/tex.h"
#include "ui/text.h"
#include "ui/theme.h"

static int s_link_sock = -1;

// Dev only (config "autopilot": true): presses buttons on a timeline so the UI
// can be checked in an emulator without a person at the controls.
// Dev only (config "monkey": true): random presses, taps, double taps, double presses and swipes for
// as long as it runs, to shake out freezes and crashes in the emulator. Never START (it restarts the
// app); the keyboard is skipped (see keyboard_input).
static void monkey(Input* in) {
    static u32 seed = 0xC0FFEEu;
    static struct { bool on; float t0, dur, x, y, x2, y2; int again; } touch;  // again: taps still to come
    static float a_again = -1;
    static int count;
    static float report_at = 10.0f;
#define RND() (seed = seed * 1664525u + 1013904223u, (float)(seed >> 8) / 16777216.0f)
    if (g_time < 6.0f) return;  // let it start up first
    static const u32 KEYS[] = {KEY_A, KEY_A, KEY_A, KEY_B, KEY_X, KEY_Y, KEY_L, KEY_R, KEY_ZL, KEY_ZR, KEY_DUP, KEY_DDOWN,
                               KEY_DUP, KEY_DDOWN, KEY_DLEFT, KEY_DRIGHT, KEY_SELECT, KEY_CPAD_LEFT, KEY_CPAD_RIGHT};
    float r = RND();
    if (!touch.on && r < 0.18f) {
        u32 k = KEYS[(int)(RND() * (sizeof KEYS / sizeof KEYS[0]))];
        in->down |= k;
        in->held |= k;
        count++;
        if (k == KEY_A && RND() < 0.25f) a_again = g_time + 0.08f + RND() * 0.1f;  // a double press
    } else if (!touch.on && r < 0.24f) {
        float x = 4 + RND() * 312, y = 4 + RND() * 232;
        bool swipe = RND() < 0.2f;
        touch = (typeof(touch)){true, g_time, swipe ? 0.25f + RND() * 0.4f : 0.03f + RND() * 0.08f, x, y,
                                swipe ? x + (RND() - 0.5f) * 80 : x, swipe ? y + (RND() - 0.5f) * 200 : y, RND() < 0.35f ? 1 : 0};
        count++;
    }
    if (a_again > 0 && g_time >= a_again) {
        in->down |= KEY_A;
        in->held |= KEY_A;
        a_again = -1;
    }
    if (touch.on) {
        float k = (g_time - touch.t0) / touch.dur;
        if (k >= 1.0f) {
            in->touching = false;
            in->touch_ended = true;
            touch.on = false;
            if (touch.again > 0) {  // the second tap of a double tap, a moment later
                touch.again--;
                touch.on = true;
                touch.t0 = g_time + 0.06f;
                touch.x2 = touch.x;
                touch.y2 = touch.y;
            }
        } else if (k >= 0.0f) {
            bool first = !in->touching && (g_time - touch.t0) < 0.02f;
            in->touching = true;
            in->touch_began = first;
            in->tx = touch.x + (touch.x2 - touch.x) * k;
            in->ty = touch.y + (touch.y2 - touch.y) * k;
            if (first) {
                in->start_x = in->tx;
                in->start_y = in->ty;
                in->moved = 0;
            }
            float d = hypotf(in->tx - in->start_x, in->ty - in->start_y);
            if (d > in->moved) in->moved = d;
        }
    }
    if (g_time >= report_at) {
        report_at = g_time + 10.0f;
        log_printf("monkey %.0f s: %d actions so far", g_time, count);
    }
#undef RND
}

// A step with KEY_TOUCH touches the bottom screen at (x, y) for dur seconds, sliding to (x2, y2) if set.
static void autopilot(Input* in) {
    static const struct { float t; u32 keys; const char* what; float x, y, x2, y2, dur; } steps[] = {
        // A walk through the app (and the screenshots for the README): History, the player, a download.
        {8.0f, KEY_R, "tab"},
        {8.4f, KEY_R, "tab"},
        {8.8f, KEY_R, "History"},
        {11.0f, 0, "SHOT home"},
        {12.0f, KEY_A, "play"},
        {18.0f, 0, "SHOT player"},
        {19.0f, KEY_TOUCH, "Download", 160, 215},
        {19.8f, KEY_DUP, "up"},
        {20.3f, KEY_DUP, "up (Standard)"},
        {21.5f, 0, "SHOT download sheet"},
        {22.5f, KEY_A, "download in Standard"},
        {23.3f, KEY_A, "pause"},
        {24.2f, KEY_B, "home"},
        {25.2f, KEY_DDOWN, "next video"},
        {26.2f, KEY_A, "play it"},
        {31.0f, KEY_TOUCH, "Download", 160, 215},
        {31.8f, KEY_DUP, "up"},
        {32.3f, KEY_DUP, "up"},
        {32.8f, KEY_DUP, "up"},
        {33.3f, KEY_DUP, "up (Ultra)"},
        {34.0f, KEY_A, "download in Ultra"},
        {34.8f, KEY_A, "pause"},
        {35.8f, KEY_B, "home"},
        {36.8f, KEY_TOUCH, "stop the Now playing bar", 300, 160},
        {37.8f, KEY_R, "Downloads"},
        {60.0f, 0, "SHOT downloads"},
        {61.0f, KEY_SELECT, "Settings"},
        {62.0f, KEY_DDOWN, "down"},
        {62.3f, KEY_DDOWN, "down"},
        {62.6f, KEY_DDOWN, "down"},
        {62.9f, KEY_DDOWN, "down"},
        {63.2f, KEY_DDOWN, "down"},
        {63.5f, KEY_DDOWN, "down"},
        {63.8f, KEY_DDOWN, "down"},
        {64.1f, KEY_DDOWN, "down"},
        {64.4f, KEY_DDOWN, "down"},
        {64.7f, KEY_DDOWN, "down"},
        {65.0f, KEY_DDOWN, "down"},
        {66.5f, 0, "SHOT settings"},
        {68.0f, KEY_B, "back"},
    };
    static size_t next;
    static struct { bool on, first; float t0, dur, x, y, x2, y2; } touch;
    while (next < sizeof steps / sizeof steps[0] && g_time >= steps[next].t) {
        if (steps[next].keys == KEY_TOUCH) {
            float x2 = steps[next].x2 > 0 ? steps[next].x2 : steps[next].x, y2 = steps[next].y2 > 0 ? steps[next].y2 : steps[next].y;
            touch = (typeof(touch)){true, true, g_time, steps[next].dur > 0.02f ? steps[next].dur : 0.02f,
                                    steps[next].x, steps[next].y, x2, y2};
        } else if (steps[next].keys == 0 && strncmp(steps[next].what, "SHOT", 4) == 0) {
            shot_request();  // both screens to the server's logs/shots
        } else if (steps[next].keys == 0 && strstr(steps[next].what, "HOME")) {
            app_simulate_home(strstr(steps[next].what, "back") == NULL);
        } else {
            in->down |= steps[next].keys;
            in->held |= steps[next].keys;  // a real press is "held" on its first frame too
        }
        log_printf("autopilot %.1f: %s", g_time, steps[next].what);
        next++;
    }
    if (touch.on) {
        float k = (g_time - touch.t0) / touch.dur;
        if (k >= 1.0f && !touch.first) {
            touch.on = false;
            in->touching = false;
            in->touch_ended = true;
        } else {
            k = k > 1.0f ? 1.0f : k;
            in->touching = true;
            in->touch_began = touch.first;
            in->tx = touch.x + (touch.x2 - touch.x) * k;
            in->ty = touch.y + (touch.y2 - touch.y) * k;
            if (touch.first) {
                in->start_x = in->tx;
                in->start_y = in->ty;
                in->moved = 0;
            }
            float d = hypotf(in->tx - in->start_x, in->ty - in->start_y);
            if (d > in->moved) in->moved = d;
            touch.first = false;
        }
    }
}

static void read_input(Input* in) {
    static bool was_touching;
    hidScanInput();
    in->down = hidKeysDown();
    in->held = hidKeysHeld();
    in->up = hidKeysUp();
    hidCircleRead(&in->circle);
    bool touching = (in->held & KEY_TOUCH) != 0;
    in->touch_began = touching && !was_touching;
    in->touch_ended = !touching && was_touching;
    in->touching = touching;
    if (touching) {
        touchPosition tp;
        hidTouchRead(&tp);
        in->tx = tp.px;
        in->ty = tp.py;
        if (in->touch_began) {
            in->start_x = in->tx;
            in->start_y = in->ty;
            in->moved = 0;
        }
        float d = hypotf(in->tx - in->start_x, in->ty - in->start_y);
        if (d > in->moved) in->moved = d;
    }
    was_touching = touching;
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    app_early_hooks();  // before anything registers its own HOME hooks: these run after theirs
    log_init();

    // Self-report first: it measures the CPU with and without the speed-up,
    // then leaves 804 MHz + L2 cache on (New 3DS).
    SelfReport report;
    selfreport_run(&report);

    romfsInit();
    gfxInitDefault();
    gfxSet3D(false);
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2);
    C2D_Prepare();
    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    bool net_ok = net_global_init();
    if (net_ok && __3dslink_host.s_addr != 0) s_link_sock = link3dsStdio();
    log_printf("Popcorn & Play %s starting (new3ds=%d, speedup x%.2f, linear %u KB free)", APP_VERSION, report.new3ds,
               report.bench_fast_ms > 0 ? report.bench_slow_ms / report.bench_fast_ms : 0.0f, report.linear_free_kb);
    void* probe = linearAlloc(64);  // where the linear heap sits: 0x14... (old) or 0x30... (what mvd reads)
    log_printf("linear heap at %p", probe);
    crumb("linear heap at %p", probe);
    linearFree(probe);

    config_folder_init();
    draw_init();
    if (!backdrop_init()) log_printf("backdrop: no texture for theme backgrounds");
    if (!ambient_init()) log_printf("ambient: no texture for Ambient mode");
    if (!text_init()) log_printf("some fonts failed to load");
    tex_init();
    config_load();
    crumbs_init();
    watchdog_start();
    accent_set(g_config.accent);
    theme_set(g_config.theme);
    sfx_init();
    net_set_server(g_config.host, g_config.port, g_config.token);
    net_set_remote(g_config.remote);
    u8 model = 0xFF;
    if (R_SUCCEEDED(cfguInit())) {
        CFGU_GetSystemModel(&model);
        // The console's language is the default soundtrack language (Settings > Audio language).
        u8 lang = CFG_LANGUAGE_EN;
        static const char* codes[] = {"ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru", "zh"};
        if (R_SUCCEEDED(CFGU_GetSystemLanguage(&lang)) && lang < sizeof codes / sizeof codes[0])
            snprintf(g_console_lang, sizeof g_console_lang, "%s", codes[lang]);
        cfguExit();
    }
    net_set_identity(model);
    workers_start();
    g_hw_video = report.new3ds && R_SUCCEEDED(report.mvd_init) && report.mvd_init != 1 && report.mvd_init != 2;
    if (!player_init()) log_printf("player: could not start");
    update_init();
    offline_init();  // downloads: scans the card, then copies what the PC has ready
    app_init();

    char json[768];
    selfreport_json(&report, json, sizeof json);
    log_printf("self-report: %s", json);
    app_post_selfreport_when_online(json);

    app_set_screen(&SCREEN_SPLASH);
    if (!net_ok) app_toast("Wi-Fi could not start", -1, TH_CRITICAL);
    else if (report.new3ds && !report.dsp_firmware)
        app_toast("No sound: DSP firmware missing", -1, TH_CAUTION);

    Input in;
    memset(&in, 0, sizeof in);
    u64 last = svcGetSystemTick();
    u64 last_frame = last;
    while (aptMainLoop()) {
        u64 t0 = svcGetSystemTick();
        float dt = (float)((t0 - last) / (double)SYSCLOCK_ARM11);
        last = t0;
        if (dt > 0.05f) dt = 0.05f;  // after a pause (HOME menu), don't jump
        g_time += dt;

        prof_frame_begin();
        watchdog_frame();
        read_input(&in);
        if (g_config.monkey) monkey(&in);
        else if (g_config.autopilot) autopilot(&in);
        if ((in.held & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT)) break;  // dev escape hatch
        prof_mark("input");
        tex_frame_begin();
        prof_mark("texture uploads");
        jobs_poll_done(16);
        prof_mark("job results");
        player_after_resume();
        app_update(&in, dt);
        prof_mark("app");
        u64 t1 = svcGetSystemTick();

        // Battery saver: menus at 30 fps (video always gets 60 refreshes a second).
        static float rate = 60.0f;
        float want = (g_config.battery_saver && player_state() == PL_IDLE) ? 30.0f : 60.0f;
        if (want != rate) {
            C3D_FrameRate(want);
            rate = want;
        }
        prof_mark("waiting for the GPU");
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        prof_mark("frame begun");
        if (g_config.gallery) theme_set(1 + (int)(g_time / 2.5f) % (THEME_COUNT - 1));  // dev: every theme in turn
        backdrop_render();
        prof_mark("theme background");
        if (!g_config.gallery) app_prerender();
        prof_mark("ambient light");
        u64 t2 = svcGetSystemTick();
        C2D_TargetClear(top, TH_BG);
        C2D_SceneBegin(top);
        if (g_config.gallery) backdrop_fill(true);
        else app_draw_top();
        C2D_TargetClear(bottom, TH_BG);
        C2D_SceneBegin(bottom);
        if (g_config.gallery) backdrop_fill(false);
        else app_draw_bottom();
        prof_mark("frame drawn");
        C3D_FrameEnd(0);
        prof_mark("frame ended");
        u64 t3 = svcGetSystemTick();
        shot_capture_if_requested(top, bottom);
        tex_gc();
        prof_mark("textures freed");
        if (update_restart_requested()) break;

        // Interval between frame starts (vsync-paced) and CPU time spent on our side.
        float interval = (float)((t2 - last_frame) / CPU_TICKS_PER_MSEC);
        last_frame = t2;
        float work = (float)(((t1 - t0) + (t3 - t2)) / CPU_TICKS_PER_MSEC);
        stats_frame(interval, work);
        // Name the phase of any frame that overran, so hitches can be traced.
        float upd = (float)((t1 - t0) / CPU_TICKS_PER_MSEC), drw = (float)((t3 - t2) / CPU_TICKS_PER_MSEC);
        if (upd > 8.0f || drw > 8.0f) log_printf("slow frame: update %.1f ms, draw %.1f ms", upd, drw);
        if (upd > 60.0f) prof_report_if_slow(60.0f);
    }

    log_printf(update_restart_requested() ? "restarting into the update" : "exiting");
    watchdog_stop();
    crumbs_clean_exit();
    app_exit();
    offline_exit();
    player_exit();
    update_exit();
    sfx_exit();
    workers_stop();
    text_exit();
    ambient_exit();
    backdrop_exit();
    draw_exit();
    if (s_link_sock >= 0) close(s_link_sock);
    net_global_exit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    romfsExit();
    return 0;
}

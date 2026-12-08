// The opening and the title screen, laid out like the sister games'.
//
// The opening plays once, when the app starts: the room you picked, dark; its lamps come on, the screen wakes
// up and lights it, the name lands, popcorn flies and the buttons come up. Any button or a touch skips to
// the end.
//
// The title: Watch, Keep watching, Search, Achievements, Rooms, Settings, and a line along the bottom that is
// about updates (or what's playing). On the room's screen is the video Keep watching goes on with, or the
// newest one. When an update is ready, a panel offers it.
//   A press   L R the lists and their tabs   Y search   SELECT settings   START what's playing, or restart
//   into an update
// With Settings > Start with videos, the opening goes on to the lists by itself.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/config.h"
#include "../../core/net.h"
#include "../../core/offline.h"
#include "../../core/record.h"
#include "../../core/sfx.h"
#include "../../core/update.h"
#include "../../core/worker.h"
#include "../../player/player.h"
#include "../accent.h"
#include "../rooms.h"
#include "../menu.h"
#include "../pics.h"
#include "../tex.h"
#include "../text.h"
#include "pic_bits.h"
#include "screens.h"
#include "ui.h"

enum { B_WATCH, B_KEEP, B_SEARCH, B_AWARDS, B_ROOMS, B_SETTINGS, B_LINE, B_COUNT };
enum { U_LATER, U_RESTART };

static Menu s_menu, s_upd;
static bool s_later;  // "Later" on the update panel: not again until the line is pressed
static C2D_TextBuf s_buf, s_line_buf, s_upd_buf;
static Label s_name[B_COUNT], s_sub[B_COUNT], s_chip_pc, s_chip_dl, s_line, s_version;
static Label s_up_title, s_up_notes, s_up_keep, s_up_later, s_up_go, s_key_l, s_key_r;
static int s_upd_for = -1;

// What can be gone on with: the latest video in your history that isn't finished, or a download's.
static VideoItem s_keep;
static bool s_have_keep, s_keep_busy, s_keep_offline;
static char s_keep_quality[8];
static float s_keep_at = -100;

// ---- the opening's clock ----------------------------------------------------------------------------

// Seconds. The clock stands at LOADED until the name and the curtain are in (the room is dark and still then).
#define LOADED 0.15f
#define LAMP_AT 0.40f
#define TV_AT 1.05f
#define LOGO_AT 1.62f
#define LAND 0.30f  // the name takes this long to land
#define MENU_AT 1.90f
#define END_AT 2.75f

static float s_t = -1.0f;
static bool s_opened;  // it has played: coming back shows the title finished
static float s_idle;   // since the title was entered
static bool s_to_lists;  // the opening goes on to the lists: the buttons don't come up
static float s_corn = 100.0f;  // since the popcorn flew

static bool opening(void) { return s_t < END_AT; }

static float ramp(float a, float b) {
    float k = (s_t - a) / (b - a);
    return k < 0 ? 0 : (k > 1 ? 1 : k);
}

#define CORNS 26

static float corn_rnd(int i, int k) {
    unsigned x = (unsigned)(i * 7919 + k * 104729 + 13);
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return (float)(x % 1000u) / 1000.0f;
}

static void sounds(float before) {
#define CUE(at, sfx) \
    if (before < (at) && s_t >= (at)) sfx_play(sfx)
    CUE(LAMP_AT, SFX_LAMP);
    CUE(TV_AT, SFX_TV);
    CUE(LOGO_AT + LAND - 0.05f, SFX_INTRO);
#undef CUE
    if (before < LOGO_AT + LAND && s_t >= LOGO_AT + LAND) s_corn = 0;
}

// ---- keep watching ---------------------------------------------------------------------------------

typedef struct {
    VideoItem v;
    bool found, ok;
} KeepJob;

static bool unfinished(const VideoItem* v) { return v->position > 20 && (v->duration <= 0 || v->position < v->duration - 15); }

static void keep_run(void* arg, NetCtx* net) {
    KeepJob* j = arg;
    HttpResp r;
    FeedPage page;
    if (net_get(net, "/history?page=0", &r, 12000) && feed_parse(r.data, r.len, &page)) {
        j->ok = true;
        for (int i = 0; i < page.count && i < 12 && !j->found; i++)
            if (unfinished(&page.items[i])) {
                j->v = page.items[i];
                j->found = true;
            }
        feed_page_free(&page);
    }
    http_resp_free(&r);
}

static void build_labels(void);

static void keep_done(void* arg) {
    KeepJob* j = arg;
    s_keep_busy = false;
    if (j->ok) {
        s_have_keep = j->found;
        s_keep_offline = false;
        if (j->found) s_keep = j->v;
        build_labels();
    }
    free(j);
}

static void keep_look(void) {
    if (!g_server.online) {  // no PC: one of the downloads
        static OffItem items[OFFLINE_MAX];
        int n = offline_list(items, OFFLINE_MAX);
        s_have_keep = false;
        for (int i = 0; i < n && !s_have_keep; i++)
            if (items[i].state == OFF_SAVED && unfinished(&items[i].v)) {
                s_keep = items[i].v;
                snprintf(s_keep_quality, sizeof s_keep_quality, "%s", items[i].quality);
                s_have_keep = s_keep_offline = true;
            }
        build_labels();
        return;
    }
    if (s_keep_busy || !config_is_paired()) return;
    KeepJob* j = calloc(1, sizeof *j);
    if (!j) return;
    s_keep_busy = true;
    if (!job_submit(Q_API, keep_run, keep_done, j)) {
        s_keep_busy = false;
        free(j);
    }
}

// ---- words -----------------------------------------------------------------------------------------

static bool ready_to_watch(void) { return config_has_server() && config_is_paired(); }

static void build_labels(void) {
    if (!s_buf) return;
    C2D_TextBufClear(s_buf);
    memset(s_sub, 0, sizeof s_sub);
    char t[220];
    if (!config_has_server()) {
        label_make(&s_name[B_WATCH], s_buf, F_HUGE, "Get started", 280, 1);
        label_make(&s_sub[B_WATCH], s_buf, F_META, "Connect this 3DS to your PC", 280, 1);
    } else if (!config_is_paired()) {
        label_make(&s_name[B_WATCH], s_buf, F_HUGE, "Pair with your PC", 280, 1);
        label_make(&s_sub[B_WATCH], s_buf, F_META, "With the 6-digit code it shows", 280, 1);
    } else {
        label_make(&s_name[B_WATCH], s_buf, F_HUGE, "Watch", 280, 1);
        const VideoItem* v = home_newest();
        if (g_server.checked && !g_server.online) snprintf(t, sizeof t, "%s", offline_saved_count() ? "Your downloads play without the PC" : "Your PC isn't answering");
        else if (v && v->channel[0]) snprintf(t, sizeof t, "Newest: %s", v->channel);
        else snprintf(t, sizeof t, "What's new from your channels");
        label_make(&s_sub[B_WATCH], s_buf, F_META, t, 276, 1);
    }
    label_make(&s_name[B_KEEP], s_buf, F_TITLE, s_have_keep ? "Keep watching" : "History", 132, 1);
    label_make(&s_sub[B_KEEP], s_buf, F_SMALL, s_have_keep ? s_keep.title : "What you watched", 130, 1);
    label_make(&s_name[B_SEARCH], s_buf, F_TITLE, "Search", 132, 1);
    label_make(&s_sub[B_SEARCH], s_buf, F_SMALL, "All of YouTube", 130, 1);
    label_make(&s_name[B_AWARDS], s_buf, F_HEAD, "Achievements", 112, 1);
    label_make(&s_name[B_ROOMS], s_buf, F_HEAD, "Rooms", 80, 1);
    label_make(&s_name[B_SETTINGS], s_buf, F_HEAD, "Settings", 90, 1);
    label_make(&s_version, s_buf, F_SMALL, APP_VERSION, 60, 1);
    label_make(&s_key_l, s_buf, F_SMALL, "L", 20, 1);
    label_make(&s_key_r, s_buf, F_SMALL, "R", 20, 1);
    const char* pc = !config_has_server()      ? "No PC yet"
                     : !g_server.checked       ? "Looking for your PC"
                     : !g_server.online        ? "PC not found"
                     : net_using_remote()      ? "PC connected, away from home"
                                               : "PC connected";
    label_make(&s_chip_pc, s_buf, F_SMALL, pc, 200, 1);
    int saved = offline_saved_count();
    if (saved > 0) {
        snprintf(t, sizeof t, "%d saved", saved);
        label_make(&s_chip_dl, s_buf, F_SMALL, t, 90, 1);
    } else {
        s_chip_dl.valid = false;
    }
    bool go = ready_to_watch();
    s_menu.r[B_SEARCH].ok = go;
    s_menu.r[B_KEEP].ok = go || s_have_keep;
}

// Anything the words are about changed?
static bool words_changed(void) {
    static int online = -1, checked, remote, saved, paired, server, newest;
    const VideoItem* v = home_newest();
    int n = v ? v->id[0] * 31 + v->id[5] * 7 + v->id[9] : 0;
    bool ch = online != g_server.online || checked != g_server.checked || remote != net_using_remote() || saved != offline_saved_count() ||
              paired != config_is_paired() || server != config_has_server() || newest != n;
    online = g_server.online, checked = g_server.checked, remote = net_using_remote(), saved = offline_saved_count();
    paired = config_is_paired(), server = config_has_server(), newest = n;
    return ch;
}

static bool panel_shown(void) { return !opening() && !s_later && update_info()->state == UPD_READY; }

static void build_panel(void) {
    const UpdateInfo* up = update_info();
    if (s_upd_for == (int)up->build) return;
    s_upd_for = (int)up->build;
    if (!s_upd_buf) s_upd_buf = C2D_TextBufNew(512);
    C2D_TextBufClear(s_upd_buf);
    label_make(&s_up_title, s_upd_buf, F_LARGE, "A new version is ready!", 268, 1);
    label_make(&s_up_notes, s_upd_buf, F_BODY, up->notes[0] ? up->notes : "It only takes a moment to restart.", 264, 4);
    label_make(&s_up_keep, s_upd_buf, F_META, "Your downloads and achievements are safe.", 264, 1);
    label_make(&s_up_later, s_upd_buf, F_TITLE, "Later", 90, 1);
    label_make(&s_up_go, s_upd_buf, F_TITLE, "Restart now", 150, 1);
}

// The bottom line: what's playing, or what is happening with updates and what pressing it does.
static bool line_lit(void) { return update_info()->state == UPD_READY && !player_mini_active(); }

static void build_line(void) {
    static char was[128];
    char t[128];
    const UpdateInfo* up = update_info();
    bool on = s_menu.focus == B_LINE;
    if (player_mini_active()) {
        const PlayerInfo* in = player_info();
        snprintf(t, sizeof t, "Playing: %.100s", in->title[0] ? in->title : "a video");
    } else {
        switch (up->state) {
            case UPD_CHECKING: snprintf(t, sizeof t, "Looking for a new version"); break;
            case UPD_DOWNLOADING: snprintf(t, sizeof t, "Getting the new version: %d%%", (int)(up->progress * 100)); break;
            case UPD_READY: snprintf(t, sizeof t, "An update is ready! Press to install it"); break;
            case UPD_CURRENT: snprintf(t, sizeof t, "%s", on ? "Up to date. Press to check again" : "You have the newest version"); break;
            case UPD_FAILED: snprintf(t, sizeof t, "%s", on ? "Press to look again" : up->error[0] ? up->error : "Couldn't look for updates"); break;
            case UPD_OFF: snprintf(t, sizeof t, "Updates work once it's installed"); break;
            default: snprintf(t, sizeof t, "Check for updates"); break;
        }
    }
    if (strcmp(t, was) == 0 && s_line.valid) return;
    snprintf(was, sizeof was, "%s", t);
    C2D_TextBufClear(s_line_buf);
    label_make(&s_line, s_line_buf, F_META, t, 276, 1);
}

// ---- screen ----------------------------------------------------------------------------------------

static void enter(void) {
    if (!s_buf) {
        s_buf = C2D_TextBufNew(1024);
        s_line_buf = C2D_TextBufNew(160);
        menu_init(&s_menu);
        menu_add(&s_menu, 10, 38, 300, 60);
        menu_add(&s_menu, 10, 103, 147, 50);
        menu_add(&s_menu, 163, 103, 147, 50);
        menu_add(&s_menu, 10, 158, 122, 46);
        menu_add(&s_menu, 138, 158, 76, 46);
        menu_add(&s_menu, 220, 158, 90, 46);
        menu_add(&s_menu, 10, 209, 300, 27);
        menu_focus(&s_menu, B_WATCH);
        menu_init(&s_upd);
        menu_add(&s_upd, 24, 162, 100, 46);
        menu_add(&s_upd, 132, 162, 164, 46);
        menu_focus(&s_upd, U_RESTART);
    }
    s_idle = 0;
    s_t = s_opened ? END_AT : 0.0f;
    s_to_lists = !s_opened && g_config.start_lists && ready_to_watch();
    build_labels();
    if (ready_to_watch()) home_prepare();
    s_keep_at = s_opened ? -100 : g_time;  // after the player, where you stopped may have changed
}

static void press(int i) {
    switch (i) {
        case B_WATCH:
            sfx_play(SFX_SELECT);
            if (!config_has_server()) app_curtain(&SCREEN_SETUP, NULL);
            else if (!config_is_paired()) setup_open_pairing();
            else home_open(g_server.checked && !g_server.online && offline_saved_count() ? HOME_DOWNLOADS : HOME_SUBS);
            break;
        case B_KEEP:
            sfx_play(SFX_SELECT);
            if (!s_have_keep) home_open(HOME_HISTORY);
            else if (s_keep_offline) player_screen_open_offline(&s_keep, s_keep_quality);
            else player_screen_open(&s_keep);
            break;
        case B_SEARCH: sfx_play(SFX_SELECT); home_open(HOME_SEARCH); break;
        case B_AWARDS: sfx_play(SFX_SELECT); you_open(YOU_AWARDS); break;
        case B_ROOMS: sfx_play(SFX_SELECT); you_open(YOU_ROOMS); break;
        case B_SETTINGS: sfx_play(SFX_SELECT); settings_open(&SCREEN_TITLE); break;
        case B_LINE:
            if (player_mini_active()) {
                player_mini_open();
            } else if (update_info()->state == UPD_READY) {
                sfx_play(SFX_OPEN);
                s_later = false;  // the panel again
            } else if (update_info()->state != UPD_OFF) {
                sfx_play(SFX_SELECT);
                update_check();
            }
            break;
        default: break;
    }
}

// What's on the room's screen: the video that's playing, else the one to go on with, else the newest.
static Thumb s_tv;
static unsigned s_tv_gen;
static char s_tv_id[16];

static void tv_tick(void) {
    const VideoItem* v = s_have_keep ? &s_keep : ready_to_watch() ? home_newest() : NULL;
    const char* id = player_mini_active() ? player_mini_id() : v ? v->id : "";
    if (id[0] && strcmp(id, s_tv_id) != 0) {
        snprintf(s_tv_id, sizeof s_tv_id, "%s", id);
        thumb_release(&s_tv);
        s_tv_gen++;
        ThumbReq r = {&s_tv, &s_tv_gen, "", TV_W, TV_H, false};
        memcpy(r.id, s_tv_id, sizeof r.id);
        thumb_fetch_batch(&r, 1, Q_HERO);
    }
    room_light(s_tv.state == THUMB_READY ? s_tv.pal : NULL);
    // Keep watching is likely to be pressed: it gets ready, once the title has been up for a moment.
    static char ready_for[16];
    if (s_have_keep && !s_keep_offline && !opening() && s_idle > 1.2f && g_server.online && strcmp(ready_for, s_keep.id) != 0 &&
        player_prepare(s_keep.id, player_pick_quality(), ""))
        snprintf(ready_for, sizeof ready_for, "%s", s_keep.id);
}

static void update(const Input* in, float dt) {
    s_idle += dt;
    s_corn += dt;
    tv_tick();
    if (opening()) {
        if (!pics_done() && s_t >= LOADED) {  // the room is dark and nothing moves yet
            pics_load_next();
            return;
        }
        float before = s_t;
        s_t += dt;
        if (!pics_done() && s_t > LOADED) s_t = LOADED;
        sounds(before);
        bool skip = in->touch_began || (in->down & (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_START | KEY_SELECT));
        if (pics_done() && (skip || s_t >= (s_to_lists ? LOGO_AT + 0.9f : END_AT))) {
            s_t = END_AT;
            s_opened = true;
            if (s_to_lists) home_open(HOME_LAST);
        }
        return;
    }
    if (s_to_lists) return;  // the curtain is closing
    if (words_changed()) {
        build_labels();
        s_keep_at = g_time - 100;
    }
    if (g_time - s_keep_at > 60.0f && g_server.checked) {
        s_keep_at = g_time;
        keep_look();
    }
    if (panel_shown()) {
        build_panel();
        int hit = menu_input(&s_upd, in, dt);
        if ((in->down & KEY_B) || hit == U_LATER) {
            s_later = true;
            sfx_play(SFX_CLOSE);
        } else if (hit == U_RESTART || (in->down & KEY_START)) {
            sfx_play(SFX_SELECT);
            update_restart();
        }
        return;
    }
    build_line();
    if (in->down & KEY_SELECT) press(B_SETTINGS);
    else if ((in->down & KEY_Y) && s_menu.r[B_SEARCH].ok) press(B_SEARCH);
    else if ((in->down & (KEY_L | KEY_R)) && ready_to_watch()) {
        sfx_play(SFX_TAB);
        home_open(HOME_LAST);
    }
    else if (in->down & KEY_START) {
        if (player_mini_active()) player_mini_open();
        else update_restart();
    } else {
        int hit = menu_input(&s_menu, in, dt);
        if (hit >= 0) press(hit);
    }
}

// ---- top screen ------------------------------------------------------------------------------------

// Popcorn flies out from behind the name when it lands, and falls past everything.
static void draw_corn(void) {
    if (s_corn > 1.9f || g_config.reduce_motion || !pic_ready(PIC_BITS)) return;
    for (int i = 0; i < CORNS; i++) {
        float t = s_corn - 0.10f * corn_rnd(i, 5);
        if (t < 0) continue;
        float side = corn_rnd(i, 1) * 2 - 1, x = 200 + side * 120 + side * t * (40 + 120 * corn_rnd(i, 2));
        float y = 44 - (90 + 170 * corn_rnd(i, 3)) * t + 0.5f * 640 * t * t;
        if (y > TOP_H + 14) continue;
        float k = 0.75f + 0.55f * corn_rnd(i, 6);
        C2D_DrawImageAtRotated(pic_image(PIC_BITS, pic_bits_kernel0_idx + i % 5), x, y, 0.5f, (corn_rnd(i, 4) * 2 - 1) * 7.0f * t + (float)i, NULL, k, k);
    }
}

// The picture on the room's screen. While the set wakes up: a bright line, opening up into it.
static void draw_picture(float x, float y, float w, float h) {
    if (player_mini_active()) {
        player_mini_picture(x, y, w, h);
        return;
    }
    float on = s_opened ? 1.0f : ramp(TV_AT + 0.16f, TV_AT + 0.60f);
    float fade = s_tv.state == THUMB_READY ? fminf(1.0f, (g_time - s_tv.shown_at) / 0.35f) : 0.0f;
    if (fade < 1.0f) {
        draw_rect_vgrad(x, y, w, h, 0xFF6E5A1Eu, 0xFF3A2410u);
        draw_shadow(x + w * 0.25f, y + h * 0.2f, w * 0.5f, h * 0.6f, 1.6f, 0x60E0D090u);
        draw_icon(ui_ic_play_idx, x + w * 0.5f - 18, y + h * 0.5f - 18, 36, 0xE8FFFFFFu);
    }
    if (fade > 0.0f) draw_image(thumb_image(&s_tv), x, y, w, h, fade);
    if (on < 1.0f) {
        float ww = w * fminf(1.0f, (s_t - TV_AT) / 0.10f), hh = fminf(h, 2.0f + h * 1.1f * ramp(TV_AT + 0.09f, TV_AT + 0.24f));
        if (hh < h) draw_rect(x, y, w, h, 0xFF000000u);
        draw_rect(x + (w - ww) * 0.5f, y + (h - hh) * 0.5f, ww, hh, col_fade(0xFFFFFAF0u, 1.0f - on));
    }
}

static void draw_top(void) {
    float lamps = 1.0f, screen = 1.0f;
    if (opening()) {
        // The lamps catch with one small flicker. Before them there's just enough light to see there's a room.
        lamps = s_t < LAMP_AT ? 0.07f : s_t < LAMP_AT + 0.05f ? 0.75f : s_t < LAMP_AT + 0.09f ? 0.40f : 0.40f + 0.60f * ramp(LAMP_AT + 0.09f, LAMP_AT + 0.34f);
        lamps *= fminf(1.0f, s_t / 0.28f);
        screen = s_t < TV_AT ? 0.0f : 0.35f + 0.65f * ramp(TV_AT + 0.08f, TV_AT + 0.30f);
    }
    room_draw_title(lamps, screen, draw_picture);
    draw_shadow(84, 22, TOP_W - 168, 28, 1.6f, col_fade(0xFF000000u, 0.50f * ramp(LOGO_AT, LOGO_AT + LAND)));  // the name stands out in any room
    float k = (s_t - LOGO_AT) / LAND;
    if (k > 0 && pic_ready(PIC_BITS)) {
        float s = k < 1 ? 1.5f - 0.5f * (1 - (1 - k) * (1 - k)) : 1.0f, since = s_t - LOGO_AT - LAND;
        if (since > 0 && since < 0.25f) s = 1 - 0.05f * sinf(since / 0.25f * 3.14159f);
        C2D_Image img = pic_image(PIC_BITS, pic_bits_logo_idx);
        float w = img.subtex->width * s, h = img.subtex->height * s;
        float bob = opening() || g_config.reduce_motion ? 0.0f : sinf(s_idle * 1.1f) * 1.3f;
        draw_image(img, (TOP_W - w) * 0.5f, 36 + bob - h * 0.5f, w, h, k < 0.5f ? k * 2 : 1);
    }
    draw_corn();
    if (!opening()) label_draw_light(&s_version, TOP_W - 8 - s_version.w, TOP_H - 4 - s_version.h, TH_LIGHT_SOFT);
}

// ---- bottom screen ---------------------------------------------------------------------------------

static float chip(float x, float y, const Label* l, int icon, u32 dot) {
    float w = l->w + 34;
    draw_chip(x, y, w, 24, 12);
    if (icon >= 0) draw_icon(icon, x + 8, y + 4, 16, TH_GOLD);
    else draw_circle(x + 15, y + 12, 4, dot);
    label_draw(l, x + 26, y + (24 - l->h) * 0.5f, TH_LIGHT);
    return w;
}

static void draw_line(float dy) {
    const NavRect* r = &s_menu.r[B_LINE];
    float lit = fmaxf(0.0f, fminf(1.0f, s_menu.lit[B_LINE].x)), y = r->y + dy;
    const UpdateInfo* up = update_info();
    if (line_lit()) lit = fmaxf(lit, 0.91f + 0.09f * sinf(g_time * 3.0f));
    if (lit > 0.02f) {
        draw_chip(r->x, y, r->w, r->h, 10);
        float old = draw_alpha();
        draw_set_alpha(old * lit);
        draw_row(r->x, y, r->w, r->h, 1);
        draw_set_alpha(old);
    } else {
        draw_chip(r->x, y, r->w, r->h, 10);
    }
    u32 ink = col_mix(TH_LIGHT_SOFT, TH_INK, lit);
    bool bar = !player_mini_active() && up->state == UPD_DOWNLOADING;
    if (bar) {
        label_draw(&s_line, r->x + 14, y + (r->h - s_line.h) * 0.5f, ink);
        draw_track(r->x + 206, y + 10, 80, 7, up->progress, acc_fill(), lit > 0.5f);
    } else {
        label_draw_center(&s_line, r->x + r->w * 0.5f, y + (r->h - s_line.h) * 0.5f, ink);
    }
}

static void draw_panel(void) {
    draw_rect(0, 0, BOT_W, BOT_H, TH_SCRIM);
    draw_card(12, 22, 296, 196, TH_R_CARD);
    label_draw(&s_up_title, 28, 34, TH_INK);
    label_draw(&s_up_notes, 28, 62, TH_INK);
    label_draw(&s_up_keep, 28, 140, TH_INK_SOFT);
    menu_button(&s_upd, U_LATER, FACE_CREAM, &s_up_later, NULL, 0);
    menu_button(&s_upd, U_RESTART, FACE_GREEN, &s_up_go, NULL, 0);
}

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    if (s_t < MENU_AT || s_to_lists) {  // the opening: only the table, as dark as the room
        float lamp = ramp(LAMP_AT, LAMP_AT + 0.2f), in = fminf(1.0f, s_t / 0.28f);
        draw_rect(0, 0, BOT_W, BOT_H, (u32)(255.0f * (1.0f - in * (0.14f + 0.52f * lamp))) << 24);
        return;
    }
    float in = opening() ? ease_bezier(TH_EASE_ENTER, ramp(MENU_AT, MENU_AT + 0.6f)) : 1.0f;  // the buttons rise into place
    if (in < 1.0f) draw_rect(0, 0, BOT_W, BOT_H, (u32)(87.0f * (1.0f - in)) << 24);
    u32 dot = !config_has_server() ? TH_LIGHT_FAINT : !g_server.checked ? TH_WARN : g_server.online ? TH_GOOD : TH_BAD;
    float w = s_chip_pc.w + 34 + (s_chip_dl.valid ? 8 + s_chip_dl.w + 34 : 0);
    float x = (BOT_W - w) * 0.5f, cy = 8 - (1 - in) * 40;
    x += chip(x, cy, &s_chip_pc, -1, dot) + 8;
    if (s_chip_dl.valid) chip(x, cy, &s_chip_dl, ui_ic_download_idx, 0);
    static const Face FACES[B_LINE] = {FACE_RED, FACE_GREEN, FACE_GREEN, FACE_CREAM, FACE_CREAM, FACE_CREAM};
    for (int i = 0; i < B_LINE; i++) menu_button(&s_menu, i, FACES[i], &s_name[i], s_sub[i].valid ? &s_sub[i] : NULL, (1 - in) * (60 + 34 * (float)i));
    if (ready_to_watch()) {  // L and R go there too
        const NavRect* r = &s_menu.r[B_WATCH];
        float cy = r->y + (r->h - 3) * 0.5f + (1 - in) * 60 + (menu_down(&s_menu, B_WATCH) ? 2 : 0);
        key_draw(r->x + 12, cy, &s_key_l, s_menu.lit[B_WATCH].x > 0.5f);
        key_draw(r->x + r->w - 29, cy, &s_key_r, s_menu.lit[B_WATCH].x > 0.5f);
    }
    draw_line((1 - in) * 264);
    if (panel_shown()) draw_panel();
}

bool title_ready(void) { return !opening(); }

const Screen SCREEN_TITLE = {enter, NULL, update, draw_top, draw_bottom};

// You: what you've watched, what you've earned, and the rooms that opens. Three tabs beside Back; L and R go through
// them. The top screen shows the one you're on large: the numbers, the achievement, or the room itself.
//   A press   L/R the other tabs   B back
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../core/config.h"
#include "../../core/record.h"
#include "../../core/sfx.h"
#include "../accent.h"
#include "../hints.h"
#include "../menu.h"
#include "../pics.h"
#include "../rooms.h"
#include "../rowlist.h"
#include "../tex.h"
#include "pic_bits.h"
#include "screens.h"
#include "ui.h"

#define TABS 3
#define LIST_Y 46.0f
static const float TAB_X[TABS] = {92, 152, 254}, TAB_W[TABS] = {56, 98, 58};

static const Screen* s_from = &SCREEN_TITLE;
static int s_tab, s_tab_down = -1;
static bool s_back_down, s_built;
static RowList s_list[TABS];
static C2D_TextBuf s_buf, s_row_buf, s_top_buf;
static Label s_tab_name[TABS];

enum { ST_TOTAL, ST_WEEK, ST_TODAY, ST_VIDEOS, ST_FINISHED, ST_BEST_DAY, ST_RUN, ST_CREATORS, ST_SINCE, ST_ROWS };
#define MAX_ROWS 32
static Label s_name[MAX_ROWS], s_val[MAX_ROWS];
static Label s_t[10], s_day[7];  // the words on the top screen

static int rows(int tab) { return tab == YOU_STATS ? ST_ROWS : tab == YOU_AWARDS ? AWARD_COUNT : ROOM_COUNT; }
static int focus(void) { return s_list[s_tab].focus; }

// ---- words ---------------------------------------------------------------------------------------------

static void date_text(int64_t when, char* out, size_t cap) {
    static const char* const MONTH[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    time_t t = (time_t)when;
    struct tm* m = when > 0 ? localtime(&t) : NULL;
    if (m) snprintf(out, cap, "%s %d, %d", MONTH[m->tm_mon], m->tm_mday, m->tm_year + 1900);
    else out[0] = 0;
}

static void stat_row(int i, const char** name, char* out, size_t cap) {
    static const char* const NAMES[ST_ROWS] = {"Watched in all", "Last 7 days", "Today", "Videos", "Watched to the end", "Most in one day", "Days in a row", "Creators", "Since"};
    const WatchStats* s = record_stats();
    *name = NAMES[i];
    switch (i) {
        case ST_TOTAL: time_text(s->seconds, out, cap); break;
        case ST_WEEK: time_text(s->week, out, cap); break;
        case ST_TODAY: time_text(s->today, out, cap); break;
        case ST_VIDEOS: snprintf(out, cap, "%lu", (unsigned long)s->videos); break;
        case ST_FINISHED: snprintf(out, cap, "%lu", (unsigned long)s->finished); break;
        case ST_BEST_DAY: time_text(s->best_day, out, cap); break;
        case ST_RUN:
            if (s->run > 0 && s->run < s->best_run) snprintf(out, cap, "%lu now, best %lu", (unsigned long)s->run, (unsigned long)s->best_run);
            else snprintf(out, cap, "%lu", (unsigned long)s->best_run);
            break;
        case ST_CREATORS: snprintf(out, cap, "%lu", (unsigned long)s->creators); break;
        default: date_text(s->since, out, cap); break;
    }
}

static int chosen_room(void) {
    int r = room_find(g_config.room);
    return r < 0 || !record_room_open(r) ? 0 : r;
}

static void build_rows(void) {
    C2D_TextBufClear(s_row_buf);
    char t[64];
    for (int i = 0; i < rows(s_tab) && i < MAX_ROWS; i++) {
        const char* name = "";
        t[0] = 0;
        if (s_tab == YOU_STATS) {
            stat_row(i, &name, t, sizeof t);
        } else if (s_tab == YOU_AWARDS) {
            name = AWARDS[i].name;
            if (!record_has(i)) award_progress_text(record_tally(), i, t, sizeof t);
        } else {
            name = ROOMS[i].name;
            snprintf(t, sizeof t, "%s", i == chosen_room() ? "Yours" : record_room_open(i) ? "" : "Closed");
        }
        label_make(&s_name[i], s_row_buf, F_TITLE, name, s_tab == YOU_STATS ? 170 : 180, 1);
        if (!t[0] || !label_make(&s_val[i], s_row_buf, s_tab == YOU_STATS ? F_HEAD : F_META, t, 130, 1)) s_val[i].valid = false;
    }
}

static void build_top(void) {
    C2D_TextBufClear(s_top_buf);
    memset(s_t, 0, sizeof s_t);
    char t[200], a[48];
    const WatchStats* w = record_stats();
    if (s_tab == YOU_STATS) {
        label_make(&s_t[0], s_top_buf, F_HUGE, "What you've watched", 340, 1);
        label_make(&s_t[1], s_top_buf, F_META, "Last 7 days", 140, 1);
        label_make(&s_t[2], s_top_buf, F_META, "Most watched video", 196, 1);
        label_make(&s_t[3], s_top_buf, F_HEAD, w->top_title[0] ? w->top_title : "None yet", w->top_id[0] ? 114 : 196, 2);
        time_text(w->top_s, a, sizeof a);
        if (w->top_id[0]) label_make(&s_t[4], s_top_buf, F_META, a, 114, 1);
        label_make(&s_t[5], s_top_buf, F_META, "Most watched creator", 196, 1);
        label_make(&s_t[6], s_top_buf, F_TITLE, w->fan[0] ? w->fan : "None yet", 196, 1);
        if (w->fan[0]) {
            time_text(w->fan_s, a, sizeof a);
            snprintf(t, sizeof t, "%s, %d video%s", a, w->fan_videos, w->fan_videos == 1 ? "" : "s");
            label_make(&s_t[7], s_top_buf, F_META, t, 196, 1);
        }
        static const char* const DAY[7] = {"M", "T", "W", "T", "F", "S", "S"};
        for (int i = 0; i < 7; i++) label_make(&s_day[i], s_top_buf, F_SMALL, DAY[(w->weekday + i + 1) % 7], 14, 1);
        if (!w->known) {
            bool old = g_server.online && strncmp(g_server.version, "1.0.", 4) == 0;  // before 1.1 the PC doesn't count
            label_make(&s_t[8], s_top_buf, F_BODY, old ? "Your PC still has an older version of Popcorn & Play. It gets the new one by itself while this app is closed. Then your numbers show up here."
                                                       : "The numbers come from your PC. They show up here once it answers.", 336, 4);
        }
    } else if (s_tab == YOU_AWARDS) {
        int i = focus();
        const AwardDef* d = &AWARDS[i];
        label_make(&s_t[0], s_top_buf, F_HUGE, d->name, 232, 1);
        label_make(&s_t[1], s_top_buf, F_BODY, d->goal, 232, 2);
        if (record_has(i)) {
            date_text(record_when(i), a, sizeof a);
            snprintf(t, sizeof t, "Earned%s%s", a[0] ? " on " : "", a);
        } else {
            award_progress_text(record_tally(), i, t, sizeof t);
        }
        label_make(&s_t[2], s_top_buf, F_META, t, 232, 1);
        if (d->room) {
            snprintf(t, sizeof t, "%s the room %s", record_has(i) ? "Opened" : "Opens", ROOMS[room_find(d->room)].name);
            label_make(&s_t[3], s_top_buf, F_HEAD, t, 320, 1);
        }
        snprintf(t, sizeof t, "%d of %d earned", record_count(), AWARD_COUNT);
        label_make(&s_t[4], s_top_buf, F_META, t, 200, 1);
    } else {
        int i = focus(), by = award_for_room(ROOMS[i].id);
        label_make(&s_t[0], s_top_buf, F_HUGE, ROOMS[i].name, 360, 1);
        if (record_room_open(i)) snprintf(t, sizeof t, "%s", ROOMS[i].about);
        else snprintf(t, sizeof t, "%s to open it", AWARDS[by].goal);
        label_make(&s_t[1], s_top_buf, F_META, t, 340, 1);
        if (!record_room_open(i)) {
            award_progress_text(record_tally(), by, t, sizeof t);
            label_make(&s_t[2], s_top_buf, F_META, t, 120, 1);
        }
    }
}

// ---- the screen ------------------------------------------------------------------------------------------

static Thumb s_top_pic;
static unsigned s_top_gen;
static char s_top_id[16];
static int s_shown_count = -1;
static uint32_t s_shown_seconds;

static void want_top_picture(void) {
    const WatchStats* w = record_stats();
    if (!w->top_id[0] || strcmp(w->top_id, s_top_id) == 0) return;
    snprintf(s_top_id, sizeof s_top_id, "%s", w->top_id);
    thumb_release(&s_top_pic);
    s_top_gen++;
    ThumbReq r = {&s_top_pic, &s_top_gen, "", 96, 54, false};
    memcpy(r.id, s_top_id, sizeof r.id);
    thumb_fetch_batch(&r, 1, Q_API);
}

static void set_tab(int tab) {
    s_tab = tab;
    int at = tab == YOU_ROOMS ? chosen_room() : s_list[tab].focus;
    rowlist_set(&s_list[tab], rows(tab), at);
    if (tab != YOU_ROOMS) room_show(chosen_room());  // after looking at others
    build_rows();
    build_top();
}

void you_open(int tab) {
    s_tab = tab;
    s_from = app_current_screen();
    if (s_from == &SCREEN_TITLE) app_curtain(&SCREEN_YOU, NULL);
    else app_set_screen(&SCREEN_YOU);
}

static void enter(void) {
    if (!s_built) {
        s_built = true;
        s_buf = C2D_TextBufNew(64);
        s_row_buf = C2D_TextBufNew(1400);
        s_top_buf = C2D_TextBufNew(700);
        static const char* const N[TABS] = {"Stats", "Achievements", "Rooms"};
        for (int i = 0; i < TABS; i++) {
            label_make(&s_tab_name[i], s_buf, F_SMALL, N[i], 94, 1);
            rowlist_init(&s_list[i], LIST_Y, BOT_H - LIST_Y - 2, 44, 40, 6);
        }
    }
    s_back_down = false, s_tab_down = -1;
    record_refresh();
    want_top_picture();
    set_tab(s_tab);
}

static void leave(void) { room_show(chosen_room()); }

static void go_back(void) {
    sfx_play(SFX_BACK);
    if (s_from == &SCREEN_TITLE) app_curtain(s_from, NULL);
    else app_set_screen(s_from);
}

static void press_room(int i) {
    if (!record_room_open(i)) {
        sfx_play(SFX_ERROR);
        return;
    }
    if (i == chosen_room()) {
        go_back();
        return;
    }
    sfx_play(SFX_LAMP);
    snprintf(g_config.room, sizeof g_config.room, "%s", ROOMS[i].id);
    room_show(i);
    config_save_async();
    build_rows();
    build_top();
}

static int tab_at(float x, float y) {
    if (y < BACK_Y - 2 || y > BACK_Y + BACK_H + 4) return -1;
    for (int i = 0; i < TABS; i++)
        if (x >= TAB_X[i] && x <= TAB_X[i] + TAB_W[i]) return i;
    return -1;
}

static void update(const Input* in, float dt) {
    static float still;  // since the highlight moved: a room is fetched once it rests
    if (s_shown_count != record_count() || s_shown_seconds != record_stats()->seconds) {
        s_shown_count = record_count(), s_shown_seconds = record_stats()->seconds;
        want_top_picture();
        build_rows();
        build_top();
    }
    room_light(NULL);
    bool on_back = in->tx < BACK_X + BACK_W + 3 && in->ty < BACK_Y + BACK_H + 4;
    if (in->touch_began) s_back_down = on_back, s_tab_down = tab_at(in->tx, in->ty);
    if (in->touch_ended) {
        bool back = s_back_down && on_back;
        int tab = s_tab_down >= 0 && tab_at(in->tx, in->ty) == s_tab_down ? s_tab_down : -1;
        s_back_down = false, s_tab_down = -1;
        if (back) {
            go_back();
            return;
        }
        if (tab >= 0 && tab != s_tab) {
            sfx_play(SFX_TAB);
            set_tab(tab);
            return;
        }
    }
    if (in->down & KEY_B) {
        go_back();
        return;
    }
    if (in->down & (KEY_L | KEY_R)) {
        sfx_play(SFX_TAB);
        set_tab((s_tab + (in->down & KEY_R ? 1 : TABS - 1)) % TABS);
        return;
    }
    RowList* l = &s_list[s_tab];
    rowlist_input(l, in, dt);
    still += dt;
    if (l->moved) {
        still = 0;
        build_top();
    }
    if (s_tab == YOU_ROOMS) {
        if (still > 0.18f) room_show(focus());
        if (l->hit >= 0) press_room(l->hit);
    } else if (s_tab == YOU_AWARDS && l->hit >= 0 && AWARDS[l->hit].room) {  // to the room it opens
        sfx_play(SFX_SELECT);
        int r = room_find(AWARDS[l->hit].room);
        set_tab(YOU_ROOMS);
        rowlist_set(&s_list[YOU_ROOMS], ROOM_COUNT, r);
        build_top();
    }
}

// ---- top screen ------------------------------------------------------------------------------------------

static void reel(int metal, float cx, float cy, float size, bool have) {
    C2D_Image img = pic_image(PIC_BITS, (size > 50 ? pic_bits_reel0_idx : pic_bits_reels0_idx) + metal);
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, col_fade(0xFFA8BCCCu, have ? draw_alpha() : 0.62f * draw_alpha()), have ? 0.0f : 0.62f);  // not yet: pale, as if under paper
    C2D_DrawParams p = {{cx - size * 0.5f, cy - size * 0.5f, size, size}, {0, 0}, 0.5f, 0};
    C2D_DrawImage(img, &p, &tint);
}

static void draw_stats_top(void) {
    const WatchStats* w = record_stats();
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    label_draw(&s_t[0], 30, 18, TH_INK);
    draw_rect(30, 50, TOP_W - 60, 1, TH_INK_LINE);
    if (!w->known) {
        label_draw(&s_t[8], 30, 60, TH_INK_SOFT);
        return;
    }
    // the week
    label_draw(&s_t[1], 30, 58, TH_INK_SOFT);
    uint32_t most = 60;
    for (int i = 0; i < 7; i++)
        if (w->last7[i] > most) most = w->last7[i];
    for (int i = 0; i < 7; i++) {
        float x = 32 + (float)i * 18, h = 98.0f * (float)w->last7[i] / (float)most;
        draw_rrect(x, 80, 12, 98, 4, 0xFFD4E4ECu);
        if (h >= 1) draw_rrect_vgrad(x, 178 - fmaxf(8, h), 12, fmaxf(8, h), 4, acc_fill(), lit_edge());
        label_draw_center(&s_day[i], x + 6, 182, i == 6 ? TH_INK : TH_INK_SOFT);
    }
    draw_rect(168, 62, 1, 140, TH_INK_LINE);
    // the video and the creator
    label_draw(&s_t[2], 180, 58, TH_INK_SOFT);
    float x = 180;
    if (w->top_id[0]) {
        if (s_top_pic.state == THUMB_READY) draw_image_rounded(thumb_image(&s_top_pic), 180, 78, 76, 43, 5, 1);
        else draw_skeleton(180, 78, 76, 43, 5, g_time);
        x = 264;
    }
    label_draw(&s_t[3], x, 76, TH_INK);
    if (s_t[4].valid) label_draw(&s_t[4], x, 78 + s_t[3].h, TH_INK_VALUE);
    draw_rect(180, 134, 190, 1, TH_INK_LINE);
    label_draw(&s_t[5], 180, 142, TH_INK_SOFT);
    label_draw(&s_t[6], 180, 160, TH_INK);
    if (s_t[7].valid) label_draw(&s_t[7], 180, 182, TH_INK_VALUE);
}

static void draw_awards_top(void) {
    int i = focus();
    bool have = record_has(i);
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    reel(AWARDS[i].metal, 80, 92, 92, have);
    label_draw(&s_t[0], 140, 34, TH_INK);
    label_draw(&s_t[1], 140, 68, TH_INK);
    if (have) {
        label_draw(&s_t[2], 140, 116, TH_INK_GOOD);
    } else {
        float k = (float)award_have(record_tally(), i) / (float)AWARDS[i].need;
        draw_track(140, 112, 226, 9, k, 0xFF1A82E6u, true);
        label_draw(&s_t[2], 140, 124, TH_INK_VALUE);
    }
    if (s_t[3].valid) {
        draw_rrect(26, 152, TOP_W - 52, 28, 8, 0xFFDCEEF6u);
        label_draw_center(&s_t[3], TOP_W * 0.5f, 152 + (28 - s_t[3].h) * 0.5f, have ? TH_INK_GOOD : TH_INK_VALUE);
    }
    label_draw_center(&s_t[4], TOP_W * 0.5f, 188, TH_INK_SOFT);
}

static void room_picture(float x, float y, float w, float h) {
    draw_rect_vgrad(x, y, w, h, 0xFF6E5A1Eu, 0xFF3A2410u);
    draw_shadow(x + w * 0.25f, y + h * 0.2f, w * 0.5f, h * 0.6f, 1.6f, 0x60E0D090u);
    draw_icon(ui_ic_play_idx, x + w * 0.5f - 18, y + h * 0.5f - 18, 36, 0xE8FFFFFFu);
}

static void draw_rooms_top(void) {
    int i = focus();
    bool open = record_room_open(i);
    // A closed room is seen through the keyhole, so to say: in the dark, its screen on.
    room_draw_title(open ? 1.0f : 0.30f, open ? 1.0f : 0.45f, room_picture);
    if (room_changing() || room_shown() != i) draw_spinner(TOP_W - 24, 22, 8, g_time, 0xC0FFFFFFu);
    if (!open && pic_ready(PIC_BITS)) pic_draw(PIC_BITS, pic_bits_lock_idx, 200 - 32, 96, 1);
    draw_rect(0, 0, TOP_W, 32, 0xC0000000u);  // the words stand out in any room
    draw_rect_vgrad(0, 32, TOP_W, 40, 0xC0000000u, 0);
    label_draw_light_center(&s_t[0], TOP_W * 0.5f, 6, TH_LIGHT);
    label_draw_light_center(&s_t[1], TOP_W * 0.5f, 32, TH_LIGHT);
    if (s_t[2].valid) label_draw_light_center(&s_t[2], TOP_W * 0.5f, 166, TH_GOLD);
}

static void draw_top(void) {
    if (s_tab == YOU_ROOMS) {
        draw_rooms_top();
        draw_rect_vgrad(0, TOP_H - 36, TOP_W, 36, 0, 0xB0000000u);
    } else {
        room_draw_soft(0, 0, TOP_W, TOP_H, 1, 1);
        if (s_tab == YOU_STATS) draw_stats_top();
        else draw_awards_top();
    }
    Hint h[3];
    int n = 0;
    if (s_tab == YOU_ROOMS && record_room_open(focus()) && focus() != chosen_room()) h[n++] = (Hint){BTN_A, BTN_NONE, "Move in"};
    if (s_tab == YOU_AWARDS && AWARDS[focus()].room) h[n++] = (Hint){BTN_A, BTN_NONE, "See the room"};
    h[n++] = (Hint){BTN_L, BTN_R, "Tabs"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Back"};
    hints_draw(h, n, false);
}

// ---- bottom screen ----------------------------------------------------------------------------------------

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    const RowList* l = &s_list[s_tab];
    for (int i = 0; i < l->n; i++) {
        if (!rowlist_seen(l, i)) continue;
        float y = rowlist_y(l, i), cy = y + l->row * 0.5f, lit = rowlist_lit(l, i), x = ROWS_X + 14;
        draw_row(ROWS_X, y, ROWS_W, l->row, lit);
        bool dim = false;
        if (s_tab == YOU_AWARDS) {
            reel(AWARDS[i].metal, ROWS_X + 25, cy, 30, record_has(i));
            x = ROWS_X + 48;
            dim = !record_has(i);
            if (record_has(i)) {
                draw_circle(ROWS_RIGHT - 9, cy, 9, TH_INK_GOOD);
                draw_icon(ui_ic_check_idx, ROWS_RIGHT - 16, cy - 7, 14, 0xFFFFFFFFu);
            }
        } else if (s_tab == YOU_ROOMS) {
            dim = !record_room_open(i);
            if (i == chosen_room()) {
                draw_circle(ROWS_RIGHT - 9, cy, 9, TH_INK_GOOD);
                draw_icon(ui_ic_check_idx, ROWS_RIGHT - 16, cy - 7, 14, 0xFFFFFFFFu);
            } else if (dim && pic_ready(PIC_BITS)) {
                pic_draw(PIC_BITS, pic_bits_locks_idx, ROWS_RIGHT - 22, cy - 12, 1);
            }
        }
        label_draw(&s_name[i], x, cy - s_name[i].h * 0.5f, dim ? TH_INK_SOFT : TH_INK);
        if (s_val[i].valid && s_tab != YOU_ROOMS) label_draw_right(&s_val[i], ROWS_RIGHT, cy - s_val[i].h * 0.5f, TH_INK_VALUE);
    }
    rowlist_bar(l);
    rowlist_cover(l);
    back_button(s_back_down);
    for (int i = 0; i < TABS; i++) {
        bool on = i == s_tab;
        float sink = draw_tab(TAB_X[i], BACK_Y, TAB_W[i], BACK_H, on ? 1 : 0, s_tab_down == i);
        label_draw_center(&s_tab_name[i], TAB_X[i] + TAB_W[i] * 0.5f, BACK_Y + (BACK_H - 3 - s_tab_name[i].h) * 0.5f + sink, on ? 0xFFFFFFFFu : TH_INK);
    }
}

const Screen SCREEN_YOU = {enter, leave, update, draw_top, draw_bottom};

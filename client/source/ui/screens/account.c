// YouTube account. Signed in: your channel's name and handle, what comes from
// the account, and Sign out / Switch account. Signed out: sign-in with a code.
// The server asks YouTube for a short code, this screen shows it, and you enter
// it at google.com/device on a phone or PC. The server keeps the sign-in.
//   Signed in:  A sign out (press twice)   X switch account   B back
//   Signed out: A new code (when expired)   B back
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/cJSON.h"
#include "../../core/sfx.h"
#include "../../core/worker.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../rooms.h"
#include "../hints.h"
#include "../menu.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

typedef enum { A_LOADING, A_WAITING, A_SIGNED_IN, A_SIGNED_OUT, A_ERROR } AState;

#define BTN_Y 188.0f
#define BTN_H 44.0f

static const Screen* s_back;
static AState s_state;
static char s_code[24], s_name[96], s_handle[64], s_error[128];
static int s_expires;
static float s_next_poll;
static bool s_busy;
static bool s_first;          // fetch a code by itself once, when the screen opens signed out
static bool s_known_in;       // Settings already knew we're signed in: show that at once
static float s_confirm_until;  // sign out asks twice
static int s_press = -1;
static C2D_TextBuf s_buf, s_dyn;
static Label s_title, s_num[3], s_step[3], s_codel, s_status, s_header, s_go;
static Label s_namel, s_handlel, s_initial, s_badge, s_sync[4], s_btn_switch, s_btn_out;
static Spring s_pop, s_show;
static Thumb s_avatar;
static unsigned s_avatar_gen;

void account_remember(bool signed_in, const char* name, const char* handle) {
    s_known_in = signed_in;
    if (signed_in) {
        snprintf(s_name, sizeof s_name, "%s", name ? name : "");
        snprintf(s_handle, sizeof s_handle, "%s", handle ? handle : "");
    }
}

typedef struct {
    char path[32];
    bool post, ok;
    long status;
    char state[16], code[24], name[96], handle[64], error[128];
    int expires;
} AccJob;

static void acc_run(void* arg, NetCtx* net) {
    AccJob* j = arg;
    HttpResp r;
    j->ok = j->post ? net_post(net, j->path, "text/plain", "", 0, &r, 20000) : net_get(net, j->path, &r, 8000);
    j->status = r.status;
    cJSON* root = r.data && r.len ? cJSON_ParseWithLength(r.data, r.len) : NULL;
    const cJSON* v;
#define STR(key, dst)                                                                         \
    if ((v = cJSON_GetObjectItemCaseSensitive(root, key)) && cJSON_IsString(v) && v->valuestring) \
    snprintf(dst, sizeof dst, "%s", v->valuestring)
    STR("state", j->state);
    STR("code", j->code);
    STR("name", j->name);
    STR("handle", j->handle);
    STR("error", j->error);
    STR("detail", j->error);
#undef STR
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "expires_in")) && cJSON_IsNumber(v)) j->expires = v->valueint;
    if (!j->ok && !j->error[0]) snprintf(j->error, sizeof j->error, "%s", net_error_text(&r));
    cJSON_Delete(root);
    http_resp_free(&r);
}

static void relabel(void);

static void acc_done(void* arg) {
    AccJob* j = arg;
    s_busy = false;
    AState before = s_state;
    if (!j->ok) {
        s_state = A_ERROR;
        snprintf(s_error, sizeof s_error, "%s", j->error);
    } else if (strcmp(j->state, "signed_in") == 0) {
        s_state = A_SIGNED_IN;
        snprintf(s_name, sizeof s_name, "%s", j->name);
        snprintf(s_handle, sizeof s_handle, "%s", j->handle);
        if (before == A_WAITING) {
            sfx_play(SFX_ON);
            spring_kick(&s_pop, 8.0f);
            app_toast("Signed in to YouTube", ui_ic_check_idx, TH_INK_GOOD);
        }
    } else if (strcmp(j->state, "waiting") == 0) {
        s_state = A_WAITING;
        snprintf(s_code, sizeof s_code, "%s", j->code);
        s_expires = j->expires;
    } else {
        if (before == A_SIGNED_IN) app_toast("Signed out of YouTube", ui_ic_person_idx, acc_fill());
        s_avatar_gen++;
        thumb_release(&s_avatar);
        s_state = A_SIGNED_OUT;
        snprintf(s_error, sizeof s_error, "%s", j->error);
    }
    s_known_in = s_state == A_SIGNED_IN;
    relabel();
    free(j);
}

static void request(const char* path, bool post) {
    if (s_busy) return;
    AccJob* j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->path, sizeof j->path, "%s", path);
    j->post = post;
    s_busy = true;
    if (!job_submit(Q_API, acc_run, acc_done, j)) {
        s_busy = false;
        free(j);
    }
}

// First letter of the name (one UTF-8 character), capitalised if it's a-z.
static void initial_of(const char* name, char* out, size_t cap) {
    const unsigned char* p = (const unsigned char*)name;
    while (*p == ' ' || *p == '@') p++;
    if (!*p) {
        snprintf(out, cap, "?");
        return;
    }
    int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : 4;
    snprintf(out, cap, "%.*s", len, (const char*)p);
    if (len == 1 && out[0] >= 'a' && out[0] <= 'z') out[0] -= 32;
}

static void relabel(void) {
    C2D_TextBufClear(s_dyn);
    char t[200];
    switch (s_state) {
        case A_LOADING: snprintf(t, sizeof t, "Asking YouTube for a code"); break;
        case A_WAITING: snprintf(t, sizeof t, "Waiting for you to enter it. The code works for %d more minutes.", (s_expires + 59) / 60); break;
        case A_SIGNED_IN: snprintf(t, sizeof t, "Signed in"); break;
        case A_SIGNED_OUT: snprintf(t, sizeof t, "%s", s_error[0] ? s_error : "Not signed in."); break;
        default: snprintf(t, sizeof t, "%s", s_error[0] ? s_error : "Something went wrong."); break;
    }
    label_make(&s_status, s_dyn, F_BODY, t, 262, 4);
    label_make(&s_codel, s_dyn, F_HUGE, s_state == A_WAITING ? s_code : "", 340, 1);
    label_make(&s_namel, s_dyn, F_HUGE, s_name[0] ? s_name : "Your account", 330, 1);
    if (!s_handle[0] || !label_make(&s_handlel, s_dyn, F_BODY, s_handle, 340, 1)) s_handlel.valid = false;
    char ini[8];
    initial_of(s_name[0] ? s_name : s_handle, ini, sizeof ini);
    label_make(&s_initial, s_dyn, F_HUGE, ini, 60, 1);
}

void account_screen_open(const Screen* back) {
    s_back = back;
    app_set_screen(&SCREEN_ACCOUNT);
}

static void enter(void) {
    if (!s_buf) {
        s_buf = C2D_TextBufNew(1024);
        s_dyn = C2D_TextBufNew(512);
        spring_init(&s_pop, 0, TH_SPRING_BOUNCY);
    }
    C2D_TextBufClear(s_buf);
    label_make(&s_title, s_buf, F_LARGE, "Sign in to YouTube", 330, 1);
    static const char* const STEPS[3] = {"On a phone or PC, open google.com/device", "Enter this code", "Pick your account and allow access"};
    for (int i = 0; i < 3; i++) {
        char n[4] = {(char)('1' + i), 0};
        label_make(&s_num[i], s_buf, F_HEAD, n, 20, 1);
        label_make(&s_step[i], s_buf, F_BODY, STEPS[i], 312, 1);
    }
    label_make(&s_header, s_buf, F_LARGE, "Account", 200, 1);
    label_make(&s_go, s_buf, F_LARGE, "Get a code", 200, 1);
    label_make(&s_badge, s_buf, F_HEAD, "Signed in to YouTube", 200, 1);
    label_make(&s_sync[0], s_buf, F_TITLE, "Your channels' new videos", 230, 1);
    label_make(&s_sync[1], s_buf, F_TITLE, "History, both ways", 230, 1);
    label_make(&s_sync[2], s_buf, F_TITLE, "Watch Later", 230, 1);
    label_make(&s_sync[3], s_buf, F_TITLE, "Likes and subscribing", 230, 1);
    label_make(&s_btn_switch, s_buf, F_TITLE, "Switch", 130, 1);
    label_make(&s_btn_out, s_buf, F_TITLE, "Sign out", 130, 1);
    s_state = s_known_in ? A_SIGNED_IN : A_LOADING;
    s_error[0] = 0;
    s_confirm_until = 0;
    relabel();
    s_busy = false;
    s_first = true;
    spring_init(&s_show, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_show, 1.0f);
    request("/account", false);  // already signed in? Then just show it.
    s_next_poll = g_time + 3.0f;
}

static void leave(void) {}

static void sign_out(void) {
    if (g_time > s_confirm_until) {
        s_confirm_until = g_time + 3.0f;
        sfx_play(SFX_TICK);
        app_toast("Press again to sign out", ui_ic_alert_idx, TH_INK_WARN);
        return;
    }
    s_confirm_until = 0;
    sfx_play(SFX_OFF);
    request("/account/signout", true);
}

static void switch_account(void) {
    // Sign out, then straight to a new code (the next sign-in picks the account).
    sfx_play(SFX_SELECT);
    s_known_in = false;
    s_name[0] = s_handle[0] = 0;
    s_state = A_LOADING;
    relabel();
    s_busy = false;
    request("/account/signout", true);
    s_first = true;
}

static void get_code(void) {
    sfx_play(SFX_SELECT);
    s_state = A_LOADING;
    relabel();
    request("/account/signin", true);
}

static bool in_rect(float x, float y, float rx, float ry, float rw, float rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int control_at(float x, float y) {
    if (in_rect(x, y, 0, 0, BACK_X + BACK_W + 4, BACK_Y + BACK_H + 4)) return 0;  // back
    if (s_state != A_SIGNED_IN) return s_state != A_WAITING && s_state != A_LOADING && in_rect(x, y, 12, BTN_Y, 296, BTN_H) ? 3 : -1;
    if (in_rect(x, y, 12, BTN_Y, 145, BTN_H)) return 1;   // switch
    if (in_rect(x, y, 163, BTN_Y, 145, BTN_H)) return 2;  // sign out
    return -1;
}

static void update(const Input* in, float dt) {
    spring_step(&s_pop, dt);
    if (s_state == A_SIGNED_IN && s_avatar.state == THUMB_EMPTY) {
        ThumbReq r = {&s_avatar, &s_avatar_gen, "avatar", 64, 64, false};
        thumb_fetch_batch(&r, 1, Q_API);
    }
    spring_step(&s_show, dt);
    if (in->down & KEY_B) {
        sfx_play(SFX_BACK);
        app_set_screen(s_back ? s_back : &SCREEN_SETTINGS);
        return;
    }
    if (in->touch_began) s_press = control_at(in->tx, in->ty);
    if (in->touch_ended) {
        int c = control_at(in->tx, in->ty);
        if (c == s_press && in->moved < 12) {
            if (c == 0) {
                sfx_play(SFX_BACK);
                app_set_screen(s_back ? s_back : &SCREEN_SETTINGS);
                return;
            }
            if (c == 1) switch_account();
            if (c == 2) sign_out();
            if (c == 3) get_code();
        }
        s_press = -1;
    }
    if (in->down & KEY_A) {
        if (s_state == A_SIGNED_IN) {
            sign_out();
        } else if (s_state != A_WAITING) {
            get_code();
        }
    }
    if ((in->down & KEY_X) && s_state == A_SIGNED_IN) switch_account();
    // Not signed in yet and no code on screen: get one straight away.
    if (s_first && s_state != A_LOADING) s_first = s_state == A_SIGNED_OUT && !s_error[0];
    if (s_first && !s_busy && !s_known_in && s_state != A_SIGNED_IN) {
        s_first = false;
        s_state = A_LOADING;
        relabel();
        request("/account/signin", true);
    }
    if (s_state == A_WAITING && g_time >= s_next_poll) {
        s_next_poll = g_time + 3.0f;
        request("/account", false);
    }
}

static void draw_hints_bar(void) {
    if (s_state == A_SIGNED_IN) {
        static const Hint h[] = {{BTN_A, BTN_NONE, "Sign out"}, {BTN_X, BTN_NONE, "Switch account"}, {BTN_B, BTN_NONE, "Back"}};
        hints_draw(h, 3, false);
    } else if (s_state == A_WAITING) {
        static const Hint h[] = {{BTN_B, BTN_NONE, "Back (finish on your phone later)"}};
        hints_draw(h, 1, false);
    } else {
        static const Hint h[] = {{BTN_A, BTN_NONE, "Get a code"}, {BTN_B, BTN_NONE, "Back"}};
        hints_draw(h, 2, false);
    }
}

static void draw_profile(void) {
    float cx = TOP_W * 0.5f, cy = 70, r = 38 * (1.0f + s_pop.x * 0.02f);
    draw_shadow(cx - r, cy - r + 4, 2 * r, 2 * r, 0.5f, 0x60000000u);
    draw_circle(cx, cy, r + 3, 0xFFFFFFFFu);
    draw_rrect_vgrad(cx - r, cy - r, 2 * r, 2 * r, r, lit_top(), lit_bottom());
    float a = s_avatar.state == THUMB_READY ? fminf(1.0f, (g_time - s_avatar.shown_at) / 0.25f) : 0.0f;
    if (a < 1.0f) label_draw_center(&s_initial, cx, cy - s_initial.h * 0.5f, TH_INK);
    if (a > 0.0f) draw_image_rounded(thumb_image(&s_avatar), cx - r, cy - r, 2 * r, 2 * r, r, a);
    label_draw_center(&s_namel, cx, 116, TH_INK);
    if (s_handlel.valid) label_draw_center(&s_handlel, cx, 144, TH_INK_SOFT);
    float w = s_badge.w + 26, x = cx - w * 0.5f;
    draw_circle(x + 9, 184, 10, TH_INK_GOOD);
    draw_icon(ui_ic_check_idx, x + 2, 177, 14, 0xFFFFFFFFu);
    label_draw(&s_badge, x + 26, 184 - s_badge.h * 0.5f, TH_INK_GOOD);
}

static void draw_steps(void) {
    label_draw(&s_title, 30, 19, TH_INK);
    draw_rect(30, 47, TOP_W - 60, 1, TH_INK_LINE);
    static const float Y[3] = {58, 88, 178};
    for (int i = 0; i < 3; i++) {
        draw_circle(41, Y[i] + 10, 11, lit_bottom());
        label_draw_center(&s_num[i], 41, Y[i] + 10 - s_num[i].h * 0.5f, TH_INK);
        label_draw(&s_step[i], 60, Y[i] + 10 - s_step[i].h * 0.5f, TH_INK);
    }
    draw_rrect(60, 114, TOP_W - 90, 52, 10, 0xFFCCE0ECu);
    draw_rring(60, 114, TOP_W - 90, 52, 10, 0xFFA4BED0u, 0xFFFFFFFFu);
    float cx = 60 + (TOP_W - 90) * 0.5f;
    if (s_state == A_WAITING) label_draw_center(&s_codel, cx, 140 - s_codel.h * 0.5f, TH_INK);
    else if (s_state == A_LOADING) draw_spinner(cx, 140, 9, g_time, TH_INK_SOFT);
}

static void draw_top(void) {
    room_draw_soft(0, 0, TOP_W, TOP_H, 1, 1);
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    if (s_state == A_SIGNED_IN) draw_profile();
    else draw_steps();
    draw_hints_bar();
}

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    back_button(s_press == 0);
    header_title(&s_header, TH_LIGHT);
    if (s_state == A_SIGNED_IN) {
        static const int icons[4] = {ui_ic_subs_idx, ui_ic_history_idx, ui_ic_later_idx, ui_ic_like_idx};
        draw_card(12, 46, BOT_W - 24, 136, TH_R_CARD);
        for (int i = 0; i < 4; i++) {
            float cy = 46 + 4 + 16 + i * 32;
            if (i) draw_rect(24, cy - 16, BOT_W - 48, 1, TH_INK_LINE);
            draw_icon(icons[i], 24, cy - 10, 20, TH_INK_SOFT);
            label_draw(&s_sync[i], 54, cy - s_sync[i].h * 0.5f, TH_INK);
            draw_circle(BOT_W - 34, cy, 9, TH_INK_GOOD);
            draw_icon(ui_ic_check_idx, BOT_W - 41, cy - 7, 14, 0xFFFFFFFFu);
        }
        bool confirm = g_time < s_confirm_until;
        button_draw(12, BTN_Y, 145, BTN_H, FACE_CREAM, &s_btn_switch, NULL, s_press == 1, 0);
        button_draw(163, BTN_Y, 145, BTN_H, confirm ? FACE_RED : FACE_CREAM, &s_btn_out, NULL, s_press == 2, 0);
        return;
    }
    draw_card(12, 46, BOT_W - 24, 132, TH_R_CARD);
    bool bad = s_state == A_ERROR;
    draw_circle(BOT_W * 0.5f, 78, 20, bad ? TH_INK_WARN : TH_INK_GOOD);
    draw_icon(bad ? ui_ic_alert_idx : ui_ic_person_idx, BOT_W * 0.5f - 12, 66, 24, 0xFFFFFFFFu);
    label_draw_center(&s_status, BOT_W * 0.5f, 106, TH_INK);
    if (s_state == A_WAITING || s_state == A_LOADING) draw_spinner(BOT_W * 0.5f, 210, 9, g_time, TH_LIGHT_SOFT);
    else button_draw(12, BTN_Y, 296, BTN_H, FACE_GREEN, &s_go, NULL, s_press == 3, 0);
}

const Screen SCREEN_ACCOUNT = {enter, leave, update, draw_top, draw_bottom};

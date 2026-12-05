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
#include "../backdrop.h"
#include "../hints.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

typedef enum { A_LOADING, A_WAITING, A_SIGNED_IN, A_SIGNED_OUT, A_ERROR } AState;

#define BTN_Y 186.0f
#define BTN_H 38.0f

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
static Label s_title, s_step[3], s_codel, s_status, s_url, s_header, s_back_l;
static Label s_namel, s_handlel, s_initial, s_badge, s_sync_title, s_sync[4], s_btn_switch, s_btn_out;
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
            app_toast("Signed in to YouTube", ui_ic_check_idx, TH_POSITIVE);
        }
    } else if (strcmp(j->state, "waiting") == 0) {
        s_state = A_WAITING;
        snprintf(s_code, sizeof s_code, "%s", j->code);
        s_expires = j->expires;
    } else {
        if (before == A_SIGNED_IN) app_toast("Signed out of YouTube", ui_ic_person_idx, acc());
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
        case A_WAITING: snprintf(t, sizeof t, "Waiting for you to approve. The code works for %d min.", (s_expires + 59) / 60); break;
        case A_SIGNED_IN: snprintf(t, sizeof t, "Signed in"); break;
        case A_SIGNED_OUT: snprintf(t, sizeof t, "%s", s_error[0] ? s_error : "Not signed in."); break;
        default: snprintf(t, sizeof t, "%s", s_error[0] ? s_error : "Something went wrong."); break;
    }
    label_make(&s_status, s_dyn, F_BODY, t, 300, 3);
    label_make(&s_codel, s_dyn, F_LARGE, s_state == A_WAITING ? s_code : "", 340, 1);
    label_make(&s_namel, s_dyn, F_LARGE, s_name[0] ? s_name : "Your account", 340, 1);
    if (!s_handle[0] || !label_make(&s_handlel, s_dyn, F_BODY, s_handle, 340, 1)) s_handlel.valid = false;
    char ini[8];
    initial_of(s_name[0] ? s_name : s_handle, ini, sizeof ini);
    label_make(&s_initial, s_dyn, F_LARGE, ini, 60, 1);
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
    label_make(&s_title, s_buf, F_TITLE, "Sign in to YouTube", 352, 1);
    label_make(&s_step[0], s_buf, F_BODY, "1  On your phone or computer, open", 340, 1);
    label_make(&s_url, s_buf, F_HEAD, "google.com/device", 340, 1);
    label_make(&s_step[1], s_buf, F_BODY, "2  Enter this code", 340, 1);
    label_make(&s_step[2], s_buf, F_BODY, "3  Pick your account and allow access", 340, 1);
    label_make(&s_header, s_buf, F_LARGE, "Account", 200, 1);
    label_make(&s_back_l, s_buf, F_SMALL, "Back", 60, 1);
    label_make(&s_badge, s_buf, F_SMALL, "YouTube account", 140, 1);
    label_make(&s_sync_title, s_buf, F_SMALL, "FROM YOUR ACCOUNT", 200, 1);
    label_make(&s_sync[0], s_buf, F_BODY, "Subscriptions feed", 230, 1);
    label_make(&s_sync[1], s_buf, F_BODY, "History, both ways", 230, 1);
    label_make(&s_sync[2], s_buf, F_BODY, "Watch Later", 230, 1);
    label_make(&s_sync[3], s_buf, F_BODY, "Likes and subscribe buttons", 230, 1);
    label_make(&s_btn_switch, s_buf, F_BODY, "Switch account", 120, 1);
    label_make(&s_btn_out, s_buf, F_BODY, "Sign out", 120, 1);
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
        app_toast("Press A again to sign out", ui_ic_alert_idx, TH_CAUTION);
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

static bool in_rect(float x, float y, float rx, float ry, float rw, float rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int control_at(float x, float y) {
    if (in_rect(x, y, BOT_W - 90, 0, 90, 40)) return 0;  // back
    if (s_state != A_SIGNED_IN) return -1;
    if (in_rect(x, y, 12, BTN_Y, 144, BTN_H)) return 1;   // switch
    if (in_rect(x, y, 164, BTN_Y, 144, BTN_H)) return 2;  // sign out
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
        }
        s_press = -1;
    }
    if (in->down & KEY_A) {
        if (s_state == A_SIGNED_IN) {
            sign_out();
        } else if (s_state != A_WAITING) {
            sfx_play(SFX_SELECT);
            s_state = A_LOADING;
            relabel();
            request("/account/signin", true);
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

static void draw_profile_top(void) {
    float t = s_show.x > 1 ? 1 : s_show.x;
    float cx = TOP_W * 0.5f, cy = 74 + (1 - t) * 6;
    float k = 1.0f + s_pop.x * 0.02f, r = 34 * k;
    // The avatar: the name's first letter on an accent disc with a glass rim.
    draw_shadow(cx - r, cy - r + 6, 2 * r, 2 * r, 0.8f, 0x80000000u);
    draw_rrect_vgrad(cx - r, cy - r, 2 * r, 2 * r, r, acc(), acc_fill());
    draw_rring(cx - r, cy - r, 2 * r, 2 * r, r, 0x99FFFFFFu, 0x1AFFFFFFu);
    if (s_avatar.state == THUMB_READY) {
        float a = fminf(1.0f, (g_time - s_avatar.shown_at) / 0.25f);
        draw_image_rounded(thumb_image(&s_avatar), cx - r, cy - r, 2 * r, 2 * r, r > 40 ? 40 : r, a);
        if (a < 1.0f) label_draw_center(&s_initial, cx, cy - s_initial.h * 0.5f, col_fade(TH_ON_ACCENT, 1 - a));
    } else {
        label_draw_center(&s_initial, cx, cy - s_initial.h * 0.5f, TH_ON_ACCENT);
    }
    label_draw_center(&s_namel, cx, cy + r + 10, TH_LABEL);
    float y = cy + r + 12 + s_namel.h;
    if (s_handlel.valid) {
        label_draw_center(&s_handlel, cx, y, TH_LABEL_SECONDARY);
        y += s_handlel.h + 8;
    } else {
        y += 6;
    }
    float bw = s_badge.w + 34;
    draw_rrect(cx - bw * 0.5f, y, bw, 20, 10, TH_POSITIVE_FILL);
    draw_icon(ui_ic_check_idx, cx - bw * 0.5f + 8, y + 2, 16, TH_ON_POSITIVE);
    label_draw(&s_badge, cx - bw * 0.5f + 27, y + (20 - s_badge.h) * 0.5f, TH_ON_POSITIVE);
}

static void draw_top(void) {
    backdrop_fill(true);
    draw_shadow(-60, -70, 260, 180, 2.5f, col_fade(acc_fill(), 0.35f));
    if (s_state == A_SIGNED_IN) {
        draw_profile_top();
        draw_hints_bar();
        return;
    }
    label_draw(&s_title, 20, 16, TH_LABEL);
    label_draw(&s_step[0], 24, 50, TH_LABEL_SECONDARY);
    label_draw(&s_url, 44, 70, acc());
    label_draw(&s_step[1], 24, 98, TH_LABEL_SECONDARY);
    draw_glass(24, 118, TOP_W - 48, 50, TH_RADIUS_LG, GLASS_THICK);
    if (s_state == A_WAITING) label_draw_center(&s_codel, TOP_W * 0.5f, 118 + (50 - s_codel.h) * 0.5f, TH_GLASS_LABEL);
    else draw_spinner(TOP_W * 0.5f, 143, 8, g_time, TH_GLASS_LABEL_SECONDARY);
    label_draw(&s_step[2], 24, 178, TH_LABEL_SECONDARY);
    draw_hints_bar();
}

static void draw_header(void) {
    label_draw(&s_header, 14, 9, TH_LABEL);
    float bw = s_back_l.w + 16;
    draw_rrect(BOT_W - 14 - bw, 12, bw, 18, 9, s_press == 0 ? TH_FILL_1 : TH_FILL_2);
    label_draw(&s_back_l, BOT_W - 14 - bw + 8, 12 + (18 - s_back_l.h) * 0.5f, TH_LABEL_SECONDARY);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    draw_header();
    if (s_state == A_SIGNED_IN) {
        float y = 46;
        label_draw(&s_sync_title, 22, y, TH_LABEL_TERTIARY);
        y += 16;
        draw_rrect(8, y, BOT_W - 16, 4 * 28 + 8, TH_RADIUS_LG, TH_BG_RAISED);
        static const int icons[4] = {ui_ic_subs_idx, ui_ic_history_idx, ui_ic_later_idx, ui_ic_like_idx};
        for (int i = 0; i < 4; i++) {
            float ry = y + 4 + i * 28;
            if (i) draw_rect(46, ry, BOT_W - 62, 1, TH_SEPARATOR);
            draw_icon(icons[i], 20, ry + 5, 18, acc());
            label_draw(&s_sync[i], 48, ry + (28 - s_sync[i].h) * 0.5f, TH_LABEL);
            draw_icon(ui_ic_check_idx, BOT_W - 36, ry + 7, 14, TH_POSITIVE);
        }
        bool confirm = g_time < s_confirm_until;
        draw_glass(12, BTN_Y, 144, BTN_H, BTN_H * 0.5f, GLASS_REGULAR);
        if (s_press == 1) draw_rrect(12, BTN_Y, 144, BTN_H, BTN_H * 0.5f, 0x22FFFFFFu);
        label_draw_center(&s_btn_switch, 84, BTN_Y + (BTN_H - s_btn_switch.h) * 0.5f, TH_GLASS_LABEL);
        draw_glass(164, BTN_Y, 144, BTN_H, BTN_H * 0.5f, GLASS_REGULAR);
        if (confirm) draw_rrect(164, BTN_Y, 144, BTN_H, BTN_H * 0.5f, col_fade(TH_CRITICAL, 0.35f));
        if (s_press == 2) draw_rrect(164, BTN_Y, 144, BTN_H, BTN_H * 0.5f, 0x22FFFFFFu);
        label_draw_center(&s_btn_out, 236, BTN_Y + (BTN_H - s_btn_out.h) * 0.5f, TH_CRITICAL);
        return;
    }
    draw_circle(BOT_W * 0.5f, 80, 24, TH_FILL_3);
    draw_icon(ui_ic_person_idx, BOT_W * 0.5f - 12, 68, 24, s_state == A_ERROR ? TH_CAUTION : TH_LABEL_SECONDARY);
    label_draw_center(&s_status, BOT_W * 0.5f, 118, TH_LABEL_SECONDARY);
    if (s_state == A_WAITING || s_state == A_LOADING) draw_spinner(BOT_W * 0.5f, 190, 7, g_time, acc());
}

const Screen SCREEN_ACCOUNT = {enter, leave, update, draw_top, draw_bottom};

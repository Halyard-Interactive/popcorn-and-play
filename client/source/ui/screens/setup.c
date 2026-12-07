// First run: enter the laptop's address, then the 6-digit pairing code.
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../core/cJSON.h"
#include "../../core/config.h"
#include "../../core/watchdog.h"
#include "../../core/log.h"
#include "../../core/sfx.h"
#include "../../core/worker.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../backdrop.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

typedef enum { ST_ADDRESS, ST_CHECKING, ST_PAIR, ST_PAIRING, ST_ERROR } Step;

static Step s_step;
static Step s_retry;  // step to repeat from the error state
static char s_status[128];
static C2D_TextBuf s_buf;
static Label s_title, s_sub, s_l_server, s_v_server, s_l_pair, s_v_pair, s_l_status, s_l_button, s_hint;
static Spring s_press;  // button squash
static bool s_dirty = true;

static void rebuild(void) {
    C2D_TextBufClear(s_buf);
    label_make(&s_title, s_buf, F_LARGE, "Popcorn & Play", 300, 1);
    label_make(&s_sub, s_buf, F_BODY, "Connect to Popcorn & Play Server on your PC.", 340, 2);
    label_make(&s_l_server, s_buf, F_HEAD, "Server", 120, 1);
    char addr[96];
    if (config_has_server()) snprintf(addr, sizeof addr, "%s:%d", g_config.host, g_config.port);
    else snprintf(addr, sizeof addr, "Not set");
    label_make(&s_v_server, s_buf, F_BODY, addr, 150, 1);
    label_make(&s_l_pair, s_buf, F_HEAD, "Pairing", 120, 1);
    label_make(&s_v_pair, s_buf, F_BODY, config_is_paired() ? "Paired" : "Not paired", 150, 1);
    label_make(&s_l_status, s_buf, F_META, s_status, 280, 2);
    const char* btn = "Set address";
    if (s_step == ST_PAIR) btn = "Enter code";
    else if (s_step == ST_ERROR) btn = "Try again";
    else if (s_step == ST_CHECKING || s_step == ST_PAIRING) btn = "Connecting";
    label_make(&s_l_button, s_buf, F_HEAD, btn, 200, 1);
    label_make(&s_hint, s_buf, F_META, "Start the server with: python -m popcornplay serve", 360, 1);
    s_dirty = false;
}

static void set_status(Step step, const char* fmt, const char* arg) {
    s_step = step;
    snprintf(s_status, sizeof s_status, fmt, arg ? arg : "");
    s_dirty = true;
}

// ---- jobs ------------------------------------------------------------------------

typedef struct {
    bool ok;
    char error[96];
    char version[24];
    char code[8];
    char token[64];
} SetupJob;

static void check_run(void* arg, NetCtx* net) {
    SetupJob* j = arg;
    HttpResp r;
    j->ok = net_get(net, "/health", &r, 4000);
    if (j->ok) {
        cJSON* root = cJSON_ParseWithLength(r.data, r.len);
        const cJSON* name = cJSON_GetObjectItemCaseSensitive(root, "name");
        const cJSON* ver = cJSON_GetObjectItemCaseSensitive(root, "version");
        j->ok = root && cJSON_IsString(name) && strcmp(name->valuestring, "ctrtube") == 0;
        if (j->ok && cJSON_IsString(ver)) snprintf(j->version, sizeof j->version, "%s", ver->valuestring);
        if (!j->ok) snprintf(j->error, sizeof j->error, "That address isn't a Popcorn & Play server.");
        cJSON_Delete(root);
    } else {
        snprintf(j->error, sizeof j->error, "%s", net_error_text(&r));
    }
    http_resp_free(&r);
}

static void check_done(void* arg) {
    SetupJob* j = arg;
    if (j->ok) {
        set_status(ST_PAIR, "Found Popcorn & Play Server %s. Enter the code from its dashboard.", j->version);
        app_check_server();
    } else {
        s_retry = ST_ADDRESS;
        set_status(ST_ERROR, "%s", j->error);
        sfx_play(SFX_ERROR);
    }
    free(j);
}

static void pair_run(void* arg, NetCtx* net) {
    SetupJob* j = arg;
    char body[96];
    snprintf(body, sizeof body, "{\"code\":\"%s\",\"name\":\"New 3DS\"}", j->code);
    HttpResp r;
    j->ok = net_post(net, "/pair", "application/json", body, strlen(body), &r, 5000);
    if (j->ok) {
        cJSON* root = cJSON_ParseWithLength(r.data, r.len);
        const cJSON* tok = cJSON_GetObjectItemCaseSensitive(root, "token");
        j->ok = cJSON_IsString(tok) && strlen(tok->valuestring) < sizeof j->token;
        if (j->ok) snprintf(j->token, sizeof j->token, "%s", tok->valuestring);
        cJSON_Delete(root);
    }
    if (!j->ok) snprintf(j->error, sizeof j->error, "%s", net_error_text(&r));
    http_resp_free(&r);
}

static void pair_done(void* arg) {
    SetupJob* j = arg;
    if (j->ok) {
        snprintf(g_config.token, sizeof g_config.token, "%s", j->token);
        config_save();
        net_set_server(g_config.host, g_config.port, g_config.token);
        log_printf("paired with %s:%d", g_config.host, g_config.port);
        app_check_server();
        app_toast("Paired with your server", ui_ic_check_idx, TH_POSITIVE);
        sfx_play(SFX_REFRESH);
        app_set_screen(&SCREEN_HOME);
    } else {
        s_retry = ST_PAIR;
        set_status(ST_ERROR, "%s", j->error);
    }
    free(j);
}

// ---- keyboard ---------------------------------------------------------------------

static void ask_address(void) {
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 21);
    swkbdSetNumpadKeys(&kb, '.', ':');
    swkbdSetHintText(&kb, "Laptop address, e.g. 192.168.1.20:8787");
    char initial[80] = "";
    if (config_has_server()) {
        snprintf(initial, sizeof initial, "%s:%d", g_config.host, g_config.port);
    } else {
        // Start from this 3DS's own network prefix: the laptop is on the same one.
        struct in_addr me = {.s_addr = (in_addr_t)gethostid()};
        const char* ip = inet_ntoa(me);
        const char* last = ip ? strrchr(ip, '.') : NULL;
        if (last && me.s_addr != 0) snprintf(initial, sizeof initial, "%.*s", (int)(last - ip + 1), ip);
    }
    swkbdSetInitialText(&kb, initial);
    char out[32];
    if (keyboard_input(&kb, out, sizeof out) != SWKBD_BUTTON_CONFIRM) return;
    char host[64];
    int port;
    if (!config_parse_address(out, host, sizeof host, &port)) {
        s_retry = ST_ADDRESS;
        set_status(ST_ERROR, "Enter an address like 192.168.1.20:8787.", NULL);
        return;
    }
    snprintf(g_config.host, sizeof g_config.host, "%s", host);
    g_config.port = port;
    g_config.token[0] = 0;  // a new server needs a new pairing
    config_save();
    net_set_server(g_config.host, g_config.port, "");
    SetupJob* j = calloc(1, sizeof *j);
    if (!j) return;
    set_status(ST_CHECKING, "Checking %s...", out);
    if (!job_submit(Q_API, check_run, check_done, j)) free(j);
}

static void ask_code(void) {
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NUMPAD, 2, 6);
    swkbdSetValidation(&kb, SWKBD_FIXEDLEN, 0, 0);
    swkbdSetHintText(&kb, "6-digit pairing code");
    char out[8];
    if (keyboard_input(&kb, out, sizeof out) != SWKBD_BUTTON_CONFIRM) return;
    SetupJob* j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->code, sizeof j->code, "%s", out);
    set_status(ST_PAIRING, "Pairing...", NULL);
    if (!job_submit(Q_API, pair_run, pair_done, j)) free(j);
}

static bool s_start_at_pairing;

void setup_open_pairing(void) {
    s_start_at_pairing = true;
    app_set_screen(&SCREEN_SETUP);
}

static void primary_action(void) {
    sfx_play(SFX_SELECT);
    spring_kick(&s_press, -6.0f);
    Step step = s_step == ST_ERROR ? s_retry : s_step;
    if (step == ST_ADDRESS) ask_address();
    else if (step == ST_PAIR) ask_code();
}

// ---- screen ------------------------------------------------------------------------

#define CARD_X 12.0f
#define CARD_Y 14.0f
#define CARD_W 296.0f
#define ROW_H 44.0f
#define BTN_Y 176.0f
#define BTN_H 40.0f

static void enter(void) {
    if (!s_buf) s_buf = C2D_TextBufNew(1024);
    spring_init(&s_press, 0.0f, TH_SPRING_GEL);
    if (s_start_at_pairing || (config_has_server() && !config_is_paired())) {
        s_start_at_pairing = false;
        set_status(ST_PAIR, "Enter the code shown in the server window.", NULL);
    } else {
        set_status(ST_ADDRESS, "Enter the address the server printed when it started.", NULL);
    }
}

static void leave(void) {}

static void update(const Input* in, float dt) {
    spring_step(&s_press, dt);
    if (s_dirty) rebuild();
    bool busy = s_step == ST_CHECKING || s_step == ST_PAIRING;
    if (busy) return;
    if (in->down & KEY_A) primary_action();
    if ((in->down & KEY_B) && config_is_paired()) {
        sfx_play(SFX_BACK);
        app_set_screen(&SCREEN_SETTINGS);
    }
    if (in->touch_ended && in->moved < 8.0f) {
        float x = in->tx, y = in->ty;
        if (x >= CARD_X && x < CARD_X + CARD_W && y >= CARD_Y && y < CARD_Y + ROW_H) {
            spring_kick(&s_press, -6.0f);
            ask_address();
        } else if (x >= CARD_X && x < CARD_X + CARD_W && y >= CARD_Y + ROW_H && y < CARD_Y + 2 * ROW_H &&
                   config_has_server()) {
            spring_kick(&s_press, -6.0f);
            ask_code();
        } else if (y >= BTN_Y && y < BTN_Y + BTN_H) {
            primary_action();
        }
    }
}

static void draw_top(void) {
    // A deep accent glow behind the brand mark.
    backdrop_fill(true);
    draw_rect_vgrad(0, 0, TOP_W, TOP_H, 0x802A140Bu, 0x00000000u);
    float cx = TOP_W * 0.5f, cy = 92.0f, r = 34.0f;
    draw_shadow(cx - r, cy - r + 6, 2 * r, 2 * r, 0.8f, 0x80000000u);
    draw_rrect_vgrad(cx - r, cy - r, 2 * r, 2 * r, r, acc(), acc_fill());
    draw_rring(cx - r, cy - r, 2 * r, 2 * r, r, 0x80FFFFFFu, 0x10FFFFFFu);
    draw_icon(ui_ic_play_idx, cx - 13, cy - 14, 28, TH_ON_ACCENT);
    label_draw_center(&s_title, cx, 140, TH_LABEL);
    label_draw_center(&s_sub, cx, 166, TH_LABEL_SECONDARY);
    label_draw_center(&s_hint, cx, 214, TH_LABEL_TERTIARY);
}

static void draw_row(float y, int icon, const Label* l, const Label* v, bool chevron) {
    draw_icon(icon, CARD_X + 12, y + (ROW_H - 18) * 0.5f, 18, acc());
    label_draw(l, CARD_X + 38, y + (ROW_H - l->h) * 0.5f, TH_GLASS_LABEL);
    float right = CARD_X + CARD_W - (chevron ? 30 : 14);
    label_draw_right(v, right, y + (ROW_H - v->h) * 0.5f, TH_GLASS_LABEL_SECONDARY);
    if (chevron) draw_icon(ui_ic_chevron_idx, CARD_X + CARD_W - 26, y + (ROW_H - 14) * 0.5f, 14, TH_LABEL_TERTIARY);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    draw_glass(CARD_X, CARD_Y, CARD_W, 2 * ROW_H, TH_RADIUS_LG, GLASS_THICK);
    draw_row(CARD_Y, ui_ic_server_idx, &s_l_server, &s_v_server, true);
    draw_rect(CARD_X + 38, CARD_Y + ROW_H, CARD_W - 50, 1, TH_SEPARATOR);
    draw_row(CARD_Y + ROW_H, ui_ic_check_idx, &s_l_pair, &s_v_pair, config_has_server());

    float sy = CARD_Y + 2 * ROW_H + 14;
    bool busy = s_step == ST_CHECKING || s_step == ST_PAIRING;
    bool err = s_step == ST_ERROR;
    float tx = CARD_X + 6;
    if (busy) {
        draw_spinner(tx + 7, sy + 7, 6, g_time, TH_LABEL_SECONDARY);
        tx += 20;
    } else if (err) {
        draw_icon(ui_ic_alert_idx, tx, sy - 1, 16, TH_CRITICAL);
        tx += 20;
    }
    label_draw(&s_l_status, tx, sy, err ? TH_CRITICAL : TH_LABEL_SECONDARY);

    // The one tinted action on this screen.
    float squash = s_press.x;  // negative while pressed
    float bw = 200 + squash * 2, bh = BTN_H + squash;
    float bx = (BOT_W - bw) * 0.5f, by = BTN_Y + (BTN_H - bh) * 0.5f;
    draw_glass(bx, by, bw, bh, bh * 0.5f, busy ? GLASS_REGULAR : GLASS_TINTED);
    float lx = (BOT_W - s_l_button.w) * 0.5f;
    if (busy) {
        draw_spinner(bx + 22, by + bh * 0.5f, 6, g_time, TH_ON_ACCENT);
    }
    label_draw(&s_l_button, lx, by + (bh - s_l_button.h) * 0.5f, TH_ON_ACCENT);
}

const Screen SCREEN_SETUP = {enter, leave, update, draw_top, draw_bottom};

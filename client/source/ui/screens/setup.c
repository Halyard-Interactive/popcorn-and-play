// First run: your PC's address, then the 6-digit pairing code. The card on the top screen says where to find
// them.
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
#include "../rooms.h"
#include "../hints.h"
#include "../menu.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

typedef enum { ST_ADDRESS, ST_CHECKING, ST_PAIR, ST_PAIRING, ST_ERROR } Step;

static Step s_step;
static Step s_retry;  // step to repeat from the error state
static char s_status[128];
static C2D_TextBuf s_buf;
static Label s_title, s_step_n[3], s_step_t[3], s_header, s_l_server, s_v_server, s_l_pair, s_v_pair, s_l_status, s_l_button;
static int s_press = -1;  // what a finger is on: 0 the button, 1 the address, 2 the code, 3 Back
static bool s_dirty = true;

static void rebuild(void) {
    static const char* const STEPS[3] = {
        "On your PC, run Popcorn & Play. It's on the same GitHub page as this app",
        "Enter the address its dashboard shows, like 192.168.1.20:8787",
        "Click Get a pairing code there, and enter the 6 digits here",
    };
    C2D_TextBufClear(s_buf);
    label_make(&s_title, s_buf, F_LARGE, "Connect to your PC", 330, 1);
    for (int i = 0; i < 3; i++) {
        char n[4] = {(char)('1' + i), 0};
        label_make(&s_step_n[i], s_buf, F_HEAD, n, 20, 1);
        label_make(&s_step_t[i], s_buf, F_BODY, STEPS[i], 306, 2);
    }
    label_make(&s_header, s_buf, F_LARGE, "Set up", 200, 1);
    label_make(&s_l_server, s_buf, F_TITLE, "Address", 120, 1);
    char addr[96];
    if (config_has_server()) snprintf(addr, sizeof addr, "%s:%d", g_config.host, g_config.port);
    else snprintf(addr, sizeof addr, "Not set");
    label_make(&s_v_server, s_buf, F_HEAD, addr, 160, 1);
    label_make(&s_l_pair, s_buf, F_TITLE, "Pairing", 120, 1);
    label_make(&s_v_pair, s_buf, F_HEAD, config_is_paired() ? "Paired" : "Not paired", 160, 1);
    label_make(&s_l_status, s_buf, F_META, s_status, 270, 2);
    const char* btn = "Enter the address";
    if (s_step == ST_PAIR) btn = "Enter the code";
    else if (s_step == ST_ERROR) btn = "Try again";
    else if (s_step == ST_CHECKING || s_step == ST_PAIRING) btn = "One moment";
    label_make(&s_l_button, s_buf, F_LARGE, btn, 240, 1);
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
        if (!j->ok) snprintf(j->error, sizeof j->error, "Something answered there, but it isn't Popcorn & Play.");
        cJSON_Delete(root);
    } else {
        snprintf(j->error, sizeof j->error, "%s", net_error_text(&r));
    }
    http_resp_free(&r);
}

static void check_done(void* arg) {
    SetupJob* j = arg;
    if (j->ok) {
        set_status(ST_PAIR, "Found your PC. Now the pairing code from its dashboard.", NULL);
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
        app_toast("Connected to your PC", ui_ic_check_idx, TH_INK_GOOD);
        sfx_play(SFX_INTRO);
        app_curtain(&SCREEN_TITLE, NULL);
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
    swkbdSetHintText(&kb, "Your PC's address, like 192.168.1.20:8787");
    char initial[80] = "";
    if (config_has_server()) {
        snprintf(initial, sizeof initial, "%s:%d", g_config.host, g_config.port);
    } else {
        // Start from this 3DS's own network: the PC is on the same one.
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
    if (app_current_screen() == &SCREEN_TITLE) app_curtain(&SCREEN_SETUP, NULL);
    else app_set_screen(&SCREEN_SETUP);
}

static void primary_action(void) {
    sfx_play(SFX_SELECT);
    Step step = s_step == ST_ERROR ? s_retry : s_step;
    if (step == ST_ADDRESS) ask_address();
    else if (step == ST_PAIR) ask_code();
}

// ---- screen ------------------------------------------------------------------------

#define ROW_X 12.0f
#define ROW_W 296.0f
#define ROW1_Y 48.0f
#define ROW2_Y 94.0f
#define BTN_Y 182.0f
#define BTN_H 50.0f

static void enter(void) {
    if (!s_buf) s_buf = C2D_TextBufNew(1024);
    s_press = -1;
    if (s_start_at_pairing || (config_has_server() && !config_is_paired())) {
        s_start_at_pairing = false;
        set_status(ST_PAIR, "Enter the 6-digit code from the dashboard on your PC.", NULL);
    } else {
        set_status(ST_ADDRESS, "Enter the address the dashboard on your PC shows.", NULL);
    }
}

static void leave(void) {}

static void go_back(void) {
    sfx_play(SFX_BACK);
    if (config_is_paired()) app_set_screen(&SCREEN_SETTINGS);
    else app_curtain(&SCREEN_TITLE, NULL);
}

static int at(float x, float y) {
    if (x < BACK_X + BACK_W + 4 && y < BACK_Y + BACK_H + 4) return 3;
    if (y >= BTN_Y && y < BTN_Y + BTN_H) return 0;
    if (y >= ROW1_Y && y < ROW1_Y + 40) return 1;
    if (y >= ROW2_Y && y < ROW2_Y + 40 && config_has_server()) return 2;
    return -1;
}

static void update(const Input* in, float dt) {
    (void)dt;
    if (s_dirty) rebuild();
    if (s_step == ST_CHECKING || s_step == ST_PAIRING) return;
    if (in->touch_began) s_press = at(in->tx, in->ty);
    int hit = -1;
    if (in->touch_ended) {
        if (s_press >= 0 && s_press == at(in->tx, in->ty)) hit = s_press;
        s_press = -1;
    }
    if ((in->down & KEY_B) || hit == 3) {
        go_back();
        return;
    }
    if ((in->down & KEY_A) || hit == 0) {
        primary_action();
    } else if (hit == 1) {
        sfx_play(SFX_SELECT);
        ask_address();
    } else if (hit == 2) {
        sfx_play(SFX_SELECT);
        ask_code();
    }
}

static int current_step(void) {
    Step st = s_step == ST_ERROR ? s_retry : s_step;
    return st == ST_PAIR || st == ST_PAIRING ? 2 : 1;
}

static void draw_top(void) {
    room_draw_soft(0, 0, TOP_W, TOP_H, 1, 1);
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    label_draw(&s_title, 30, 19, TH_INK);
    draw_rect(30, 47, TOP_W - 60, 1, TH_INK_LINE);
    float y = 58;
    for (int i = 0; i < 3; i++) {  // the ones done have a tick, the one to do now is gold
        bool done = i < current_step() && config_has_server(), now = i == current_step();
        draw_circle(41, y + 11, 12, done ? TH_INK_GOOD : now ? lit_bottom() : 0xFFB8CAD8u);
        if (done) draw_icon(ui_ic_check_idx, 33, y + 3, 16, 0xFFFFFFFFu);
        else label_draw_center(&s_step_n[i], 41, y + 11 - s_step_n[i].h * 0.5f, TH_INK);
        label_draw(&s_step_t[i], 62, y + (s_step_t[i].h < 24 ? 2 : -3), done ? TH_INK_SOFT : TH_INK);
        y += 50;
    }
    static const Hint code[] = {{BTN_A, BTN_NONE, "Enter the code"}, {BTN_B, BTN_NONE, "Back"}};
    static const Hint address[] = {{BTN_A, BTN_NONE, "Enter the address"}, {BTN_B, BTN_NONE, "Back"}};
    hints_draw(current_step() == 2 ? code : address, 2, false);
}

static void draw_line(float y, const Label* l, const Label* v, bool pressed, bool good) {
    draw_row(ROW_X, y + (pressed ? 1 : 0), ROW_W, 40, 0);
    float cy = y + 20 + (pressed ? 1 : 0);
    label_draw(l, ROW_X + 14, cy - l->h * 0.5f, TH_INK);
    label_draw_right(v, ROW_X + ROW_W - 32, cy - v->h * 0.5f, good ? TH_INK_GOOD : TH_INK_VALUE);
    draw_icon(ui_ic_chevron_idx, ROW_X + ROW_W - 26, cy - 7, 14, TH_INK_SOFT);
}

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    back_button(s_press == 3);
    header_title(&s_header, TH_LIGHT);
    draw_line(ROW1_Y, &s_l_server, &s_v_server, s_press == 1, false);
    draw_line(ROW2_Y, &s_l_pair, &s_v_pair, s_press == 2, config_is_paired());

    bool busy = s_step == ST_CHECKING || s_step == ST_PAIRING, err = s_step == ST_ERROR;
    float sy = 142 + (34 - s_l_status.h) * 0.5f, total = s_l_status.w + (busy || err ? 24 : 0), x = (BOT_W - total) * 0.5f;
    if (busy) draw_spinner(x + 8, sy + s_l_status.h * 0.5f, 6, g_time, TH_LIGHT_SOFT);
    else if (err) draw_icon(ui_ic_alert_idx, x, sy + s_l_status.h * 0.5f - 8, 16, TH_WARN);
    label_draw_light(&s_l_status, x + (busy || err ? 24 : 0), sy, TH_LIGHT);
    button_draw(ROW_X, BTN_Y, ROW_W, BTN_H, busy ? FACE_DARK : FACE_GREEN, &s_l_button, NULL, s_press == 0, 0);
}

const Screen SCREEN_SETUP = {enter, leave, update, draw_top, draw_bottom};

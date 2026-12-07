// App-wide state shared by the screens: time, input, server status, toasts.
#pragma once
#include <3ds.h>
#include <stdbool.h>

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240

typedef struct {
    u32 down, held, up;
    bool touching, touch_began, touch_ended;
    float tx, ty;         // touch position (bottom screen)
    float start_x, start_y;
    float moved;          // max distance from the touch start
    circlePosition circle;
} Input;

typedef struct {
    bool online;       // last /health call succeeded
    bool checked;      // at least one /health answer (or failure) so far
    bool paired;
    bool steps;        // it makes a video in several qualities at once (player/steps.h)
    char version[24];
    char ytdlp[24];
    char ffmpeg[24];
    char deno[24];
    char error[96];    // last connection error, user-facing
    char remote_kind[12];   // away from home: "tailscale", "cf_quick", "cf_token", or ""
    char remote_state[10];  // "on", "starting", "error" (as the server reports it)
    char remote_error[84];
} ServerInfo;

typedef struct {
    void (*enter)(void);
    void (*leave)(void);
    void (*update)(const Input* in, float dt);
    void (*draw_top)(void);
    void (*draw_bottom)(void);
} Screen;

extern float g_time;  // seconds since start
extern ServerInfo g_server;

void app_set_screen(const Screen* s);
// The same behind a curtain, for going to and from the title screen: it closes, the screens change, it
// opens. `then` (or NULL) runs once it's open. With Reduce motion: the plain change.
void app_curtain(const Screen* s, void (*then)(void));
const Screen* app_current_screen(void);
// Short message on the bottom screen. icon: atlas index or -1.
void app_toast(const char* msg, int icon, u32 tint);
// Ask the server for /health now (result lands in g_server).
void app_check_server(void);
void app_post_selfreport_when_online(const char* json);

// Called from main.c
void app_init(void);
void app_update(const Input* in, float dt);
// First thing in main, before the graphics and sound libraries start (their HOME hooks come after).
void app_early_hooks(void);
void app_simulate_home(bool going);  // dev only: the app's side of the HOME menu, in an emulator
// Once a frame after C3D_FrameBegin, before the screens draw: GPU work they read (render to texture).
void app_prerender(void);
void app_draw_top(void);
void app_draw_bottom(void);
void app_exit(void);

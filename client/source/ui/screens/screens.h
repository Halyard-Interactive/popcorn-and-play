#pragma once
#include "../../app.h"
#include "../../core/feed.h"

extern const Screen SCREEN_TITLE;     // the opening, then the main menu
bool title_ready(void);               // the opening is over
extern const Screen SCREEN_SETUP;     // server address + pairing
extern const Screen SCREEN_HOME;      // the lists, the highlighted video on the television
extern const Screen SCREEN_SETTINGS;  // settings, with explanations on the top screen
extern const Screen SCREEN_PLAYER;    // a video playing
extern const Screen SCREEN_ACCOUNT;   // YouTube sign-in with a code
extern const Screen SCREEN_YOU;       // stats, achievements, rooms

// Load the feed early (called by the title screen) so the lists open filled.
void home_prepare(void);
// Open the lists at one of them (with the curtain).
enum { HOME_LAST = -1, HOME_SUBS, HOME_SEARCH, HOME_LATER, HOME_HISTORY, HOME_DOWNLOADS };  // last: the tab it was left on
void home_open(int tab);
// The newest video from your channels, or NULL.
const VideoItem* home_newest(void);
// Your stats, achievements and rooms, at one of the three. B goes back to where it was opened.
enum { YOU_STATS, YOU_AWARDS, YOU_ROOMS };
void you_open(int tab);
// Settings; B returns to `back`.
void settings_open(const Screen* back);
// Open Setup at the pairing step (Settings > Pair again).
void setup_open_pairing(void);
// Play a video (from any list).
void player_screen_open(const VideoItem* v);
// A download from the SD card (plays with no connection).
void player_screen_open_offline(const VideoItem* v, const char* quality);
// After B in the player the video keeps playing: a small picture on the top screen (every
// screen) and a Now playing bar on Home.
bool player_mini_active(void);
void player_mini_tick(void);                      // every frame, when the player screen isn't showing
void player_mini_draw_top(void);                  // the picture-in-picture
void player_mini_picture(float x, float y, float w, float h);  // the same on the title's television
const char* player_mini_id(void);                  // what's playing, or ""
void player_mini_draw_bottom(float y);            // the Now playing bar
bool player_mini_hit(float x, float y, float bar_y);
bool player_mini_touch(const Input* in, float y);  // true if the touch was on the bar
void player_mini_open(void);                      // back to the full player
void player_mini_stop(void);
void player_mini_toggle(void);
// HOME menu or sleep (from the APT hook in app.c): bottom screen lit again, playback paused.
void player_screen_suspend(bool sleeping);
void player_screen_resume(void);
// Once a frame, inside it, before the screens draw: the video frame to the GPU and Ambient mode's blur.
void player_screen_prerender(void);
// The quality a video opened now would play at (the setting, or Auto's pick for this Wi-Fi).
const char* player_pick_quality(void);
// YouTube account (sign-in, or the signed-in page); B returns to `back`.
void account_screen_open(const Screen* back);
// What Settings learned from the server, so the account page opens showing it straight away.
void account_remember(bool signed_in, const char* name, const char* handle);

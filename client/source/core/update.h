// Self-update: when the server has a newer build, save its .cia on the SD card in
// the background (a drop carries on where it stopped), check its SHA-256, install
// it with the AM service, and offer a restart. Only for the installed app; a .3dsx run from the Homebrew Launcher
// is a development build and never updates itself.
#pragma once
#include <stdbool.h>
#include <stddef.h>

extern const unsigned g_app_build;  // build number baked in at compile time (version.c)

typedef enum {
    UPD_IDLE,
    UPD_CHECKING,
    UPD_DOWNLOADING,
    UPD_READY,    // installed; takes effect on restart
    UPD_CURRENT,  // already up to date
    UPD_FAILED,
    UPD_OFF,      // not the installed app (e.g. run through the Homebrew Launcher)
} UpdateState;

typedef struct {
    UpdateState state;
    unsigned build;    // server's build
    char version[16];  // server's version string
    float progress;    // 0..1 while downloading
    char error[64];
} UpdateInfo;

void update_init(void);
// Check now (no-op while a check or download runs). Installs if newer.
void update_check(void);
// Call every frame: copies the worker's state for the UI and schedules
// periodic checks while the server is online.
void update_tick(bool server_online, float now);
const UpdateInfo* update_info(void);
// Relaunch into the installed update (app exits; the system starts it again).
void update_restart(void);
bool update_restart_requested(void);
void update_exit(void);
// "Deeds & Dice was updated": a message for the screen after the update thread installed a game (UI thread).
bool update_take_note(char* out, size_t cap);

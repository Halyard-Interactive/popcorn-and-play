// Self-update from the project's newest GitHub release, on any Wi-Fi: no PC needed.
// Each release has a latest.json (tools/release.ps1 writes it): the version, the build, and the .cia's name,
// size and SHA-256. When its build is newer, the .cia is saved on the SD card in the background (a drop
// carries on where it stopped), checked, installed with the AM service, and a restart is offered. Files only
// ever come from this project's own releases, whatever latest.json says. Only for the installed app; a .3dsx
// run from the Homebrew Launcher is a development build and never updates itself.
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
    unsigned build;    // the newest one
    char version[16];
    char notes[200];   // what's new, in a sentence or two
    float progress;    // 0..1 while downloading
    char error[64];
} UpdateInfo;

void update_init(void);
// Check now (no-op while a check or download runs). Installs if newer.
void update_check(void);
// Call every frame: copies the worker's state for the UI, and looks now and then (Settings: Automatic updates).
void update_tick(float now);
const UpdateInfo* update_info(void);
// Relaunch into the installed update (app exits; the system starts it again).
void update_restart(void);
bool update_restart_requested(void);
void update_exit(void);

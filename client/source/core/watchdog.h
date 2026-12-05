// Freeze watchdog: a quiet thread that notices when the UI thread stops finishing frames (a freeze)
// and writes where it was (the last timing mark, the screen, the player's state) to the breadcrumbs
// on the SD card. After a hard reboot, the next start sends them to the server. It also writes the
// breadcrumbs to the card twice a second, so no other thread has to.
#pragma once
#include <stdbool.h>

void watchdog_start(void);
void watchdog_stop(void);
void watchdog_frame(void);         // UI thread, once per frame
void watchdog_pause(bool paused);  // HOME menu, sleep, the keyboard: waiting on purpose, not frozen
bool watchdog_paused(void);

// Handing over to the HOME menu (or sleep, or an applet), step by step. Each step goes in the
// breadcrumbs; if the steps stop for 8 s before the hand-over is done, that goes in too. A freeze
// there needs a hard reboot, and the next start sends where it stopped.
enum {
    HOME_NONE,         // in the app
    HOME_SUSPEND,      // our hook began
    HOME_PAUSED,       // playback paused
    HOME_PARKED,       // the video and sound threads stopped, the decoder off
    HOME_OURS_DONE,    // our hook finished
    HOME_GPU_IDLE,     // every hook finished (the graphics library waited for the GPU)
    HOME_SOUND_GOING,  // the sound library is handing the DSP over
    HOME_SOUND_GONE,   // ...and has: next, the HOME menu
};
// step HOME_SUSPEND starts a hand-over; expect_sound: the DSP steps will follow (the HOME menu
// with sound in use), else it's done at HOME_GPU_IDLE.
void watchdog_home(int step, const char* what);
void watchdog_home_begin(bool expect_sound);
// The system keyboard (it holds the UI thread while open), with the watchdog told. Returns the button.
#include <3ds.h>
SwkbdButton keyboard_input(SwkbdState* kb, char* out, size_t cap);

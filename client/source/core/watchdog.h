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
// The system keyboard (it holds the UI thread while open), with the watchdog told. Returns the button.
#include <3ds.h>
SwkbdButton keyboard_input(SwkbdState* kb, char* out, size_t cap);

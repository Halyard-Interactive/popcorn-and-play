// Settings shared with the server's dashboard: this 3DS reports its settings
// whenever they change, and picks up changes made on the PC (at start-up, then
// every couple of minutes while nothing is playing).
#pragma once
#include <stdbool.h>

// Every frame. online: the server answers; idle: a good moment to apply changes.
void devsync_tick(bool online, bool idle);
// Ask for changes at the next chance (e.g. right after coming online).
void devsync_now(void);

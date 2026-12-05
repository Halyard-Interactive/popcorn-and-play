// Crash breadcrumbs: a few lines about risky steps (the hardware decoder),
// written to the SD card within half a second so they survive a crash or a freeze. The
// regular log only reaches the server every few seconds and dies with the app.
//
// At start-up, if the last run didn't end cleanly, its breadcrumbs are kept
// for the server (crumbs_previous), along with any new Luma crash dumps.
#pragma once
#include <stdbool.h>
#include <stddef.h>

void crumbs_init(void);
// One step of handing over to the HOME menu (or sleep, an applet): a crumb, and a line in its own
// file written through the FS service directly, at once (safe in the system's hooks: no lock that
// one of our other threads could be holding).
void crumbs_home(const char* line);
void crumb(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Write waiting lines to the card (the watchdog thread does this twice a second).
void crumbs_flush(void);
void crumbs_clean_exit(void);
// The last run's breadcrumbs if it crashed, else NULL. Valid until crumbs_forget().
const char* crumbs_previous(void);
void crumbs_forget(void);

// Luma3DS crash dumps (sdmc:/luma/dumps/arm11) not sent yet: fills `path` with
// the newest one and returns true. Mark it sent after a successful upload.
bool crumbs_next_dump(char* path, size_t cap);
void crumbs_dump_sent(const char* path);

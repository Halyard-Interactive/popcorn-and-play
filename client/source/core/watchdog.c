#include "watchdog.h"

#include <3ds.h>
#include <stdio.h>

#include "../app.h"
#include "../player/player.h"
#include "config.h"
#include "crumbs.h"
#include "log.h"
#include "prof.h"

#define FREEZE_SECS 4.0

static Thread s_thread;
static volatile bool s_quit;
// A frame counter (32 bits: read and written in one go, unlike a 64-bit tick on this CPU).
static volatile u32 s_frames;
static volatile int s_paused;

void watchdog_frame(void) { s_frames++; }

void watchdog_pause(bool paused) {
    s_paused += paused ? 1 : -1;
    if (s_paused < 0) s_paused = 0;
    s_frames++;
}

static void watch(void* arg) {
    (void)arg;
    bool reported = false;
    double worst = 0;
    u32 seen = s_frames;
    u64 since = svcGetSystemTick();  // when the frame count last moved (this thread's own clock)
    while (!s_quit) {
        svcSleepThread(250LL * 1000 * 1000);
        u64 now = svcGetSystemTick();
        u32 frames = s_frames;
        if (frames != seen || s_paused) {
            seen = frames;
            since = now;
        }
        double stuck = (double)(now - since) / SYSCLOCK_ARM11;
        if (s_paused) {
            stuck = 0;
        } else if (stuck > FREEZE_SECS && !reported) {
            reported = true;
            crumb("freeze: no frame for %.1f s, after \"%s\" (player state %d)", stuck, prof_last(), (int)player_state());
        } else if (stuck > worst && reported) {
            worst = stuck;
        }
        if (reported && stuck < 1.0) {
            crumb("freeze: over after %.1f s", worst);
            log_printf("watchdog: the UI was stuck for %.1f s after \"%s\"", worst, prof_last());
            reported = false;
            worst = 0;
        }
        crumbs_flush();
    }
}

void watchdog_start(void) {
    s_frames++;
    // On the system core, above the busy threads there (it only wakes four times a second, briefly),
    // so it still runs when something else is stuck.
    s_thread = threadCreate(watch, NULL, 8 * 1024, 0x28, 1, false);
    if (!s_thread) s_thread = threadCreate(watch, NULL, 8 * 1024, 0x28, -2, false);
}

void watchdog_stop(void) {
    if (!s_thread) return;
    s_quit = true;
    threadJoin(s_thread, 2ULL * 1000 * 1000 * 1000);
    threadFree(s_thread);
    s_thread = NULL;
}

SwkbdButton keyboard_input(SwkbdState* kb, char* out, size_t cap) {
    if (g_config.monkey) {  // the dev monkey tester never opens it: it "types" a short search,
        if (kb->type == SWKBD_TYPE_NUMPAD) return SWKBD_BUTTON_NONE;  // and leaves address and pairing alone
        snprintf(out, cap, "rain");
        return SWKBD_BUTTON_CONFIRM;
    }
    watchdog_pause(true);
    SwkbdButton b = swkbdInputText(kb, out, cap);
    watchdog_pause(false);
    return b;
}

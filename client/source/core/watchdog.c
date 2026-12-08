#include "watchdog.h"

#include <3ds.h>
#include <stdio.h>

#include "../app.h"
#include "../player/player.h"
#include "config.h"
#include "crumbs.h"
#include "log.h"
#include "net.h"
#include "prof.h"

#define FREEZE_SECS 4.0

static Thread s_thread;
static volatile bool s_quit;
// A frame counter (32 bits: read and written in one go, unlike a 64-bit tick on this CPU).
static volatile u32 s_frames;
static volatile int s_paused;

void watchdog_frame(void) { s_frames++; }

static volatile int s_home_step;
static const char* volatile s_home_what = "";
static volatile bool s_home_sound;

void watchdog_home_begin(bool expect_sound) { s_home_sound = expect_sound; }

void watchdog_home(int step, const char* what) {
    s_home_what = what;
    s_home_step = step;
    crumbs_home(what);  // on the card at once (and a crumb)
}

bool watchdog_paused(void) { return s_paused > 0; }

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
    int home_seen = HOME_NONE;
    u64 home_since = since;
    bool home_told = false;
    int away_note = 0;  // notes written during this stay in the HOME menu
    u64 last = since;
    while (!s_quit) {
        svcSleepThread(250LL * 1000 * 1000);
        u64 now = svcGetSystemTick();
        double gap = (double)(now - last) / SYSCLOCK_ARM11;
        last = now;
        if (gap > 0.9 && !s_paused) log_printf("watchdog: the whole app stood still for %.1f s (the system's doing)", gap);
        // Handing over to the HOME menu: a step that doesn't move on is a freeze there.
        int step = s_home_step;
        if (step != home_seen) {
            home_seen = step;
            home_since = now;
            home_told = false;
        }
        int done = s_home_sound ? HOME_SOUND_GONE : HOME_GPU_IDLE;
        if (step > HOME_NONE && step < done && !home_told && (double)(now - home_since) / SYSCLOCK_ARM11 > 8.0) {
            home_told = true;
            crumb("home: stuck for 8 s after step %d, \"%s\" (player state %d)", step, s_home_what, (int)player_state());
        }
        // Handed over: a note now and then while the system has the console, so a freeze there shows
        // whether this app was still running (and what it was doing) or everything stopped.
        if (step >= done) {
            static const int AT[] = {1, 2, 3, 5, 8, 13, 20, 30, 45, 60, 90, 120, 180, 300, 600};
            double away = (double)(now - home_since) / SYSCLOCK_ARM11;
            if (away_note < (int)(sizeof AT / sizeof AT[0]) && away >= AT[away_note]) {
                char net[64], line[160];
                net_activity(net, sizeof net);
                snprintf(line, sizeof line, "still away %d s: app running, network %s%s, player %d%s", AT[away_note], net,
                         net_held() ? " (held)" : "", (int)player_state(), player_parked() ? " parked" : "");
                crumbs_home(line);
                away_note++;
            }
        } else {
            away_note = 0;
        }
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

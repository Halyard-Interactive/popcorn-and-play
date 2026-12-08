// Settings, as in the sister games: one list that scrolls, each row showing its control the way it works. Up and down
// go along it, left and right change the row you're on, A switches it, steps it or opens it; or touch. The card on
// the top screen explains the row in plain words. Changes apply at once and are saved in the background.
// "Which parts" and "Your PC" open a short list of their own; B goes back from there.
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../core/config.h"
#include "../../core/log.h"
#include "../../core/net.h"
#include "../../core/quality.h"
#include "../../core/record.h"
#include "../../core/sfx.h"
#include "../../core/update.h"
#include "../../core/worker.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../hints.h"
#include "../menu.h"
#include "../rooms.h"
#include "../rowlist.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define THUMB_DIR CACHE_DIR "/thumbs"
#define LIST_Y 46.0f
#define STEP 44.0f
#define ROW 40.0f

// What a row is: a switch; a value left and right step through; something A opens or does; or words only.
typedef enum { K_SWITCH, K_STEP, K_OPEN, K_WORDS } Kind;

typedef enum {
    R_QUALITY, R_PLUS, R_AUTOPLAY, R_AUDIO, R_SKIPS, R_SKIPL, R_SBMODE, R_SBCATS, R_AMBIENT, R_DIM, R_BATTERY,
    R_SOUND, R_ROOM, R_ACCENT, R_MOTION, R_START, R_SHORTS, R_ACCOUNT, R_PC, R_HISTORY, R_CACHE, R_METER, R_AUTOUPD, R_CHECKUPD, R_CREDITS,
    // Which parts
    R_CAT0, R_CAT_LAST = R_CAT0 + SB_CAT_COUNT - 1,
    // Your PC
    R_SERVER, R_AWAY, R_ADDRESS, R_PAIR,
    R_COUNT
} RowId;

enum { P_MAIN, P_PARTS, P_PC, PAGES };
static const struct {
    const char* title;
    short first, last;
} PAGE[PAGES] = {{"Settings", R_QUALITY, R_CREDITS}, {"Which parts", R_CAT0, R_CAT_LAST}, {"Your PC", R_SERVER, R_PAIR}};

static const struct {
    Kind kind;
    const char* name;
    const char* help;  // NULL: help() says it
} ROWS[R_COUNT] = {
    [R_QUALITY] = {K_STEP, "Quality", NULL},
    [R_PLUS] = {K_SWITCH, "Playback+", "The video you're on gets ready before you press Play, and a minute of it is loaded ahead. On weak Wi-Fi the picture gets softer for a while instead of stopping."},
    [R_AUTOPLAY] = {K_SWITCH, "Autoplay", "When a video ends, the first one in Up next plays. A countdown shows first, and B cancels it."},
    [R_AUDIO] = {K_STEP, "Video language", NULL},
    [R_SKIPS] = {K_STEP, "ZL and ZR", NULL},
    [R_SKIPL] = {K_STEP, "L and R", NULL},
    [R_SBMODE] = {K_STEP, "Sponsors", NULL},
    [R_SBCATS] = {K_OPEN, "Which parts", "Sponsors, intros, reminders to subscribe: choose which parts of a video count. SponsorBlock's viewers mark them."},
    [R_AMBIENT] = {K_SWITCH, "Ambient light", "The video's own light glows around the picture and falls on the table below."},
    [R_DIM] = {K_STEP, "Dim this screen", NULL},
    [R_BATTERY] = {K_SWITCH, "Battery saver", "During a video the lower screen turns off instead of dimming, and the battery lasts longer. Touch it or press a button to wake it."},
    [R_SOUND] = {K_STEP, "Sounds", "How loud the menus are. Videos follow the slider on the side of your 3DS."},
    [R_ROOM] = {K_OPEN, "Room", NULL},
    [R_ACCENT] = {K_STEP, "Highlight", "The color of whatever you're on."},
    [R_MOTION] = {K_SWITCH, "Less motion", "No curtain, nothing that slides or flickers."},
    [R_START] = {K_SWITCH, "Start with videos", "The app opens on your videos, with New, Search, Later, History and Saved along the bottom. B there goes to the title screen."},
    [R_SHORTS] = {K_SWITCH, "Hide Shorts", "Keeps Shorts out of your videos and out of search."},
    [R_ACCOUNT] = {K_OPEN, "YouTube", NULL},
    [R_PC] = {K_OPEN, "Your PC", "The PC that gets the videos: whether it answers, its address, and pairing with it again."},
    [R_HISTORY] = {K_OPEN, "Clear history", "Forgets what you watched here and where you stopped. Your stats and achievements stay, and so does the history in your YouTube account."},
    [R_CACHE] = {K_OPEN, "Clear pictures", "Frees the space the videos' pictures take on the SD card. They come back as you browse."},
    [R_METER] = {K_SWITCH, "Frame counter", "Frames per second in the corner, for finding problems. For a video's own numbers, press X while it plays."},
    [R_AUTOUPD] = {K_SWITCH, "Automatic updates", "Looks for a new version by itself when the app starts, over any Wi-Fi, and offers it on the title screen."},
    [R_CHECKUPD] = {K_OPEN, "Check for updates", NULL},
    [R_CREDITS] = {K_WORDS, "Credits", NULL},
    [R_CAT0 + SB_CAT_SPONSOR] = {K_SWITCH, "Sponsors", "Paid promotions and sponsor reads."},
    [R_CAT0 + SB_CAT_SELFPROMO] = {K_SWITCH, "Self-promotion", "Unpaid plugs: merchandise, Patreon, other channels."},
    [R_CAT0 + SB_CAT_INTERACTION] = {K_SWITCH, "Reminders", "\"Like, subscribe and ring the bell.\""},
    [R_CAT0 + SB_CAT_INTRO] = {K_SWITCH, "Intros", "Intro animations and title cards."},
    [R_CAT0 + SB_CAT_OUTRO] = {K_SWITCH, "Outros", "Credits and end cards."},
    [R_CAT0 + SB_CAT_PREVIEW] = {K_SWITCH, "Previews and recaps", "What happened last time, and what is still to come."},
    [R_CAT0 + SB_CAT_MUSIC] = {K_SWITCH, "Talking in music videos", "Parts of a music video that aren't music."},
    [R_CAT0 + SB_CAT_FILLER] = {K_SWITCH, "Tangents", "Jokes and tangents that aren't what the video is about."},
    [R_SERVER] = {K_OPEN, "Connection", NULL},
    [R_AWAY] = {K_OPEN, "Away from home", NULL},
    [R_ADDRESS] = {K_OPEN, "Address", "Where this 3DS finds your PC at home. Change it if the PC gets a new address."},
    [R_PAIR] = {K_OPEN, "Pair again", "With a new 6-digit code, from the dashboard on the PC."},
};

// Soundtrack languages offered (codes as YouTube uses them).
static const struct {
    const char* code;
    const char* name;
} LANGS[] = {
    {"", "This 3DS's"}, {"orig", "Original"}, {"en", "English"}, {"es", "Spanish"},
    {"fr", "French"}, {"de", "German"}, {"it", "Italian"}, {"pt", "Portuguese"},
    {"ja", "Japanese"}, {"ko", "Korean"}, {"zh", "Chinese"}, {"ru", "Russian"},
    {"nl", "Dutch"}, {"hi", "Hindi"}, {"ar", "Arabic"}, {"id", "Indonesian"},
};
#define LANG_COUNT ((int)(sizeof LANGS / sizeof LANGS[0]))
static const int SB_MODE_ORDER[4] = {SB_SKIP, SB_ASK, SB_MARK, SB_OFF};
static const int SHORT_SKIPS[3] = {5, 10, 15};
static const int LONG_SKIPS[3] = {15, 30, 60};
// How loud, in words, as in the sister games.
static const char* const LEVELS[4] = {"Off", "Quiet", "Medium", "Loud"};
static const int VOLUMES[4] = {0, 45, 70, 95};

static const Screen* s_back_to = &SCREEN_TITLE;
static bool s_back_down, s_built;
static int s_page;
static RowList s_list[PAGES];
static C2D_TextBuf s_buf, s_val_buf, s_top_buf;
static Label s_name[R_COUNT], s_value[R_COUNT], s_header[PAGES], s_egg;
static Label s_top_title, s_top_help, s_top_foot, s_credit[8][2];
static Spring s_knob[R_COUNT];  // switch knobs, 0 = off, 1 = on
static bool s_dirty;
static float s_dirty_at;
static long s_cache_bytes = -1;
static char s_account[96] = "Checking", s_handle[64];
static Thumb s_avatar;  // the YouTube account's picture, on its row
static unsigned s_avatar_gen;
static bool s_account_busy;
static bool s_sure;  // "Clear history" was pressed once: a second press clears it

static int row_of(int page, int i) { return PAGE[page].first + i; }
static int row(void) { return row_of(s_page, s_list[s_page].focus); }

// ---- values ----------------------------------------------------------------------------------------------

static int sound_level(void) {
    if (!g_config.sound_on || g_config.sound_volume == 0) return 0;
    int best = 1;
    for (int i = 2; i < 4; i++)
        if (abs(g_config.sound_volume - VOLUMES[i]) < abs(g_config.sound_volume - VOLUMES[best])) best = i;
    return best;
}

static bool* flag(int r) {
    switch (r) {
        case R_PLUS: return &g_config.playback_plus;
        case R_AUTOPLAY: return &g_config.autoplay;
        case R_AMBIENT: return &g_config.ambient;
        case R_BATTERY: return &g_config.battery_saver;
        case R_MOTION: return &g_config.reduce_motion;
        case R_START: return &g_config.start_lists;
        case R_SHORTS: return &g_config.hide_shorts;
        case R_METER: return &g_config.show_stats;
        case R_AUTOUPD: return &g_config.auto_update;
        default: return NULL;
    }
}

static bool is_on(int r) {
    if (r >= R_CAT0 && r <= R_CAT_LAST) return g_config.sb_cats >> (r - R_CAT0) & 1;
    bool* f = flag(r);
    return f && *f;
}

static int steps(int r) {
    switch (r) {
        case R_QUALITY: return QUALITY_COUNT;
        case R_AUDIO: return LANG_COUNT;
        case R_SKIPS:
        case R_SKIPL: return 3;
        case R_SBMODE: return 4;
        case R_DIM: return DIM_CHOICES;
        case R_SOUND: return 4;
        case R_ACCENT: return ACCENT_COUNT;
        default: return 0;
    }
}

static int at_step(int r) {
    switch (r) {
        case R_QUALITY: return quality_position(g_config.quality);
        case R_AUDIO:
            for (int i = 0; i < LANG_COUNT; i++)
                if (strcmp(LANGS[i].code, g_config.audio_lang) == 0) return i;
            return 0;
        case R_SKIPS:
            for (int i = 0; i < 3; i++)
                if (SHORT_SKIPS[i] == g_config.skip_short) return i;
            return 1;
        case R_SKIPL:
            for (int i = 0; i < 3; i++)
                if (LONG_SKIPS[i] == g_config.skip_long) return i;
            return 1;
        case R_SBMODE:
            for (int i = 0; i < 4; i++)
                if (SB_MODE_ORDER[i] == g_config.sb_mode) return i;
            return 0;
        case R_DIM:
            for (int i = 0; i < DIM_CHOICES; i++)
                if (DIM_SECS[i] == g_config.dim_secs) return i;
            return 2;
        case R_SOUND: return sound_level();
        case R_ACCENT: return accent_index();
        default: return 0;
    }
}

static void set_step(int r, int i) {
    switch (r) {
        case R_QUALITY: g_config.quality = QUALITY_ORDER[i]; break;
        case R_AUDIO: snprintf(g_config.audio_lang, sizeof g_config.audio_lang, "%s", LANGS[i].code); break;
        case R_SKIPS: g_config.skip_short = SHORT_SKIPS[i]; break;
        case R_SKIPL: g_config.skip_long = LONG_SKIPS[i]; break;
        case R_SBMODE: g_config.sb_mode = SB_MODE_ORDER[i]; break;
        case R_DIM: g_config.dim_secs = DIM_SECS[i]; break;
        case R_SOUND:
            g_config.sound_on = i > 0;
            if (i) g_config.sound_volume = VOLUMES[i];
            break;
        case R_ACCENT:
            accent_set(i);
            g_config.accent = i;
            break;
        default: break;
    }
}

static const char* lang_name(const char* code) {
    for (int i = 2; i < LANG_COUNT; i++)
        if (strcmp(LANGS[i].code, code) == 0) return LANGS[i].name;
    return code;
}

// How the PC is reached away from home, in plain words.
static const char* remote_name(const char* kind) {
    if (strcmp(kind, "tailscale") == 0) return "Tailscale";
    if (strcmp(kind, "cf_quick") == 0) return "a Cloudflare quick tunnel";
    if (strcmp(kind, "cf_token") == 0) return "your Cloudflare tunnel";
    return "the internet";
}

static void value(int r, char* t, size_t cap) {
    t[0] = 0;
    switch (r) {
        case R_QUALITY: snprintf(t, cap, "%s", QUALITY[g_config.quality].name); break;
        case R_AUDIO: snprintf(t, cap, "%s", LANGS[at_step(r)].name); break;
        case R_SKIPS: snprintf(t, cap, "%d seconds", g_config.skip_short); break;
        case R_SKIPL: snprintf(t, cap, "%d seconds", g_config.skip_long); break;
        case R_SBMODE: {
            static const char* const N[4] = {"Skip them", "Ask first", "Only mark", "Off"};
            snprintf(t, cap, "%s", N[at_step(r)]);
            break;
        }
        case R_SBCATS: {
            int n = 0;
            for (int i = 0; i < SB_CAT_COUNT; i++) n += g_config.sb_cats >> i & 1;
            snprintf(t, cap, "%d of %d", n, SB_CAT_COUNT);
            break;
        }
        case R_DIM:
            if (g_config.dim_secs <= 0) snprintf(t, cap, "Never");
            else if (g_config.dim_secs < 60) snprintf(t, cap, "%d seconds", g_config.dim_secs);
            else snprintf(t, cap, "%d minute%s", g_config.dim_secs / 60, g_config.dim_secs == 60 ? "" : "s");
            break;
        case R_SOUND: snprintf(t, cap, "%s", LEVELS[sound_level()]); break;
        case R_ROOM: snprintf(t, cap, "%s", ROOMS[room_shown()].name); break;
        case R_ACCENT: snprintf(t, cap, "%s", ACCENTS[accent_index()].name); break;
        case R_ACCOUNT: snprintf(t, cap, "%s", s_account); break;
        case R_PC:
        case R_SERVER: snprintf(t, cap, "%s", !g_server.checked ? "Looking" : g_server.online ? "Connected" : "Not found"); break;
        case R_AWAY:
            snprintf(t, cap, "%s", net_using_remote()    ? "In use"
                                   : g_config.remote[0] ? "Ready"
                                   : g_server.online && strcmp(g_server.remote_state, "starting") == 0 ? "Starting"
                                   : g_server.online && strcmp(g_server.remote_state, "error") == 0    ? "Not working"
                                                                                                        : "Not set up");
            break;
        case R_ADDRESS:
            if (net_using_remote()) snprintf(t, cap, "Over the internet");
            else snprintf(t, cap, "%s:%d", g_config.host, g_config.port);
            break;
        case R_HISTORY: snprintf(t, cap, "%s", s_sure ? "Press A again" : ""); break;
        case R_CACHE:
            if (s_cache_bytes >= 0) snprintf(t, cap, "%.1f MB", (double)s_cache_bytes / (1024.0 * 1024.0));
            break;
        case R_CHECKUPD: {
            const UpdateInfo* up = update_info();
            switch (up->state) {
                case UPD_CHECKING: snprintf(t, cap, "Checking"); break;
                case UPD_DOWNLOADING: snprintf(t, cap, "%d%%", (int)(up->progress * 100)); break;
                case UPD_READY: snprintf(t, cap, "Restart"); break;
                case UPD_CURRENT: snprintf(t, cap, "Up to date"); break;
                case UPD_FAILED: snprintf(t, cap, "Try again"); break;
                case UPD_OFF: snprintf(t, cap, "Off"); break;
                default: snprintf(t, cap, "Check now"); break;
            }
            break;
        }
        default: break;
    }
}

// What the card on the top screen says about a row.
static void help(int r, char* t, size_t cap) {
    if (ROWS[r].help) {
        snprintf(t, cap, "%s", ROWS[r].help);
        return;
    }
    t[0] = 0;
    switch (r) {
        case R_QUALITY: {
            const QualityDef* q = &QUALITY[g_config.quality];
            if (g_config.quality == QUALITY_AUTO) snprintf(t, cap, "As good as your Wi-Fi allows. It changes by itself during a video, without stopping it.");
            else if (g_config.quality == QUALITY_AUDIO) snprintf(t, cap, "Just the sound, with the video's picture on the screen. It starts sooner and keeps going on weak Wi-Fi. About %d MB an hour.", q->mb_hour);
            else
                snprintf(t, cap, "%s Up to %d frames a second, about %d MB an hour.",
                         g_config.quality == QUALITY_LOW    ? "For weak Wi-Fi, hotspots and being away."
                         : g_config.quality == QUALITY_STD  ? "Sharp on this screen, on ordinary Wi-Fi."
                         : g_config.quality == QUALITY_HIGH ? "Cleaner when there's a lot going on, or little light."
                         : g_config.quality == QUALITY_ULTRA ? "Smooth and clean, for strong Wi-Fi."
                                                             : "The sharpest it gets. It needs strong Wi-Fi and keeps the PC busy.",
                         q->fps, q->mb_hour);
            break;
        }
        case R_AUDIO: {
            int i = at_step(r);
            if (i == 1) snprintf(t, cap, "Always the soundtrack the video was made with.");
            else snprintf(t, cap, "When a video has several soundtracks, the one in %s plays. Others play their own.", lang_name(config_audio_lang()));
            break;
        }
        case R_SKIPS: snprintf(t, cap, "ZL and ZR jump %d seconds back and ahead in a video. So do left and right on the +Control Pad.", g_config.skip_short); break;
        case R_SKIPL: snprintf(t, cap, "L and R jump %d seconds back and ahead in a video.", g_config.skip_long); break;
        case R_SBMODE: {
            static const char* const N[4] = {"Sponsor reads and the like are skipped, with a note that says so.", "When a sponsor read starts, a note asks. START skips it.",
                                             "Sponsor reads only show on the bar you seek with, each kind in its color.", "Videos play right through, sponsors and all."};
            snprintf(t, cap, "%s", N[at_step(r)]);
            break;
        }
        case R_DIM:
            if (g_config.dim_secs <= 0) snprintf(t, cap, "The lower screen stays bright during a video.");
            else snprintf(t, cap, "The lower screen goes dim when nothing has been pressed for a while during a video.");
            break;
        case R_ROOM: snprintf(t, cap, "%s Achievements open more rooms.", ROOMS[room_shown()].about); break;
        case R_ACCOUNT:
            if (s_handle[0]) snprintf(t, cap, "Signed in as %s (%s). Your videos, history and Watch Later come from there.", s_account, s_handle);
            else snprintf(t, cap, "Sign in, and your videos, history and Watch Later come from your account. You enter a code at google.com/device, never a password here.");
            break;
        case R_SERVER:
            if (g_server.online) snprintf(t, cap, "Connected%s. The PC runs version %s.", net_using_remote() ? " over the internet" : " on your home Wi-Fi", g_server.version);
            else snprintf(t, cap, "%s. Is it on, with Popcorn & Play running by the clock? At home, is this 3DS on the same Wi-Fi?", g_server.error[0] ? g_server.error : "Your PC doesn't answer");
            break;
        case R_AWAY:
            if (net_using_remote()) snprintf(t, cap, "In use now, through %s. Everything works as it does at home, perhaps a little slower.", remote_name(g_config.remote_kind));
            else if (g_config.remote[0]) snprintf(t, cap, "Ready: your videos play on any Wi-Fi, through %s. It changes over by itself. Leave the PC on.", remote_name(g_config.remote_kind));
            else if (g_server.online && strcmp(g_server.remote_state, "error") == 0) snprintf(t, cap, "Set up, but not working now. The PC says: %s", g_server.remote_error[0] ? g_server.remote_error : "the tunnel is down");
            else snprintf(t, cap, "Videos only play on your home Wi-Fi. To watch anywhere, open the dashboard on the PC and turn on Watch away from home.");
            break;
        case R_CHECKUPD: {
            const UpdateInfo* up = update_info();
            switch (up->state) {
                case UPD_CHECKING: snprintf(t, cap, "Looking for a new version."); break;
                case UPD_DOWNLOADING: snprintf(t, cap, "Getting the new version, %s. You can go on using the app.", up->version); break;
                case UPD_READY: snprintf(t, cap, "Version %s is ready. Press A to restart. %s", up->version, up->notes); break;
                case UPD_CURRENT: snprintf(t, cap, "You have the newest version, %s.", APP_VERSION); break;
                case UPD_FAILED: snprintf(t, cap, "%s. Press A to look again.", up->error[0] ? up->error : "That didn't work"); break;
                case UPD_OFF: snprintf(t, cap, "Updates work when the app is installed with FBI."); break;
                default: snprintf(t, cap, "Look for a newer version of the app now."); break;
            }
            break;
        }
        default: break;
    }
}

static void build_values(void) {
    C2D_TextBufClear(s_val_buf);
    char t[96];
    for (int r = PAGE[s_page].first; r <= PAGE[s_page].last; r++) {
        value(r, t, sizeof t);
        float room = ROWS[r].kind == K_STEP ? 104 : ROWS_W - 28 - s_name[r].w - 34 - (r == R_ACCOUNT ? 28 : 0);
        if (!t[0] || !label_make(&s_value[r], s_val_buf, F_HEAD, t, room, 1)) s_value[r].valid = false;
    }
}

static void build_top(void) {
    C2D_TextBufClear(s_top_buf);
    char t[360];
    int r = row();
    label_make(&s_top_title, s_top_buf, F_HUGE, ROWS[r].name, 340, 1);
    help(r, t, sizeof t);
    if (!t[0] || !label_make(&s_top_help, s_top_buf, F_BODY, t, 336, 5)) s_top_help.valid = false;
    if (update_info()->state == UPD_READY) snprintf(t, sizeof t, "A new version is ready on the title screen.");
    else snprintf(t, sizeof t, "Version %s. Changes are saved right away.", APP_VERSION);
    label_make(&s_top_foot, s_top_buf, F_META, t, 330, 1);
    if (r != R_CREDITS) return;
    static const char* const C[8][2] = {
        {"App", "Popcorn & Play " APP_VERSION ", by Soft apps"}, {"Sounds", "ar21749, Fission9, misjoc, Kenney, FOSSarts,"}, {"", "spitefuloctopus, D. D. Teoli Jr., ezwa"},
        {"Lettering", "Fredoka"},                                {"Materials", "Poly Haven"},                       {"Videos", "yt-dlp, FFmpeg, SponsorBlock"},
        {"More", "github.com/Halyard-Interactive/"},                  {"", "popcorn-and-play"},
    };
    for (int i = 0; i < 8; i++) {
        if (C[i][0][0]) label_make(&s_credit[i][0], s_top_buf, F_META, C[i][0], 80, 1);
        else s_credit[i][0].valid = false;
        label_make(&s_credit[i][1], s_top_buf, F_META, C[i][1], 268, 1);
    }
}

// ---- jobs ------------------------------------------------------------------------------------------------

typedef struct {
    bool clear;
    long bytes;
} CacheJob;

static void cache_run(void* arg, NetCtx* net) {
    (void)net;
    CacheJob* j = arg;
    DIR* d = opendir(THUMB_DIR);
    if (!d) return;
    char path[300];
    struct dirent* e;
    struct stat st;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof path, THUMB_DIR "/%s", e->d_name);
        if (stat(path, &st) != 0) continue;
        j->bytes += (long)st.st_size;
        if (j->clear) remove(path);
    }
    closedir(d);
}

static void cache_done(void* arg) {
    CacheJob* j = arg;
    if (j->clear) {
        char msg[64];
        snprintf(msg, sizeof msg, "%.1f MB of pictures cleared", (double)j->bytes / (1024.0 * 1024.0));
        app_toast(msg, ui_ic_check_idx, TH_INK_GOOD);
        s_cache_bytes = 0;
    } else {
        s_cache_bytes = j->bytes;
    }
    if (s_built) build_values();
    free(j);
}

static void cache_job(bool clear) {
    CacheJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->clear = clear;
    if (!job_submit(Q_BULK, cache_run, cache_done, j)) free(j);
}

static void clear_history_run(void* arg, NetCtx* net) {
    HttpResp r;
    *(bool*)arg = net_post(net, "/history/clear", "text/plain", "", 0, &r, 8000);
    http_resp_free(&r);
}

static void clear_history_done(void* arg) {
    if (*(bool*)arg) app_toast("History cleared", ui_ic_check_idx, TH_INK_GOOD);
    else app_toast("Your PC didn't answer", ui_ic_alert_idx, TH_INK_WARN);
    free(arg);
}

typedef struct {
    char text[96], handle[64];
    bool in;
} AccountJob;

static void json_str(const char* json, const char* key, char* out, size_t cap) {
    char pat[32];
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    const char* n = strstr(json, pat);
    out[0] = 0;
    if (!n) return;
    n += strlen(pat);
    const char* e = strchr(n, '"');
    int len = e ? (int)(e - n) : 0;
    if (len > 0) snprintf(out, cap, "%.*s", len > (int)cap - 1 ? (int)cap - 1 : len, n);
}

static void account_run(void* arg, NetCtx* net) {
    AccountJob* j = arg;
    HttpResp r;
    snprintf(j->text, sizeof j->text, "Sign in");
    if (net_get(net, "/account", &r, 8000) && r.data) {
        if (strstr(r.data, "\"signed_in\"")) {
            j->in = true;
            json_str(r.data, "name", j->text, sizeof j->text);
            json_str(r.data, "handle", j->handle, sizeof j->handle);
            if (!j->text[0]) snprintf(j->text, sizeof j->text, "Signed in");
        } else if (strstr(r.data, "\"waiting\"")) {
            snprintf(j->text, sizeof j->text, "Waiting for the code");
        }
    } else {
        snprintf(j->text, sizeof j->text, "PC not found");
    }
    http_resp_free(&r);
}

static void account_done(void* arg) {
    AccountJob* j = arg;
    snprintf(s_account, sizeof s_account, "%s", j->text);
    snprintf(s_handle, sizeof s_handle, "%s", j->handle);
    account_remember(j->in, j->text, j->handle);
    if (j->in && s_avatar.state == THUMB_EMPTY) {
        ThumbReq r = {&s_avatar, &s_avatar_gen, "avatar", 64, 64, false};
        thumb_fetch_batch(&r, 1, Q_API);
    }
    s_account_busy = false;
    if (s_built) {
        build_values();
        build_top();
    }
    free(j);
}

static void account_refresh(void) {
    if (s_account_busy) return;
    AccountJob* j = calloc(1, sizeof *j);
    if (!j) return;
    s_account_busy = true;
    if (!job_submit(Q_API, account_run, account_done, j)) {
        s_account_busy = false;
        free(j);
    }
}

// ---- changing things ---------------------------------------------------------------------------------------

static void changed(void) {
    s_dirty = true;
    s_dirty_at = g_time;
    build_values();
    build_top();
}

static void set_switch(int r, bool on) {
    if (is_on(r) == on) return;
    if (r >= R_CAT0 && r <= R_CAT_LAST) g_config.sb_cats ^= 1 << (r - R_CAT0);
    else *flag(r) = on;
    spring_to(&s_knob[r], on ? 1.0f : 0.0f);
    sfx_play(SFX_SELECT);
    changed();
}

// The stick stops at the ends; A and touch go round, as in the sister games.
static void step(int r, int dir, bool round) {
    int n = steps(r), to = at_step(r) + dir;
    to = round ? (to + n) % n : to < 0 ? 0 : to >= n ? n - 1 : to;
    if (to == at_step(r)) return;
    set_step(r, to);
    sfx_play(SFX_SELECT);  // after the change, so a new volume is heard at once
    changed();
}

static void open_page(int page) {
    s_page = page;
    s_sure = false;
    RowList* l = &s_list[page];
    rowlist_set(l, PAGE[page].last - PAGE[page].first + 1, page == P_MAIN ? l->focus : 0);
    build_values();
    build_top();
}

static void press(int r) {
    if (ROWS[r].kind == K_SWITCH) {
        set_switch(r, !is_on(r));
        return;
    }
    if (ROWS[r].kind == K_STEP) {
        step(r, 1, true);
        return;
    }
    if (ROWS[r].kind != K_OPEN) return;
    sfx_play(SFX_SELECT);
    switch (r) {
        case R_SBCATS: open_page(P_PARTS); break;
        case R_PC: open_page(P_PC); break;
        case R_ROOM: you_open(YOU_ROOMS); break;
        case R_ACCOUNT: account_screen_open(&SCREEN_SETTINGS); break;
        case R_HISTORY: {
            s_sure = !s_sure;
            build_values();
            if (s_sure) break;
            bool* ok = calloc(1, sizeof *ok);
            if (ok && !job_submit(Q_API, clear_history_run, clear_history_done, ok)) free(ok);
            break;
        }
        case R_CACHE: cache_job(true); break;
        case R_CHECKUPD:
            if (update_info()->state == UPD_READY) update_restart();
            else update_check();
            break;
        case R_SERVER:
        case R_AWAY:
            app_check_server();
            app_toast("Looking for your PC", ui_ic_server_idx, acc_fill());
            break;
        case R_ADDRESS: app_set_screen(&SCREEN_SETUP); break;
        case R_PAIR: setup_open_pairing(); break;
        default: break;
    }
}

// ---- the screen ----------------------------------------------------------------------------------------------

void settings_open(const Screen* back) {
    s_back_to = back;
    s_page = P_MAIN;
    s_list[P_MAIN].focus = 0;
    if (back == &SCREEN_TITLE) app_curtain(&SCREEN_SETTINGS, NULL);
    else app_set_screen(&SCREEN_SETTINGS);
}

static void go_back(void) {
    sfx_play(SFX_BACK);
    if (s_page != P_MAIN) {
        open_page(P_MAIN);
        return;
    }
    if (s_back_to == &SCREEN_TITLE) app_curtain(s_back_to, NULL);
    else app_set_screen(s_back_to);
}

static void enter(void) {
    if (!s_built) {
        s_buf = C2D_TextBufNew(1024);
        s_val_buf = C2D_TextBufNew(640);
        s_top_buf = C2D_TextBufNew(900);
        int focus = s_list[P_MAIN].focus;
        for (int p = 0; p < PAGES; p++) {
            rowlist_init(&s_list[p], LIST_Y, BOT_H - LIST_Y - 2, STEP, ROW, p == P_MAIN ? 46 : 6);
            label_make(&s_header[p], s_buf, F_LARGE, PAGE[p].title, 200, 1);
        }
        s_list[P_MAIN].focus = focus;
        for (int r = 0; r < R_COUNT; r++) label_make(&s_name[r], s_buf, F_TITLE, ROWS[r].name, 190, 1);
        label_make(&s_egg, s_buf, F_SMALL, "for Puddles", 200, 1);
        s_built = true;
    }
    s_back_down = false;
    for (int r = 0; r < R_COUNT; r++) spring_init(&s_knob[r], is_on(r) ? 1.0f : 0.0f, TH_SPRING_SNAPPY);
    open_page(s_page);
    cache_job(false);  // how much the pictures take, for their row
    account_refresh();
}

static void leave(void) {
    if (s_dirty) config_save_async();
    s_dirty = false;
}

static void update(const Input* in, float dt) {
    for (int r = 0; r < R_COUNT; r++) spring_step(&s_knob[r], dt);
    if (s_dirty && g_time - s_dirty_at > 0.8f) {  // save once the fiddling stops
        config_save_async();
        s_dirty = false;
    }
    static UpdateState shown = (UpdateState)-1;  // what changes by itself
    static int pct = -1, online = -1;
    const UpdateInfo* up = update_info();
    if (up->state != shown || (int)(up->progress * 100) != pct || online != g_server.online) {
        shown = up->state, pct = (int)(up->progress * 100), online = g_server.online;
        build_values();
        build_top();
    }
    room_light(NULL);
    bool on_back = in->tx < BACK_X + BACK_W + 4 && in->ty < BACK_Y + BACK_H + 4;
    if (in->touch_began) s_back_down = on_back;
    bool back = in->touch_ended && s_back_down && on_back;
    if (in->touch_ended) s_back_down = false;
    if (back || (in->down & (KEY_B | KEY_SELECT))) {
        go_back();
        return;
    }
    RowList* l = &s_list[s_page];
    rowlist_input(l, in, dt);
    if (l->moved) {
        if (s_sure) {  // moving off it calls it off
            s_sure = false;
            build_values();
        }
        build_top();
    }
    int r = row();
    if (l->hit >= 0) {
        bool left = ROWS[r].kind == K_STEP && l->hit_x >= 0 && l->hit_x > ROWS_RIGHT - 124 && l->hit_x < ROWS_RIGHT - 84;
        if (left) step(r, -1, true);  // touched on the left arrow
        else press(r);
    } else if (l->side) {
        if (ROWS[r].kind == K_SWITCH) set_switch(r, l->side > 0);
        else if (ROWS[r].kind == K_STEP) step(r, l->side, false);
    }
}

// ---- drawing ---------------------------------------------------------------------------------------------------

// Puddles: a few quiet words at the very bottom, under the last row.
static void draw_egg(float cy) {
    if (cy < LIST_Y || cy > BOT_H + 20) return;
    float x = (BOT_W - (s_egg.w + 14.0f)) * 0.5f;
    u32 c = col_fade(TH_GOLD, 0.8f * draw_alpha());
    draw_circle(x + 2.6f, cy - 1.2f, 2.6f, col_fade(TH_GOLD, 0.8f));  // a small heart
    draw_circle(x + 7.4f, cy - 1.2f, 2.6f, col_fade(TH_GOLD, 0.8f));
    C2D_DrawTriangle(x + 0.1f, cy - 0.4f, c, x + 9.9f, cy - 0.4f, c, x + 5.0f, cy + 5.0f, c, 0.5f);
    label_draw(&s_egg, x + 14.0f, cy - s_egg.h * 0.5f, TH_LIGHT_SOFT);
}

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    const RowList* l = &s_list[s_page];
    for (int i = 0; i < l->n; i++) {
        if (!rowlist_seen(l, i)) continue;
        int r = row_of(s_page, i);
        float y = rowlist_y(l, i), cy = y + ROW * 0.5f, lit = rowlist_lit(l, i);
        draw_row(ROWS_X, y, ROWS_W, ROW, lit);
        label_draw(&s_name[r], ROWS_X + 14, cy - s_name[r].h * 0.5f, TH_INK);
        const Label* v = &s_value[r];
        switch (ROWS[r].kind) {
            case K_SWITCH: draw_toggle(ROWS_RIGHT - TOGGLE_W, cy - TOGGLE_H * 0.5f, s_knob[r].x); break;
            case K_STEP:
                row_value(v, cy, lit, 62);
                if (r == R_SOUND) {  // three bars, as in Sizzle & Fizz
                    for (int k = 0; k < 3; k++) {
                        float h = 9.0f + (float)k * 5;
                        draw_rrect(ROWS_X + 92 + (float)k * 10, cy + 9 - h, 8, h, 2, k < sound_level() ? 0xFF146AE8u : 0xFFAAC0CEu);
                    }
                } else if (r == R_ACCENT) {
                    draw_circle(ROWS_X + 116, cy, 8, ACCENTS[accent_index()].fill);
                }
                break;
            case K_OPEN:
                row_arrow(ROWS_RIGHT - 4, cy, 1, TH_INK);
                if (!v->valid) break;
                label_draw_right(v, ROWS_RIGHT - 16, cy - v->h * 0.5f, (r == R_SERVER || r == R_PC) && g_server.checked && !g_server.online ? TH_INK_BAD : TH_INK);
                if (r == R_ACCOUNT && s_avatar.state == THUMB_READY && s_handle[0])
                    draw_image_rounded(thumb_image(&s_avatar), ROWS_RIGHT - 16 - v->w - 30, cy - 12, 24, 24, 12, 1.0f);
                break;
            case K_WORDS: break;
        }
    }
    if (s_page == P_MAIN) draw_egg(rowlist_y(l, l->n - 1) + ROW + 24);
    rowlist_bar(l);
    rowlist_cover(l);
    back_button(s_back_down);
    header_title(&s_header[s_page], TH_LIGHT);
}

static void draw_top(void) {
    room_draw_soft(0, 0, TOP_W, TOP_H, 1, 1);
    int r = row();
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    label_draw(&s_top_title, 30, 18, TH_INK);
    draw_rect(30, 50, TOP_W - 60, 1, TH_INK_LINE);
    if (r == R_CREDITS) {
        for (int i = 0; i < 8; i++) {
            float y = 58 + 18 * (float)i;
            if (s_credit[i][0].valid) label_draw(&s_credit[i][0], 30, y, TH_INK_VALUE);
            label_draw(&s_credit[i][1], 106, y, TH_INK);
        }
    } else {
        if (s_top_help.valid) label_draw(&s_top_help, 30, 60, TH_INK);
        if (!player_mini_active()) {  // (the small picture has the corner)
            draw_rrect(26, 178, TOP_W - 52, 28, 8, 0xFFDCEEF6u);
            label_draw_center(&s_top_foot, TOP_W * 0.5f, 178 + (28 - s_top_foot.h) * 0.5f, update_info()->state == UPD_READY ? TH_INK_GOOD : TH_INK_SOFT);
        }
    }
    Hint h[2];
    int n = 0;
    if (ROWS[r].kind != K_WORDS) h[n++] = (Hint){BTN_A, BTN_NONE, ROWS[r].kind == K_OPEN ? (r == R_HISTORY || r == R_CACHE ? "Clear" : r == R_CHECKUPD || r == R_SERVER || r == R_AWAY ? "Check" : "Open") : "Change"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Back"};
    hints_draw(h, n, false);
}

const Screen SCREEN_SETTINGS = {enter, leave, update, draw_top, draw_bottom};

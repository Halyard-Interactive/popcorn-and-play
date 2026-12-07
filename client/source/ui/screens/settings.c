// Settings, as in the sister apps: cream rows on the walnut, the one you're on in gold; the card on the top
// screen explains it. Changes apply at once and are saved in the background.
//   A change   left/right adjust   L/R the group before and after   B back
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
#include "../../core/sfx.h"
#include "../../core/update.h"
#include "../../core/worker.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../backdrop.h"
#include "../hints.h"
#include "../menu.h"
#include "../scroll.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define THUMB_DIR CACHE_DIR "/thumbs"
#define HEADER_H 44.0f
#define ROW_H 44.0f  // a row of 40, and the gap
#define ROW_BOX 40.0f
#define SECTION_H 26.0f
#define CARD_X 8.0f
#define CARD_W 298.0f
#define CONTENT_TOP 44.0f

typedef enum { K_SWITCH, K_SLIDER, K_ACCENT, K_CHOICE, K_VALUE, K_ACTION, K_INFO } Kind;
typedef enum {
    R_ACCOUNT, R_SOUND, R_VOLUME, R_ACCENT, R_THEME, R_MOTION, R_START, R_QUALITY, R_AUDIO, R_SKIPS, R_SKIPL, R_AUTOPLAY,
    R_PLUS, R_AMBIENT, R_DIM, R_BATTERY, R_SBMODE, R_SBCATS, R_SHORTS, R_HISTORY, R_SERVER, R_AWAY, R_ADDRESS, R_PAIR, R_AUTOUPD, R_CHECKUPD, R_CACHE, R_METER, R_ABOUT,
    R_COUNT
} RowId;

#define MAX_BULLETS 4

typedef struct {
    Kind kind;
    const char* section;
    const char* title;
    const char* bullets[MAX_BULLETS];  // what the top screen says about it
} RowDef;

static const RowDef ROWS[R_COUNT] = {
    [R_ACCOUNT] = {K_VALUE, "YouTube", "Account",
                   {"Your feed, history and Watch Later come from YouTube", "You sign in with a code at google.com/device, no password here"}},
    [R_SOUND] = {K_SWITCH, "Sound and look", "Sounds", {"What you hear as you move, choose and go back"}},
    [R_VOLUME] = {K_SLIDER, "Sound and look", "Volume",
                  {"How loud the menu sounds are", "Videos follow the 3DS's own volume slider"}},
    [R_ACCENT] = {K_ACCENT, "Sound and look", "Highlight", {"The colour of whatever you're on"}},
    [R_THEME] = {K_CHOICE, "Sound and look", "Background", {"The living room, or a pattern in its place"}},
    [R_MOTION] = {K_SWITCH, "Sound and look", "Less motion", {"No curtain, no sliding, no drifting backgrounds"}},
    [R_START] = {K_SWITCH, "Sound and look", "Start with videos",
                 {"The app opens on your videos, with New, Search, Later, History and Saved along the bottom", "B there goes to the title screen"}},
    [R_QUALITY] = {K_CHOICE, "Playback", "Quality", {NULL}},
    [R_AUDIO] = {K_CHOICE, "Playback", "Audio language", {"The soundtrack to play when a video has several"}},
    [R_SKIPS] = {K_CHOICE, "Playback", "ZL and ZR", {NULL}},
    [R_SKIPL] = {K_CHOICE, "Playback", "L and R", {NULL}},
    [R_AUTOPLAY] = {K_SWITCH, "Playback", "Autoplay",
                    {"When a video ends, the first one in Up next plays", "A countdown shows first: B cancels it"}},
    [R_PLUS] = {K_SWITCH, "Playback", "Playback+",
                {"The video you're on gets ready, so Play starts at once", "Loads a minute ahead, and skips back at once",
                 "On slow Wi-Fi the quality goes down for a while instead of stopping"}},
    [R_AMBIENT] = {K_SWITCH, "Playback", "Ambient light",
                   {"The video's light glows around the picture and falls on the table below"}},
    [R_DIM] = {K_CHOICE, "Playback", "Dim lower screen", {"During a video, the lower screen dims when nothing is pressed"}},
    [R_BATTERY] = {K_SWITCH, "Playback", "Battery saver",
                   {"During a video, the lower screen turns off instead of dimming",
                    "It waits as long as Dim lower screen says", "Touch it or press a button to wake it"}},
    [R_SBMODE] = {K_CHOICE, "SponsorBlock", "Marked parts", {"Sponsor reads and other parts that viewers marked"}},
    [R_SBCATS] = {K_CHOICE, "SponsorBlock", "Which parts", {"Pick which kinds count", "Each has its own colour on the seek bar"}},
    [R_SHORTS] = {K_SWITCH, "Library", "Hide Shorts", {"Keeps vertical Shorts out of your feed and search"}},
    [R_HISTORY] = {K_ACTION, "Library", "Clear history",
                   {"Forgets what you watched here and where you stopped", "Your YouTube account's own history isn't touched"}},
    [R_SERVER] = {K_ACTION, "Your PC", "Connection", {NULL}},
    [R_AWAY] = {K_ACTION, "Your PC", "Away from home", {NULL}},
    [R_ADDRESS] = {K_VALUE, "Your PC", "Address", {"Where this 3DS finds your PC at home", "Change it if the PC gets a new address"}},
    [R_PAIR] = {K_ACTION, "Your PC", "Pair again", {"With a new 6-digit code from the dashboard on the PC"}},
    [R_AUTOUPD] = {K_SWITCH, "Updates", "Automatic updates",
                   {"New versions come from GitHub by themselves, on any Wi-Fi", "You choose when to restart"}},
    [R_CHECKUPD] = {K_ACTION, "Updates", "New version", {"Looks on GitHub for a newer version now"}},
    [R_CACHE] = {K_ACTION, "Storage and more", "Clear pictures",
                 {"Frees the space saved thumbnails take on the SD card", "They come back as you browse"}},
    [R_METER] = {K_SWITCH, "Storage and more", "Debug mode",
                 {"A frame-rate meter in the corner, and more detail in the PC's log", "For a video's own numbers, press X while it plays"}},
    [R_ABOUT] = {K_INFO, "Storage and more", "About", {NULL}},
};

// Soundtrack languages offered (codes as YouTube uses them).
static const struct {
    const char* code;
    const char* name;
} LANGS[] = {
    {"", "Same as this 3DS"}, {"orig", "Original soundtrack"}, {"en", "English"}, {"es", "Spanish"},
    {"fr", "French"}, {"de", "German"}, {"it", "Italian"}, {"pt", "Portuguese"},
    {"ja", "Japanese"}, {"ko", "Korean"}, {"zh", "Chinese"}, {"ru", "Russian"},
    {"nl", "Dutch"}, {"hi", "Hindi"}, {"ar", "Arabic"}, {"id", "Indonesian"},
};
#define LANG_COUNT ((int)(sizeof LANGS / sizeof LANGS[0]))
static const int SB_MODE_ORDER[] = {SB_SKIP, SB_ASK, SB_MARK, SB_OFF};  // the picker's order
static const char* SB_MODE_NAMES[] = {"Skip automatically", "Ask first (START skips)", "Only mark the seek bar", "Off"};
static const char* SB_CAT_NAMES[SB_CAT_COUNT] = {"Sponsors", "Self-promotion", "Subscribe reminders", "Intros",
                                                 "Outros", "Previews and recaps", "Non-music in music videos",
                                                 "Filler tangents"};
static const int SHORT_SKIPS[] = {5, 10, 15};
static const int LONG_SKIPS[] = {15, 30, 60};

// How the server is reached away from home, in plain words.
static const char* remote_name(const char* kind) {
    if (strcmp(kind, "tailscale") == 0) return "Tailscale";
    if (strcmp(kind, "cf_quick") == 0) return "a Cloudflare quick tunnel";
    if (strcmp(kind, "cf_token") == 0) return "your Cloudflare tunnel";
    return "the internet";
}

static void away_text(char* out, size_t cap) {
    const char* k = g_config.remote_kind;
    const char* how = strcmp(k, "tailscale") == 0 ? "Tailscale" : k[0] ? "Cloudflare" : "";
    if (net_using_remote()) snprintf(out, cap, "In use%s%s", how[0] ? " \xC2\xB7 " : "", how);
    else if (g_config.remote[0]) snprintf(out, cap, "Ready%s%s", how[0] ? " \xC2\xB7 " : "", how);
    else if (g_server.online && strcmp(g_server.remote_state, "starting") == 0) snprintf(out, cap, "Starting...");
    else if (g_server.online && strcmp(g_server.remote_state, "error") == 0) snprintf(out, cap, "Not working");
    else snprintf(out, cap, "Not set up");
}

static void dim_name(int secs, char* out, size_t cap) {
    if (secs <= 0) snprintf(out, cap, "Never");
    else if (secs < 60) snprintf(out, cap, "%d seconds", secs);
    else if (secs == 60) snprintf(out, cap, "1 minute");
    else snprintf(out, cap, "%d minutes", secs / 60);
}

static const char* lang_name(const char* code) {
    for (int i = 2; i < LANG_COUNT; i++)
        if (strcmp(LANGS[i].code, code) == 0) return LANGS[i].name;
    return code;
}

static float s_row_y[R_COUNT];       // content y of each row
static float s_section_y[R_COUNT];   // content y of a section title, or -1
static float s_content_h;

static const Screen* s_back_to = &SCREEN_HOME;
static bool s_back_down;
static C2D_TextBuf s_buf, s_val_buf, s_top_buf;
static Label s_title[R_COUNT], s_section[R_COUNT], s_value[R_COUNT], s_header;
static Label s_top_section, s_top_title, s_top_bullet[MAX_BULLETS + 1], s_top_foot;
static int s_top_nbullets;
static Spring s_knob[R_COUNT];  // switch knobs, 0 = off, 1 = on
static Spring s_hl, s_vol;
static Scroller s_scroll;
static int s_focus;

// Puddles: a few quiet words at the very bottom, under the last card.
#define EGG_H 92.0f
static float s_egg_y;  // content y of the line
static Label s_egg;
static float s_repeat_at;
static int s_repeat_dir;
static bool s_dragging, s_slider_drag;
static bool s_dirty;
static float s_dirty_at;
static long s_cache_bytes = -1;
static UpdateState s_shown_update = (UpdateState)-1;
static int s_shown_pct = -1;
static bool s_built;

// ---- values -----------------------------------------------------------------------------

// The pop-up list for the K_CHOICE rows: A picks, B puts things back.
static int s_picker = -1;  // row being picked, or -1
static int s_pick, s_pick_was;
static Spring s_pick_hl, s_pick_show;
static C2D_TextBuf s_pick_buf;
static Label s_pick_label[16], s_pick_note[16], s_pick_title, s_pick_bullet[MAX_BULLETS + 1];
static int s_pick_nbullets;
static char s_account[96] = "Checking...";
static char s_handle[64];
static Thumb s_avatar;  // the YouTube account's picture, on the account row
static unsigned s_avatar_gen;
static bool s_account_busy;

static bool switch_value(int r) {
    switch (r) {
        case R_SOUND: return g_config.sound_on;
        case R_METER: return g_config.show_stats;
        case R_SHORTS: return g_config.hide_shorts;
        case R_AUTOUPD: return g_config.auto_update;
        case R_MOTION: return g_config.reduce_motion;
        case R_START: return g_config.start_lists;
        case R_AUTOPLAY: return g_config.autoplay;
        case R_BATTERY: return g_config.battery_saver;
        case R_PLUS: return g_config.playback_plus;
        case R_AMBIENT: return g_config.ambient;
        default: return false;
    }
}

// ---- the K_CHOICE rows' options ------------------------------------------------------------

static int opt_count(int r) {
    switch (r) {
        case R_THEME: return THEME_COUNT;
        case R_QUALITY: return QUALITY_COUNT;
        case R_AUDIO: return LANG_COUNT;
        case R_SKIPS: return 3;
        case R_SKIPL: return 3;
        case R_DIM: return DIM_CHOICES;
        case R_SBMODE: return 4;
        case R_SBCATS: return SB_CAT_COUNT;
        default: return 0;
    }
}

static bool pick_multi(int r) { return r == R_SBCATS; }  // several options at once

static int opt_current(int r) {
    switch (r) {
        case R_THEME: return theme_index();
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
        case R_DIM:
            for (int i = 0; i < DIM_CHOICES; i++)
                if (DIM_SECS[i] == g_config.dim_secs) return i;
            return 2;
        case R_SBMODE:
            for (int i = 0; i < 4; i++)
                if (SB_MODE_ORDER[i] == g_config.sb_mode) return i;
            return 0;
        default: return 0;
    }
}

static void opt_name(int r, int i, char* out, size_t cap) {
    switch (r) {
        case R_THEME: snprintf(out, cap, "%s", THEMES[i].name); break;
        case R_QUALITY: snprintf(out, cap, "%s", QUALITY[QUALITY_ORDER[i]].name); break;
        case R_AUDIO: snprintf(out, cap, "%s", LANGS[i].name); break;
        case R_SKIPS: snprintf(out, cap, "%d seconds", SHORT_SKIPS[i]); break;
        case R_SKIPL: snprintf(out, cap, "%d seconds", LONG_SKIPS[i]); break;
        case R_DIM: dim_name(DIM_SECS[i], out, cap); break;
        case R_SBMODE: snprintf(out, cap, "%s", SB_MODE_NAMES[i]); break;
        case R_SBCATS: snprintf(out, cap, "%s", SB_CAT_NAMES[i]); break;
        default: out[0] = 0; break;
    }
}

// Short text on the right of an option in the picker.
static void opt_note(int r, int i, char* out, size_t cap) {
    out[0] = 0;
    if (r == R_QUALITY) {
        i = QUALITY_ORDER[i];
        if (i == QUALITY_AUTO) snprintf(out, cap, "picks for you");
        else if (i == QUALITY_AUDIO) snprintf(out, cap, "sound only");
        else snprintf(out, cap, "%d fps", QUALITY[i].fps);
    } else if (r == R_AUDIO && i == 0) {
        snprintf(out, cap, "%s", lang_name(g_console_lang));
    }
}

// What the value column shows for the row.
static void opt_value(int r, char* out, size_t cap) {
    if (r == R_AUDIO && !g_config.audio_lang[0]) snprintf(out, cap, "%s (3DS)", lang_name(g_console_lang));
    else if (r == R_AUDIO && strcmp(g_config.audio_lang, "orig") == 0) snprintf(out, cap, "Original");
    else if (r == R_SKIPS) snprintf(out, cap, "%d s", g_config.skip_short);
    else if (r == R_SKIPL) snprintf(out, cap, "%d s", g_config.skip_long);
    else if (r == R_SBMODE) snprintf(out, cap, "%s", g_config.sb_mode == SB_SKIP ? "Skip" : g_config.sb_mode == SB_ASK ? "Ask first"
                                                      : g_config.sb_mode == SB_MARK ? "Mark only" : "Off");
    else if (r == R_SBCATS) {
        int n = 0;
        for (int i = 0; i < SB_CAT_COUNT; i++) n += (g_config.sb_cats >> i) & 1;
        snprintf(out, cap, "%d of %d", n, SB_CAT_COUNT);
    }
    else opt_name(r, opt_current(r), out, cap);
}

static void opt_apply(int r, int i) {
    switch (r) {
        case R_THEME:
            theme_set(i);
            g_config.theme = i;
            break;
        case R_QUALITY: g_config.quality = QUALITY_ORDER[i]; break;
        case R_AUDIO: snprintf(g_config.audio_lang, sizeof g_config.audio_lang, "%s", LANGS[i].code); break;
        case R_SKIPS: g_config.skip_short = SHORT_SKIPS[i]; break;
        case R_SKIPL: g_config.skip_long = LONG_SKIPS[i]; break;
        case R_DIM: g_config.dim_secs = DIM_SECS[i]; break;
        case R_SBMODE: g_config.sb_mode = SB_MODE_ORDER[i]; break;
        case R_SBCATS: g_config.sb_cats ^= 1 << i; break;  // a toggle
        default: break;
    }
}

// Bullet points for option i of a choice row (the top screen while it's highlighted or picked).
static int opt_bullets(int r, int i, char out[][112], int max) {
    int n = 0;
#define B(...) (n < max ? (void)snprintf(out[n++], 112, __VA_ARGS__) : (void)0)
    if (r == R_QUALITY) {
        i = QUALITY_ORDER[i];
        const QualityDef* q = &QUALITY[i];
        if (i == QUALITY_AUTO) {
            B("High when your Wi-Fi is fast enough, and less when it isn't");
            B("It changes during a video without stopping it");
        } else if (i == QUALITY_AUDIO) {
            B("Just the sound, with the video's picture on the screen");
            B("Starts sooner, and keeps going on weak Wi-Fi");
            B("About %d MB an hour", q->mb_hour);
        } else {
            B("Up to %d fps, made from YouTube's %dp version", q->fps, q->source);
            B("Up to %.1f Mbps, about %d MB an hour", q->mbps, q->mb_hour);
            B("%s", i == QUALITY_LOW    ? "For weak Wi-Fi, hotspots, or away from home"
                    : i == QUALITY_STD  ? "Sharp on this screen, on ordinary home Wi-Fi"
                    : i == QUALITY_HIGH ? "Cleaner in fast and dark scenes"
                    : i == QUALITY_ULTRA ? "For strong Wi-Fi"
                                         : "The sharpest it gets. Strong Wi-Fi, and work for the PC");
        }
    } else if (r == R_THEME) {
        B("%s", THEMES[i].blurb);
    } else if (r == R_AUDIO) {
        if (i == 0) B("The 3DS's language: %s", lang_name(g_console_lang));
        else if (i == 1) B("Always the one the video was made with");
        else B("%s when a video has it", LANGS[i].name);
        if (i != 1) B("Other videos play their own soundtrack");
    } else if (r == R_SKIPS) {
        B("ZL and ZR jump %d seconds back and ahead", SHORT_SKIPS[i]);
        B("So do Left and Right on the +Control Pad");
    } else if (r == R_SKIPL) {
        B("L and R jump %d seconds back and ahead", LONG_SKIPS[i]);
    } else if (r == R_DIM) {
        char t[24];
        dim_name(DIM_SECS[i], t, sizeof t);
        if (i == 0) B("It stays bright");
        else B("After %s", t);
    } else if (r == R_SBMODE) {
        static const char* what[] = {"They're skipped, with a note saying so", "It asks, and START skips", "They only show on the seek bar",
                                     "SponsorBlock isn't used"};
        B("%s", what[i]);
    } else if (r == R_SBCATS) {
        static const char* what[SB_CAT_COUNT] = {"Paid promotions and sponsor reads", "Unpaid plugs: merch, Patreon, other channels",
                                                 "\"Like and subscribe\" reminders", "Intro animations and title cards",
                                                 "Credits and end cards", "Recaps of earlier episodes and previews",
                                                 "Talking parts in music videos", "Tangents that aren't the main content"};
        B("%s", what[i]);
    }
#undef B
    return n;
}

static void update_text(char* out, size_t cap) {
    const UpdateInfo* up = update_info();
    switch (up->state) {
        case UPD_CHECKING: snprintf(out, cap, "Looking"); break;
        case UPD_DOWNLOADING: snprintf(out, cap, "Getting it: %d%%", (int)(up->progress * 100)); break;
        case UPD_READY: snprintf(out, cap, "Ready: restart"); break;
        case UPD_CURRENT: snprintf(out, cap, "Up to date"); break;
        case UPD_FAILED: snprintf(out, cap, "Try again"); break;
        case UPD_OFF: snprintf(out, cap, "Once installed"); break;
        default: snprintf(out, cap, "Check now"); break;
    }
}

static void build_values(void) {
    C2D_TextBufClear(s_val_buf);
    char t[96];
    for (int r = 0; r < R_COUNT; r++) {
        t[0] = 0;
        switch (r) {
            case R_VOLUME: snprintf(t, sizeof t, "%d%%", g_config.sound_volume); break;
            case R_THEME:
            case R_QUALITY:
            case R_AUDIO:
            case R_SKIPS:
            case R_SKIPL:
            case R_SBMODE:
            case R_SBCATS:
            case R_DIM: opt_value(r, t, sizeof t); break;
            case R_ACCOUNT: snprintf(t, sizeof t, "%s", s_account); break;
            case R_SERVER:
                snprintf(t, sizeof t, "%s", !g_server.checked ? "Looking" : g_server.online ? "Connected" : "Not found");
                break;
            case R_AWAY: away_text(t, sizeof t); break;
            case R_ADDRESS:
                if (net_using_remote()) snprintf(t, sizeof t, "Over the internet");
                else snprintf(t, sizeof t, "%s:%d", g_config.host, g_config.port);
                break;
            case R_CHECKUPD: update_text(t, sizeof t); break;
            case R_CACHE:
                if (s_cache_bytes >= 0) snprintf(t, sizeof t, "%.1f MB", (double)s_cache_bytes / (1024.0 * 1024.0));
                break;
            case R_ABOUT: snprintf(t, sizeof t, "%s", APP_VERSION); break;
            default: break;
        }
        float max_w = CARD_W - 28 - s_title[r].w - 34 - (r == R_ACCOUNT ? 28 : 0);
        if (!t[0] || !label_make(&s_value[r], s_val_buf, F_HEAD, t, max_w, 1)) s_value[r].valid = false;
    }
    const UpdateInfo* up = update_info();
    s_shown_update = up->state;
    s_shown_pct = (int)(up->progress * 100);
}

static void build_top(void) {
    C2D_TextBufClear(s_top_buf);
    const RowDef* d = &ROWS[s_focus];
    char b[MAX_BULLETS + 1][112];
    int n = 0;
#define B(...) (n <= MAX_BULLETS ? (void)snprintf(b[n++], 112, __VA_ARGS__) : (void)0)
    if (s_focus == R_ABOUT) {
        B("Popcorn & Play %s, build %u", APP_VERSION, g_app_build);
        if (g_server.online) B("The PC runs %s, with yt-dlp %s", g_server.version, g_server.ytdlp);
        B("github.com/ShadowsDistant/popcorn-and-play");
        B("Sounds by Kenney, lettering Fredoka");
    } else if (s_focus == R_AWAY) {
        const char* how = remote_name(g_config.remote_kind);
        if (net_using_remote()) {
            B("In use now, through %s", how);
            B("Everything works as at home, perhaps a little slower");
        } else if (g_config.remote[0]) {
            B("Ready: videos keep playing on any Wi-Fi, through %s", how);
            B("It switches by itself. Leave the PC on");
            if (g_server.online && strcmp(g_server.remote_state, "error") == 0)
                B("The PC says: %s", g_server.remote_error[0] ? g_server.remote_error : "the tunnel isn't working");
        } else if (g_server.online && strcmp(g_server.remote_state, "starting") == 0) {
            B("Starting on the PC: ready in a moment");
        } else if (g_server.online && strcmp(g_server.remote_state, "error") == 0) {
            B("Set up on the PC, but not working right now");
            if (g_server.remote_error[0]) B("The PC says: %s", g_server.remote_error);
        } else {
            B("Not set up: videos only play on your home Wi-Fi");
            B("To watch anywhere, open the dashboard on the PC and turn on Watch away from home");
        }
    } else if (s_focus == R_SERVER) {
        if (g_server.online) {
            B("Connected%s", net_using_remote() ? " over the internet" : " on your home Wi-Fi");
            B("The PC runs version %s", g_server.version);
        } else {
            B("%s", g_server.error[0] ? g_server.error : "No answer from your PC");
            B("Is it on, with Popcorn & Play running by the clock?");
            B("At home, is this 3DS on the same Wi-Fi?");
        }
    } else {
        for (int i = 0; i < MAX_BULLETS && d->bullets[i]; i++) B("%s", d->bullets[i]);
        if (d->kind == K_CHOICE) {
            char now[MAX_BULLETS][112];
            int m = opt_bullets(s_focus, opt_current(s_focus), now, s_focus == R_SBCATS ? 0 : MAX_BULLETS);
            for (int i = 0; i < m; i++) B("%s", now[i]);
        }
        if (s_focus == R_ACCOUNT) {
            if (s_handle[0]) B("Now: %s (%s)", s_account, s_handle);
            else B("Now: %s", s_account);
        }
        if (s_focus == R_ACCENT) {
            B("Now: %s", ACCENTS[accent_index()].name);
            if (theme_index()) B("The background you picked brings its own");
        }
        if (s_focus == R_CHECKUPD && update_info()->state == UPD_FAILED) B("Last time: %s", update_info()->error);
    }
#undef B
    if (n > MAX_BULLETS) n = MAX_BULLETS;
    label_make(&s_top_title, s_top_buf, F_HUGE, d->title, 230, 1);
    label_make(&s_top_section, s_top_buf, F_META, d->section, 340 - s_top_title.w - 12, 1);
    s_top_nbullets = n;
    for (int i = 0; i < n; i++) label_make(&s_top_bullet[i], s_top_buf, F_BODY, b[i], 326, 2);
    char foot[96];
    if (update_info()->state == UPD_READY) snprintf(foot, sizeof foot, "A new version is ready: press START to restart.");
    else snprintf(foot, sizeof foot, "Version %s. Changes are saved right away.", APP_VERSION);
    label_make(&s_top_foot, s_top_buf, F_META, foot, 330, 1);
}

static void layout(void) {
    float y = CONTENT_TOP;
    const char* section = NULL;
    for (int r = 0; r < R_COUNT; r++) {
        s_section_y[r] = -1;
        if (!section || strcmp(section, ROWS[r].section) != 0) {
            section = ROWS[r].section;
            s_section_y[r] = y;
            y += SECTION_H;
        }
        s_row_y[r] = y;
        y += ROW_H;
    }
    s_egg_y = y + 30;
    s_content_h = y + EGG_H;
    scroller_set_range(&s_scroll, 0.0f, fmaxf(0.0f, s_content_h - BOT_H));
}

static void build_static(void) {
    C2D_TextBufClear(s_buf);
    label_make(&s_header, s_buf, F_LARGE, "Settings", 200, 1);
    label_make(&s_egg, s_buf, F_SMALL, "for Puddles", 200, 1);
    for (int r = 0; r < R_COUNT; r++) {
        label_make(&s_title[r], s_buf, F_TITLE, ROWS[r].title, 190, 1);
        if (s_section_y[r] >= 0) label_make(&s_section[r], s_buf, F_HEAD, ROWS[r].section, 200, 1);
        else s_section[r].valid = false;
    }
}

static void mark_dirty(void) {
    s_dirty = true;
    s_dirty_at = g_time;
}

// ---- storage jobs -------------------------------------------------------------------------

typedef struct {
    bool clear;
    long bytes;
    int files;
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
        j->files++;
        if (j->clear) remove(path);
    }
    closedir(d);
}

static void cache_done(void* arg) {
    CacheJob* j = arg;
    if (j->clear) {
        char msg[64];
        snprintf(msg, sizeof msg, "Cleared %.1f MB of thumbnails", (double)j->bytes / (1024.0 * 1024.0));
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

// ---- actions ------------------------------------------------------------------------------

static void set_switch(int r, bool on) {
    if (switch_value(r) == on) return;
    if (r == R_SOUND && !on) sfx_play(SFX_OFF);  // play before muting
    switch (r) {
        case R_SOUND: g_config.sound_on = on; break;
        case R_METER: g_config.show_stats = on; break;
        case R_SHORTS: g_config.hide_shorts = on; break;
        case R_AUTOUPD: g_config.auto_update = on; break;
        case R_MOTION: g_config.reduce_motion = on; break;
        case R_START: g_config.start_lists = on; break;
        case R_AUTOPLAY: g_config.autoplay = on; break;
        case R_BATTERY: g_config.battery_saver = on; break;
        case R_PLUS: g_config.playback_plus = on; break;
        case R_AMBIENT: g_config.ambient = on; break;
        default: return;
    }
    if (!(r == R_SOUND && !on)) sfx_play(on ? SFX_ON : SFX_OFF);
    spring_to(&s_knob[r], on ? 1.0f : 0.0f);
    mark_dirty();
}

static void set_volume(int v) {
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == g_config.sound_volume) return;
    g_config.sound_volume = v;
    spring_to(&s_vol, (float)v);
    sfx_play(SFX_TICK);  // at the new volume
    build_values();
    mark_dirty();
}

static void set_accent(int i) {
    i = (i % ACCENT_COUNT + ACCENT_COUNT) % ACCENT_COUNT;
    if (i == accent_index()) return;
    accent_set(i);
    g_config.accent = i;
    sfx_play(SFX_TICK);
    build_values();
    build_top();
    mark_dirty();
}

static void set_choice(int r, int dir) {
    int n = opt_count(r);
    if (n <= 0) return;
    opt_apply(r, ((opt_current(r) + dir) % n + n) % n);
    sfx_play(SFX_TICK);
    build_values();
    build_top();
    mark_dirty();
}

static void clear_history_run(void* arg, NetCtx* net) {
    HttpResp r;
    *(bool*)arg = net_post(net, "/history/clear", "text/plain", "", 0, &r, 8000);
    http_resp_free(&r);
}

static void clear_history_done(void* arg) {
    if (*(bool*)arg) app_toast("Watch history cleared", ui_ic_check_idx, TH_INK_GOOD);
    else app_toast("Couldn't reach the server", ui_ic_alert_idx, TH_INK_WARN);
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
    snprintf(j->text, sizeof j->text, "Not signed in");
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
        snprintf(j->text, sizeof j->text, "Server offline");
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

static int pick_count(void) { return opt_count(s_picker); }

static void pick_labels(void) {
    C2D_TextBufClear(s_pick_buf);
    int n = pick_count();
    char t[96];
    for (int i = 0; i < n && i < 16; i++) {
        opt_name(s_picker, i, t, sizeof t);
        label_make(&s_pick_label[i], s_pick_buf, F_TITLE, t, 220, 1);
        opt_note(s_picker, i, t, sizeof t);
        if (!t[0] || !label_make(&s_pick_note[i], s_pick_buf, F_META, t, 112, 1)) s_pick_note[i].valid = false;
    }
    opt_name(s_picker, s_pick, t, sizeof t);
    label_make(&s_pick_title, s_pick_buf, F_HUGE, t, 330, 1);
    char b[MAX_BULLETS + 1][112];
    s_pick_nbullets = opt_bullets(s_picker, s_pick, b, MAX_BULLETS);
    for (int i = 0; i < s_pick_nbullets; i++) label_make(&s_pick_bullet[i], s_pick_buf, F_BODY, b[i], 326, 2);
}

static void picker_open(int r) {
    s_picker = r;
    s_pick = s_pick_was = opt_current(r);
    spring_init(&s_pick_hl, (float)s_pick, TH_SPRING_SNAPPY);
    spring_init(&s_pick_show, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_pick_show, 1.0f);
    if (!s_pick_buf) s_pick_buf = C2D_TextBufNew(2048);
    pick_labels();
    sfx_play(SFX_OPEN);
}

static void picker_move(int i) {
    int n = pick_count();
    i = (i % n + n) % n;
    if (i == s_pick) return;
    s_pick = i;
    spring_to(&s_pick_hl, (float)i);
    if (s_picker == R_THEME) theme_set(i);  // live preview
    pick_labels();
    sfx_play(SFX_MOVE);
}

static void picker_close(bool keep) {
    if (keep) {
        opt_apply(s_picker, s_pick);
        mark_dirty();
        sfx_play(SFX_SELECT);
    } else {
        if (s_picker == R_THEME) theme_set(s_pick_was);
        sfx_play(SFX_CLOSE);
    }
    s_picker = -1;
    build_values();
    build_top();
}

#define PICK_ROW 34.0f
#define PICK_VISIBLE 6  // rows on screen; longer lists scroll

static int pick_shown(void) { return pick_count() < PICK_VISIBLE ? pick_count() : PICK_VISIBLE; }

static int pick_top(void) {
    float h = pick_shown() * PICK_ROW + 16;
    return (int)((BOT_H - h) * 0.5f);
}

// First row shown: keeps the highlight away from the edges.
static float pick_first(void) {
    float first = s_pick_hl.x - (PICK_VISIBLE - 1) * 0.5f;
    float max = (float)(pick_count() - pick_shown());
    return first < 0 ? 0 : (first > max ? max : first);
}

static void pick_toggle(int i) {
    opt_apply(s_picker, i);
    mark_dirty();
    sfx_play((g_config.sb_cats >> i) & 1 ? SFX_ON : SFX_OFF);
    pick_labels();
}

// Up (-1) or down (1) in the list this frame: pressed, held or pushed.
static int pick_step(const Input* in, float dt) {
    static StickDir stick;
    static Repeat rep;
    stick = stick_dir(stick, in->circle.dx, in->circle.dy);
    int dir = (in->held & KEY_DUP) || stick == STICK_UP ? -1 : (in->held & KEY_DDOWN) || stick == STICK_DOWN ? 1 : 0;
    return repeat_step(&rep, dir, dt) ? dir : 0;
}

static bool picker_update(const Input* in, float dt) {
    int step;
    spring_step(&s_pick_hl, dt);
    spring_step(&s_pick_show, dt);
    if (s_picker < 0) return false;
    if (pick_multi(s_picker)) {  // A toggles, B (or START) is done: nothing to put back
        if (in->down & (KEY_B | KEY_START)) {
            s_picker = -1;
            sfx_play(SFX_CLOSE);
            build_values();
            build_top();
            return true;
        }
        if (in->down & KEY_A) {
            pick_toggle(s_pick);
            return true;
        }
    }
    if (in->down & KEY_B) picker_close(false);
    else if (in->down & KEY_A) picker_close(true);
    else if ((step = pick_step(in, dt)) != 0) picker_move(s_pick + step);
    else if (in->touch_ended && in->moved < 8) {
        int i = (int)((in->ty - pick_top() - 8) / PICK_ROW + pick_first() + 0.0001f);
        if (in->tx > 20 && in->tx < BOT_W - 20 && i >= 0 && i < pick_count()) {
            if (pick_multi(s_picker)) {
                picker_move(i);
                pick_toggle(i);
            } else if (i == s_pick) picker_close(true);
            else picker_move(i);
        }
    }
    return true;
}

static void check_mark(float cx, float cy) {
    draw_circle(cx, cy, 9, TH_INK_GOOD);
    draw_icon(ui_ic_check_idx, cx - 7, cy - 7, 14, 0xFFFFFFFFu);
}

static void picker_draw_bottom(void) {
    if (s_picker < 0) return;
    float a = fminf(1.0f, fmaxf(0.0f, s_pick_show.x));
    float old = draw_alpha();
    draw_set_alpha(old * a);
    draw_rect(0, 0, BOT_W, BOT_H, TH_SCRIM);
    int n = pick_count();
    float h = pick_shown() * PICK_ROW + 16, top = (float)pick_top() + (1.0f - a) * 12.0f;
    float first = pick_first();
    draw_card(16, top, BOT_W - 32, h, TH_R_CARD);
    for (int i = 0; i < n && i < 16; i++) {
        float y = top + 8 + (i - first) * PICK_ROW;
        if (y < top + 2 || y > top + h - PICK_ROW - 2) continue;  // outside the window
        float lit = fmaxf(0.0f, 1.0f - fabsf(s_pick_hl.x - (float)i)), cy = y + (PICK_ROW - 4) * 0.5f + 1;
        if (lit > 0.02f) {
            draw_set_alpha(old * a * lit);
            draw_row(23, y + 1, BOT_W - 46, PICK_ROW - 4, 1);
            draw_set_alpha(old * a);
        }
        float x = 34;
        if (s_picker == R_THEME && i > 0) {
            draw_circle(x + 7, cy, 8, THEMES[i].bg);
            draw_circle(x + 7, cy, 4, THEMES[i].fill);
            x += 22;
        }
        label_draw(&s_pick_label[i], x, cy - s_pick_label[i].h * 0.5f, TH_INK);
        if (s_pick_note[i].valid) label_draw_right(&s_pick_note[i], BOT_W - 58, cy - s_pick_note[i].h * 0.5f, TH_INK_SOFT);
        if (pick_multi(s_picker)) {
            if ((g_config.sb_cats >> i) & 1) check_mark(BOT_W - 42, cy);
            else draw_rring(BOT_W - 51, cy - 9, 18, 18, 9, TH_INK_FAINT, TH_INK_FAINT);
        } else if (i == s_pick_was) {
            check_mark(BOT_W - 42, cy);
        }
    }
    draw_scrollbar(BOT_W - 13, top + 4, h - 8, n * PICK_ROW + 8, first * PICK_ROW);
    draw_set_alpha(old);
}

static void draw_bullets(const Label* l, int n, float x, float y) {
    for (int i = 0; i < n; i++) {
        draw_circle(x + 3, y + 10, 2.6f, TH_INK_VALUE);
        label_draw(&l[i], x + 14, y, TH_INK);
        y += l[i].h + 3;
    }
}

// The card on the top screen: a name, what it belongs to, and what it does.
static void draw_explained(const Label* title, const Label* section, const Label* bullets, int n) {
    draw_card(14, 10, TOP_W - 28, 204, TH_R_CARD);
    label_draw(title, 30, 18, TH_INK);
    if (section) label_draw_right(section, TOP_W - 30, 28, TH_INK_FAINT);
    draw_rect(30, 50, TOP_W - 60, 1, TH_INK_LINE);
    draw_bullets(bullets, n, 30, 60);
}

static void activate(int r) {
    switch (ROWS[r].kind) {
        case K_SWITCH: set_switch(r, !switch_value(r)); break;
        case K_SLIDER: set_volume(g_config.sound_volume >= 100 ? 0 : g_config.sound_volume + 25); break;
        case K_ACCENT: set_accent(accent_index() + 1); break;
        case K_CHOICE: picker_open(r); return;
        default: break;
    }
    if (r == R_ACCOUNT) {
        sfx_play(SFX_SELECT);
        account_screen_open(&SCREEN_SETTINGS);
        return;
    }
    if (r == R_SERVER) {
        sfx_play(SFX_SELECT);
        app_check_server();
        app_toast("Looking for your PC", ui_ic_server_idx, acc_fill());
        return;
    }
    if (r == R_AWAY) {  // check now (the server says what's set up)
        sfx_play(SFX_SELECT);
        app_check_server();
        app_toast("Asking your PC", ui_ic_server_idx, acc_fill());
        return;
    }
    if (r == R_ADDRESS) {
        sfx_play(SFX_SELECT);
        app_set_screen(&SCREEN_SETUP);
    } else if (r == R_PAIR) {
        sfx_play(SFX_SELECT);
        setup_open_pairing();
    } else if (r == R_CHECKUPD) {
        sfx_play(SFX_SELECT);
        if (update_info()->state == UPD_READY) update_restart();
        else update_check();
    } else if (r == R_CACHE) {
        sfx_play(SFX_SELECT);
        cache_job(true);
    } else if (r == R_HISTORY) {
        sfx_play(SFX_SELECT);
        bool* ok = calloc(1, sizeof *ok);
        if (ok && !job_submit(Q_API, clear_history_run, clear_history_done, ok)) free(ok);
    }
}

static void focus(int r) {
    if (r < 0) r = 0;
    if (r >= R_COUNT) {
        r = R_COUNT - 1;
        scroller_scroll_to(&s_scroll, fmaxf(0.0f, s_content_h - BOT_H));  // the puddle under the last card
    }
    if (r == s_focus) return;
    sfx_play(SFX_MOVE);
    s_focus = r;
    spring_to(&s_hl, s_row_y[r]);
    build_top();
    // Keep the row (and its section title) visible.
    float top = s_section_y[r] >= 0 ? s_section_y[r] : s_row_y[r] - 4;
    float bot = s_row_y[r] + ROW_H + 4;
    if (top < s_scroll.pos + HEADER_H) scroller_scroll_to(&s_scroll, top - HEADER_H);
    else if (bot > s_scroll.pos + BOT_H) scroller_scroll_to(&s_scroll, bot - BOT_H);
}

// ---- geometry of the controls (content coordinates) ----------------------------------------

#define SL_X0 104.0f
#define SL_X1 238.0f
#define DOT_R 6.5f
#define DOT_STEP 17.0f

static float dot_x(int i) { return CARD_X + CARD_W - 15 - DOT_R - (float)(ACCENT_COUNT - 1 - i) * DOT_STEP; }

// ---- Puddles ------------------------------------------------------------------------------

static void egg_draw_bottom(float base) {
    float cy = base + s_egg_y;
    if (cy < -30 || cy > BOT_H + 30) return;
    float x = (BOT_W - (s_egg.w + 14.0f)) * 0.5f, hy = cy;
    u32 c = col_fade(TH_GOLD, 0.8f * draw_alpha());
    draw_circle(x + 2.6f, hy - 1.2f, 2.6f, col_fade(TH_GOLD, 0.8f));  // a small heart
    draw_circle(x + 7.4f, hy - 1.2f, 2.6f, col_fade(TH_GOLD, 0.8f));
    C2D_DrawTriangle(x + 0.1f, hy - 0.4f, c, x + 9.9f, hy - 0.4f, c, x + 5.0f, hy + 5.0f, c, 0.5f);
    label_draw(&s_egg, x + 14.0f, cy - s_egg.h * 0.5f, TH_LIGHT_SOFT);
}

// ---- screen -------------------------------------------------------------------------------

void settings_open(const Screen* back) {
    s_back_to = back;
    s_focus = R_ACCOUNT;
    s_scroll.pos = 0;
    if (back == &SCREEN_TITLE) app_curtain(&SCREEN_SETTINGS, NULL);
    else app_set_screen(&SCREEN_SETTINGS);
}

static void go_back(void) {
    sfx_play(SFX_BACK);
    if (s_back_to == &SCREEN_TITLE) app_curtain(s_back_to, NULL);
    else app_set_screen(s_back_to);
}

static void enter(void) {
    if (!s_built) {
        s_buf = C2D_TextBufNew(1280);
        s_val_buf = C2D_TextBufNew(768);
        s_top_buf = C2D_TextBufNew(1024);
        scroller_init(&s_scroll, BOT_H);
        s_built = true;
    }
    layout();
    build_static();
    for (int r = 0; r < R_COUNT; r++) spring_init(&s_knob[r], switch_value(r) ? 1.0f : 0.0f, TH_SPRING_SNAPPY);
    spring_init(&s_vol, (float)g_config.sound_volume, TH_SPRING_FOLLOW);
    spring_init(&s_hl, s_row_y[s_focus], TH_SPRING_SNAPPY);
    scroller_set_range(&s_scroll, 0.0f, fmaxf(0.0f, s_content_h - BOT_H));
    build_values();
    build_top();
    cache_job(false);  // size of the thumbnail cache, for its row
    s_picker = -1;
    account_refresh();
}

static void leave(void) {
    if (s_dirty) config_save_async();
    s_dirty = false;
}

static int dir_from_input(const Input* in) {
    int dir = 0;
    if (in->held & KEY_DUP) dir = -1;
    if (in->held & KEY_DDOWN) dir = 1;
    if (in->circle.dy > 40) dir = -1;
    if (in->circle.dy < -40) dir = 1;
    return dir;
}

static int row_at(float content_y) {
    for (int r = 0; r < R_COUNT; r++)
        if (content_y >= s_row_y[r] && content_y < s_row_y[r] + ROW_H) return r;
    return -1;
}

static void touch_control(int r, float x, float content_y, bool tap) {
    (void)content_y;
    switch (ROWS[r].kind) {
        case K_SLIDER:
            if (x >= SL_X0 - 10 && x <= SL_X1 + 10) {
                float k = (x - SL_X0) / (SL_X1 - SL_X0);
                set_volume((int)(fmaxf(0.0f, fminf(1.0f, k)) * 100.0f / 5.0f + 0.5f) * 5);
            }
            break;
        case K_ACCENT:
            for (int i = 0; i < ACCENT_COUNT; i++)
                if (fabsf(x - dot_x(i)) <= DOT_STEP * 0.5f) set_accent(i);
            break;
        default:
            if (tap) activate(r);
            break;
    }
}

static void update(const Input* in, float dt) {
    if (picker_update(in, dt)) return;
    for (int r = 0; r < R_COUNT; r++) spring_step(&s_knob[r], dt);
    spring_step(&s_vol, dt);
    spring_step(&s_hl, dt);
    scroller_step(&s_scroll, dt);

    if (s_dirty && g_time - s_dirty_at > 0.8f) {  // save once the user stops fiddling
        config_save_async();
        s_dirty = false;
    }
    const UpdateInfo* up = update_info();  // keep the update row live
    static bool shown_online;
    if (up->state != s_shown_update || (int)(up->progress * 100) != s_shown_pct || shown_online != g_server.online) {
        shown_online = g_server.online;
        build_values();
        build_top();
    }

    if (in->down & (KEY_B | KEY_SELECT)) {
        go_back();
        return;
    }
    if (in->down & (KEY_L | KEY_R)) {  // the group before, or after
        int r = s_focus, d = in->down & KEY_R ? 1 : -1;
        if (d < 0)
            while (r > 0 && s_section_y[r] < 0) r--;  // this group's first, unless already on it
        if (d > 0 || r == s_focus)
            for (r += d; r > 0 && r < R_COUNT && s_section_y[r] < 0;) r += d;
        if (r >= 0 && r < R_COUNT) {
            focus(r);
            scroller_scroll_to(&s_scroll, s_section_y[r] - HEADER_H);
        }
    }
    if (in->down & KEY_START) update_restart();
    if (in->down & KEY_A) {
        if (s_focus == R_ABOUT) scroller_scroll_to(&s_scroll, fmaxf(0.0f, s_content_h - BOT_H));  // shows the last line
        else activate(s_focus);
    }
    const RowDef* d = &ROWS[s_focus];
    int lr = (in->down & KEY_DRIGHT) ? 1 : (in->down & KEY_DLEFT) ? -1 : 0;
    if (lr) {
        if (d->kind == K_SLIDER) set_volume(g_config.sound_volume + lr * 5);
        else if (d->kind == K_ACCENT) set_accent(accent_index() + lr);
        else if (d->kind == K_CHOICE) set_choice(s_focus, lr);
        else if (d->kind == K_SWITCH) set_switch(s_focus, lr > 0);
    }

    int dir = dir_from_input(in);
    if (dir == 0) {
        s_repeat_dir = 0;
    } else if (dir != s_repeat_dir) {
        s_repeat_dir = dir;
        s_repeat_at = g_time + 0.32f;
        focus(s_focus + dir);
    } else if (g_time >= s_repeat_at) {
        s_repeat_at = g_time + 0.085f;
        focus(s_focus + dir);
    }

    // Touch: drag to scroll, drag the volume knob, tap rows and controls.
    bool on_back = in->tx < BACK_X + BACK_W + 4 && in->ty < BACK_Y + BACK_H + 4;
    if (in->touch_began) s_back_down = on_back;
    if (in->touch_ended && s_back_down) {
        s_back_down = false;
        if (on_back) {
            go_back();
            return;
        }
    }
    if (in->touch_began) {
        float cy = in->ty + s_scroll.pos;
        int r = in->ty < HEADER_H ? -1 : row_at(cy);
        s_slider_drag = r == R_VOLUME && in->tx >= SL_X0 - 12;
        s_dragging = !s_slider_drag;
        if (s_slider_drag) {
            if (r != s_focus) focus(r);
            touch_control(r, in->tx, cy, false);
        } else {
            scroller_touch_begin(&s_scroll, in->ty);
        }
    }
    if (in->touching) {
        if (s_slider_drag) touch_control(R_VOLUME, in->tx, 0, false);
        else if (s_dragging && in->moved > 5) scroller_touch_move(&s_scroll, in->ty, dt);
    }
    if (in->touch_ended) {
        if (s_dragging) {
            scroller_touch_end(&s_scroll);
            if (in->moved <= 5) {
                float cy = in->ty + s_scroll.pos;
                int r = in->ty < HEADER_H ? -1 : row_at(cy);
                if (r >= 0) {
                    if (r != s_focus) focus(r);
                    touch_control(r, in->tx, cy, true);
                }
            }
        }
        s_dragging = s_slider_drag = false;
    }
}

// ---- drawing ------------------------------------------------------------------------------

static void draw_slider(float y, float v) {
    float cy = y + ROW_BOX * 0.5f, k = v / 100.0f, kx = SL_X0 + k * (SL_X1 - SL_X0);
    draw_track(SL_X0, cy - 3.5f, SL_X1 - SL_X0, 7, k, g_config.sound_on ? 0xFF1A82E6u : TH_INK_FAINT, true);
    draw_shadow(kx - 8, cy - 6, 16, 16, 0.2f, 0x70000000u);
    draw_circle(kx, cy, 9, 0xFFFFFFFFu);
    draw_rring(kx - 9, cy - 9, 18, 18, 9, 0x30000000u, 0x60000000u);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    float base = -s_scroll.pos;
    for (int r = 0; r < R_COUNT; r++) {
        float y = base + s_row_y[r];
        if (s_section_y[r] >= 0 && base + s_section_y[r] > -20 && base + s_section_y[r] < BOT_H)
            label_draw_light(&s_section[r], CARD_X + 6, base + s_section_y[r] + 6, TH_LIGHT_SOFT);
        if (y + ROW_H < HEADER_H - 8 || y > BOT_H) continue;
        const RowDef* d = &ROWS[r];
        float lit = fmaxf(0.0f, 1.0f - fabsf(s_hl.x - s_row_y[r]) / ROW_H), cy = y + ROW_BOX * 0.5f;
        draw_row(CARD_X, y, CARD_W, ROW_BOX, lit);
        bool off = r == R_VOLUME && !g_config.sound_on;
        label_draw(&s_title[r], CARD_X + 14, cy - s_title[r].h * 0.5f, off ? TH_INK_FAINT : TH_INK);
        float right = CARD_X + CARD_W - 12;
        const Label* v = &s_value[r];
        switch (d->kind) {
            case K_SWITCH: draw_toggle(right - TOGGLE_W, cy - TOGGLE_H * 0.5f, s_knob[r].x); break;
            case K_SLIDER:
                draw_slider(y, s_vol.x);
                label_draw_right(v, right, cy - v->h * 0.5f, TH_INK_VALUE);
                break;
            case K_ACCENT:
                for (int i = 0; i < ACCENT_COUNT; i++) {
                    float cx = dot_x(i);
                    if (i == accent_index()) {
                        draw_circle(cx, cy, DOT_R + 3, TH_INK);
                        draw_circle(cx, cy, DOT_R + 1.5f, 0xFFFFFFFFu);
                    }
                    draw_circle(cx, cy, DOT_R, ACCENTS[i].fill);
                }
                break;
            case K_VALUE:
            case K_CHOICE:
            case K_ACTION:
                draw_icon(ui_ic_chevron_idx, right - 13, cy - 7, 14, TH_INK_SOFT);
                if (!v->valid) break;
                label_draw_right(v, right - 18, cy - v->h * 0.5f, r == R_SERVER && g_server.checked && !g_server.online ? TH_INK_BAD : TH_INK_VALUE);
                if (r == R_ACCOUNT && s_avatar.state == THUMB_READY)
                    draw_image_rounded(thumb_image(&s_avatar), right - 18 - v->w - 30, cy - 12, 24, 24, 12, 1.0f);
                if (r == R_THEME && theme_index() > 0) {
                    draw_circle(right - 18 - v->w - 13, cy, 7, THEMES[theme_index()].bg);
                    draw_circle(right - 18 - v->w - 13, cy, 3.5f, THEMES[theme_index()].fill);
                }
                break;
            case K_INFO: label_draw_right(v, right, cy - v->h * 0.5f, TH_INK_VALUE); break;
        }
    }
    egg_draw_bottom(base);
    draw_scrollbar(BOT_W - 8, HEADER_H + 4, BOT_H - HEADER_H - 12, s_content_h - HEADER_H, s_scroll.pos);

    backdrop_part(false, 0, 0, BOT_W, HEADER_H - 4, 1, 1);
    backdrop_part(false, 0, HEADER_H - 4, BOT_W, 8, 1, 0);
    back_button(s_back_down);
    header_title(&s_header, TH_LIGHT);
    picker_draw_bottom();
}

static void draw_hints_bar(void) {
    if (s_picker >= 0) {
        static const Hint h[] = {{BTN_A, BTN_NONE, "Choose"}, {BTN_DPAD_UD, BTN_NONE, "Move"}, {BTN_B, BTN_NONE, "Cancel"}};
        static const Hint m[] = {{BTN_A, BTN_NONE, "On / off"}, {BTN_DPAD_UD, BTN_NONE, "Move"}, {BTN_B, BTN_NONE, "Done"}};
        hints_draw(pick_multi(s_picker) ? m : h, 3, false);
        return;
    }
    const char* a = NULL;
    switch (ROWS[s_focus].kind) {
        case K_SWITCH: a = switch_value(s_focus) ? "Turn off" : "Turn on"; break;
        case K_CHOICE: a = "Choose"; break;
        case K_VALUE: a = s_focus == R_ACCOUNT ? "Open" : "Change"; break;
        case K_ACTION: a = s_focus == R_SERVER || s_focus == R_AWAY ? "Look again" : s_focus == R_CHECKUPD ? "Check" : s_focus == R_PAIR ? "Pair" : "Clear"; break;
        case K_SLIDER: a = "Louder"; break;
        case K_ACCENT: a = "Next colour"; break;
        default: break;
    }
    Hint h[4];
    int n = 0;
    if (a) h[n++] = (Hint){BTN_A, BTN_NONE, a};
    if (ROWS[s_focus].kind == K_SLIDER || ROWS[s_focus].kind == K_ACCENT || ROWS[s_focus].kind == K_CHOICE)
        h[n++] = (Hint){BTN_DPAD_LR, BTN_NONE, "Adjust"};
    h[n++] = (Hint){BTN_L, BTN_R, "Groups"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Back"};
    hints_draw(h, n, false);
}

static void draw_top(void) {
    backdrop_fill(true);
    if (s_picker >= 0) {
        draw_explained(&s_pick_title, NULL, s_pick_bullet, s_pick_nbullets);
    } else {
        draw_explained(&s_top_title, &s_top_section, s_top_bullet, s_top_nbullets);
        if (player_mini_active()) {  // the small picture has the corner
            draw_hints_bar();
            return;
        }
        draw_rrect(26, 178, TOP_W - 52, 28, 8, 0xFFDCEEF6u);
        label_draw_center(&s_top_foot, TOP_W * 0.5f, 178 + (28 - s_top_foot.h) * 0.5f, update_info()->state == UPD_READY ? TH_INK_GOOD : TH_INK_SOFT);
    }
    draw_hints_bar();
}

const Screen SCREEN_SETTINGS = {enter, leave, update, draw_top, draw_bottom};

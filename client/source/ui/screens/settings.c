// Settings: grouped list on the bottom screen; the top screen explains
// whatever is highlighted, in a few bullet points. Changes apply at once and
// are saved in the background.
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
#include "../scroll.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define THUMB_DIR CACHE_DIR "/thumbs"
#define HEADER_H 40.0f
#define ROW_H 38.0f
#define SECTION_H 26.0f
#define GAP 8.0f
#define CARD_X 8.0f
#define CARD_W (BOT_W - 16.0f)
#define CONTENT_TOP 42.0f

typedef enum { K_SWITCH, K_SLIDER, K_ACCENT, K_CHOICE, K_VALUE, K_ACTION, K_INFO } Kind;
typedef enum {
    R_ACCOUNT, R_SOUND, R_VOLUME, R_ACCENT, R_THEME, R_MOTION, R_QUALITY, R_AUDIO, R_SKIPS, R_SKIPL, R_AUTOPLAY,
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
    [R_ACCOUNT] = {K_VALUE, "YouTube", "YouTube account",
                   {"Your feed, history and Watch Later come from YouTube",
                    "Videos you watch here show up in your YouTube history",
                    "Sign in with a code at google.com/device, no password"}},
    [R_SOUND] = {K_SWITCH, "Sound", "Sound effects", {"Soft clicks and chimes as you move, choose and go back"}},
    [R_VOLUME] = {K_SLIDER, "Sound", "Volume",
                  {"How loud the sound effects are", "The 3DS volume slider still applies on top"}},
    [R_ACCENT] = {K_ACCENT, "Look", "Accent colour", {"The colour of selections, buttons and highlights"}},
    [R_THEME] = {K_CHOICE, "Look", "Theme", {"Recolours everything in palettes that nod to classic games"}},
    [R_MOTION] = {K_SWITCH, "Look", "Reduce motion", {"Calmer animations", "No sliding tabs or stretching lens"}},
    [R_QUALITY] = {K_CHOICE, "Playback", "Quality", {NULL}},
    [R_AUDIO] = {K_CHOICE, "Playback", "Audio language",
                 {"Some videos come with dubbed soundtracks",
                  "Plays this language when a video has it",
                  "Otherwise plays the video's own soundtrack"}},
    [R_SKIPS] = {K_CHOICE, "Playback", "ZL / ZR skip",
                 {"How far ZL and ZR jump back and ahead", "Left and Right on the +Control Pad do the same"}},
    [R_SKIPL] = {K_CHOICE, "Playback", "L / R skip", {"How far L and R jump back and ahead"}},
    [R_AUTOPLAY] = {K_SWITCH, "Playback", "Autoplay",
                    {"When a video ends, the first one in Up next plays", "A countdown shows first: B cancels it"}},
    [R_PLUS] = {K_SWITCH, "Playback", "Playback+",
                {"The video you rest on gets ready, so Play starts at once", "Loads further ahead, so videos rarely stop",
                 "On slow Wi-Fi, steps the quality down instead of pausing", "Skipping back is instant (a little more memory)"}},
    [R_AMBIENT] = {K_SWITCH, "Playback", "Ambient mode",
                   {"A soft, blurred copy of the video glows around it", "and spills onto the bottom screen, like YouTube's ambient mode"}},
    [R_DIM] = {K_CHOICE, "Playback", "Dim bottom screen",
               {"During a video, the bottom screen dims when nothing is pressed",
                "Touch it or press any button to light it up again"}},
    [R_BATTERY] = {K_SWITCH, "Playback", "Battery saver",
                   {"During a video, the bottom screen turns off instead of dimming",
                    "When: the Dim bottom screen time (Never keeps it on)", "Menus run at 30 fps",
                    "Touch the screen or press a button to wake it"}},
    [R_SBMODE] = {K_CHOICE, "SponsorBlock", "When a marked part plays",
                  {"Parts of videos that viewers marked on SponsorBlock", "Skip them, ask first, or only show them",
                   "Private: it never learns which video you watch"}},
    [R_SBCATS] = {K_CHOICE, "SponsorBlock", "Parts to look for",
                  {"Pick which kinds of parts count", "Each shows in its own colour on the seek bar"}},
    [R_SHORTS] = {K_SWITCH, "Library", "Hide Shorts", {"Keeps vertical Shorts out of your feed and search"}},
    [R_HISTORY] = {K_ACTION, "Library", "Clear watch history",
                   {"Forgets what you watched here and where you stopped", "Watch Later and subscriptions stay",
                    "Your YouTube account's own history isn't touched"}},
    [R_SERVER] = {K_ACTION, "Server", "Status", {NULL}},
    [R_AWAY] = {K_ACTION, "Server", "Away from home", {NULL}},
    [R_ADDRESS] = {K_VALUE, "Server", "Address",
                   {"The PC running Popcorn & Play Server", "Change it if the PC's address changes"}},
    [R_PAIR] = {K_ACTION, "Server", "Pair again", {"Connect with a new 6-digit code from the server's dashboard"}},
    [R_AUTOUPD] = {K_SWITCH, "Updates", "Automatic updates",
                   {"Downloads new versions in the background", "You choose when to restart"}},
    [R_CHECKUPD] = {K_ACTION, "Updates", "Check for updates", {"Asks the server for a newer version now"}},
    [R_CACHE] = {K_ACTION, "Storage", "Clear thumbnail cache",
                 {"Frees space on the SD card", "Thumbnails download again when needed"}},
    [R_METER] = {K_SWITCH, "Debug", "Debug mode",
                 {"Frame-rate meter in the corner", "Sends more detail to the server's logs",
                  "Playback numbers: the Debug button in the player"}},
    [R_ABOUT] = {K_INFO, "About", "Popcorn & Play", {NULL}},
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

static void away_text(char* out, size_t cap, bool long_form) {
    (void)long_form;
    const char* k = g_config.remote_kind;
    const char* how = strcmp(k, "tailscale") == 0 ? "Tailscale" : k[0] ? "Cloudflare" : "";
    if (net_using_remote()) snprintf(out, cap, "In use now%s%s", how[0] ? " \xC2\xB7 " : "", how);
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
static float s_card_top[R_COUNT], s_card_bot[R_COUNT];  // per row: its card's extent
static float s_content_h;

static C2D_TextBuf s_buf, s_val_buf, s_top_buf;
static Label s_title[R_COUNT], s_section[R_COUNT], s_value[R_COUNT], s_header, s_back;
static Label s_top_section, s_top_title, s_top_bullet[MAX_BULLETS + 1], s_top_header;
static int s_top_nbullets;
static Spring s_knob[R_COUNT];  // switch knobs, 0 = off, 1 = on
static Spring s_hl, s_vol;
static Scroller s_scroll;
static int s_focus;

// Puddles: a few quiet words at the very bottom, under the last card.
#define EGG_H 92.0f
static float s_egg_y;  // content y of the line
static Label s_egg;
static float s_focus_t = 1.0f;  // top-screen text fade, 0 -> 1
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
        else snprintf(out, cap, "400\xC3\x97" "225 \xC2\xB7 %s%d fps", "", QUALITY[i].fps);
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
            B("Starts at Standard, or High on fast Wi-Fi");
            B("Switches to Data saver if a video keeps stopping");
            B("Picture: 400\xC3\x97" "225 (fills the top screen), up to 30 fps");
        } else if (i == QUALITY_AUDIO) {
            B("Just the sound: the top screen shows the video's picture");
            B("Starts sooner, and keeps going on weak Wi-Fi");
            B("About %d MB an hour, a sixth of Standard", q->mb_hour);
            B("Good for music, podcasts and talks");
        } else {
            B("Picture: 400\xC3\x97" "225 (fills the top screen), up to %d fps", q->fps);
            B("Made from YouTube's %dp version", q->source);
            B("Up to %.1f Mbps, about %d MB an hour", q->mbps, q->mb_hour);
            B("%s", i == QUALITY_LOW    ? "For weak Wi-Fi, hotspots, or away from home"
                    : i == QUALITY_STD  ? "Sharp on the 3DS screen. Needs ordinary home Wi-Fi"
                    : i == QUALITY_HIGH ? "Sharpened, cleanest in fast and dark scenes"
                    : i == QUALITY_ULTRA ? "60 fps when the video has it, sharpened. Strong Wi-Fi"
                                         : "The sharpest it gets, 60 fps when it can. Strong Wi-Fi, a busy PC");
        }
    } else if (r == R_THEME) {
        B("%s", THEMES[i].blurb);
        if (i == 0) B("Uses your accent colour");
    } else if (r == R_AUDIO) {
        if (i == 0) B("Follows the 3DS's language: %s", lang_name(g_console_lang));
        else if (i == 1) B("Always the soundtrack the video was made with");
        else B("%s when a video has a %s soundtrack", LANGS[i].name, LANGS[i].name);
        B("Videos without that language play their own soundtrack");
        B("Applies to every video, from the next one you play");
    } else if (r == R_SKIPS) {
        B("ZL and ZR jump %d seconds back and ahead", SHORT_SKIPS[i]);
        B("So do Left and Right on the +Control Pad");
    } else if (r == R_SKIPL) {
        B("L and R jump %d seconds back and ahead", LONG_SKIPS[i]);
    } else if (r == R_DIM) {
        char t[24];
        dim_name(DIM_SECS[i], t, sizeof t);
        if (i == 0) B("The bottom screen stays bright");
        else B("Dims after %s without a press", t);
    } else if (r == R_SBMODE) {
        static const char* what[] = {"Jumps over the part by itself, with a note saying so",
                                     "Shows a prompt over the video: START skips the part",
                                     "Only shows the parts on the seek bar", "SponsorBlock isn't used"};
        B("%s", what[i]);
    } else if (r == R_SBCATS) {
        static const char* what[SB_CAT_COUNT] = {"Paid promotions and sponsor reads", "Unpaid plugs: merch, Patreon, other channels",
                                                 "\"Like and subscribe\" reminders", "Intro animations and title cards",
                                                 "Credits and end cards", "Recaps of earlier episodes and previews",
                                                 "Talking parts in music videos", "Tangents that aren't the main content"};
        B("%s", what[i]);
        B("A turns it on or off \xC2\xB7 B when done");
    }
#undef B
    return n;
}

static void update_text(char* out, size_t cap) {
    const UpdateInfo* up = update_info();
    switch (up->state) {
        case UPD_CHECKING: snprintf(out, cap, "Checking..."); break;
        case UPD_DOWNLOADING: snprintf(out, cap, "Downloading %d%%", (int)(up->progress * 100)); break;
        case UPD_READY: snprintf(out, cap, "Ready, press A to restart"); break;
        case UPD_CURRENT: snprintf(out, cap, "Up to date"); break;
        case UPD_FAILED: snprintf(out, cap, "%s", up->error); break;
        case UPD_OFF: snprintf(out, cap, "Not for Homebrew Launcher builds"); break;
        default: out[0] = 0; break;
    }
}

static void build_values(void) {
    C2D_TextBufClear(s_val_buf);
    char t[96];
    for (int r = 0; r < R_COUNT; r++) {
        t[0] = 0;
        switch (r) {
            case R_VOLUME: snprintf(t, sizeof t, "%d%%", g_config.sound_volume); break;
            case R_ACCENT: snprintf(t, sizeof t, "%s", ACCENTS[accent_index()].name); break;
            case R_THEME:
            case R_QUALITY:
            case R_AUDIO:
            case R_SKIPS:
            case R_SKIPL:
            case R_DIM: opt_value(r, t, sizeof t); break;
            case R_ACCOUNT: snprintf(t, sizeof t, "%s", s_account); break;
            case R_SERVER:
                if (!g_server.checked) snprintf(t, sizeof t, "Checking...");
                else if (!g_server.online) snprintf(t, sizeof t, "Offline");
                else snprintf(t, sizeof t, "Online \xC2\xB7 v%s%s", g_server.version,
                              update_info()->state == UPD_READY ? " \xC2\xB7 update ready"
                              : update_info()->state == UPD_CURRENT ? " \xC2\xB7 up to date" : "");
                break;
            case R_AWAY: away_text(t, sizeof t, false); break;
            case R_ADDRESS:
                if (net_using_remote()) snprintf(t, sizeof t, "Away: over the internet");
                else snprintf(t, sizeof t, "%s:%d", g_config.host, g_config.port);
                break;
            case R_CHECKUPD: update_text(t, sizeof t); break;
            case R_CACHE:
                if (s_cache_bytes >= 0) snprintf(t, sizeof t, "%.1f MB", (double)s_cache_bytes / (1024.0 * 1024.0));
                break;
            case R_ABOUT: snprintf(t, sizeof t, "%s (%u)", APP_VERSION, g_app_build); break;
            default: break;
        }
        if (r == R_ACCENT) continue;  // shown as swatches, named on the top screen
        float max_w = (r == R_CHECKUPD || r == R_SERVER) ? 170 : 140;
        if (!t[0] || !label_make(&s_value[r], s_val_buf, F_META, t, max_w, 1)) s_value[r].valid = false;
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
        B("Version %s, build %u", APP_VERSION, g_app_build);
        B("Server %s, yt-dlp %s", g_server.version[0] ? g_server.version : "offline",
          g_server.ytdlp[0] ? g_server.ytdlp : "unknown");
        B("Part of the Soft apps for the 3DS");
        B("Sounds by Kenney (kenney.nl), free to use");
    } else if (s_focus == R_AWAY) {
        const char* how = remote_name(g_config.remote_kind);
        if (net_using_remote()) {
            B("In use now: you're away from home, connected through %s", how);
            B("Everything works as it does at home (it may load a little slower)");
        } else if (g_config.remote[0]) {
            B("Ready: Popcorn & Play keeps working when you leave home, through %s", how);
            B("When the home address doesn't answer, it switches by itself");
            B("It needs the PC on, with Popcorn & Play Server running");
            if (g_server.online && strcmp(g_server.remote_state, "error") == 0)
                B("The PC says: %s", g_server.remote_error[0] ? g_server.remote_error : "the tunnel isn't working");
        } else if (g_server.online && strcmp(g_server.remote_state, "starting") == 0) {
            B("Starting on the PC (%s): ready in a moment", how);
        } else if (g_server.online && strcmp(g_server.remote_state, "error") == 0) {
            B("Set up on the PC (%s), but not working right now", how);
            if (g_server.remote_error[0]) B("The PC says: %s", g_server.remote_error);
        } else {
            B("Not set up: Popcorn & Play only works on your home Wi-Fi");
            B("To use it anywhere, open Popcorn & Play Server's dashboard on the PC");
            B("and turn on Remote access (Tailscale or a Cloudflare tunnel)");
        }
    } else if (s_focus == R_SERVER) {
        if (g_server.online) {
            B("Online: Popcorn & Play Server %s", g_server.version);
            B("At %s%s", net_using_remote() ? "its internet address" : g_config.host,
              net_using_remote() ? " (away from home)" : "");
            B("yt-dlp %s, ffmpeg %s", g_server.ytdlp, g_server.ffmpeg);
            if (update_info()->state == UPD_READY) B("An update is installed: press START to restart");
            else if (update_info()->state == UPD_CURRENT) B("This app is up to date");
        } else {
            B("Can't reach the server: %s", g_server.error[0] ? g_server.error : "no answer");
            B("Is the PC on, with Popcorn & Play Server running (icon by the clock)?");
            B("Is this 3DS on the same Wi-Fi as the PC?");
        }
    } else if (d->kind == K_CHOICE) {
        n = opt_bullets(s_focus, opt_current(s_focus), b, MAX_BULLETS);
        if (s_focus == R_THEME || s_focus == R_AUDIO || s_focus == R_SKIPS || s_focus == R_SKIPL || s_focus == R_DIM || s_focus == R_SBMODE ||
            s_focus == R_SBCATS) {
            // The row's own explanation first, then the current option's.
            char mine[MAX_BULLETS + 1][112];
            int m = 0;
            for (int i = 0; i < MAX_BULLETS && d->bullets[i]; i++) snprintf(mine[m++], 112, "%s", d->bullets[i]);
            for (int i = 0; i < n && m <= MAX_BULLETS; i++) snprintf(mine[m++], 112, "%s", b[i]);
            n = m > MAX_BULLETS ? MAX_BULLETS : m;
            memcpy(b, mine, sizeof b);
        }
    } else {
        for (int i = 0; i < MAX_BULLETS && d->bullets[i]; i++) B("%s", d->bullets[i]);
        if (s_focus == R_ACCOUNT) {
            if (s_handle[0]) B("Now: %s (%s)", s_account, s_handle);
            else B("Now: %s", s_account);
        }
        if (s_focus == R_ACCENT) {
            B("Now: %s", ACCENTS[accent_index()].name);
            if (theme_index()) B("A theme is on, so its own colours are used");
        }
    }
#undef B
    if (n > MAX_BULLETS) n = MAX_BULLETS;
    label_make(&s_top_header, s_top_buf, F_LARGE, "Settings", 260, 1);
    label_make(&s_top_section, s_top_buf, F_META, d->section, 260, 1);
    label_make(&s_top_title, s_top_buf, F_TITLE, d->title, 352, 1);
    s_top_nbullets = n;
    for (int i = 0; i < n; i++) label_make(&s_top_bullet[i], s_top_buf, F_BODY, b[i], 340, 1);
}

static void layout(void) {
    float y = CONTENT_TOP;
    const char* section = NULL;
    int card_start = 0;
    for (int r = 0; r <= R_COUNT; r++) {
        bool new_section = r == R_COUNT || !section || strcmp(section, ROWS[r].section) != 0;
        if (new_section && section) {  // close the previous card
            for (int k = card_start; k < r; k++) {
                s_card_top[k] = s_row_y[card_start];
                s_card_bot[k] = y;
            }
            y += GAP;
        }
        if (r == R_COUNT) break;
        s_section_y[r] = -1;
        if (new_section) {
            section = ROWS[r].section;
            s_section_y[r] = y;
            y += SECTION_H;
            card_start = r;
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
    label_make(&s_back, s_buf, F_SMALL, "Back", 80, 1);
    label_make(&s_egg, s_buf, F_SMALL, "for Puddles", 200, 1);
    for (int r = 0; r < R_COUNT; r++) {
        label_make(&s_title[r], s_buf, F_BODY, ROWS[r].title, 180, 1);
        if (s_section_y[r] >= 0) label_make(&s_section[r], s_buf, F_SMALL, ROWS[r].section, 200, 1);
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
        app_toast(msg, ui_ic_check_idx, TH_POSITIVE);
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
    if (*(bool*)arg) app_toast("Watch history cleared", ui_ic_check_idx, TH_POSITIVE);
    else app_toast("Couldn't reach the server", ui_ic_alert_idx, TH_CAUTION);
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
        label_make(&s_pick_label[i], s_pick_buf, F_BODY, t, 160, 1);
        opt_note(s_picker, i, t, sizeof t);
        if (!t[0] || !label_make(&s_pick_note[i], s_pick_buf, F_META, t, 110, 1)) s_pick_note[i].valid = false;
    }
    label_make(&s_pick_title, s_pick_buf, F_TITLE, ROWS[s_picker].title, 352, 1);
    char b[MAX_BULLETS + 1][112];
    s_pick_nbullets = opt_bullets(s_picker, s_pick, b, MAX_BULLETS);
    for (int i = 0; i < s_pick_nbullets; i++) label_make(&s_pick_bullet[i], s_pick_buf, F_BODY, b[i], 340, 1);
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

#define PICK_ROW 28.0f
#define PICK_VISIBLE 7  // rows on screen; longer lists scroll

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

static bool picker_update(const Input* in, float dt) {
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
    else if (in->down & (KEY_DUP | KEY_CPAD_UP)) picker_move(s_pick - 1);
    else if (in->down & (KEY_DDOWN | KEY_CPAD_DOWN)) picker_move(s_pick + 1);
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

static void picker_draw_bottom(void) {
    if (s_picker < 0) return;
    float a = fminf(1.0f, fmaxf(0.0f, s_pick_show.x));
    float old = draw_alpha();
    draw_set_alpha(old * a);
    draw_rect(0, 0, BOT_W, BOT_H, TH_SCRIM);
    int n = pick_count();
    float h = pick_shown() * PICK_ROW + 16, top = (float)pick_top() + (1.0f - a) * 12.0f;
    float first = pick_first();
    draw_glass(16, top, BOT_W - 32, h, TH_RADIUS_LG, GLASS_THICK);
    draw_rrect(22, top + 8 + (s_pick_hl.x - first) * PICK_ROW, BOT_W - 44, PICK_ROW, 9, TH_FILL_SELECTED);
    for (int i = 0; i < n && i < 16; i++) {
        float y = top + 8 + (i - first) * PICK_ROW;
        if (y < top + 2 || y > top + h - PICK_ROW - 2) continue;  // outside the window
        float x = 34;
        if (s_picker == R_THEME && i > 0) {
            draw_circle(x + 6, y + PICK_ROW * 0.5f, 7, THEMES[i].bg);
            draw_circle(x + 6, y + PICK_ROW * 0.5f, 3.5f, THEMES[i].fill);
            x += 20;
        }
        label_draw(&s_pick_label[i], x, y + (PICK_ROW - s_pick_label[i].h) * 0.5f, TH_GLASS_LABEL);
        if (s_pick_note[i].valid)
            label_draw_right(&s_pick_note[i], BOT_W - 58, y + (PICK_ROW - s_pick_note[i].h) * 0.5f,
                             TH_GLASS_LABEL_SECONDARY);
        if (pick_multi(s_picker)) {  // a check box per option
            bool on = (g_config.sb_cats >> i) & 1;
            float bx = BOT_W - 54, by = y + (PICK_ROW - 18) * 0.5f;
            if (on) draw_rrect(bx, by, 18, 18, 5, acc_fill());
            else draw_rring(bx, by, 18, 18, 5, 0x80FFFFFFu, 0x50FFFFFFu);
            if (on) draw_icon(ui_ic_check_idx, bx + 1, by + 1, 16, TH_ON_ACCENT);
        } else if (i == s_pick_was) {
            draw_icon(ui_ic_check_idx, BOT_W - 52, y + (PICK_ROW - 16) * 0.5f, 16, acc());
        }
    }
    draw_set_alpha(old);
}

static void draw_bullets(const Label* l, int n, float x, float y) {
    for (int i = 0; i < n; i++) {
        float ly = y + i * 19;
        draw_circle(x + 3, ly + l[i].h * 0.5f + 1, 2.2f, acc());
        label_draw(&l[i], x + 12, ly, TH_GLASS_LABEL_SECONDARY);
    }
}

static void picker_draw_top(void) {
    if (s_picker < 0) return;
    backdrop_part(true, 0, 80, TOP_W, 136, 1, 1);
    draw_glass(14, 84, TOP_W - 28, 126, TH_RADIUS_LG, GLASS_REGULAR);
    label_draw(&s_pick_title, 28, 94, TH_GLASS_LABEL);
    draw_bullets(s_pick_bullet, s_pick_nbullets, 30, 122);
    if (s_picker == R_THEME) {
        draw_rrect(TOP_W - 110, 96, 40, 12, 6, acc_glass());
        draw_rrect(TOP_W - 64, 99, 30, 6, 3, acc());
    }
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
        update_check();
        app_toast("Checking the server", ui_ic_server_idx, acc());
        return;
    }
    if (r == R_AWAY) {  // check now (the server says what's set up)
        sfx_play(SFX_SELECT);
        app_check_server();
        app_toast("Checking with the PC", ui_ic_server_idx, acc());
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
    s_focus_t = 0.0f;
    build_top();
    // Keep the row (and its section title) visible.
    float top = (s_section_y[r] >= 0 ? s_section_y[r] : s_row_y[r]) - 4;
    float bot = s_row_y[r] + ROW_H + 6;
    if (top < s_scroll.pos + HEADER_H) scroller_scroll_to(&s_scroll, top - HEADER_H);
    else if (bot > s_scroll.pos + BOT_H) scroller_scroll_to(&s_scroll, bot - BOT_H);
}

// ---- geometry of the controls (content coordinates) ----------------------------------------

#define SW_W 36.0f
#define SW_H 22.0f
#define SL_X0 128.0f
#define SL_X1 254.0f
#define DOT_R 6.0f
#define DOT_STEP 17.0f

static float dot_x(int i) { return CARD_X + CARD_W - 14 - DOT_R - (float)(ACCENT_COUNT - 1 - i) * DOT_STEP; }

// ---- Puddles ------------------------------------------------------------------------------

static void egg_draw_bottom(float base) {
    float cy = base + s_egg_y;
    if (cy < -30 || cy > BOT_H + 30) return;
    float x = (BOT_W - (s_egg.w + 14.0f)) * 0.5f, hy = cy;
    u32 c = col_fade(acc(), 0.7f * draw_alpha());
    draw_circle(x + 2.6f, hy - 1.2f, 2.6f, col_fade(acc(), 0.7f));  // a small heart
    draw_circle(x + 7.4f, hy - 1.2f, 2.6f, col_fade(acc(), 0.7f));
    C2D_DrawTriangle(x + 0.1f, hy - 0.4f, c, x + 9.9f, hy - 0.4f, c, x + 5.0f, hy + 5.0f, c, 0.5f);
    label_draw(&s_egg, x + 14.0f, cy - s_egg.h * 0.5f, TH_LABEL_TERTIARY);
}

// ---- screen -------------------------------------------------------------------------------

static void enter(void) {
    if (!s_built) {
        s_buf = C2D_TextBufNew(1024);
        s_val_buf = C2D_TextBufNew(512);
        s_top_buf = C2D_TextBufNew(1024);
        scroller_init(&s_scroll, BOT_H);
        s_built = true;
    }
    layout();
    build_static();
    for (int r = 0; r < R_COUNT; r++) spring_init(&s_knob[r], switch_value(r) ? 1.0f : 0.0f, TH_SPRING_SNAPPY);
    spring_init(&s_vol, (float)g_config.sound_volume, TH_SPRING_FOLLOW);
    s_focus = R_ACCOUNT;
    spring_init(&s_hl, s_row_y[s_focus], TH_SPRING_SNAPPY);
    scroller_set_range(&s_scroll, 0.0f, fmaxf(0.0f, s_content_h - BOT_H));
    s_scroll.pos = 0;
    s_focus_t = 1.0f;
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
    s_focus_t = fminf(1.0f, s_focus_t + dt / TH_DURATION_FAST);

    if (s_dirty && g_time - s_dirty_at > 0.8f) {  // save once the user stops fiddling
        config_save_async();
        s_dirty = false;
    }
    const UpdateInfo* up = update_info();  // keep the update row live
    static bool shown_online;
    if (up->state != s_shown_update || (int)(up->progress * 100) != s_shown_pct || shown_online != g_server.online) {
        shown_online = g_server.online;
        build_values();
    }

    if (in->down & (KEY_B | KEY_SELECT)) {
        sfx_play(SFX_CLOSE);
        app_set_screen(&SCREEN_HOME);
        return;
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
    if (in->touch_began) {
        float cy = in->ty + s_scroll.pos;
        int r = row_at(cy);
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
                int r = row_at(cy);
                if (in->ty < HEADER_H && in->tx > BOT_W - 90) {
                    sfx_play(SFX_CLOSE);
                    app_set_screen(&SCREEN_HOME);
                    return;
                }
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

static void draw_switch(float x, float y, float k) {
    u32 track = col_mix(TH_FILL_1, TH_TOGGLE_ON, k);
    draw_rrect(x, y, SW_W, SW_H, SW_H * 0.5f, track);
    float kx = x + 2 + k * (SW_W - SW_H);
    draw_shadow(kx + 1, y + 3, SW_H - 4, SW_H - 4, 0.2f, 0x66000000u);
    draw_circle(kx + (SW_H - 4) * 0.5f, y + SW_H * 0.5f, (SW_H - 4) * 0.5f, TH_KNOB);
}

static void draw_slider(float y, float v) {
    float cy = y + ROW_H * 0.5f;
    float k = v / 100.0f;
    float kx = SL_X0 + k * (SL_X1 - SL_X0);
    draw_rrect(SL_X0, cy - 2, SL_X1 - SL_X0, 4, 2, TH_FILL_1);
    if (kx > SL_X0 + 1) draw_rrect(SL_X0, cy - 2, kx - SL_X0, 4, 2, g_config.sound_on ? acc_fill() : TH_FILL_2);
    draw_shadow(kx - 6, cy - 5, 12, 12, 0.2f, 0x66000000u);
    draw_circle(kx, cy, 8, TH_KNOB);
}

static void draw_bottom(void) {
    backdrop_fill(false);
    float base = -s_scroll.pos;
    // Cards first, then the highlight, then the rows on top.
    for (int r = 0; r < R_COUNT; r++) {
        if (s_section_y[r] < 0) continue;
        float top = base + s_card_top[r], bot = base + s_card_bot[r];
        if (bot < 0 || top > BOT_H) continue;
        label_draw(&s_section[r], CARD_X + 12, base + s_section_y[r] + 10, TH_LABEL_TERTIARY);
        draw_rrect(CARD_X, top, CARD_W, bot - top, TH_RADIUS_LG, TH_BG_RAISED);
    }
    float hy = base + s_hl.x;
    draw_rrect(CARD_X + 4, hy + 3, CARD_W - 8, ROW_H - 6, 11, TH_FILL_SELECTED);

    for (int r = 0; r < R_COUNT; r++) {
        float y = base + s_row_y[r];
        if (y + ROW_H < 0 || y > BOT_H) continue;
        if (y > base + s_card_top[r] + 1) draw_rect(CARD_X + 14, y, CARD_W - 28, 1, TH_SEPARATOR);
        const RowDef* d = &ROWS[r];
        u32 title_c = d->kind == K_ACTION ? acc() : TH_LABEL;
        if (r == R_VOLUME && !g_config.sound_on) title_c = TH_LABEL_TERTIARY;
        label_draw(&s_title[r], CARD_X + 14, y + (ROW_H - s_title[r].h) * 0.5f, title_c);
        float right = CARD_X + CARD_W - 14;
        switch (d->kind) {
            case K_SWITCH: draw_switch(right - SW_W, y + (ROW_H - SW_H) * 0.5f, s_knob[r].x); break;
            case K_SLIDER:
                draw_slider(y, s_vol.x);
                label_draw_right(&s_value[r], right, y + (ROW_H - s_value[r].h) * 0.5f, TH_LABEL_SECONDARY);
                break;
            case K_ACCENT:
                for (int i = 0; i < ACCENT_COUNT; i++) {
                    float cx = dot_x(i), cy = y + ROW_H * 0.5f;
                    if (i == accent_index()) draw_rring(cx - DOT_R - 3, cy - DOT_R - 3, 2 * DOT_R + 6, 2 * DOT_R + 6, DOT_R + 3, 0xE6FFFFFFu, 0x99FFFFFFu);
                    draw_circle(cx, cy, DOT_R, ACCENTS[i].fill);
                }
                break;
            case K_VALUE:
                label_draw_right(&s_value[r], right - 16, y + (ROW_H - s_value[r].h) * 0.5f, TH_LABEL_SECONDARY);
                if (r == R_ACCOUNT && s_avatar.state == THUMB_READY)
                    draw_image_rounded(thumb_image(&s_avatar), right - 16 - s_value[r].w - 30, y + (ROW_H - 22) * 0.5f, 22,
                                       22, 11, 1.0f);
                draw_icon(ui_ic_chevron_idx, right - 12, y + (ROW_H - 14) * 0.5f, 14, TH_LABEL_TERTIARY);
                break;
            case K_CHOICE: {
                // < value >, with the theme's own colours as a swatch.
                float vx = right - 14 - s_value[r].w;
                float cy = y + (ROW_H - s_value[r].h) * 0.5f;
                draw_icon(ui_ic_chevron_idx, right - 12, y + (ROW_H - 14) * 0.5f, 14, TH_LABEL_TERTIARY);
                label_draw(&s_value[r], vx, cy, TH_LABEL_SECONDARY);
                if (r == R_THEME && theme_index() > 0) {
                    const ThemeDef* t = &THEMES[theme_index()];
                    draw_circle(vx - 12, y + ROW_H * 0.5f, 6, t->bg);
                    draw_rring(vx - 18, y + ROW_H * 0.5f - 6, 12, 12, 6, 0x66FFFFFFu, 0x33FFFFFFu);
                    draw_circle(vx - 12, y + ROW_H * 0.5f, 3, t->fill);
                }
                break;
            }
            case K_ACTION:
            case K_INFO:
                label_draw_right(&s_value[r], right, y + (ROW_H - s_value[r].h) * 0.5f,
                                 r == R_CHECKUPD && update_info()->state == UPD_READY ? TH_POSITIVE : TH_LABEL_SECONDARY);
                break;
        }
    }

    egg_draw_bottom(base);

    // Header with a scroll edge, like Home.
    backdrop_part(false, 0, 0, BOT_W, HEADER_H - 8, 1, 1);
    backdrop_part(false, 0, HEADER_H - 8, BOT_W, 14, 1, 0);
    label_draw(&s_header, 14, 9, TH_LABEL);
    float bw = s_back.w + 16;
    draw_rrect(BOT_W - 14 - bw, 12, bw, 18, 9, TH_FILL_2);
    label_draw(&s_back, BOT_W - 14 - bw + 8, 12 + (18 - s_back.h) * 0.5f, TH_LABEL_SECONDARY);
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
        case K_ACTION: a = (s_focus == R_SERVER || s_focus == R_AWAY) ? "Check again" : "Run"; break;
        case K_SLIDER: a = "Step"; break;
        case K_ACCENT: a = "Next colour"; break;
        default: break;
    }
    Hint h[4];
    int n = 0;
    if (a) h[n++] = (Hint){BTN_A, BTN_NONE, a};
    if (ROWS[s_focus].kind == K_SLIDER || ROWS[s_focus].kind == K_ACCENT || ROWS[s_focus].kind == K_CHOICE)
        h[n++] = (Hint){BTN_DPAD_LR, BTN_NONE, "Adjust"};
    h[n++] = (Hint){BTN_DPAD_UD, BTN_NONE, "Move"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Back"};
    hints_draw(h, n, false);
}

static void draw_top(void) {
    backdrop_fill(true);
    // A soft glow of the accent colour from the top-left corner.
    draw_shadow(-60, -70, 260, 180, 2.5f, col_fade(acc_fill(), 0.35f));
    // The settings bead.
    float bx = 24, by = 22, r = 22;
    draw_shadow(bx, by + 4, 2 * r, 2 * r, 0.5f, 0x80000000u);
    draw_rrect_vgrad(bx, by, 2 * r, 2 * r, r, acc(), acc_fill());
    draw_rring(bx, by, 2 * r, 2 * r, r, 0x80FFFFFFu, 0x14FFFFFFu);
    draw_icon(ui_ic_settings_idx, bx + r - 10, by + r - 10, 20, TH_ON_ACCENT);
    label_draw(&s_top_header, 80, 24, TH_LABEL);
    label_draw(&s_top_section, 81, 48, TH_LABEL_TERTIARY);

    // The highlighted setting, explained. Fades in when the focus moves.
    float t = ease_bezier(TH_EASE_ENTER, s_focus_t);
    float old = draw_alpha();
    draw_set_alpha(old * t);
    float dy = (1.0f - t) * 6.0f;
    draw_glass(14, 84, TOP_W - 28, 126, TH_RADIUS_LG, GLASS_REGULAR);
    label_draw(&s_top_title, 28, 94 + dy, TH_GLASS_LABEL);
    draw_bullets(s_top_bullet, s_top_nbullets, 30, 122 + dy);
    if (s_focus == R_ACCENT || s_focus == R_THEME) {  // live preview of the accent
        draw_rrect(TOP_W - 110, 96 + dy, 40, 12, 6, acc_glass());
        draw_rrect(TOP_W - 64, 99 + dy, 30, 6, 3, acc());
    }
    draw_set_alpha(old);
    picker_draw_top();
    draw_hints_bar();
}

const Screen SCREEN_SETTINGS = {enter, leave, update, draw_top, draw_bottom};

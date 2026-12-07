// Settings saved on the SD card at sdmc:/3ds/popcornplay/config.json.
#pragma once
#include <stdbool.h>

#define APP_DIR "sdmc:/3ds/popcornplay"
#define CACHE_DIR APP_DIR "/cache"

typedef struct {
    char host[64];     // server IP or name, no port
    int port;          // default 8787
    char token[64];    // pairing token from the server
    char remote[136];  // the server's internet address (learned from it at home), or empty
    char beacon[200];  // where the server writes its internet address (a gist), learned at home
    char remote_kind[12];  // ...and how it's reached: "tailscale", "cf_quick", "cf_token", or empty
    bool show_stats;   // frame-time meter on the top screen
    bool sound_on;     // UI sound effects
    int sound_volume;  // 0..100
    bool hide_shorts;  // keep Shorts out of the feed
    int accent;        // index into ACCENTS (ui/accent.h)
    bool auto_update;  // download and install new builds in the background
    int quality;       // QUALITY_* below
    bool stats_nerds;  // stats overlay on the video
    bool battery_saver;  // bottom screen off while a video plays, dimmer, lighter animations
    bool reduce_motion;  // calmer springs, no parallax
    int theme;         // index into THEMES (ui/accent.h); 0 = plain accent colours
    char audio_lang[12];  // soundtrack language: "" = the console's, "orig" = the video's own, else a code ("es")
    int skip_short;    // seconds ZL/ZR and Left/Right on the D-pad jump (5, 10, 15)
    int skip_long;     // seconds L/R jump (15, 30, 60)
    bool skip_sponsors;  // SponsorBlock on (kept for older files: sb_mode != SB_OFF)
    int sb_mode;       // SB_* below: what happens when a marked part plays
    int sb_cats;       // which SponsorBlock categories, a bit each (SB_CAT_* order)
    bool autoplay;     // play the next suggested video when one ends
    int dim_secs;      // the player's bottom screen dims after this long without a press; 0 = never
    bool playback_plus;  // Playback+: more in memory, loads further ahead, starts sooner, instant skips back
    bool ambient;      // Ambient mode: the video's colours glow around it and onto the bottom screen
    bool start_lists;  // after the opening: straight to the lists and their tabs, not the title's buttons
    bool autopilot;    // dev only: scripted input for emulator checks (never saved)
    bool monkey;       // dev only: random presses and taps for minutes, to shake out freezes (never saved)
    bool gallery;      // dev only: just the theme backgrounds, a new one every 2.5 s (never saved)
} Config;

enum { QUALITY_AUTO, QUALITY_LOW, QUALITY_STD, QUALITY_HIGH, QUALITY_ULTRA, QUALITY_AUDIO, QUALITY_ULTRAPLUS, QUALITY_COUNT };
// Choices for dim_secs (Settings and the dashboard offer these).
#define DIM_CHOICES 5
extern const int DIM_SECS[DIM_CHOICES];
enum { SB_OFF, SB_SKIP, SB_ASK, SB_MARK, SB_MODE_COUNT };
// SponsorBlock's categories, in the server's order (server/popcornplay/sponsor.py).
enum { SB_CAT_SPONSOR, SB_CAT_SELFPROMO, SB_CAT_INTERACTION, SB_CAT_INTRO, SB_CAT_OUTRO, SB_CAT_PREVIEW, SB_CAT_MUSIC,
       SB_CAT_FILLER, SB_CAT_COUNT };
// Index of a SponsorBlock category name, or -1.
int sb_category(const char* name);

extern Config g_config;
extern char g_console_lang[8];  // the 3DS's system language as a code ("en"), set by main.c
extern unsigned g_config_rev;   // bumped on every save, so changes can be reported to the server

// The soundtrack language to ask the server for ("" = the video's original).
const char* config_audio_lang(void);
// The settings the server's dashboard can see and change, as JSON object members (no braces).
int config_settings_json(char* out, int cap);
// Apply changes from the dashboard (a cJSON object). Returns true if anything changed.
struct cJSON;
bool config_apply_changes(const struct cJSON* changes);

// Makes the app's folder on the SD card, carrying over the one it had under its earlier name. Call
// before anything reads or writes there.
void config_folder_init(void);
void config_load(void);
// Writes now, on the calling thread (SD writes take tens of ms: not for the UI thread).
bool config_save(void);
// Snapshot now, write on a worker thread. Use this from the UI.
void config_save_async(void);
bool config_has_server(void);
bool config_is_paired(void);
// Parse "192.168.1.20:8787" or "192.168.1.20" into host and port.
bool config_parse_address(const char* text, char* host, int host_cap, int* port);

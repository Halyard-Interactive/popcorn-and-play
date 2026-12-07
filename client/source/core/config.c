#include "config.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cJSON.h"
#include "log.h"
#include "worker.h"

#define CONFIG_PATH APP_DIR "/config.json"

Config g_config = {
    .port = 8787,
    .show_stats = false,
    .sound_on = true,
    .sound_volume = 75,
    .hide_shorts = true,
    .accent = 0,
    .auto_update = true,
    .quality = 0,
    .skip_short = 10,
    .skip_long = 30,
    .skip_sponsors = true,
    .sb_mode = SB_SKIP,
    .sb_cats = (1 << SB_CAT_SPONSOR) | (1 << SB_CAT_SELFPROMO) | (1 << SB_CAT_INTERACTION),
    .autoplay = true,
    .dim_secs = 60,
    .playback_plus = true,
    .ambient = true,
};

const int DIM_SECS[DIM_CHOICES] = {0, 30, 60, 120, 300};

int sb_category(const char* name) {
    static const char* names[SB_CAT_COUNT] = {"sponsor", "selfpromo", "interaction", "intro", "outro", "preview",
                                              "music_offtopic", "filler"};
    for (int i = 0; i < SB_CAT_COUNT; i++)
        if (name && strcmp(name, names[i]) == 0) return i;
    return -1;
}
char g_console_lang[8] = "en";
unsigned g_config_rev;

// The folder the app had on the card as SoftTube: pairing, settings, downloads. A rename, so it
// takes no time however many downloads are in it.
#define OLD_DIR_RAW "/3ds/ctrtube"
#define DIR_RAW "/3ds/popcornplay"

static bool s_from_softtube;

void config_folder_init(void) {
    mkdir("sdmc:/3ds", 0777);
    FS_Archive sd;
    if (R_SUCCEEDED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
        Handle d;
        bool have = R_SUCCEEDED(FSUSER_OpenDirectory(&d, sd, fsMakePath(PATH_ASCII, DIR_RAW)));
        if (have) FSDIR_Close(d);
        bool old = !have && R_SUCCEEDED(FSUSER_OpenDirectory(&d, sd, fsMakePath(PATH_ASCII, OLD_DIR_RAW)));
        if (old) {
            FSDIR_Close(d);
            Result rc = FSUSER_RenameDirectory(sd, fsMakePath(PATH_ASCII, OLD_DIR_RAW), sd, fsMakePath(PATH_ASCII, DIR_RAW));
            s_from_softtube = R_SUCCEEDED(rc);
            log_printf("settings and downloads from SoftTube: %s (0x%08lX)", R_SUCCEEDED(rc) ? "carried over" : "couldn't move them",
                       (unsigned long)rc);
        }
        FSUSER_CloseArchive(sd);
    }
    mkdir(APP_DIR, 0777);
    mkdir(CACHE_DIR, 0777);
}

static int clamp_choice(int v, const int* allowed, int n, int fallback) {
    for (int i = 0; i < n; i++)
        if (allowed[i] == v) return v;
    return fallback;
}

static const int SHORT_SKIPS[] = {5, 10, 15};
static const int LONG_SKIPS[] = {15, 30, 60};

static void copy_json_str(char* dst, size_t cap, const cJSON* root, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsString(v) && v->valuestring) {
        snprintf(dst, cap, "%s", v->valuestring);
    }
}

void config_load(void) {
    FILE* f = fopen(CONFIG_PATH, "rb");
    if (!f) return;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    cJSON* root = cJSON_Parse(buf);
    if (!root) {
        log_printf("config: unreadable, using defaults");
        return;
    }
    copy_json_str(g_config.host, sizeof g_config.host, root, "host");
    copy_json_str(g_config.token, sizeof g_config.token, root, "token");
    copy_json_str(g_config.remote, sizeof g_config.remote, root, "remote");
    copy_json_str(g_config.remote_kind, sizeof g_config.remote_kind, root, "remote_kind");
    copy_json_str(g_config.beacon, sizeof g_config.beacon, root, "beacon");
    const cJSON* port = cJSON_GetObjectItemCaseSensitive(root, "port");
    if (cJSON_IsNumber(port) && port->valueint > 0 && port->valueint < 65536) g_config.port = port->valueint;
    const cJSON* stats = cJSON_GetObjectItemCaseSensitive(root, "show_stats");
    if (cJSON_IsBool(stats)) g_config.show_stats = cJSON_IsTrue(stats);
    const cJSON* v;
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "sound_on"))) g_config.sound_on = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "sound_volume")) && v->valueint >= 0 && v->valueint <= 100)
        g_config.sound_volume = v->valueint;
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "hide_shorts"))) g_config.hide_shorts = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "accent"))) g_config.accent = v->valueint;
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "auto_update"))) g_config.auto_update = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "quality")) && v->valueint >= 0 && v->valueint < QUALITY_COUNT)
        g_config.quality = v->valueint;
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "stats_nerds"))) g_config.stats_nerds = cJSON_IsTrue(v);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "battery_saver"))) g_config.battery_saver = cJSON_IsTrue(v);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "reduce_motion"))) g_config.reduce_motion = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "theme")) && v->valueint >= 0) g_config.theme = v->valueint;
    copy_json_str(g_config.audio_lang, sizeof g_config.audio_lang, root, "audio_lang");
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "skip_short")))
        g_config.skip_short = clamp_choice(v->valueint, SHORT_SKIPS, 3, 10);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "skip_long")))
        g_config.skip_long = clamp_choice(v->valueint, LONG_SKIPS, 3, 30);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "skip_sponsors"))) g_config.skip_sponsors = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "sb_mode")) && v->valueint >= 0 && v->valueint < SB_MODE_COUNT)
        g_config.sb_mode = v->valueint;
    else if (!g_config.skip_sponsors)
        g_config.sb_mode = SB_OFF;  // a file from before the modes
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "sb_cats"))) g_config.sb_cats = v->valueint & 0xFF;
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "autoplay"))) g_config.autoplay = cJSON_IsTrue(v);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "playback_plus"))) g_config.playback_plus = cJSON_IsTrue(v);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "ambient"))) g_config.ambient = cJSON_IsTrue(v);
    if (cJSON_IsBool(v = cJSON_GetObjectItemCaseSensitive(root, "start_lists"))) g_config.start_lists = cJSON_IsTrue(v);
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(root, "dim_secs")))
        g_config.dim_secs = clamp_choice(v->valueint, DIM_SECS, DIM_CHOICES, 60);
    g_config.autopilot = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "autopilot"));
    g_config.monkey = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "monkey"));
    g_config.gallery = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "gallery"));
    cJSON_Delete(root);
    if (s_from_softtube) {  // its highlight and background were picked for another look: start with this one's
        g_config.accent = g_config.theme = 0;
        config_save();
    }
}

static char* serialize(void) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "host", g_config.host);
    cJSON_AddNumberToObject(root, "port", g_config.port);
    cJSON_AddStringToObject(root, "token", g_config.token);
    cJSON_AddStringToObject(root, "remote", g_config.remote);
    cJSON_AddStringToObject(root, "remote_kind", g_config.remote_kind);
    cJSON_AddStringToObject(root, "beacon", g_config.beacon);
    cJSON_AddBoolToObject(root, "show_stats", g_config.show_stats);
    cJSON_AddBoolToObject(root, "sound_on", g_config.sound_on);
    cJSON_AddNumberToObject(root, "sound_volume", g_config.sound_volume);
    cJSON_AddBoolToObject(root, "hide_shorts", g_config.hide_shorts);
    cJSON_AddNumberToObject(root, "accent", g_config.accent);
    cJSON_AddBoolToObject(root, "auto_update", g_config.auto_update);
    cJSON_AddNumberToObject(root, "quality", g_config.quality);
    cJSON_AddBoolToObject(root, "stats_nerds", g_config.stats_nerds);
    cJSON_AddBoolToObject(root, "battery_saver", g_config.battery_saver);
    cJSON_AddBoolToObject(root, "reduce_motion", g_config.reduce_motion);
    cJSON_AddNumberToObject(root, "theme", g_config.theme);
    cJSON_AddStringToObject(root, "audio_lang", g_config.audio_lang);
    cJSON_AddNumberToObject(root, "skip_short", g_config.skip_short);
    cJSON_AddNumberToObject(root, "skip_long", g_config.skip_long);
    g_config.skip_sponsors = g_config.sb_mode != SB_OFF;
    cJSON_AddBoolToObject(root, "skip_sponsors", g_config.skip_sponsors);
    cJSON_AddNumberToObject(root, "sb_mode", g_config.sb_mode);
    cJSON_AddNumberToObject(root, "sb_cats", g_config.sb_cats);
    cJSON_AddBoolToObject(root, "autoplay", g_config.autoplay);
    cJSON_AddNumberToObject(root, "dim_secs", g_config.dim_secs);
    cJSON_AddBoolToObject(root, "playback_plus", g_config.playback_plus);
    cJSON_AddBoolToObject(root, "ambient", g_config.ambient);
    cJSON_AddBoolToObject(root, "start_lists", g_config.start_lists);
    if (g_config.autopilot) cJSON_AddBoolToObject(root, "autopilot", true);  // keep dev runs scripted
    if (g_config.monkey) cJSON_AddBoolToObject(root, "monkey", true);
    char* text = cJSON_Print(root);
    cJSON_Delete(root);
    return text;
}

static bool write_text(const char* text) {
    // Write then rename, so a crash mid-write never leaves a broken file.
    bool ok = false;
    FILE* f = fopen(CONFIG_PATH ".tmp", "wb");
    if (f) {
        size_t n = strlen(text);
        ok = fwrite(text, 1, n, f) == n;
        ok = (fclose(f) == 0) && ok;
        if (ok) {
            remove(CONFIG_PATH);
            ok = rename(CONFIG_PATH ".tmp", CONFIG_PATH) == 0;
        }
    }
    if (!ok) log_printf("config: save failed");
    return ok;
}

bool config_save(void) {
    char* text = serialize();
    if (!text) return false;
    bool ok = write_text(text);
    free(text);
    return ok;
}

static void save_run(void* arg, NetCtx* net) {
    (void)net;
    write_text(arg);
}

static void save_done(void* arg) { free(arg); }

void config_save_async(void) {
    g_config_rev++;
    char* text = serialize();
    if (!text) return;
    if (!job_submit(Q_BULK, save_run, save_done, text)) {
        write_text(text);  // workers not running (start-up): write here
        free(text);
    }
}

bool config_has_server(void) { return g_config.host[0] != 0; }

bool config_is_paired(void) { return g_config.token[0] != 0; }

bool config_parse_address(const char* text, char* host, int host_cap, int* port) {
    while (*text == ' ') text++;
    // Accept a pasted "http://" prefix.
    if (strncmp(text, "http://", 7) == 0) text += 7;
    const char* colon = strrchr(text, ':');
    size_t hlen = colon ? (size_t)(colon - text) : strlen(text);
    while (hlen > 0 && (text[hlen - 1] == ' ' || text[hlen - 1] == '/')) hlen--;
    if (hlen == 0 || hlen >= (size_t)host_cap) return false;
    for (size_t i = 0; i < hlen; i++) {
        char c = text[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
        if (!ok) return false;
    }
    int p = 8787;
    if (colon) {
        char* end;
        long v = strtol(colon + 1, &end, 10);
        while (*end == ' ' || *end == '/') end++;
        if (*end != 0 || v <= 0 || v > 65535) return false;
        p = (int)v;
    }
    memcpy(host, text, hlen);
    host[hlen] = 0;
    *port = p;
    return true;
}

const char* config_audio_lang(void) {
    if (strcmp(g_config.audio_lang, "orig") == 0) return "";
    return g_config.audio_lang[0] ? g_config.audio_lang : g_console_lang;
}

int config_settings_json(char* out, int cap) {
    return snprintf(out, (size_t)cap,
                    "\"quality\":%d,\"audio_lang\":\"%s\",\"accent\":%d,\"theme\":%d,\"sound_on\":%s,"
                    "\"sound_volume\":%d,\"hide_shorts\":%s,\"auto_update\":%s,\"battery_saver\":%s,"
                    "\"reduce_motion\":%s,\"skip_short\":%d,\"skip_long\":%d,\"skip_sponsors\":%s,"
                    "\"show_stats\":%s,\"console_lang\":\"%s\",\"sb_mode\":%d,\"sb_cats\":%d,\"autoplay\":%s,\"dim_secs\":%d,"
                    "\"playback_plus\":%s,\"ambient\":%s,\"start_lists\":%s",
                    g_config.quality, g_config.audio_lang, g_config.accent, g_config.theme,
                    g_config.sound_on ? "true" : "false", g_config.sound_volume, g_config.hide_shorts ? "true" : "false",
                    g_config.auto_update ? "true" : "false", g_config.battery_saver ? "true" : "false",
                    g_config.reduce_motion ? "true" : "false", g_config.skip_short, g_config.skip_long,
                    g_config.sb_mode != SB_OFF ? "true" : "false", g_config.show_stats ? "true" : "false", g_console_lang,
                    g_config.sb_mode, g_config.sb_cats, g_config.autoplay ? "true" : "false", g_config.dim_secs,
                    g_config.playback_plus ? "true" : "false", g_config.ambient ? "true" : "false", g_config.start_lists ? "true" : "false");
}

static bool set_bool(bool* field, const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsBool(v) || *field == cJSON_IsTrue(v)) return false;
    *field = cJSON_IsTrue(v);
    return true;
}

static bool set_int(int* field, const cJSON* o, const char* key, int lo, int hi) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v) || v->valueint < lo || v->valueint > hi || *field == v->valueint) return false;
    *field = v->valueint;
    return true;
}

bool config_apply_changes(const cJSON* c) {
    bool any = false;
    any |= set_int(&g_config.quality, c, "quality", 0, QUALITY_COUNT - 1);
    any |= set_int(&g_config.accent, c, "accent", 0, 31);
    any |= set_int(&g_config.theme, c, "theme", 0, 31);
    any |= set_int(&g_config.sound_volume, c, "sound_volume", 0, 100);
    any |= set_bool(&g_config.sound_on, c, "sound_on");
    any |= set_bool(&g_config.hide_shorts, c, "hide_shorts");
    any |= set_bool(&g_config.auto_update, c, "auto_update");
    any |= set_bool(&g_config.battery_saver, c, "battery_saver");
    any |= set_bool(&g_config.reduce_motion, c, "reduce_motion");
    any |= set_int(&g_config.sb_mode, c, "sb_mode", 0, SB_MODE_COUNT - 1);
    any |= set_int(&g_config.sb_cats, c, "sb_cats", 0, 255);
    any |= set_bool(&g_config.autoplay, c, "autoplay");
    any |= set_bool(&g_config.playback_plus, c, "playback_plus");
    any |= set_bool(&g_config.ambient, c, "ambient");
    any |= set_bool(&g_config.start_lists, c, "start_lists");
    const cJSON* sk = cJSON_GetObjectItemCaseSensitive(c, "skip_sponsors");
    if (cJSON_IsBool(sk) && !cJSON_GetObjectItemCaseSensitive(c, "sb_mode") && cJSON_IsTrue(sk) != (g_config.sb_mode != SB_OFF)) {
        g_config.sb_mode = cJSON_IsTrue(sk) ? SB_SKIP : SB_OFF;  // from an older dashboard
        any = true;
    }
    any |= set_bool(&g_config.show_stats, c, "show_stats");
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(c, "skip_short");
    if (cJSON_IsNumber(v)) {
        int s = clamp_choice(v->valueint, SHORT_SKIPS, 3, g_config.skip_short);
        any |= s != g_config.skip_short;
        g_config.skip_short = s;
    }
    v = cJSON_GetObjectItemCaseSensitive(c, "skip_long");
    if (cJSON_IsNumber(v)) {
        int s = clamp_choice(v->valueint, LONG_SKIPS, 3, g_config.skip_long);
        any |= s != g_config.skip_long;
        g_config.skip_long = s;
    }
    v = cJSON_GetObjectItemCaseSensitive(c, "dim_secs");
    if (cJSON_IsNumber(v)) {
        int s = clamp_choice(v->valueint, DIM_SECS, DIM_CHOICES, g_config.dim_secs);
        any |= s != g_config.dim_secs;
        g_config.dim_secs = s;
    }
    v = cJSON_GetObjectItemCaseSensitive(c, "audio_lang");
    if (cJSON_IsString(v) && v->valuestring && strlen(v->valuestring) < sizeof g_config.audio_lang &&
        strcmp(v->valuestring, g_config.audio_lang) != 0) {
        snprintf(g_config.audio_lang, sizeof g_config.audio_lang, "%s", v->valuestring);
        any = true;
    }
    return any;
}

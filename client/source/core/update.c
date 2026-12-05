#include "update.h"

#include <3ds.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "config.h"
#include "log.h"
#include "net.h"

#define CHECK_PERIOD (30.0f * 60.0f)

static LightLock s_lock;
static UpdateInfo s_shared;  // written by the update thread under s_lock
static UpdateInfo s_ui;      // copy for the UI thread
static Thread s_thread;
static volatile bool s_busy;
static bool s_restart;
static float s_next_check = 3.0f;  // first check shortly after start-up
static char s_note[96];  // for the screen: a game that was updated
static bool s_note_on;
#define GAMES_FILE APP_DIR "/games.json"  // the build of each game SoftTube installed last

static void set_state(UpdateState st, const char* error) {
    LightLock_Lock(&s_lock);
    s_shared.state = st;
    if (error) snprintf(s_shared.error, sizeof s_shared.error, "%s", error);
    LightLock_Unlock(&s_lock);
}

typedef struct {
    Handle cia;
    u64 offset;
    u64 total;
    mbedtls_sha256_context sha;
    bool write_failed;
} Sink;

static bool s_track;  // the download counts as this app's update progress

static bool sink_write(const void* data, size_t len, void* user) {
    Sink* s = user;
    u32 written = 0;
    if (R_FAILED(FSFILE_Write(s->cia, &written, s->offset, data, (u32)len, 0)) || written != len) {
        s->write_failed = true;
        return false;
    }
    mbedtls_sha256_update_ret(&s->sha, data, len);
    s->offset += len;
    if (s_track) {
        LightLock_Lock(&s_lock);
        s_shared.progress = s->total ? (float)s->offset / (float)s->total : 0.0f;
        LightLock_Unlock(&s_lock);
    }
    return true;
}

static bool hex_equal(const unsigned char* digest, const char* hex) {
    static const char* H = "0123456789abcdef";
    if (strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++) {
        if (hex[2 * i] != H[digest[i] >> 4] || hex[2 * i + 1] != H[digest[i] & 15]) return false;
    }
    return true;
}

// Download a .cia from the server straight into the installer, checking its SHA-256 before it's
// committed. NULL on success, else why not (AM must be initialised).
static const char* install_cia(NetCtx* net, const char* path, u64 total, const char* want_sha) {
    Sink sink = {0};
    sink.total = total;
    // The HOME menu uses the installer too: while ours is open, HOME is refused (the system shows its
    // "not now" icon) instead of left waiting.
    aptSetHomeAllowed(false);
    Result rc = AM_StartCiaInstall(MEDIATYPE_SD, &sink.cia);
    if (R_FAILED(rc)) {
        aptSetHomeAllowed(true);
        log_printf("update: AM_StartCiaInstall 0x%08lX", (unsigned long)rc);
        return "Installer refused the update";
    }
    mbedtls_sha256_init(&sink.sha);
    mbedtls_sha256_starts_ret(&sink.sha, 0);
    HttpResp r;
    bool ok = net_get_stream(net, path, sink_write, &sink, &r, 300000);
    unsigned char digest[32];
    mbedtls_sha256_finish_ret(&sink.sha, digest);
    mbedtls_sha256_free(&sink.sha);
    const char* why = NULL;
    if (ok && sink.offset == total && hex_equal(digest, want_sha)) {
        rc = AM_FinishCiaInstall(sink.cia);
        if (R_FAILED(rc)) {
            why = "Install didn't finish";
            log_printf("update: AM_FinishCiaInstall 0x%08lX", (unsigned long)rc);
        }
    } else {
        AM_CancelCIAInstall(sink.cia);
        why = !ok ? (sink.write_failed ? "Couldn't write the update" : net_error_text(&r)) : "Download was damaged, try again";
        log_printf("update: %s failed (ok=%d bytes=%llu/%llu)", path, ok, (unsigned long long)sink.offset,
                   (unsigned long long)total);
    }
    aptSetHomeAllowed(true);
    return why;
}

static void note(const char* msg) {
    LightLock_Lock(&s_lock);
    snprintf(s_note, sizeof s_note, "%s", msg);
    s_note_on = true;
    LightLock_Unlock(&s_lock);
}

bool update_take_note(char* out, size_t cap) {
    bool on = false;
    LightLock_Lock(&s_lock);
    if (s_note_on) {
        snprintf(out, cap, "%s", s_note);
        s_note_on = false;
        on = true;
    }
    LightLock_Unlock(&s_lock);
    return on;
}

// The PC's other games (Deeds & Dice, Sizzle & Fizz): one that's installed here gets the build the PC
// offers when it's newer than the one SoftTube installed last. This works away from home too, through
// the same address as everything else (the games themselves only look on the home Wi-Fi).
static void games_check(NetCtx* net) {
    HttpResp r;
    if (!net_get(net, "/games", &r, 8000)) {
        http_resp_free(&r);
        return;
    }
    cJSON* root = cJSON_ParseWithLength(r.data, r.len);
    http_resp_free(&r);
    if (!root) return;
    cJSON* done = NULL;
    FILE* f = fopen(GAMES_FILE, "rb");
    if (f) {
        char buf[1024];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        done = cJSON_Parse(buf);
    }
    if (!cJSON_IsObject(done)) {
        cJSON_Delete(done);
        done = cJSON_CreateObject();
    }
    bool am = R_SUCCEEDED(amInit());
    const cJSON* g;
    cJSON_ArrayForEach(g, cJSON_GetObjectItemCaseSensitive(root, "games")) {
        const cJSON* key = cJSON_GetObjectItemCaseSensitive(g, "key");
        const cJSON* name = cJSON_GetObjectItemCaseSensitive(g, "name");
        const cJSON* title = cJSON_GetObjectItemCaseSensitive(g, "title");
        const cJSON* build = cJSON_GetObjectItemCaseSensitive(g, "build");
        const cJSON* size = cJSON_GetObjectItemCaseSensitive(g, "size");
        const cJSON* sha = cJSON_GetObjectItemCaseSensitive(g, "sha256");
        const cJSON* url = cJSON_GetObjectItemCaseSensitive(g, "url");
        if (!am || !cJSON_IsString(key) || !cJSON_IsString(title) || !cJSON_IsNumber(build) || !cJSON_IsNumber(size) ||
            !cJSON_IsString(sha) || !cJSON_IsString(url) || strncmp(url->valuestring, "/games/", 7) != 0)
            continue;
        u64 tid = strtoull(title->valuestring, NULL, 16);
        AM_TitleEntry info;
        if ((tid >> 32) != 0x00040000ull || R_FAILED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &tid, &info))) continue;  // not on this 3DS
        const cJSON* last = cJSON_GetObjectItemCaseSensitive(done, key->valuestring);
        if (cJSON_IsNumber(last) && last->valuedouble >= build->valuedouble) continue;
        const char* label = cJSON_IsString(name) ? name->valuestring : key->valuestring;
        log_printf("update: %s build %.0f from the PC", label, build->valuedouble);
        const char* why = install_cia(net, url->valuestring, (u64)size->valuedouble, sha->valuestring);
        char msg[96];
        if (!why) {
            cJSON_DeleteItemFromObjectCaseSensitive(done, key->valuestring);
            cJSON_AddNumberToObject(done, key->valuestring, build->valuedouble);
            char* text = cJSON_PrintUnformatted(done);
            FILE* w = text ? fopen(GAMES_FILE, "wb") : NULL;
            if (w) {
                fputs(text, w);
                fclose(w);
            }
            free(text);
            snprintf(msg, sizeof msg, "%s was updated", label);
        } else {
            snprintf(msg, sizeof msg, "%s couldn't update: %s", label, why);
        }
        note(msg);
    }
    if (am) amExit();
    cJSON_Delete(done);
    cJSON_Delete(root);
}

static void update_thread(void* unused) {
    (void)unused;
    NetCtx* net = net_ctx_new();
    HttpResp r;
    set_state(UPD_CHECKING, NULL);
    if (!net || !net_get(net, "/update", &r, 6000)) {
        set_state(UPD_FAILED, net ? net_error_text(&r) : "Out of memory");
        if (net) http_resp_free(&r);
        goto out;
    }
    cJSON* root = cJSON_ParseWithLength(r.data, r.len);
    http_resp_free(&r);
    const cJSON* build = cJSON_GetObjectItemCaseSensitive(root, "build");
    const cJSON* size = cJSON_GetObjectItemCaseSensitive(root, "size");
    const cJSON* sha = cJSON_GetObjectItemCaseSensitive(root, "sha256");
    const cJSON* ver = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsNumber(build) || !cJSON_IsNumber(size) || !cJSON_IsString(sha)) {
        cJSON_Delete(root);
        set_state(UPD_FAILED, "Bad update info from the server");
        goto out;
    }
    unsigned server_build = (unsigned)build->valuedouble;
    char want_sha[65];
    snprintf(want_sha, sizeof want_sha, "%s", sha->valuestring);
    LightLock_Lock(&s_lock);
    s_shared.build = server_build;
    snprintf(s_shared.version, sizeof s_shared.version, "%s", cJSON_IsString(ver) ? ver->valuestring : "");
    LightLock_Unlock(&s_lock);
    u64 total = (u64)size->valuedouble;
    cJSON_Delete(root);
    if (server_build <= g_app_build) {
        set_state(UPD_CURRENT, NULL);
        goto games;
    }

    log_printf("update: build %u -> %u, %llu KB", g_app_build, server_build, (unsigned long long)(total / 1024));
    if (R_FAILED(amInit())) {
        set_state(UPD_FAILED, "Can't reach the installer (AM)");
        goto games;
    }
    set_state(UPD_DOWNLOADING, NULL);
    s_track = true;
    const char* why = install_cia(net, "/update/cia", total, want_sha);
    s_track = false;
    if (!why) {
        set_state(UPD_READY, NULL);
        log_printf("update: installed build %u", server_build);
    } else {
        set_state(UPD_FAILED, why);
    }
    amExit();
games:
    if (!envIsHomebrew()) games_check(net);
out:
    net_ctx_free(net);
    s_busy = false;
}

void update_init(void) {
    LightLock_Init(&s_lock);
    if (envIsHomebrew()) {
        s_shared.state = s_ui.state = UPD_OFF;  // .3dsx: development build
    }
}

void update_check(void) {
    if (s_busy || s_shared.state == UPD_OFF || s_shared.state == UPD_READY) return;
    if (s_thread) {
        threadJoin(s_thread, 2ULL * 1000 * 1000 * 1000);  // it has finished (s_busy is false): never wait long
        threadFree(s_thread);
        s_thread = NULL;
    }
    s_busy = true;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    // Lowest priority, on core 1 when allowed: never competes with drawing.
    s_thread = threadCreate(update_thread, NULL, 32 * 1024, prio + 4, 1, false);
    if (!s_thread) s_thread = threadCreate(update_thread, NULL, 32 * 1024, prio + 4, -2, false);
    if (!s_thread) s_busy = false;
}

void update_tick(bool server_online, float now) {
    LightLock_Lock(&s_lock);
    s_ui = s_shared;
    LightLock_Unlock(&s_lock);
    if (server_online && g_config.auto_update && now >= s_next_check && !s_busy) {
        s_next_check = now + CHECK_PERIOD;
        update_check();
    }
}

const UpdateInfo* update_info(void) { return &s_ui; }

void update_restart(void) {
    if (s_ui.state != UPD_READY) return;
    aptSetChainloaderToSelf();
    s_restart = true;
}

bool update_restart_requested(void) { return s_restart; }

void update_exit(void) {
    if (s_thread) {
        threadJoin(s_thread, 5ULL * 1000 * 1000 * 1000);
        threadFree(s_thread);
        s_thread = NULL;
    }
}

#include "update.h"

#include <3ds.h>
#include <curl/curl.h>
#include <dirent.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cJSON.h"
#include "config.h"
#include "log.h"
#include "net.h"
#include "offline.h"

#ifndef UPDATE_FROM
#define UPDATE_FROM "https://github.com/Halyard-Interactive/popcorn-and-play/releases"
#endif
#define LATEST UPDATE_FROM "/latest/download/latest.json"

#define CHECK_PERIOD (60.0f * 60.0f)
#define RETRY_PERIOD (3.0f * 60.0f)  // after a look that failed, or a download that stopped part way

static LightLock s_lock;
static UpdateInfo s_shared;  // written by the update thread under s_lock
static UpdateInfo s_ui;      // copy for the UI thread
static Thread s_thread;
static volatile bool s_busy;
static bool s_restart;
static float s_next_check = 6.0f;  // first look once the opening is over

static void set_state(UpdateState st, const char* error) {
    LightLock_Lock(&s_lock);
    s_shared.state = st;
    if (error) snprintf(s_shared.error, sizeof s_shared.error, "%s", error);
    LightLock_Unlock(&s_lock);
}

static volatile bool s_quit;        // the app is closing
static volatile bool s_unfinished;  // a download stopped part way: look again soon

static void show_progress(float p) {
    LightLock_Lock(&s_lock);
    s_shared.progress = p;
    LightLock_Unlock(&s_lock);
}

static bool hex_equal(const unsigned char* digest, const char* hex) {
    static const char* H = "0123456789abcdef";
    if (strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++) {
        if (hex[2 * i] != H[digest[i] >> 4] || hex[2 * i + 1] != H[digest[i] & 15]) return false;
    }
    return true;
}

// An update is first saved on the SD card, then installed from there:
// - The installer only takes big blocks. Over the internet the first bytes come in pieces of 1369, and
//   it refused the one that crossed from the .cia's headers into its contents (0.12.0, every update away
//   from home stopped at 13690 bytes).
// - A download that drops, or stops for the HOME menu, carries on where it was, even another day.
// - HOME only has to be refused for the few seconds of the install.
#define UPDATES_DIR APP_DIR "/updates"
#define BLOCK (128 * 1024)
#define DOWNLOAD_SHARE 0.9f  // of the progress shown; the install is the rest
#define SPACE_MARGIN (16ull << 20)
#define MAX_IDLE 5  // tries in a row that brought nothing

static u64 file_size(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 ? (u64)st.st_size : 0;
}

// Named after its contents: a newer build never carries on an older one's file.
static void saved_name(const char* sha, char* out, size_t cap) { snprintf(out, cap, UPDATES_DIR "/%.16s.cia", sha); }

typedef struct {
    FILE* f;
    u64 done, total;
    bool write_failed, gave_way;
} Save;

static bool save_write(const void* data, size_t len, void* user) {
    Save* s = user;
    if (fwrite(data, 1, len, s->f) != len) {
        s->write_failed = true;
        return false;
    }
    s->done += len;
    show_progress(DOWNLOAD_SHARE * (float)s->done / (float)s->total);
    if (offline_streaming()) s->gave_way = true;  // a video started: it needs the connection more
    return !s->gave_way && !s_quit;
}

static void pause_ms(int ms) {
    for (; ms > 0 && !s_quit; ms -= 100) svcSleepThread(100 * 1000 * 1000);
}

// Bring the whole file to the SD card. NULL on success, else why not.
static const char* download(NetCtx* net, const char* url, u64 total, const char* file) {
    mkdir(UPDATES_DIR, 0777);
    u64 have = file_size(file);
    u64 freeb, all, used;
    offline_storage(&freeb, &all, &used);
    u64 need = (have < total ? total - have : 0) + total + SPACE_MARGIN;  // the file, then the installed copy
    if (freeb < need) {
        log_printf("update: %llu MB free, %llu MB needed", (unsigned long long)(freeb >> 20), (unsigned long long)(need >> 20));
        return "Not enough space on the SD card";
    }
    int idle = 0;
    while (have != total) {
        while (offline_streaming() && !s_quit) pause_ms(500);
        if (s_quit) return "Stopped";
        if (have > total) {
            remove(file);
            have = 0;
        }
        Save s = {.f = fopen(file, have ? "ab" : "wb"), .done = have, .total = total};
        if (!s.f) return "Couldn't write to the SD card";
        setvbuf(s.f, NULL, _IOFBF, 64 * 1024);
        HttpResp r;
        bool ok = net_get_stream_public(net, url, have, save_write, &s, &r, 300000);
        if (fclose(s.f) != 0) s.write_failed = true;
        if (s_quit) return "Stopped";
        if (s.write_failed) return "Couldn't write to the SD card";
        u64 now = file_size(file);
        if (ok && now == total) break;
        log_printf("update: stopped at %llu of %llu (HTTP %ld curl %d)%s", (unsigned long long)now,
                   (unsigned long long)total, r.status, r.curl_code, s.gave_way ? ", a video is playing" : "");
        if (r.status == 416 || r.curl_code == CURLE_RANGE_ERROR) now = total + 1;  // can't carry on: from the start
        if (now > have && now <= total) idle = 0;
        else if (!net_stopped(&r) && !s.gave_way) idle++;
        have = now;
        if (idle >= MAX_IDLE || (r.status >= 400 && r.status < 500 && r.status != 416)) {
            s_unfinished = true;
            return ok ? "The download was damaged" : "Couldn't download it from GitHub";
        }
        pause_ms(1000 + 2000 * idle);
    }
    return NULL;
}

// Install a saved .cia, checking its SHA-256 before it's committed.
static const char* install(const char* file, u64 total, const char* want_sha) {
    u8* buf = malloc(BLOCK);
    if (!buf) return "Out of memory";
    FILE* f = fopen(file, "rb");
    if (!f) {
        free(buf);
        return "Couldn't read the SD card";
    }
    setvbuf(f, NULL, _IONBF, 0);
    while (net_held() && !s_quit) pause_ms(100);  // not while the HOME menu is up
    // The HOME menu uses the installer too: while ours is open, HOME is refused instead of left waiting.
    // It's opened only now, not for the download, which can take minutes.
    aptSetHomeAllowed(false);
    Handle cia = 0;
    const char* why = NULL;
    bool keep = false;  // the file is fine: no need to fetch it again for the next try
    Result rc = amInit();
    bool am = R_SUCCEEDED(rc);
    if (!am) {
        log_printf("update: amInit 0x%08lX", (unsigned long)rc);
        why = "Can't reach the installer (AM)";
        keep = true;
    } else if (R_FAILED(rc = AM_StartCiaInstall(MEDIATYPE_SD, &cia))) {
        log_printf("update: AM_StartCiaInstall 0x%08lX", (unsigned long)rc);
        why = "Installer refused the update";
        keep = true;
    } else {
        mbedtls_sha256_context sha;
        mbedtls_sha256_init(&sha);
        mbedtls_sha256_starts_ret(&sha, 0);
        u64 off = 0;
        while (!why && off < total) {
            size_t want = total - off < BLOCK ? (size_t)(total - off) : BLOCK;
            u32 written = 0;
            if (s_quit) why = "Stopped";
            else if (fread(buf, 1, want, f) != want) why = "Couldn't read the SD card";
            else if (R_FAILED(rc = FSFILE_Write(cia, &written, off, buf, (u32)want, 0)) || written != want) {
                log_printf("update: installer stopped at %llu: 0x%08lX", (unsigned long long)off, (unsigned long)rc);
                why = "Couldn't write the update";
            }
            if (why) break;
            mbedtls_sha256_update_ret(&sha, buf, want);
            off += want;
            show_progress(DOWNLOAD_SHARE + (1.0f - DOWNLOAD_SHARE) * (float)off / (float)total);
        }
        unsigned char digest[32];
        mbedtls_sha256_finish_ret(&sha, digest);
        mbedtls_sha256_free(&sha);
        if (!why && !hex_equal(digest, want_sha)) {
            log_printf("update: the saved file doesn't match, deleted");
            why = "Download was damaged, try again";
        }
        if (why) {
            AM_CancelCIAInstall(cia);
        } else if (R_FAILED(rc = AM_FinishCiaInstall(cia))) {
            log_printf("update: AM_FinishCiaInstall 0x%08lX", (unsigned long)rc);
            why = "Install didn't finish";
            keep = true;
        }
    }
    if (am) amExit();
    aptSetHomeAllowed(true);
    fclose(f);
    free(buf);
    if (!keep && !s_quit) remove(file);  // installed, or no good
    return why;
}

static const char* fetch_and_install(NetCtx* net, const char* url, u64 total, const char* sha) {
    char file[96];
    saved_name(sha, file, sizeof file);
    const char* why = download(net, url, total, file);
    return why ? why : install(file, total, sha);
}

// Delete saved files for anything but the build on offer (an older one, or another app's from 0.12.x).
static void drop_old_files(const char* sha) {
    DIR* d = opendir(UPDATES_DIR);
    if (!d) return;
    char old[8][64];
    int olds = 0;
    struct dirent* e;
    while ((e = readdir(d)) != NULL && olds < 8) {
        bool wanted = e->d_name[0] == '.' || strlen(e->d_name) >= sizeof old[0];
        if (strncmp(e->d_name, sha, 16) == 0) wanted = true;
        if (!wanted) snprintf(old[olds++], sizeof old[0], "%s", e->d_name);
    }
    closedir(d);
    for (int i = 0; i < olds; i++) {
        char path[128];
        snprintf(path, sizeof path, UPDATES_DIR "/%s", old[i]);
        remove(path);
    }
}

// A name from latest.json that goes into an address: letters, digits and ._- only.
static bool plain_name(const char* s) {
    if (!*s || *s == '.' || strlen(s) > 60) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '_' || *s == '-')) return false;
    return true;
}

static void update_thread(void* unused) {
    (void)unused;
    NetCtx* net = net_ctx_new();
    HttpResp r;
    if (net) net_ctx_stop_flag(net, &s_quit);
    set_state(UPD_CHECKING, NULL);
    bool ok = net && net_get_public(net, LATEST, &r, 30000);
    for (int i = 0; net && !ok && i < 8 && net_stopped(&r) && !s_quit; i++) {  // the HOME menu came up: again after it
        http_resp_free(&r);
        while (net_held() && !s_quit) pause_ms(100);
        ok = net_get_public(net, LATEST, &r, 30000);
    }
    if (!ok) {
        log_printf("update: no answer from GitHub (HTTP %ld curl %d)", net ? r.status : 0, net ? r.curl_code : 0);
        set_state(UPD_FAILED, "Couldn't reach GitHub");
        s_unfinished = true;
        if (net) http_resp_free(&r);
        goto out;
    }
    cJSON* root = cJSON_ParseWithLength(r.data, r.len);
    http_resp_free(&r);
    const cJSON* app = cJSON_GetObjectItemCaseSensitive(root, "app");
    const cJSON* build = cJSON_GetObjectItemCaseSensitive(app, "build");
    const cJSON* size = cJSON_GetObjectItemCaseSensitive(app, "size");
    const cJSON* sha = cJSON_GetObjectItemCaseSensitive(app, "sha256");
    const cJSON* file = cJSON_GetObjectItemCaseSensitive(app, "file");
    const cJSON* tag = cJSON_GetObjectItemCaseSensitive(root, "tag");
    const cJSON* ver = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON* notes = cJSON_GetObjectItemCaseSensitive(root, "notes");
    if (!cJSON_IsNumber(build) || !cJSON_IsNumber(size) || size->valuedouble < 1 || !cJSON_IsString(sha) || strlen(sha->valuestring) != 64 ||
        !cJSON_IsString(file) || !plain_name(file->valuestring) || !cJSON_IsString(tag) || !plain_name(tag->valuestring)) {
        cJSON_Delete(root);
        set_state(UPD_FAILED, "GitHub's answer made no sense");
        goto out;
    }
    char want_sha[65], url[256];
    unsigned newest = (unsigned)build->valuedouble;
    u64 total = (u64)size->valuedouble;
    snprintf(want_sha, sizeof want_sha, "%s", sha->valuestring);
    snprintf(url, sizeof url, UPDATE_FROM "/download/%s/%s", tag->valuestring, file->valuestring);
    LightLock_Lock(&s_lock);
    s_shared.build = newest;
    snprintf(s_shared.version, sizeof s_shared.version, "%s", cJSON_IsString(ver) ? ver->valuestring : "");
    snprintf(s_shared.notes, sizeof s_shared.notes, "%s", cJSON_IsString(notes) ? notes->valuestring : "");
    LightLock_Unlock(&s_lock);
    cJSON_Delete(root);
    drop_old_files(want_sha);
    if (newest <= g_app_build) {
        set_state(UPD_CURRENT, NULL);
        goto out;
    }

    log_printf("update: build %u -> %u, %llu KB", g_app_build, newest, (unsigned long long)(total / 1024));
    set_state(UPD_DOWNLOADING, NULL);
    const char* why = fetch_and_install(net, url, total, want_sha);
    if (!why) {
        set_state(UPD_READY, NULL);
        log_printf("update: installed build %u", newest);
    } else {
        set_state(UPD_FAILED, why);
    }
out:
    net_ctx_free(net);
    s_busy = false;
}

void update_init(void) {
    LightLock_Init(&s_lock);
    remove(APP_DIR "/games.json");  // 0.12.x kept the other games' builds here
#ifndef TEST_UPDATES
    if (envIsHomebrew()) s_shared.state = s_ui.state = UPD_OFF;  // .3dsx: development build
#endif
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
    // Lowest priority, and not on core 1: that's the system's, and the HOME menu needs all of it.
    s_thread = threadCreate(update_thread, NULL, 32 * 1024, prio + 4, 2, false);
    if (!s_thread) s_thread = threadCreate(update_thread, NULL, 32 * 1024, prio + 4, -2, false);
    if (!s_thread) s_busy = false;
}

void update_tick(float now) {
    LightLock_Lock(&s_lock);
    s_ui = s_shared;
    LightLock_Unlock(&s_lock);
    if (s_unfinished && !s_busy) {
        s_unfinished = false;
        if (s_next_check > now + RETRY_PERIOD) s_next_check = now + RETRY_PERIOD;
    }
    if (g_config.auto_update && now >= s_next_check && !s_busy) {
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
    s_quit = true;
    if (s_thread) {
        threadJoin(s_thread, 5ULL * 1000 * 1000 * 1000);
        threadFree(s_thread);
        s_thread = NULL;
    }
}

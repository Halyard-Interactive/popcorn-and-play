#include "crumbs.h"

#include <3ds.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "update.h"

#define CRUMBS APP_DIR "/crumbs.log"
#define PREV APP_DIR "/crumbs_prev.log"   // earlier runs' trouble, kept until the server has it
#define HOME_LOG APP_DIR "/home.log"      // the last hand-over to the HOME menu, step by step
#define HOME_LOG_RAW "/3ds/popcornplay/home.log"
#define SENT APP_DIR "/dumps_sent.txt"
#define DUMPS "sdmc:/luma/dumps/arm11"
#define CLEAN "-- clean exit"
#define MAX_LINES 400  // per run: enough for a start-up and a few plays

static FILE* s_file;
static LightLock s_lock;
static LightLock s_flush_lock;  // the watchdog and a clean exit may both write
static int s_lines;
static char* s_prev;
// Lines wait here and reach the card from the watchdog thread (crumbs_flush), so no thread ever
// waits on the SD card while it holds a lock or draws a frame.
static char s_pend[8192];
static size_t s_pend_len;
static FS_Archive s_sd;
static Handle s_home;  // HOME_LOG, open for the whole run
static LightLock s_home_lock;  // the hooks and the watchdog's notes during the HOME menu both write
static u64 s_home_off;

// A lock that might be held by a thread the system has frozen (HOME menu): give up after ~10 ms
// rather than wait forever.
static bool lock_briefly(LightLock* l) {
    for (int i = 0; i < 20; i++) {
        if (LightLock_TryLock(l) == 0) return true;
        svcSleepThread(500 * 1000);
    }
    return false;
}

static char* read_text(const char* path, long keep) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    long start = n > keep ? n - keep : 0;
    fseek(f, start, SEEK_SET);
    char* buf = n > start ? malloc((size_t)(n - start) + 1) : NULL;
    if (buf) {
        size_t got = fread(buf, 1, (size_t)(n - start), f);
        buf[got] = 0;
        if (!got) {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

// Did the last hand-over finish (back in the app, or the app closed)? If not, its lines are news.
// The sound coming back and notes from the HOME menu may follow, so: is any line after the last
// "going to"/"opening" one a return?
static bool home_finished(const char* text) {
    bool back = false;
    for (const char* line = text; line && *line;) {
        const char* end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line) : strlen(line);
        char buf[200];
        if (n >= sizeof buf) n = sizeof buf - 1;
        memcpy(buf, line, n);
        buf[n] = 0;
        if (strstr(buf, "going to") || strstr(buf, "opening the keyboard")) back = false;
        if (strstr(buf, "back in the app") || strstr(buf, "awake again") || strstr(buf, "-- clean exit")) back = true;
        line = end ? end + 1 : NULL;
    }
    return back;
}

static void home_open(void) {
    if (R_FAILED(FSUSER_OpenArchive(&s_sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) return;
    if (R_FAILED(FSUSER_OpenFile(&s_home, s_sd, fsMakePath(PATH_ASCII, HOME_LOG_RAW), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
        s_home = 0;
        return;
    }
    FSFILE_SetSize(s_home, 0);
    s_home_off = 0;
}

void crumbs_init(void) {
    LightLock_Init(&s_lock);
    LightLock_Init(&s_flush_lock);
    LightLock_Init(&s_home_lock);
    // What to tell the server: anything from earlier runs it never got, the last run's breadcrumbs
    // if it didn't end cleanly, and the last HOME hand-over if it never finished.
    char* older = read_text(PREV, 6000);
    char* last = read_text(CRUMBS, 6000);
    if (last && strstr(last, CLEAN)) {
        free(last);
        last = NULL;
    }
    char* home = read_text(HOME_LOG, 4000);
    if (home && home_finished(home)) {
        free(home);
        home = NULL;
    }
    size_t need = (older ? strlen(older) : 0) + (last ? strlen(last) : 0) + (home ? strlen(home) + 32 : 0) + 4;
    if (older || last || home) {
        s_prev = malloc(need);
        if (s_prev) {
            snprintf(s_prev, need, "%s%s%s%s", older ? older : "", last ? last : "",
                     home ? "-- the last HOME hand-over:\n" : "", home ? home : "");
            FILE* p = fopen(PREV, "wb");  // kept until it has been sent (crumbs_forget)
            if (p) {
                fputs(s_prev, p);
                fclose(p);
            }
        }
    }
    free(older);
    free(last);
    free(home);
    home_open();
    s_file = fopen(CRUMBS, "wb");
    crumb("-- start %s build %u", APP_VERSION, g_app_build);
}

void crumbs_home(const char* line) {
    crumb("home: %s", line);
    if (!s_home) return;
    u64 ms = osGetTime();
    char full[200];
    int n = snprintf(full, sizeof full, "%02u:%02u:%02u.%03u %s\n", (unsigned)(ms / 3600000 % 24),
                     (unsigned)(ms / 60000 % 60), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000), line);
    if (n <= 0) return;
    if (n >= (int)sizeof full) n = (int)sizeof full - 1;
    if (!lock_briefly(&s_home_lock)) return;
    u32 written = 0;
    if (R_SUCCEEDED(FSFILE_Write(s_home, &written, s_home_off, full, (u32)n, FS_WRITE_FLUSH))) s_home_off += written;
    LightLock_Unlock(&s_home_lock);
}

void crumb(const char* fmt, ...) {
    if (!s_file || s_lines >= MAX_LINES) return;
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    u64 ms = osGetTime();
    char full[224];
    int n = snprintf(full, sizeof full, "%02u:%02u:%02u.%03u %s\n", (unsigned)(ms / 3600000 % 24),
                     (unsigned)(ms / 60000 % 60), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000), line);
    if (n <= 0) return;
    if (n >= (int)sizeof full) n = (int)sizeof full - 1;
    if (!lock_briefly(&s_lock)) return;  // never wait long: this runs in the system's HOME hooks too
    if (s_pend_len + (size_t)n <= sizeof s_pend) {
        memcpy(s_pend + s_pend_len, full, (size_t)n);
        s_pend_len += (size_t)n;
        s_lines++;
    }
    LightLock_Unlock(&s_lock);
}

void crumbs_flush(void) {
    static char out[sizeof s_pend];
    LightLock_Lock(&s_flush_lock);
    LightLock_Lock(&s_lock);
    size_t n = s_pend_len;
    memcpy(out, s_pend, n);
    s_pend_len = 0;
    FILE* f = s_file;
    LightLock_Unlock(&s_lock);
    if (n && f) {
        fwrite(out, 1, n, f);
        fflush(f);
        fsync(fileno(f));  // on the card now, not in a buffer
    }
    LightLock_Unlock(&s_flush_lock);
}

void crumbs_clean_exit(void) {
    if (s_home) {
        crumbs_home("-- clean exit");
        FSFILE_Close(s_home);
        s_home = 0;
        FSUSER_CloseArchive(s_sd);
    }
    if (!s_file) return;
    s_lines = 0;
    crumb(CLEAN);
    crumbs_flush();
    LightLock_Lock(&s_lock);
    FILE* f = s_file;
    s_file = NULL;
    LightLock_Unlock(&s_lock);
    fclose(f);
}

const char* crumbs_previous(void) { return s_prev; }

void crumbs_forget(void) {
    free(s_prev);
    s_prev = NULL;
    remove(PREV);  // the server has it now
}

static bool was_sent(const char* name) {
    FILE* f = fopen(SENT, "rb");
    if (!f) return false;
    char line[128];
    bool found = false;
    while (!found && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        found = strcmp(line, name) == 0;
    }
    fclose(f);
    return found;
}

bool crumbs_next_dump(char* path, size_t cap) {
    DIR* d = opendir(DUMPS);
    if (!d) return false;
    char best[128] = "";
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        const char* n = e->d_name;
        size_t len = strlen(n);
        if (len < 5 || strcmp(n + len - 4, ".dmp") != 0 || len >= sizeof best) continue;
        // Luma numbers its dumps; the newest sorts last.
        if (strcmp(n, best) > 0 && !was_sent(n)) snprintf(best, sizeof best, "%s", n);
    }
    closedir(d);
    if (!best[0]) return false;
    snprintf(path, cap, DUMPS "/%s", best);
    return true;
}

void crumbs_dump_sent(const char* path) {
    const char* name = strrchr(path, '/');
    name = name ? name + 1 : path;
    FILE* f = fopen(SENT, "ab");
    if (!f) return;
    fprintf(f, "%s\n", name);
    fclose(f);
}

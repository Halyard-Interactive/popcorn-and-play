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

void crumbs_init(void) {
    LightLock_Init(&s_lock);
    LightLock_Init(&s_flush_lock);
    FILE* f = fopen(CRUMBS, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        long start = n > 6000 ? n - 6000 : 0;
        fseek(f, start, SEEK_SET);
        char* buf = malloc((size_t)(n - start) + 1);
        if (buf) {
            size_t got = fread(buf, 1, (size_t)(n - start), f);
            buf[got] = 0;
            // Ended cleanly? Then there is nothing to report.
            if (got > 0 && !strstr(buf, CLEAN)) s_prev = buf;
            else free(buf);
        }
        fclose(f);
    }
    s_file = fopen(CRUMBS, "wb");
    crumb("-- start %s build %u", APP_VERSION, g_app_build);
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
    LightLock_Lock(&s_lock);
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

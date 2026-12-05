#include "log.h"

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define LOG_CAP 8192

static LightLock s_lock;
static char s_buf[LOG_CAP];
static size_t s_len;
static bool s_dropped;

void log_init(void) {
    LightLock_Init(&s_lock);
    s_len = 0;
}

void log_printf(const char* fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    line[n] = 0;
    fputs(line, stdout);
    svcOutputDebugString(line, n);  // shows up in emulator logs (Azahar)

    LightLock_Lock(&s_lock);
    if (s_len + (size_t)n < LOG_CAP) {
        memcpy(s_buf + s_len, line, (size_t)n);
        s_len += (size_t)n;
    } else {
        s_dropped = true;
    }
    LightLock_Unlock(&s_lock);
}

size_t log_drain(char* out, size_t cap) {
    if (!cap) return 0;
    LightLock_Lock(&s_lock);
    size_t n = 0;
    if (s_dropped && cap > 32) {
        n = (size_t)snprintf(out, cap, "(log lines dropped)\n");
        s_dropped = false;
    }
    size_t take = s_len < cap - 1 - n ? s_len : cap - 1 - n;
    memcpy(out + n, s_buf, take);
    memmove(s_buf, s_buf + take, s_len - take);
    s_len -= take;
    LightLock_Unlock(&s_lock);
    n += take;
    out[n] = 0;
    return n;
}

// Logging: lines go to stdout (shown by `3dslink -s` on the laptop) and into a
// buffer that is posted to the server's /debug/log with the periodic stats.
#pragma once
#include <stddef.h>

void log_init(void);
void log_printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Move buffered lines into `out` (NUL-terminated). Returns bytes copied.
size_t log_drain(char* out, size_t cap);

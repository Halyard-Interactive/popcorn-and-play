// Word wrap with an ellipsis on the last line. Pure C, unit-tested on the laptop.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Advance width of one code point in pixels.
typedef float (*GlyphWidthFn)(void* ctx, uint32_t cp);

// Decode one UTF-8 code point from s; returns bytes used (>= 1), 0 at the end.
// Invalid bytes decode as U+FFFD and consume one byte.
int utf8_next(const char* s, uint32_t* cp);

// Breaks `in` into at most `max_lines` lines no wider than `max_w`, separated
// by '\n' in `out`. Breaks at spaces when it can, inside words when it must
// (long words, scripts without spaces). If text is left over, the last line
// ends with U+2026. Returns the number of lines written (0 for empty input).
int textfit(const char* in, char* out, size_t out_cap, float max_w, int max_lines, GlyphWidthFn width, void* ctx);

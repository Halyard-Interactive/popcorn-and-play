#include "textfit.h"

#include <string.h>

#define ELLIPSIS 0x2026u
#define MAX_CPS 1600

int utf8_next(const char* s, uint32_t* cp) {
    const unsigned char* p = (const unsigned char*)s;
    if (p[0] == 0) return 0;
    if (p[0] < 0x80) {
        *cp = p[0];
        return 1;
    }
    int n = 0;
    uint32_t c = 0;
    if ((p[0] & 0xE0) == 0xC0) { n = 2; c = p[0] & 0x1F; }
    else if ((p[0] & 0xF0) == 0xE0) { n = 3; c = p[0] & 0x0F; }
    else if ((p[0] & 0xF8) == 0xF0) { n = 4; c = p[0] & 0x07; }
    else { *cp = 0xFFFD; return 1; }
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        c = (c << 6) | (p[i] & 0x3F);
    }
    *cp = c;
    return n;
}

static size_t utf8_put(char* out, size_t cap, size_t at, uint32_t cp) {
    char buf[4];
    size_t n;
    if (cp < 0x80) { buf[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { buf[0] = (char)(0xC0 | (cp >> 6)); buf[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12)); buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18)); buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    if (at + n + 1 > cap) return at;  // no room: drop it
    memcpy(out + at, buf, n);
    return at + n;
}

static int is_space(uint32_t cp) { return cp == ' ' || cp == '\t' || cp == 0x3000; }

int textfit(const char* in, char* out, size_t out_cap, float max_w, int max_lines, GlyphWidthFn width, void* ctx) {
    static uint32_t cps[MAX_CPS];  // static: long descriptions shouldn't eat the UI thread's stack
    static float ws[MAX_CPS];
    int n = 0;
    if (out_cap) out[0] = 0;
    if (!in || !out_cap || max_lines < 1) return 0;

    // Decode: tabs become spaces, runs of spaces collapse, line breaks stay (at most one empty
    // line in a row), and spaces before a line break go.
    for (const char* p = in; *p && n < MAX_CPS;) {
        uint32_t cp;
        p += utf8_next(p, &cp);
        if (cp == '\r') continue;
        if (cp == '\t') cp = ' ';
        if (cp == '\n') {
            while (n > 0 && is_space(cps[n - 1])) n--;
            if (n == 0 || (n >= 2 && cps[n - 1] == '\n' && cps[n - 2] == '\n')) continue;
            cps[n] = cp;
            ws[n] = 0.0f;
            n++;
            continue;
        }
        if (is_space(cp) && (n == 0 || is_space(cps[n - 1]) || cps[n - 1] == '\n')) continue;
        cps[n] = cp;
        ws[n] = width(ctx, cp);
        n++;
    }
    while (n > 0 && (is_space(cps[n - 1]) || cps[n - 1] == '\n')) n--;
    if (n == 0) return 0;

    size_t at = 0;
    int lines = 0;
    int i = 0;
    float ell_w = width(ctx, ELLIPSIS);
    while (i < n && lines < max_lines) {
        while (i < n && is_space(cps[i])) i++;  // no leading spaces on a line
        if (i >= n) break;
        int start = i, brk = -1;
        float w = 0.0f;
        int end = start;
        int hard = 0;  // the line ends at a line break in the text
        while (end < n) {
            if (cps[end] == '\n') {
                hard = 1;
                break;
            }
            if (w + ws[end] > max_w && end > start) break;
            if (is_space(cps[end])) brk = end;
            w += ws[end];
            end++;
        }
        // A line that fills up exactly at a space breaks there.
        if (end < n && is_space(cps[end])) brk = end;
        int last_line = (lines == max_lines - 1);
        int line_end;  // exclusive
        int next;
        if (hard) {
            line_end = end;
            next = end + 1;
        } else if (end >= n) {
            line_end = n;
            next = n;
        } else if (brk > start) {
            line_end = brk;
            next = brk + 1;
        } else {
            line_end = end;  // hard break inside a word
            next = end;
        }
        if (last_line && next < n) {
            // Text left over: fit as much as possible plus an ellipsis.
            float lw = 0.0f;
            int e = start;
            while (e < n && cps[e] != '\n' && lw + ws[e] + ell_w <= max_w) lw += ws[e++];
            while (e > start && is_space(cps[e - 1])) e--;
            if (lines > 0) at = utf8_put(out, out_cap, at, '\n');
            for (int k = start; k < e; k++) at = utf8_put(out, out_cap, at, cps[k]);
            at = utf8_put(out, out_cap, at, ELLIPSIS);
            lines++;
            break;
        }
        while (line_end > start && is_space(cps[line_end - 1])) line_end--;
        if (lines > 0) at = utf8_put(out, out_cap, at, '\n');
        for (int k = start; k < line_end; k++) at = utf8_put(out, out_cap, at, cps[k]);
        lines++;
        i = next;
    }
    out[at] = 0;
    return lines;
}

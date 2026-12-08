// Host-side unit tests for the 3DS client's pure-C modules.
// Build and run: python tools/host_test.py
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/awards.h"
#include "core/cts.h"
#include "core/dns.h"
#include "core/feed.h"
#include "player/steps.h"
#include "player/sync.h"
#include "ui/nav.h"
#include "ui/anim.h"
#include "ui/scroll.h"
#include "ui/textfit.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        checks++;                                                         \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                 \
    } while (0)
#define CHECK_STR(a, b)                                                                 \
    do {                                                                                \
        checks++;                                                                       \
        if (strcmp((a), (b)) != 0) {                                                    \
            failures++;                                                                 \
            printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b));     \
        }                                                                               \
    } while (0)

// ---- springs ---------------------------------------------------------------

static void test_spring_converges(void) {
    Spring s;
    spring_init(&s, 0.0f, 0.34f, 0.82f);  // snappy
    spring_to(&s, 100.0f);
    float peak = 0.0f;
    for (int i = 0; i < 120; i++) {  // 2 s at 60 fps
        spring_step(&s, 1.0f / 60.0f);
        if (s.x > peak) peak = s.x;
    }
    CHECK(fabsf(s.x - 100.0f) < 0.5f);
    CHECK(spring_settled(&s, 0.5f));
    CHECK(peak > 100.0f && peak < 110.0f);  // underdamped: small overshoot
}

static void test_spring_critical_no_overshoot(void) {
    Spring s;
    spring_init(&s, 0.0f, 0.46f, 1.0f);  // smooth
    spring_to(&s, 1.0f);
    float peak = 0.0f;
    for (int i = 0; i < 180; i++) {
        spring_step(&s, 1.0f / 60.0f);
        if (s.x > peak) peak = s.x;
    }
    CHECK(peak <= 1.0005f);
    CHECK(fabsf(s.x - 1.0f) < 1e-3f);
}

static void test_spring_frame_rate_independent(void) {
    Spring a, b;
    spring_init(&a, 0.0f, 0.38f, 0.76f);
    spring_init(&b, 0.0f, 0.38f, 0.76f);
    spring_to(&a, 50.0f);
    spring_to(&b, 50.0f);
    for (int i = 0; i < 30; i++) spring_step(&a, 1.0f / 60.0f);
    for (int i = 0; i < 15; i++) spring_step(&b, 1.0f / 30.0f);
    CHECK(fabsf(a.x - b.x) < 0.2f);  // a dropped frame doesn't change the path
}

static void test_spring_keeps_velocity_on_retarget(void) {
    Spring s;
    spring_init(&s, 0.0f, 0.38f, 0.76f);
    spring_to(&s, 100.0f);
    for (int i = 0; i < 6; i++) spring_step(&s, 1.0f / 60.0f);
    float v = s.v;
    spring_to(&s, -100.0f);
    CHECK(s.v == v);  // no velocity reset: motion is continuous
}

static void test_bezier(void) {
    CHECK(ease_bezier(0.2f, 0.0f, 0.0f, 1.0f, 0.0f) == 0.0f);
    CHECK(ease_bezier(0.2f, 0.0f, 0.0f, 1.0f, 1.0f) == 1.0f);
    CHECK(fabsf(ease_bezier(0.0f, 0.0f, 1.0f, 1.0f, 0.37f) - 0.37f) < 1e-3f);  // linear
    float mid = ease_bezier(0.2f, 0.0f, 0.0f, 1.0f, 0.5f);                      // ease-standard
    CHECK(mid > 0.75f && mid < 0.95f);  // decelerating curve is well past half at t=0.5
    float prev = 0.0f;
    int monotonic = 1;
    for (int i = 1; i <= 100; i++) {
        float y = ease_bezier(0.2f, 0.0f, 0.0f, 1.0f, i / 100.0f);
        if (y < prev - 1e-4f) monotonic = 0;
        prev = y;
    }
    CHECK(monotonic);
}

// ---- scrolling ---------------------------------------------------------------

static void test_scroll_fling_decelerates_and_stops(void) {
    Scroller s;
    scroller_init(&s, 240.0f);
    scroller_set_range(&s, 0.0f, 2000.0f);
    scroller_touch_begin(&s, 200.0f);
    for (int i = 0; i < 5; i++) scroller_touch_move(&s, 200.0f - 20.0f * (i + 1), 1.0f / 60.0f);
    scroller_touch_end(&s);
    CHECK(s.mode == SCROLL_FLING);
    float p0 = s.pos;
    for (int i = 0; i < 600 && s.mode != SCROLL_IDLE; i++) scroller_step(&s, 1.0f / 60.0f);
    CHECK(s.mode == SCROLL_IDLE);
    CHECK(s.pos > p0 + 100.0f && s.pos <= 2000.0f);
}

static void test_scroll_rubber_band_and_return(void) {
    Scroller s;
    scroller_init(&s, 240.0f);
    scroller_set_range(&s, 0.0f, 500.0f);
    scroller_touch_begin(&s, 50.0f);
    scroller_touch_move(&s, 250.0f, 1.0f / 60.0f);  // pull down 200 px past the top
    CHECK(s.pos < 0.0f && s.pos > -200.0f);         // resisted
    CHECK(scroller_overscroll_top(&s) > 0.0f);
    scroller_touch_end(&s);
    CHECK(s.mode == SCROLL_SPRING);
    for (int i = 0; i < 180; i++) scroller_step(&s, 1.0f / 60.0f);
    CHECK(s.mode == SCROLL_IDLE && fabsf(s.pos) < 0.5f);
}

static void test_scroll_to_clamps(void) {
    Scroller s;
    scroller_init(&s, 240.0f);
    scroller_set_range(&s, 0.0f, 300.0f);
    scroller_scroll_to(&s, 1000.0f);
    for (int i = 0; i < 120; i++) scroller_step(&s, 1.0f / 60.0f);
    CHECK(fabsf(s.pos - 300.0f) < 0.5f);
}

static void test_scroll_regrab_mid_bounce_is_continuous(void) {
    Scroller s;
    scroller_init(&s, 240.0f);
    scroller_set_range(&s, 0.0f, 500.0f);
    scroller_touch_begin(&s, 0.0f);
    scroller_touch_move(&s, 150.0f, 1.0f / 60.0f);
    scroller_touch_end(&s);
    scroller_step(&s, 1.0f / 60.0f);
    float before = s.pos;
    scroller_touch_begin(&s, 100.0f);
    scroller_touch_move(&s, 100.0f, 1.0f / 60.0f);  // finger hasn't moved
    CHECK(fabsf(s.pos - before) < 0.5f);             // no jump when grabbed
}

// ---- text fitting --------------------------------------------------------------

static float w_fixed(void* ctx, uint32_t cp) {
    (void)ctx;
    return cp == 0x2026u ? 6.0f : 6.0f;  // monospace 6 px, ellipsis too
}

static void test_textfit_wraps_on_spaces(void) {
    char out[256];
    int n = textfit("hello world again", out, sizeof out, 66.0f, 3, w_fixed, NULL);  // 11 chars per line
    CHECK(n == 2);
    CHECK_STR(out, "hello world\nagain");
}

static void test_textfit_ellipsis(void) {
    char out[256];
    int n = textfit("one two three four five six", out, sizeof out, 42.0f, 2, w_fixed, NULL);  // 7 chars
    CHECK(n == 2);
    // Last line: "three" fits with the ellipsis; trailing space trimmed.
    CHECK_STR(out, "one two\nthree\xE2\x80\xA6");
}

static void test_textfit_hard_break_long_word(void) {
    char out[256];
    int n = textfit("abcdefghijkl", out, sizeof out, 30.0f, 3, w_fixed, NULL);  // 5 chars
    CHECK(n == 3);
    CHECK_STR(out, "abcde\nfghij\nkl");
}

static void test_textfit_single_line_truncation(void) {
    char out[256];
    int n = textfit("A long video title", out, sizeof out, 48.0f, 1, w_fixed, NULL);  // 8 chars
    CHECK(n == 1);
    CHECK_STR(out, "A long\xE2\x80\xA6");
}

static void test_textfit_utf8_and_whitespace(void) {
    char out[256];
    // Line breaks stay (descriptions), runs of empty lines become one, spaces around them go.
    int n = textfit("  caf\xC3\xA9 \n\n\n  ol\xC3\xA9  ", out, sizeof out, 200.0f, 3, w_fixed, NULL);
    CHECK(n == 3);
    CHECK_STR(out, "caf\xC3\xA9\n\nol\xC3\xA9");
    n = textfit("caf\xC3\xA9\nol\xC3\xA9", out, sizeof out, 200.0f, 1, w_fixed, NULL);  // no room for the rest
    CHECK(n == 1);
    CHECK_STR(out, "caf\xC3\xA9\xE2\x80\xA6");
    CHECK(textfit("a  b\tc", out, sizeof out, 200.0f, 1, w_fixed, NULL) == 1);
    CHECK_STR(out, "a b c");
    CHECK(textfit("", out, sizeof out, 100.0f, 2, w_fixed, NULL) == 0);
    CHECK(textfit("   ", out, sizeof out, 100.0f, 2, w_fixed, NULL) == 0);
}

static void test_textfit_cjk_breaks_anywhere(void) {
    char out[256];
    // 6 CJK chars, 3 per line
    int n = textfit("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE6\x96\x87\xE5\xAD\x97\xE5\x88\x97", out, sizeof out, 18.0f, 2, w_fixed, NULL);
    CHECK(n == 2);
    CHECK_STR(out, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\n\xE6\x96\x87\xE5\xAD\x97\xE5\x88\x97");
}

static void test_textfit_tiny_buffer_is_safe(void) {
    char out[6];
    textfit("hello world", out, sizeof out, 1000.0f, 1, w_fixed, NULL);
    CHECK(strlen(out) < sizeof out);
}

// ---- feed --------------------------------------------------------------------

static void test_feed_parse(void) {
    const char* json =
        "{\"demo\":true,\"items\":[{\"id\":\"aaaaaaaaaaa\",\"title\":\"T\\u00e9st\",\"channel\":\"Chan\","
        "\"channel_id\":\"UCx\",\"published\":1796310001,\"views\":1234,\"duration\":0},"
        "{\"title\":\"no id, skipped\"}],\"next\":1}";
    FeedPage p;
    CHECK(feed_parse(json, strlen(json), &p));
    CHECK(p.count == 1);
    CHECK(p.demo);
    CHECK(p.next_page == 1);
    CHECK_STR(p.items[0].id, "aaaaaaaaaaa");
    CHECK_STR(p.items[0].title, "T\xC3\xA9st");
    CHECK(p.items[0].published == 1796310001);
    CHECK(p.items[0].views == 1234);
    feed_page_free(&p);

    const char* last = "{\"items\":[],\"next\":null}";
    CHECK(feed_parse(last, strlen(last), &p));
    CHECK(p.count == 0 && p.next_page == -1 && !p.demo);
    feed_page_free(&p);

    CHECK(!feed_parse("{bad", 4, &p));
    CHECK(!feed_parse("{\"x\":1}", 7, &p));
}

static void test_feed_long_title_truncates_on_utf8_boundary(void) {
    char json[1024] = "{\"items\":[{\"id\":\"aaaaaaaaaaa\",\"title\":\"";
    for (int i = 0; i < 150; i++) strcat(json, "\xC3\xA9");  // 300 bytes of é
    strcat(json, "\"}]}");
    FeedPage p;
    CHECK(feed_parse(json, strlen(json), &p));
    size_t n = strlen(p.items[0].title);
    CHECK(n < sizeof p.items[0].title);
    CHECK(n % 2 == 0);  // never cut a 2-byte character in half
    feed_page_free(&p);
}

static void test_formats(void) {
    char b[64];
    int64_t now = 1796310001;
    format_age(now, now - 30, b, sizeof b);
    CHECK_STR(b, "Just now");
    format_age(now, now - 3600, b, sizeof b);
    CHECK_STR(b, "1 hour ago");
    format_age(now, now - 3 * 86400, b, sizeof b);
    CHECK_STR(b, "3 days ago");
    format_age(now, now - 400 * 86400, b, sizeof b);
    CHECK_STR(b, "1 year ago");
    format_age(now, 0, b, sizeof b);
    CHECK_STR(b, "");
    format_views(1, b, sizeof b);
    CHECK_STR(b, "1 view");
    format_views(999, b, sizeof b);
    CHECK_STR(b, "999 views");
    format_views(1000, b, sizeof b);
    CHECK_STR(b, "1K views");
    format_views(1234, b, sizeof b);
    CHECK_STR(b, "1.2K views");
    format_views(56789, b, sizeof b);
    CHECK_STR(b, "56K views");
    format_views(1234567, b, sizeof b);
    CHECK_STR(b, "1.2M views");
    format_views(2000000, b, sizeof b);
    CHECK_STR(b, "2M views");
    format_duration(0, b, sizeof b);
    CHECK_STR(b, "");
    format_duration(65, b, sizeof b);
    CHECK_STR(b, "1:05");
    format_duration(3723, b, sizeof b);
    CHECK_STR(b, "1:02:03");
}

// ---- segments and sync -------------------------------------------------------

static size_t put16(unsigned char* b, size_t o, unsigned v) { b[o] = v & 255; b[o + 1] = (v >> 8) & 255; return o + 2; }
static size_t put32(unsigned char* b, size_t o, unsigned v) { o = put16(b, o, v & 0xFFFF); return put16(b, o, v >> 16); }

// A CTS1 segment with two video frames (2 and 1 NALs) and two MP3 frames, built by hand.
static size_t make_segment(unsigned char* b) {
    memset(b, 0, 512);
    memcpy(b, "CTS1", 4);
    put16(b, 4, 1); put16(b, 6, 64); put32(b, 8, 7); put32(b, 12, 2); put32(b, 16, 3); put32(b, 20, 28000);
    put16(b, 24, 512); put16(b, 26, 256); put16(b, 28, 400); put16(b, 30, 224); put16(b, 32, 25); put16(b, 34, 1);
    put32(b, 36, 2); put32(b, 40, 2); put32(b, 44, 32000); put16(b, 48, 2);
    size_t o = 64;
    put32(b, 52, 64);
    // frame 1: pts 28000, key, NALs of 5 and 3 bytes
    o = put32(b, o, 8 + 4 + 5 + 4 + 3); o = put32(b, o, 28000); o = put16(b, o, 2); o = put16(b, o, 1);
    o = put32(b, o, 5); memcpy(b + o, "\0\0\1\x67\x42", 5); o += 5;
    o = put32(b, o, 3); memcpy(b + o, "\0\0\1", 3); o += 3;
    while (o % 4) o++;
    // frame 2: pts 28040, not key, one NAL of 4 bytes
    o = put32(b, o, 8 + 4 + 4); o = put32(b, o, 28040); o = put16(b, o, 1); o = put16(b, o, 0);
    o = put32(b, o, 4); memcpy(b + o, "\0\0\1\x41", 4); o += 4;
    while (o % 4) o++;
    put32(b, 56, (unsigned)o);
    o = put16(b, o, 3); o = put16(b, o, 0); o = put32(b, o, (unsigned)-35); memcpy(b + o, "abc", 3); o += 3;
    while (o % 4) o++;
    o = put16(b, o, 2); o = put16(b, o, 0); o = put32(b, o, 1); memcpy(b + o, "de", 2); o += 2;
    return o;
}

static void test_cts_parse(void) {
    unsigned char b[512];
    size_t n = make_segment(b);
    CtsSegment s;
    CHECK(cts_parse(b, n, &s));
    CHECK(s.segment == 7 && s.epoch == 2 && (s.flags & CTS_LAST) && (s.flags & CTS_KEYSTART));
    CHECK(s.start_ms == 28000 && s.vis_w == 400 && s.vis_h == 224 && s.fps_num == 25 && s.audio_rate == 32000);
    CtsCursor c;
    CtsVideoFrame f;
    cts_cursor_video(&s, &c);
    CHECK(cts_next_video(&s, &c, &f));
    CHECK(f.pts_ms == 28000 && f.key && f.nal_count == 2);
    const unsigned char* p = f.nals;
    const unsigned char* nal;
    unsigned len;
    CHECK(cts_next_nal(&f, &p, &nal, &len) && len == 5 && nal[3] == 0x67);
    CHECK(cts_next_nal(&f, &p, &nal, &len) && len == 3);
    CHECK(!cts_next_nal(&f, &p, &nal, &len));
    CHECK(cts_next_video(&s, &c, &f) && f.pts_ms == 28040 && !f.key && f.nal_count == 1);
    CHECK(!cts_next_video(&s, &c, &f));
    CtsAudioFrame a;
    cts_cursor_audio(&s, &c);
    CHECK(cts_next_audio(&s, &c, &a) && a.pts_ms == -35 && a.len == 3 && memcmp(a.data, "abc", 3) == 0);
    CHECK(cts_next_audio(&s, &c, &a) && a.pts_ms == 1 && a.len == 2);
    CHECK(!cts_next_audio(&s, &c, &a));
}

static void test_cts_rejects_bad_input(void) {
    unsigned char b[512];
    size_t n = make_segment(b);
    CtsSegment s;
    CHECK(!cts_parse(b, 40, &s));
    b[0] = 'X';
    CHECK(!cts_parse(b, n, &s));
    b[0] = 'C';
    put32(b, 56, 4000);  // audio offset past the end
    CHECK(!cts_parse(b, n, &s));
    // A truncated buffer: records past the end are not read.
    n = make_segment(b);
    CHECK(cts_parse(b, n - 6, &s));
    CtsCursor c;
    CtsAudioFrame a;
    cts_cursor_audio(&s, &c);
    CHECK(cts_next_audio(&s, &c, &a));
    CHECK(!cts_next_audio(&s, &c, &a));
}

static void test_avsync_converges(void) {
    // Audio starts 80 ms ahead; the DSP's real clock runs 0.1% fast.
    AvSync s;
    avsync_init(&s, 32000);
    CHECK(fabs(s.nominal - 32000 * 59.8261 / 60) < 0.01);
    double audio_ms = 80, media_ms = 0, rate = s.rate;
    double max_late = 0;
    for (int i = 0; i < 60 * 40; i++) {  // 40 s of refreshes
        double dt = 1.0 / 59.8261;
        media_ms += 1000.0 / 60.0;
        audio_ms += dt * rate * 1.001 * 1000.0 / 32000.0;  // samples played -> ms
        rate = avsync_update(&s, audio_ms, media_ms);
        if (i > 60 * 20 && fabs(s.err_ms) > max_late) max_late = fabs(s.err_ms);
    }
    CHECK(max_late < 15);
    CHECK(fabs(s.rate / s.nominal - 1) <= 0.0051);
}

static void test_refresh_count(void) {
    double tps = 268111856.0;
    CHECK(refreshes_since(1000, 1000, tps) == 0);
    CHECK(refreshes_since(0, (uint64_t)(tps / 59.8261 * 120 + 0.4 * tps / 59.8261), tps) == 120);
    CHECK(refreshes_since(0, (uint64_t)(tps / 59.8261 * 120 + 0.6 * tps / 59.8261), tps) == 121);
    CHECK(refreshes_since(5000, 10, tps) == 0);
}

// The title screen's buttons: every one can be reached, and going down across a wide one comes back to the
// same column.
static void test_nav_title_menu(void) {
    const NavRect r[7] = {{10, 38, 300, 60, true},  {10, 103, 147, 50, true},  {163, 103, 147, 50, true}, {10, 158, 96, 46, true},
                          {112, 158, 96, 46, true}, {214, 158, 96, 46, true}, {10, 209, 300, 27, true}};
    float gx, gy;
    nav_home(r, 2, &gx, &gy);  // Search
    int at = nav_next(r, 7, 2, 0, -1, &gx, &gy);
    CHECK(at == 0);  // up: Watch
    CHECK(nav_next(r, 7, at, 0, 1, &gx, &gy) == 2);  // and down again: Search, not Keep watching
    nav_home(r, 5, &gx, &gy);
    CHECK(nav_next(r, 7, 5, 0, 1, &gx, &gy) == 6);  // down to the bottom line
    CHECK(nav_next(r, 7, 6, 0, -1, &gx, &gy) == 5);
    nav_home(r, 3, &gx, &gy);
    CHECK(nav_next(r, 7, 3, 1, 0, &gx, &gy) == 4);
    CHECK(nav_next(r, 7, 3, -1, 0, &gx, &gy) == -1);  // nothing that way
}

static void test_nav_stick_and_repeat(void) {
    CHECK(stick_dir(STICK_NONE, 20, -30) == STICK_NONE);  // resting
    CHECK(stick_dir(STICK_NONE, 30, 120) == STICK_UP);
    CHECK(stick_dir(STICK_UP, 100, 110) == STICK_UP);  // a wobble doesn't change direction
    CHECK(stick_dir(STICK_UP, 140, 70) == STICK_RIGHT);
    Repeat rep = {0};
    int steps = 0;
    for (int i = 0; i < 60; i++) steps += repeat_step(&rep, 1, 1.0f / 60.0f);
    CHECK(steps >= 4 && steps <= 7);  // held for a second
    CHECK(!repeat_step(&rep, 0, 0.016f) && repeat_step(&rep, -1, 0.016f));
}

// ---- quality steps, on connections that slow down and drop out ------------------------------------

typedef float (*Line)(double t);  // the connection: kbps at a moment

typedef struct {
    int stalls, changes, lowest, last;
    double waited, first_play;  // s spent waiting after it had started; when it started
    float mean;                 // step
} Watched;

// Five minutes of a video loaded and played the way player.c does it, in 50 ms moments.
static Watched watch(Line line, int top, float known, bool careful) {
    static const float MOST[STEP_N] = {476, 828, 1560, 2360, 2760};
    const float full = 60, dt = 0.05f;
    Steps s;
    steps_begin(&s, top, known, careful, 0);
    Watched w = {0, 0, s.cur, 0, 0, -1, 0};
    double pos = 1, loaded = 0, quiet = 0, began = 0;  // it was left 1 s into a segment
    float got = 0, size = 0;
    int step = -1, was = -1, count = 0;
    bool playing = false, ran_out = false;
    for (double t = 0; t < 300; t += dt) {
        float ahead = (float)(loaded - pos);
        if (step < 0 && ahead < full) {
            step = steps_next(&s, ahead, full, t);
            if (was >= 0 && step != was) w.changes++;
            was = step;
            size = MOST[step] * (0.45f + 0.25f * (float)(count % 3)) * 4000.0f / 8.0f;
            got = 0;
            quiet = t + 0.15;  // there and back
            began = -1;
        }
        if (step >= 0 && t >= quiet) {
            if (began < 0) began = t;
            got += line(t) * 1000.0f / 8.0f * dt;
            float ms = (float)(t - began) * 1000.0f;
            if (got >= size) {
                steps_got(&s, step, (size_t)size, ms);
                loaded += 4;
                count++;
                w.mean += (float)step;
                w.lowest = step < w.lowest ? step : w.lowest;
                step = -1;
            } else if (steps_give_up(&s, step, (size_t)got, (size_t)size, ms, ahead, t)) {
                step = -1;
            }
        }
        if (playing) {
            pos += dt;
            if (pos >= loaded) {
                playing = false;
                ran_out = true;
                s.stalls++;
                w.stalls++;
            }
        } else if ((loaded - pos) * 1000.0 >= steps_start_ms(&s, ran_out, full * 1000 - 8000)) {
            playing = true;
            if (w.first_play < 0) w.first_play = t;
        } else if (w.first_play >= 0) {
            w.waited += dt;
        }
    }
    w.last = s.cur;
    w.mean /= (float)(count ? count : 1);
    return w;
}

static float line_home(double t) { (void)t; return 20000; }
static float line_drops(double t) { return fmod(t, 45) > 30 && fmod(t, 45) < 43 ? 0 : 5000; }  // 13 s of nothing, again and again
static float line_slow(double t) { (void)t; return 900; }
static float line_bad(double t) { (void)t; return 330; }
static float line_sinks(double t) { return t < 60 ? 5000 : t < 150 ? 700 : 5000; }
static float line_shaky(double t) { return fmaxf(0, 900 + 800 * (float)sin(t * 0.9) + 500 * (float)sin(t * 0.13)); }

static void test_steps_good_connection_stays_at_the_top(void) {
    Watched w = watch(line_home, 3, 0, false);
    CHECK(w.stalls == 0 && w.changes == 0 && w.lowest == 3);
    CHECK(w.first_play < 1.0);
    w = watch(line_home, 3, 0, true);  // away from home, speed not known: one step lower at first, then up once
    CHECK(w.stalls == 0 && w.changes == 1 && w.last == 3);
}

static void test_steps_drop_outs_are_played_through(void) {
    Watched w = watch(line_drops, 3, 5000, true);
    CHECK(w.stalls == 0);
    CHECK(w.changes <= 2);
    CHECK(w.mean > 2.7f);
}

static void test_steps_slow_connection_settles(void) {
    Watched w = watch(line_slow, 3, 0, true);
    CHECK(w.stalls <= 1 && w.waited < 10);
    CHECK(w.changes <= 3);
    w = watch(line_shaky, 3, 0, true);
    CHECK(w.stalls <= 1 && w.changes <= 5);
    w = watch(line_bad, 3, 0, true);  // less than the lowest step's most: it can only wait now and then
    CHECK(w.last == 0 && w.stalls <= 3);
}

static void test_steps_go_down_and_come_back(void) {
    Watched w = watch(line_sinks, 3, 5000, true);
    CHECK(w.stalls == 0);
    CHECK(w.last == 3 && w.lowest <= 1);
    CHECK(w.changes <= 6);
}

static void test_steps_rules(void) {
    CHECK(step_index("ultra") == 3 && step_index("audio") == -1);
    Steps s;
    steps_begin(&s, 3, 6000, true, 0);
    CHECK(s.cur == 3);
    CHECK(steps_start_ms(&s, false, 60000) > 1000);  // not with one second loaded
    CHECK(steps_start_ms(&s, false, 60000) < 4000);
    s.stalls = 1;
    CHECK(steps_start_ms(&s, true, 60000) >= 8000);  // ran out: more than the next segment
    CHECK(steps_start_ms(&s, true, 6000) == 6000);
    CHECK(steps_next(&s, 2, 60, 100) == 3);  // little loaded but fast: nothing to change
    CHECK(!steps_give_up(&s, 3, 400000, 600000, 5000, 1, 100));  // two thirds are in: let it come
    CHECK(steps_give_up(&s, 3, 50000, 600000, 5000, 1, 100) && s.cur < 2);
    CHECK(!steps_give_up(&s, 0, 5000, 200000, 9000, 0, 100));  // nothing lower
}

// ---- achievements ------------------------------------------------------------

static void test_awards(void) {
    CHECK(AWARD_COUNT <= 64);
    int rooms = 0;
    for (int i = 0; i < AWARD_COUNT; i++) {
        CHECK(award_find(AWARDS[i].id) == i);  // every id once
        CHECK(AWARDS[i].need > 0 && strlen(AWARDS[i].id) < 20 && strlen(AWARDS[i].goal) < 56);
        if (!AWARDS[i].room) continue;
        rooms++;
        CHECK(award_for_room(AWARDS[i].room) == i);
    }
    CHECK(rooms == 8);
    CHECK(award_for_room("movie_night") == -1 && award_find("nothing") == -1);

    Tally t = {{0}};
    uint64_t have = 0;
    int got[64];
    CHECK(awards_check(&t, &have, got, 64) == 0 && have == 0);
    t.n[AW_VIDEOS] = 1;
    CHECK(awards_check(&t, &have, got, 64) == 1 && got[0] == award_find("first_showing"));
    CHECK(awards_check(&t, &have, got, 64) == 0);  // only once
    t.n[AW_VIDEOS] = 0;                            // the PC forgot: what's earned stays
    CHECK(awards_check(&t, &have, got, 64) == 0 && awards_count(have) == 1);
    for (int i = 0; i < AW_AWARDS; i++) t.n[i] = 1000000;
    int n = awards_check(&t, &have, got, 64);
    CHECK(n == AWARD_COUNT - 1 && got[n - 1] == award_find("final_cut"));  // the twentieth opens the last
    CHECK(awards_count(have) == AWARD_COUNT);

    char b[48];
    Tally h = {{0}};
    h.n[AW_SECONDS] = 42 * 60 + 10;
    award_progress_text(&h, award_find("season_ticket"), b, sizeof b);
    CHECK_STR(b, "42 min of 5 h");
    h.n[AW_VIDEOS] = 300;
    award_progress_text(&h, award_find("regular"), b, sizeof b);
    CHECK_STR(b, "25 of 25");
    time_text(3600 + 20 * 60, b, sizeof b);
    CHECK_STR(b, "1 h 20 min");
    time_text(30, b, sizeof b);
    CHECK_STR(b, "30 s");
}

static void test_sister_games(void) {
    Tally t = {{0}};
    CHECK(tally_sizzle(&t, "version=1\ncoins=12\norders_served=73\ntrophies=11\ns0.stars=3,2,1\n"));
    CHECK(t.n[AW_SF_ORDERS] == 73 && t.n[AW_SF_TROPHIES] == 3);  // 11 = 1011 in bits
    CHECK(!tally_sizzle(&t, "not a save") && t.n[AW_SF_ORDERS] == 73);
    uint8_t d[4 + 2 + 24 * 4] = {'D', 'D', 'P', 'G', 1, 24};
    d[6] = 5, d[10] = 2, d[11] = 1;
    CHECK(tally_deeds(&t, d, sizeof d) && t.n[AW_DD_GAMES] == 5 && t.n[AW_DD_WINS] == 258);
    d[0] = 'X';
    CHECK(!tally_deeds(&t, d, sizeof d) && !tally_deeds(&t, d, 3));
}

// ---- looking up names --------------------------------------------------------

static void test_dns(void) {
    uint8_t q[300];
    size_t n = dns_question(q, sizeof q, 0x1234, "api.example.com");
    static const uint8_t WANT[] = {0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 3, 'a', 'p', 'i', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1};
    CHECK(n == sizeof WANT && memcmp(q, WANT, n) == 0);
    CHECK(dns_question(q, sizeof q, 1, "") == 0 && dns_question(q, sizeof q, 1, "a..b") == 0 && dns_question(q, 20, 1, "api.example.com") == 0);
    // the answer: an alias first, then two addresses
    uint8_t a[200];
    memcpy(a, WANT, sizeof WANT);
    a[2] = 0x81, a[3] = 0x80, a[7] = 3;
    size_t o = sizeof WANT;
    static const uint8_t REST[] = {0xC0, 12, 0, 5, 0, 1, 0, 0, 0, 60, 0, 4, 1, 'x', 0xC0, 16, 0xC0, 12, 0, 1, 0, 1, 0, 0, 1, 44, 0, 4, 104, 16, 1, 2,
                                   0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 200, 0, 4, 104, 16, 1, 3};
    memcpy(a + o, REST, sizeof REST);
    o += sizeof REST;
    uint32_t ip[4] = {0}, ttl = 0;
    CHECK(dns_answer(a, o, 0x1234, ip, 4, &ttl) == 2 && ttl == 200);
    static const uint8_t FIRST[4] = {104, 16, 1, 2}, SECOND[4] = {104, 16, 1, 3};
    CHECK(memcmp(&ip[0], FIRST, 4) == 0 && memcmp(&ip[1], SECOND, 4) == 0);
    CHECK(dns_answer(a, o, 0x1235, ip, 4, &ttl) == -1);  // somebody else's
    CHECK(dns_answer(a, o, 0x1234, ip, 1, &ttl) == 1);
    for (size_t cut = 0; cut < o; cut++) dns_answer(a, cut, 0x1234, ip, 4, &ttl);  // cut short anywhere: no reading past the end
    a[3] = 0x83;  // no such name
    CHECK(dns_answer(a, o, 0x1234, ip, 4, &ttl) == 0);
}

int main(void) {
    test_awards();
    test_dns();
    test_sister_games();
    test_steps_good_connection_stays_at_the_top();
    test_steps_drop_outs_are_played_through();
    test_steps_slow_connection_settles();
    test_steps_go_down_and_come_back();
    test_steps_rules();
    test_nav_title_menu();
    test_nav_stick_and_repeat();
    test_spring_converges();
    test_spring_critical_no_overshoot();
    test_spring_frame_rate_independent();
    test_spring_keeps_velocity_on_retarget();
    test_bezier();
    test_scroll_fling_decelerates_and_stops();
    test_scroll_rubber_band_and_return();
    test_scroll_to_clamps();
    test_scroll_regrab_mid_bounce_is_continuous();
    test_textfit_wraps_on_spaces();
    test_textfit_ellipsis();
    test_textfit_hard_break_long_word();
    test_textfit_single_line_truncation();
    test_textfit_utf8_and_whitespace();
    test_textfit_cjk_breaks_anywhere();
    test_textfit_tiny_buffer_is_safe();
    test_feed_parse();
    test_feed_long_title_truncates_on_utf8_boundary();
    test_formats();
    test_cts_parse();
    test_cts_rejects_bad_input();
    test_avsync_converges();
    test_refresh_count();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

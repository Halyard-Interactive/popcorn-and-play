#include "net.h"

#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"

#define SOC_BUFFER_SIZE 0x100000
#define PIECE_QUIET_MS 4000.0f  // nothing for this long in the middle of a piece of video
#define MAX_BODY (4u * 1024u * 1024u)

struct NetCtx {
    CURL* curl;
    const volatile bool* stop;
    // A piece of video on its way in (net_get_piece).
    NetPiece* piece;
    NetKeep keep;
    void* user;
    size_t seen;       // what it had when last looked at
    u64 seen_at;       // ...and since when it has had that
    float quiet_ms;    // the longest wait for the first byte
};

static u32* s_soc_buf;
static LightLock s_lock;
static char s_base[96];    // home network: http://ip:port
static char s_remote[136]; // internet: https://name (a tunnel), or empty
static bool s_use_remote;
static char s_auth[96];
static char s_ident[64];
static bool s_random;             // the console's random numbers work: without them, no encryption
static volatile bool s_hold;      // the HOME menu is up: no transfers (see net_hold)
static volatile int s_active;     // transfers under way
static char s_last_path[40];      // the latest one's path, for the HOME menu log

void net_hold(bool hold) { s_hold = hold; }
bool net_held(void) { return s_hold; }

void net_activity(char* out, size_t cap) {
    snprintf(out, cap, "%d transfer%s, last %s", s_active, s_active == 1 ? "" : "s", s_last_path[0] ? s_last_path : "none");
}

// Asked about once a second during a transfer (more often while data flows): non-zero stops it.
static int on_progress(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)dltotal, (void)dlnow, (void)ultotal, (void)ulnow;
    NetCtx* ctx = user;
    NetPiece* p = ctx->piece;
    if (s_hold || (ctx->stop && *ctx->stop)) {
        if (p) p->held = true;
        return 1;
    }
    if (!p) return 0;
    u64 now = svcGetSystemTick();
    if (p->len != ctx->seen) {
        ctx->seen = p->len;
        ctx->seen_at = now;
    } else if ((float)((now - ctx->seen_at) / CPU_TICKS_PER_MSEC) > (p->len > p->from ? PIECE_QUIET_MS : ctx->quiet_ms)) {
        p->quiet = true;  // the connection is there in name only: carry on over a new one
        return 1;
    }
    if (ctx->keep && !ctx->keep(p, ctx->user)) {
        p->given_up = true;
        return 1;
    }
    return 0;
}

// Before a transfer: wait while the HOME menu is up, then set the stop check.
static void transfer_begin(NetCtx* ctx, const char* what) {
    CURL* c = ctx->curl;
    while (s_hold && threadGetCurrent() && !(ctx->stop && *ctx->stop)) svcSleepThread(50 * 1000 * 1000);  // never the main thread (NULL)
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, ctx);
    const char* p = strstr(what, "://");
    p = p ? strchr(p + 3, '/') : what;
    snprintf(s_last_path, sizeof s_last_path, "%s", p ? p : what);
    __atomic_add_fetch(&s_active, 1, __ATOMIC_SEQ_CST);
}

static CURLcode transfer_run(CURL* c) {
    CURLcode rc = curl_easy_perform(c);
    __atomic_sub_fetch(&s_active, 1, __ATOMIC_SEQ_CST);
    return rc;
}

#define CA_BUNDLE "romfs:/cacert.pem"  // Mozilla's roots (curl.se), for https tunnels

// The console's own random numbers (ssl:C), which the encryption's keys are made from. The service is
// open only while one is drawn: 1.0.3 kept it open all the time, and the HOME menu came up late or never.
static LightLock s_random_lock;

Result __real_sslcGenerateRandomData(u8* buf, u32 size);

static Result random_draw(u8* buf, u32 size) {
    LightLock_Lock(&s_random_lock);
    srvSetBlockingPolicy(true);  // for this thread: busy means an error, not a wait
    Result rc = sslcInit(0);
    srvSetBlockingPolicy(false);
    if (R_SUCCEEDED(rc)) {
        rc = __real_sslcGenerateRandomData(buf, size);
        sslcExit();
    }
    LightLock_Unlock(&s_random_lock);
    return rc;
}

// mbedtls calls sslcGenerateRandomData for its keys without opening the service, and doesn't look at the
// result: the keys could be guessed. The linker sends that call here (--wrap in the Makefile). It never
// comes back without random numbers, and waits while the HOME menu is up. Nothing gets this far when the
// first try at the start failed (see unsafe).
Result __wrap_sslcGenerateRandomData(u8* buf, u32 size) {
    for (;;) {
        bool wait = s_hold && threadGetCurrent();  // never the main thread (NULL)
        if (!wait && R_SUCCEEDED(random_draw(buf, size))) return 0;
        svcSleepThread(20 * 1000 * 1000);
    }
}

bool net_global_init(void) {
    LightLock_Init(&s_lock);
    LightLock_Init(&s_random_lock);
    s_soc_buf = memalign(0x1000, SOC_BUFFER_SIZE);
    if (!s_soc_buf) return false;
    Result rc = socInit(s_soc_buf, SOC_BUFFER_SIZE);
    if (R_FAILED(rc)) {
        free(s_soc_buf);
        s_soc_buf = NULL;
        return false;
    }
    static u8 a[32], b[32];
    for (int i = 0; i < 25; i++) {  // busy for a moment: half a second at most
        rc = random_draw(a, sizeof a);
        if (R_SUCCEEDED(rc)) rc = random_draw(b, sizeof b);
        if (R_SUCCEEDED(rc)) break;
        svcSleepThread(20 * 1000 * 1000);
    }
    s_random = R_SUCCEEDED(rc) && memcmp(a, b, sizeof a) != 0;
    log_printf(s_random ? "net: random numbers from the console" : "net: no random numbers (0x%08lX), so no secure connections", (unsigned long)rc);
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
}

void net_global_exit(void) {
    curl_global_cleanup();
    s_random = false;
    if (s_soc_buf) {
        socExit();
        free(s_soc_buf);
        s_soc_buf = NULL;
    }
}

NetCtx* net_ctx_new(void) {
    NetCtx* ctx = calloc(1, sizeof *ctx);
    if (!ctx) return NULL;
    ctx->curl = curl_easy_init();
    if (!ctx->curl) {
        free(ctx);
        return NULL;
    }
    return ctx;
}

void net_ctx_free(NetCtx* ctx) {
    if (!ctx) return;
    curl_easy_cleanup(ctx->curl);
    free(ctx);
}

void net_ctx_stop_flag(NetCtx* ctx, const volatile bool* stop) { ctx->stop = stop; }

void net_set_identity(int model) {
    snprintf(s_ident, sizeof s_ident, "X-3DS: model=%d; app=%s", model, APP_VERSION);
}

void net_set_remote(const char* url) {
    LightLock_Lock(&s_lock);
    snprintf(s_remote, sizeof s_remote, "%s", url && strncmp(url, "https://", 8) == 0 ? url : "");
    size_t n = strlen(s_remote);
    while (n > 0 && s_remote[n - 1] == '/') s_remote[--n] = 0;
    if (!s_remote[0]) s_use_remote = false;
    LightLock_Unlock(&s_lock);
}

void net_use_remote(bool remote) {
    LightLock_Lock(&s_lock);
    s_use_remote = remote && s_remote[0];
    LightLock_Unlock(&s_lock);
}

bool net_using_remote(void) { return s_use_remote; }
bool net_has_remote(void) { return s_remote[0] != 0; }

// The URL for path on the chosen (or current) address. Returns false if unusable.
static bool make_url(char* url, size_t cap, char* auth, size_t auth_cap, const char* path, int which) {
    LightLock_Lock(&s_lock);
    bool remote = which < 0 ? s_use_remote : which == 1;
    snprintf(url, cap, "%s%s", remote ? s_remote : s_base, path);
    snprintf(auth, auth_cap, "%s", s_auth);
    LightLock_Unlock(&s_lock);
    if (strncmp(url, "https://", 8) == 0) return url[8] != 0 && url[8] != '/';
    return strncmp(url, "http://", 7) == 0 && url[7] != ':';
}

// No secure connection without random numbers (see net_global_init).
static bool unsafe(const char* url) { return !s_random && strncmp(url, "https://", 8) == 0; }

static void tls_options(CURL* c, const char* url) {
    if (strncmp(url, "https://", 8) != 0) return;
    // Away from home: the connection crosses the internet and the 3DS works out the encryption, which
    // together can pass the 2.5 s that are plenty on the home Wi-Fi.
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(c, CURLOPT_CAINFO, CA_BUNDLE);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
}

void net_set_server(const char* host, int port, const char* token) {
    LightLock_Lock(&s_lock);
    snprintf(s_base, sizeof s_base, "http://%s:%d", host, port);
    if (token && token[0]) snprintf(s_auth, sizeof s_auth, "Authorization: Bearer %s", token);
    else s_auth[0] = 0;
    LightLock_Unlock(&s_lock);
}

static size_t on_data(char* ptr, size_t size, size_t nmemb, void* user) {
    HttpResp* r = user;
    size_t n = size * nmemb;
    if (r->len + n + 1 > MAX_BODY) return 0;  // abort runaway responses
    char* grown = realloc(r->data, r->len + n + 1);
    if (!grown) return 0;
    r->data = grown;
    memcpy(r->data + r->len, ptr, n);
    r->len += n;
    r->data[r->len] = 0;
    return n;
}

static bool perform(NetCtx* ctx, const char* path, bool post, const char* content_type, const void* body, size_t len,
                    HttpResp* out, long timeout_ms, int which) {
    memset(out, 0, sizeof *out);
    char url[320];
    char auth[96];
    if (!ctx || !make_url(url, sizeof url, auth, sizeof auth, path, which)) {
        out->curl_code = CURLE_URL_MALFORMAT;
        return false;
    }
    if (unsafe(url)) {
        out->curl_code = CURLE_SSL_CONNECT_ERROR;
        return false;
    }

    CURL* c = ctx->curl;
    curl_easy_reset(c);  // keeps the connection cache
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 2500L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PopcornPlay/" APP_VERSION " (New 3DS)");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");  // thumbnails and lists come compressed (curl unpacks them)
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 64L * 1024L);
    tls_options(c, url);

    struct curl_slist* headers = NULL;
    if (auth[0]) headers = curl_slist_append(headers, auth);
    if (s_ident[0]) headers = curl_slist_append(headers, s_ident);
    if (post) {
        char ct[96];
        snprintf(ct, sizeof ct, "Content-Type: %s", content_type ? content_type : "application/octet-stream");
        headers = curl_slist_append(headers, ct);
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body ? body : "");
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)len);
    }
    if (headers) curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);

    transfer_begin(ctx, url);
    CURLcode rc = transfer_run(c);
    out->curl_code = (int)rc;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out->status);
    double total = 0;
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
    out->ms = (float)(total * 1000.0);
    curl_slist_free_all(headers);
    if (!out->data) {
        out->data = calloc(1, 1);
    }
    return rc == CURLE_OK && out->status >= 200 && out->status < 300;
}

// For public addresses: secure ones only, also after a redirect (GitHub sends downloads on to its storage).
static bool public_options(CURL* c, const char* url, long timeout_ms) {
#ifndef TEST_UPDATES  // (an update test serves them from the PC, without encryption)
    if (strncmp(url, "https://", 8) != 0) return false;
#endif
    if (unsafe(url)) return false;
    curl_easy_reset(c);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PopcornPlay/" APP_VERSION);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
#ifndef TEST_UPDATES
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#endif
    tls_options(c, url);
    return true;
}

bool net_get_public(NetCtx* ctx, const char* url, HttpResp* out, long timeout_ms) {
    memset(out, 0, sizeof *out);
    if (!ctx || !public_options(ctx->curl, url, timeout_ms)) {
        out->curl_code = CURLE_URL_MALFORMAT;
        return false;
    }
    CURL* c = ctx->curl;
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    transfer_begin(ctx, url);
    CURLcode rc = transfer_run(c);
    out->curl_code = (int)rc;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out->status);
    if (!out->data) out->data = calloc(1, 1);
    return rc == CURLE_OK && out->status >= 200 && out->status < 300;
}

typedef struct {
    NetSink sink;
    void* user;
} StreamCtx;

static size_t on_stream(char* ptr, size_t size, size_t nmemb, void* user) {
    StreamCtx* s = user;
    size_t n = size * nmemb;
    return s->sink(ptr, n, s->user) ? n : 0;
}

static void stream_options(CURL* c, StreamCtx* sc, unsigned long long from) {
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_stream);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, sc);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 64L * 1024L);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);  // don't stream an error page into the sink
    // Nothing for 15 s: the connection is dead, even if nobody said so. The caller carries on with a new one.
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 15L);
    if (from) curl_easy_setopt(c, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)from);  // carry on a copy after a drop
}

bool net_get_stream_public(NetCtx* ctx, const char* url, unsigned long long from, NetSink sink, void* user, HttpResp* out, long timeout_ms) {
    memset(out, 0, sizeof *out);
    if (!ctx || !public_options(ctx->curl, url, timeout_ms)) {
        out->curl_code = CURLE_URL_MALFORMAT;
        return false;
    }
    StreamCtx sc = {sink, user};
    CURL* c = ctx->curl;
    stream_options(c, &sc, from);
    transfer_begin(ctx, url);
    CURLcode rc = transfer_run(c);
    out->curl_code = (int)rc;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out->status);
    return rc == CURLE_OK && out->status >= 200 && out->status < 300;
}

bool net_get_stream_from(NetCtx* ctx, const char* path, unsigned long long from, NetSink sink, void* user, HttpResp* out,
                         long timeout_ms) {
    memset(out, 0, sizeof *out);
    char url[320], auth[96];
    if (!ctx || !make_url(url, sizeof url, auth, sizeof auth, path, -1) || unsafe(url)) {
        out->curl_code = CURLE_URL_MALFORMAT;
        return false;
    }
    StreamCtx sc = {sink, user};
    CURL* c = ctx->curl;
    curl_easy_reset(c);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 2500L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PopcornPlay/" APP_VERSION " (New 3DS)");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");  // thumbnails and lists come compressed (curl unpacks them)
    stream_options(c, &sc, from);
    tls_options(c, url);
    struct curl_slist* headers = NULL;
    if (auth[0]) headers = curl_slist_append(headers, auth);
    if (s_ident[0]) headers = curl_slist_append(headers, s_ident);
    if (headers) curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    transfer_begin(ctx, url);
    CURLcode rc = transfer_run(c);
    out->curl_code = (int)rc;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &out->status);
    double total = 0;
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
    out->ms = (float)(total * 1000.0);
    curl_slist_free_all(headers);
    return rc == CURLE_OK && out->status >= 200 && out->status < 300;
}

// ---- pieces of video ------------------------------------------------------------------------------

static size_t on_piece(char* ptr, size_t size, size_t nmemb, void* user) {
    NetCtx* ctx = user;
    NetPiece* p = ctx->piece;
    size_t n = size * nmemb;
    if (p->status == 0) {  // the first bytes of this answer
        curl_easy_getinfo(ctx->curl, CURLINFO_RESPONSE_CODE, &p->status);
        curl_off_t length = -1;
        curl_easy_getinfo(ctx->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
        if (p->status == 200) {  // all of it (from the start again, if the PC has made it anew since)
            free(p->data);
            p->data = NULL;
            p->len = p->from = 0;
            p->size = length > 0 ? (size_t)length : 0;
            if (p->size == 0 || p->size > MAX_BODY || !(p->data = malloc(p->size))) return 0;
            ctx->seen = 0;
        }
        if (!p->first) p->first = svcGetSystemTick();
    }
    if (p->status != 200 && p->status != 206) return n;  // an error's words: the status says enough
    if (!p->data || p->len + n > p->size) return 0;
    memcpy(p->data + p->len, ptr, n);
    p->len += n;
    return n;
}

bool net_get_piece(NetCtx* ctx, const char* path, NetPiece* p, float quiet_ms, NetKeep keep, void* user) {
    p->status = 0;
    p->quiet = p->given_up = p->held = false;
    p->from = p->len;
    char url[320], auth[96], more[200];
    if (p->len > 0) snprintf(more, sizeof more, "%s&from=%u&of=%u", path, (unsigned)p->len, (unsigned)p->size);
    if (!ctx || !make_url(url, sizeof url, auth, sizeof auth, p->len > 0 ? more : path, -1)) {
        p->curl_code = CURLE_URL_MALFORMAT;
        return false;
    }
    if (unsafe(url)) {
        p->curl_code = CURLE_SSL_CONNECT_ERROR;
        return false;
    }
    CURL* c = ctx->curl;
    curl_easy_reset(c);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "PopcornPlay/" APP_VERSION " (New 3DS)");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_piece);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, ctx);
    curl_easy_setopt(c, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 64L * 1024L);
    tls_options(c, url);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, strncmp(url, "https://", 8) == 0 ? 7000L : 2500L);  // then again: the Wi-Fi may be back
    struct curl_slist* headers = NULL;
    if (auth[0]) headers = curl_slist_append(headers, auth);
    if (s_ident[0]) headers = curl_slist_append(headers, s_ident);
    if (headers) curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    transfer_begin(ctx, url);
    ctx->piece = p;
    ctx->keep = keep;
    ctx->user = user;
    ctx->seen = p->len;
    ctx->seen_at = svcGetSystemTick();
    ctx->quiet_ms = quiet_ms;
    CURLcode rc = transfer_run(c);
    ctx->piece = NULL;
    ctx->keep = NULL;
    p->curl_code = (int)rc;
    if (!p->status) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &p->status);
    curl_slist_free_all(headers);
    bool done = rc == CURLE_OK && (p->status == 200 || p->status == 206) && p->size > 0 && p->len == p->size;
    if (done) p->ms = (float)((svcGetSystemTick() - p->first) / CPU_TICKS_PER_MSEC);
    return done;
}

void net_piece_free(NetPiece* p) {
    free(p->data);
    memset(p, 0, sizeof *p);
}

bool net_get_stream(NetCtx* ctx, const char* path, NetSink sink, void* user, HttpResp* out, long timeout_ms) {
    return net_get_stream_from(ctx, path, 0, sink, user, out, timeout_ms);
}

bool net_get(NetCtx* ctx, const char* path, HttpResp* out, long timeout_ms) {
    return perform(ctx, path, false, NULL, NULL, 0, out, timeout_ms, -1);
}

bool net_get_at(NetCtx* ctx, bool remote, const char* path, HttpResp* out, long timeout_ms) {
    return perform(ctx, path, false, NULL, NULL, 0, out, timeout_ms, remote ? 1 : 0);
}

bool net_post(NetCtx* ctx, const char* path, const char* content_type, const void* body, size_t len, HttpResp* out,
              long timeout_ms) {
    return perform(ctx, path, true, content_type, body, len, out, timeout_ms, -1);
}

void http_resp_free(HttpResp* r) {
    free(r->data);
    r->data = NULL;
    r->len = 0;
}

bool net_stopped(const HttpResp* r) { return r->curl_code == CURLE_ABORTED_BY_CALLBACK; }

const char* net_error_text(const HttpResp* r) {
    switch (r->curl_code) {
        case CURLE_OK:
            break;
        case CURLE_URL_MALFORMAT:
            return "Set your PC's address first";
        case CURLE_COULDNT_RESOLVE_HOST:
            return "No internet, or that name doesn't exist";
        case CURLE_COULDNT_CONNECT:
            return "Your PC doesn't answer";
        case CURLE_OPERATION_TIMEDOUT:
            return "Your PC took too long to answer";
        case CURLE_ABORTED_BY_CALLBACK:
            return "Stopped for the HOME menu";
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PEER_FAILED_VERIFICATION:
            return "The secure connection failed";
        default:
            return "Network error";
    }
    if (r->status == 401) return "Pair this 3DS with your PC";
    if (r->status == 403) return "Wrong or expired pairing code";
    if (r->status >= 500) return "Something went wrong on your PC";
    if (r->status >= 400) return "Your PC refused that";
    return "Your PC sent something unexpected";
}

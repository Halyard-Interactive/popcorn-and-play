// HTTP to the PC's server (and public pages) with libcurl. Each worker thread owns one NetCtx
// (a curl handle), so connections are reused (keep-alive) per thread.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char* data;  // NUL-terminated for convenience
    size_t len;
    long status;    // HTTP status, 0 if no response
    int curl_code;  // CURLcode
    float ms;       // total time
} HttpResp;

typedef struct NetCtx NetCtx;

bool net_global_init(void);
// While the HOME menu (or another system applet) is up: transfers under way stop at once and new
// ones wait until the app is back, so nothing of ours runs while the system has the console.
void net_hold(bool hold);
void net_closing(void);      // the app is closing: every transfer stops now, for good
bool net_leaving(void);      // one of the two: a wait on this thread should end
int net_active(void);        // transfers under way
float net_let_go_ms(void);   // how long the last net_hold took to stop them all (-1: not yet)
bool net_held(void);
// What the network is doing right now, in a few words (for the HOME menu log).
void net_activity(char* out, size_t cap);
void net_global_exit(void);
NetCtx* net_ctx_new(void);
void net_ctx_free(NetCtx* ctx);
// Transfers on this context also stop once *stop is true (a thread that has to end).
void net_ctx_stop_flag(NetCtx* ctx, const volatile bool* stop);

// Server address and token, copied under a lock (safe from any thread).
void net_set_server(const char* host, int port, const char* token);
// Sent with every request so the server's dashboard can name this console.
void net_set_identity(int model);
// The server's address on the internet (a tunnel, https://...), used away from home.
void net_set_remote(const char* url);
// Which address requests go to: false = home network, true = remote.
void net_use_remote(bool remote);
bool net_using_remote(void);
bool net_has_remote(void);
// One GET to a chosen address (health checks), whichever is in use.
bool net_get_at(NetCtx* ctx, bool remote, const char* path, HttpResp* out, long timeout_ms);

bool net_get(NetCtx* ctx, const char* path, HttpResp* out, long timeout_ms);
bool net_post(NetCtx* ctx, const char* path, const char* content_type, const void* body, size_t len, HttpResp* out,
              long timeout_ms);
// Streams the body to `sink` instead of memory (large downloads). The sink
// returns false to abort. out->data stays NULL.
typedef bool (*NetSink)(const void* data, size_t len, void* user);
bool net_get_stream(NetCtx* ctx, const char* path, NetSink sink, void* user, HttpResp* out, long timeout_ms);
// The same from byte `from` on (a Range request): a copy that dropped carries on where it stopped.
bool net_get_stream_from(NetCtx* ctx, const char* path, unsigned long long from, NetSink sink, void* user, HttpResp* out,
                         long timeout_ms);
// GETs to a full public address (the address gist, GitHub releases): redirects are followed, and nothing
// about this 3DS or its PC is sent.
bool net_get_public(NetCtx* ctx, const char* url, HttpResp* out, long timeout_ms);
bool net_get_stream_public(NetCtx* ctx, const char* url, unsigned long long from, NetSink sink, void* user, HttpResp* out, long timeout_ms);
void http_resp_free(HttpResp* r);

// A piece of video. Wi-Fi that's far from home drops out now and then, and a connection that went through
// that often stays quiet long after the Wi-Fi is back. So one that goes quiet is dropped, and the next call
// with the same NetPiece goes on from the byte it had, over a new connection.
typedef struct {
    char* data;        // NULL at first; taken over by whoever sets it to NULL
    size_t len, size;  // so far, and all of it (0: not known yet)
    size_t from;       // what it had when this call began
    long status;
    int curl_code;
    unsigned long long first;  // the tick of its very first byte
    float ms;          // all here: from the first byte to the last
    bool quiet;        // this call ended because nothing came any more
    bool given_up;     // ...or because `keep` said no
    bool held;         // ...or for the HOME menu
} NetPiece;
// Asked now and then while it comes in: false gives it up.
typedef bool (*NetKeep)(const NetPiece* p, void* user);
// True: all of it is here. path has a query already. quiet_ms: the longest wait for the first byte (the PC
// may still be making it).
bool net_get_piece(NetCtx* ctx, const char* path, NetPiece* p, float quiet_ms, NetKeep keep, void* user);
void net_piece_free(NetPiece* p);

// Short human-readable reason for a failed request ("Server not reachable", ...).
const char* net_error_text(const HttpResp* r);
// The transfer was stopped for the HOME menu (net_hold): not a failure, try again later.
bool net_stopped(const HttpResp* r);

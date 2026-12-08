// Between the network library and the system's sockets. On the 3DS every socket call of an app goes through one
// connection to the socket service, one call at a time, and two of them can sit there for seconds: waiting for data
// (poll) and looking up a name (getaddrinfo). Meanwhile the app's other transfers stood still, and so did the HOME
// menu and closing the app when they came at that moment.
//
// The linker sends those calls here instead (--wrap in the Makefile):
//   poll          asks whether there's anything, and sleeps on our side in between
//   getaddrinfo   asks the Wi-Fi's own name servers itself, remembers the answer for everyone, and carries on with
//                 an old one when no server answers. Only if nobody answers does it fall back to the system's.
#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "dns.h"
#include "log.h"
#include "net.h"

int __real_poll(struct pollfd* fds, nfds_t n, int timeout);
int __real_getaddrinfo(const char* host, const char* port, const struct addrinfo* hints, struct addrinfo** out);
void __real_freeaddrinfo(struct addrinfo* a);

static float ms_since(u64 t) { return (float)((svcGetSystemTick() - t) / CPU_TICKS_PER_MSEC); }

int __wrap_poll(struct pollfd* fds, nfds_t n, int timeout) {
    u64 t0 = svcGetSystemTick();
    int nap = 2;
    for (;;) {
        int r = __real_poll(fds, n, 0);
        if (r != 0 || timeout == 0) return r;
        if (net_leaving()) return 0;  // the HOME menu, or the app is closing: the transfer stops itself
        if (timeout > 0 && ms_since(t0) >= (float)timeout) return 0;
        svcSleepThread((s64)nap * 1000 * 1000);
        if (nap < 10) nap++;
    }
}

// ---- names -----------------------------------------------------------------------------------------------

#define NOT_NOW 2  // (any number but 0: the caller only looks whether it worked)
#define NAMES 8
#define IPS 4
static struct {
    char host[128];
    u32 ip[IPS];
    int n;
    u64 until;  // osGetTime's milliseconds
} s_names[NAMES];
static int s_next;
static LightLock s_lock = 1;  // (a LightLock that nobody holds)

static bool recall(const char* host, bool old_too, u32* ip, int* n) {
    bool hit = false;
    LightLock_Lock(&s_lock);
    for (int i = 0; i < NAMES && !hit; i++)
        if (s_names[i].n && strcmp(s_names[i].host, host) == 0 && (old_too || osGetTime() < s_names[i].until)) {
            *n = s_names[i].n;
            memcpy(ip, s_names[i].ip, sizeof s_names[i].ip);
            hit = true;
        }
    LightLock_Unlock(&s_lock);
    return hit;
}

static void remember(const char* host, const u32* ip, int n, u32 ttl) {
    if (strlen(host) >= sizeof s_names[0].host) return;
    ttl = ttl < 300 ? 300 : ttl > 3600 ? 3600 : ttl;  // at least five minutes: asking again costs more than it's worth
    LightLock_Lock(&s_lock);
    int k = -1;
    for (int i = 0; i < NAMES; i++)
        if (strcmp(s_names[i].host, host) == 0) k = i;
    if (k < 0) k = s_next, s_next = (s_next + 1) % NAMES;
    snprintf(s_names[k].host, sizeof s_names[k].host, "%s", host);
    s_names[k].n = n;
    memcpy(s_names[k].ip, ip, (size_t)n * sizeof ip[0]);
    s_names[k].until = osGetTime() + (u64)ttl * 1000;
    LightLock_Unlock(&s_lock);
}

static int servers(u32* out, int max) {
    int n = 0;
    SOCU_DNSTableEntry t[14];  // the service fills this many, whatever there is
    memset(t, 0, sizeof t);
    socklen_t len = sizeof t;
    if (SOCU_GetNetworkOpt(SOL_CONFIG, NETOPT_DNS_TABLE, t, &len) == 0)
        for (size_t i = 0; i < len / sizeof t[0] && i < 2 && n < max; i++)
            if (t[i].ip.s_addr && t[i].ip.s_addr != 0xFFFFFFFFu) out[n++] = t[i].ip.s_addr;
    static const u8 PUBLIC[2][4] = {{1, 1, 1, 1}, {8, 8, 8, 8}};
    for (int i = 0; i < 2 && n < max; i++) memcpy(&out[n++], PUBLIC[i], 4);
    return n;
}

// Ask, and take the first answer. How many addresses; 0: there is no such name; -1: nobody answered.
static int ask(const char* host, u32* ip, u32* ttl) {
    u8 q[300], a[600];
    u16 id = (u16)(svcGetSystemTick() * 2654435761u >> 13);
    size_t qn = dns_question(q, sizeof q, id, host);
    if (!qn) return 0;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    u32 who[4];
    int n = servers(who, 4), got = -1;
    // One server after another, then all of them again: the first to answer wins, also if it was asked earlier.
    for (int k = 0; k < n * 2 && got < 0 && !net_leaving(); k++) {
        struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr = {who[k % n]}};
        sendto(s, q, qn, 0, (struct sockaddr*)&to, sizeof to);
        u64 t0 = svcGetSystemTick();
        float wait = k < n ? 450.0f : 900.0f;
        while (got < 0 && ms_since(t0) < wait && !net_leaving()) {
            struct pollfd p = {s, POLLIN, 0};
            if (__wrap_poll(&p, 1, 60) <= 0) continue;
            ssize_t r = recvfrom(s, a, sizeof a, 0, NULL, NULL);
            if (r > 0) got = dns_answer(a, (size_t)r, id, ip, IPS, ttl);
        }
    }
    close(s);
    return got;
}

// Our answers come in one piece, marked, so freeaddrinfo knows them.
#define OURS 0x504E5021
typedef struct {
    u32 mark;
    struct addrinfo a[IPS];
    struct sockaddr_in s[IPS];
} Found;

int __wrap_getaddrinfo(const char* host, const char* port, const struct addrinfo* hints, struct addrinfo** out) {
    struct in_addr plain;
    if (!host || !*host || inet_pton(AF_INET, host, &plain) == 1 || (hints && hints->ai_family != AF_INET && hints->ai_family != AF_UNSPEC))
        return __real_getaddrinfo(host, port, hints, out);
    u32 ip[IPS] = {0}, ttl = 0;
    int n = 0;
    if (!recall(host, false, ip, &n)) {
        u64 t0 = svcGetSystemTick();
        n = ask(host, ip, &ttl);
        if (n > 0) {
            remember(host, ip, n, ttl);
            if (ms_since(t0) > 900) log_printf("net: a name took %.0f ms to look up", (double)ms_since(t0));
        } else if (net_leaving()) {
            return NOT_NOW;
        } else if (recall(host, true, ip, &n)) {
            log_printf("net: no name server answers; carrying on with the address from before");
        } else {
            int rc = __real_getaddrinfo(host, port, hints, out);
            log_printf("net: asked the system for a name instead: %d (%.0f ms in all)", rc, (double)ms_since(t0));
            return rc;
        }
    }
    Found* f = calloc(1, sizeof *f);
    if (!f) return NOT_NOW;
    f->mark = OURS;
    int p = port ? atoi(port) : 0, type = hints && hints->ai_socktype ? hints->ai_socktype : SOCK_STREAM;
    for (int i = 0; i < n; i++) {
        f->s[i] = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons((u16)p), .sin_addr = {ip[i]}};
        f->a[i] = (struct addrinfo){.ai_family = AF_INET, .ai_socktype = type, .ai_addrlen = sizeof f->s[i], .ai_addr = (struct sockaddr*)&f->s[i],
                                    .ai_next = i + 1 < n ? &f->a[i + 1] : NULL};
    }
    *out = f->a;
    return 0;
}

void __wrap_freeaddrinfo(struct addrinfo* a) {
    if (!a) return;
    Found* f = (Found*)((char*)a - offsetof(Found, a));
    if (a->ai_addr == (struct sockaddr*)&f->s[0] && f->mark == OURS) free(f);
    else __real_freeaddrinfo(a);
}

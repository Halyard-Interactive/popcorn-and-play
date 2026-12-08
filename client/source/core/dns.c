#include "dns.h"

#include <string.h>

size_t dns_question(uint8_t* out, size_t cap, uint16_t id, const char* host) {
    size_t len = strlen(host), o = 12;
    if (!len || len > 253 || cap < len + 18) return 0;
    memset(out, 0, 12);
    out[0] = (uint8_t)(id >> 8), out[1] = (uint8_t)id;
    out[2] = 1;  // please ask around for me
    out[5] = 1;  // one question
    for (const char* p = host; *p;) {
        const char* dot = strchr(p, '.');
        size_t n = dot ? (size_t)(dot - p) : strlen(p);
        if (!n || n > 63) return 0;
        out[o++] = (uint8_t)n;
        memcpy(out + o, p, n);
        o += n;
        p += n + (dot ? 1 : 0);
    }
    out[o++] = 0;
    out[o++] = 0, out[o++] = 1;  // an IPv4 address
    out[o++] = 0, out[o++] = 1;  // on the internet
    return o;
}

// Past a name (which may end in a pointer to an earlier one). 0: it runs off the end.
static size_t skip_name(const uint8_t* m, size_t n, size_t o) {
    while (o < n) {
        uint8_t k = m[o];
        if (k == 0) return o + 1;
        if ((k & 0xC0) == 0xC0) return o + 2 <= n ? o + 2 : 0;
        if (k & 0xC0) return 0;
        o += (size_t)k + 1;
    }
    return 0;
}

int dns_answer(const uint8_t* m, size_t n, uint16_t id, uint32_t* ips, int max, uint32_t* ttl) {
    if (n < 12 || m[0] != id >> 8 || m[1] != (id & 0xFF) || !(m[2] & 0x80)) return -1;
    int questions = m[4] << 8 | m[5], answers = m[6] << 8 | m[7], got = 0;
    if (m[3] & 0x0F) return 0;  // no such name, or the server couldn't
    size_t o = 12;
    for (int i = 0; i < questions; i++) {
        o = skip_name(m, n, o);
        if (!o || (o += 4) > n) return -1;
    }
    uint32_t good = 0xFFFFFFFFu;
    for (int i = 0; i < answers; i++) {
        o = skip_name(m, n, o);
        if (!o || o + 10 > n) break;
        int type = m[o] << 8 | m[o + 1];
        uint32_t t = (uint32_t)m[o + 4] << 24 | (uint32_t)m[o + 5] << 16 | (uint32_t)m[o + 6] << 8 | m[o + 7];
        size_t len = (size_t)(m[o + 8] << 8 | m[o + 9]);
        o += 10;
        if (o + len > n) break;
        if (type == 1 && len == 4) {
            if (got < max) memcpy(&ips[got++], m + o, 4);
            if (t < good) good = t;
        }
        o += len;
    }
    if (ttl) *ttl = got ? good : 0;
    return got;
}

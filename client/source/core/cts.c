#include "cts.h"

#include <string.h>

#define HEADER 64

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool cts_parse(const void* buf, size_t len, CtsSegment* out) {
    const uint8_t* b = buf;
    memset(out, 0, sizeof *out);
    if (!buf || len < HEADER || memcmp(b, "CTS1", 4) != 0 || rd16(b + 4) != 1) return false;
    out->segment = rd32(b + 8);
    out->epoch = rd32(b + 12);
    out->flags = rd32(b + 16);
    out->start_ms = (int32_t)rd32(b + 20);
    out->coded_w = rd16(b + 24);
    out->coded_h = rd16(b + 26);
    out->vis_w = rd16(b + 28);
    out->vis_h = rd16(b + 30);
    out->fps_num = rd16(b + 32);
    out->fps_den = rd16(b + 34);
    out->nvideo = rd32(b + 36);
    out->naudio = rd32(b + 40);
    out->audio_rate = rd32(b + 44);
    out->channels = rd16(b + 48);
    out->video_off = rd32(b + 52);
    out->audio_off = rd32(b + 56);
    out->base = b;
    out->len = len;
    if (out->video_off < HEADER || out->video_off > len || out->audio_off < out->video_off || out->audio_off > len)
        return false;
    if (out->fps_num == 0 || out->fps_den == 0) return false;
    return true;
}

void cts_cursor_video(const CtsSegment* s, CtsCursor* c) {
    c->index = 0;
    c->offset = s->video_off;
}

void cts_cursor_audio(const CtsSegment* s, CtsCursor* c) {
    c->index = 0;
    c->offset = s->audio_off;
}

static uint32_t pad4(uint32_t n) { return (n + 3u) & ~3u; }

bool cts_next_video(const CtsSegment* s, CtsCursor* c, CtsVideoFrame* f) {
    if (c->index >= s->nvideo) return false;
    uint32_t off = c->offset;
    if ((size_t)off + 12 > s->audio_off) return false;
    uint32_t size = rd32(s->base + off);
    if (size < 8 || (size_t)off + 4 + size > s->audio_off) return false;
    const uint8_t* p = s->base + off + 4;
    f->pts_ms = (int32_t)rd32(p);
    f->nal_count = rd16(p + 4);
    f->key = (rd16(p + 6) & 1) != 0;
    f->nals = p + 8;
    f->end = p + size;
    c->offset = pad4(off + 4 + size);
    c->index++;
    return true;
}

bool cts_next_audio(const CtsSegment* s, CtsCursor* c, CtsAudioFrame* f) {
    if (c->index >= s->naudio) return false;
    uint32_t off = c->offset;
    if ((size_t)off + 8 > s->len) return false;
    const uint8_t* p = s->base + off;
    f->len = rd16(p);
    f->pts_ms = (int32_t)rd32(p + 4);
    f->data = p + 8;
    if ((size_t)off + 8 + f->len > s->len) return false;
    c->offset = pad4(off + 8 + f->len);
    c->index++;
    return true;
}

bool cts_next_nal(const CtsVideoFrame* f, const uint8_t** p, const uint8_t** nal, uint32_t* len) {
    if (*p + 4 > f->end) return false;
    uint32_t n = rd32(*p);
    if (n == 0 || *p + 4 + n > f->end) return false;
    *nal = *p + 4;
    *len = n;
    *p += 4 + n;
    return true;
}

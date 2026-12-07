// Segments from the server ("CTS1", see server/popcornplay/repack.py): video
// frames as NAL units ready for the hardware decoder, MP3 frames, each with a
// media timestamp in ms. Read in place, no copies. Pure C, unit-tested on the laptop.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CTS_LAST 1u       // last segment of the video
#define CTS_KEYSTART 2u   // starts with a keyframe

typedef struct {
    uint32_t segment, epoch, flags;
    int32_t start_ms;
    uint16_t coded_w, coded_h, vis_w, vis_h, fps_num, fps_den;
    uint32_t nvideo, naudio, audio_rate;
    uint16_t channels;
    const uint8_t* base;
    size_t len;
    uint32_t video_off, audio_off;
} CtsSegment;

typedef struct {
    int32_t pts_ms;
    bool key;
    uint16_t nal_count;
    const uint8_t* nals;  // nal_count x (u32 length, bytes)
    const uint8_t* end;
} CtsVideoFrame;

typedef struct {
    int32_t pts_ms;
    uint16_t len;
    const uint8_t* data;
} CtsAudioFrame;

// Cursor through one kind of record.
typedef struct {
    uint32_t index;
    uint32_t offset;
} CtsCursor;

bool cts_parse(const void* buf, size_t len, CtsSegment* out);
void cts_cursor_video(const CtsSegment* s, CtsCursor* c);
void cts_cursor_audio(const CtsSegment* s, CtsCursor* c);
bool cts_next_video(const CtsSegment* s, CtsCursor* c, CtsVideoFrame* f);
bool cts_next_audio(const CtsSegment* s, CtsCursor* c, CtsAudioFrame* f);
// Walk the NAL units of a frame: *p starts at f->nals. Returns false at the end.
bool cts_next_nal(const CtsVideoFrame* f, const uint8_t** p, const uint8_t** nal, uint32_t* len);

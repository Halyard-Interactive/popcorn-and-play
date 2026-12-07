// Downloads for watching with no connection. Your PC converts a video once (see the server's
// offline.py); a background thread here copies it to the SD card, then it plays from the card.
//
// A download is a folder, sdmc:/3ds/popcornplay/offline/<id>_<quality>/: video.ctp (the segments),
// index.bin (where each starts), info.json (what /play would answer), thumbnails, "done" when
// complete, "pos" (where you stopped).
#pragma once
#include <3ds/types.h>
#include <stdbool.h>
#include <stddef.h>

#include "config.h"
#include "feed.h"

#define OFFLINE_DIR APP_DIR "/offline"
#define OFFLINE_MAX 48

typedef enum {
    OFF_SAVED,       // on the card: plays with no connection
    OFF_COPYING,     // coming over from the PC
    OFF_READY,       // ready on the PC, waiting to be copied
    OFF_CONVERTING,  // the PC is making it
    OFF_QUEUED,      // waiting its turn on the PC
    OFF_FAILED,      // the PC couldn't make it (error says why)
} OffState;

typedef struct {
    VideoItem v;      // id, title, channel, duration; position = where you stopped
    char quality[8];  // audio, low, std, high, ultra
    OffState state;
    float progress;   // 0..1: making it on the PC, or copying it here
    u64 size;         // bytes on the card (or expected)
    char error[64];
} OffItem;

void offline_init(void);  // scans the card and starts the copier (after the network is up)
void offline_exit(void);
// A copy of the list (newest first, ones on their way at the top). Returns how many.
int offline_list(OffItem* out, int cap);
unsigned offline_rev(void);  // changes whenever the list does
int offline_saved_count(void);
// Ask the PC for a download (and show it in the list at once). False if this quality is already here.
bool offline_request(const VideoItem* v, const char* quality);
// Delete one from the card (and tell the PC), or stop one still on its way.
void offline_delete(const char* id, const char* quality);
// A saved copy of this video: its quality (any, best first). False if none.
bool offline_find(const char* id, char* quality, size_t cap);
// The state of this video's download, if there is one (for the player's Download button).
bool offline_state(const char* id, OffState* state, float* progress, char* quality, size_t cap);
// The folder of a saved copy.
void offline_dir(const char* id, const char* quality, char* out, size_t cap);
// SD card space (bytes): free, total, and what downloads take.
void offline_storage(u64* free_bytes, u64* total_bytes, u64* used_bytes);
u64 offline_estimate(float duration_s, const char* quality);
// Where you stopped in a saved copy (seconds; 0 = from the start).
float offline_position(const char* id, const char* quality);
void offline_save_position(const char* id, const char* quality, float seconds);
bool offline_streaming(void);  // a video is coming over the network now: big copies wait
void offline_poke(void);  // look at the PC's list now
// "Ultra", "Audio only"... for a download quality key.
const char* offline_quality_name(const char* quality);
// A message from the copier for the screen (UI thread, each frame).
bool offline_take_toast(char* out, size_t cap);

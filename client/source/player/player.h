// Video playback: segments from the server, H.264 on the New 3DS's hardware
// decoder (MVD), MP3 through the DSP, the picture locked to the display.
//
// Three threads do the work and the UI thread only picks which decoded frame
// to show:
//   loader  /play, then segments ahead of the playhead (its own connection)
//   video   NAL units -> MVD -> a ring of decoded frames in linear memory
//   audio   MP3 -> PCM -> DSP wave buffers, at a rate the sync servo sets
// A decoded frame reaches the screen through one GPU transfer into a texture,
// queued in the same frame that draws it.
#pragma once
#include <citro2d.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PL_IDLE,
    PL_OPENING,    // asking the server for the video
    PL_BUFFERING,  // waiting for enough to play smoothly
    PL_PLAYING,
    PL_PAUSED,
    PL_ENDED,
    PL_ERROR,
} PlayerState;

typedef struct {
    char id[16];
    char title[200];
    char channel[80];
    char channel_id[32];
    float duration;
    int64_t views, likes, published, subscribers;
    char description[1200];
    int vis_w, vis_h, fps;
    int video_kbps, audio_kbps;
    char quality[16];  // the server's name for it ("ultraplus" is 9 letters)
    char step[16];     // the one of the part playing now: lower than `quality` while the connection is slow
    bool audio_only;      // the Audio only quality: sound, no picture (the screen shows the thumbnail)
    char audio_lang[12];  // the soundtrack's language, as the server picked it
    bool saved, subscribed;
    bool account;        // signed in to YouTube on the server (likes work)
    char like[12];       // LIKE, DISLIKE, INDIFFERENT, or "" (not known)
    int nchapters;
    struct { float t; char title[64]; } chapters[24];
    int nskips;          // parts viewers marked as sponsor reads and the like (SponsorBlock)
    struct { float a, b; char cat[16]; } skips[24];
    bool ready;  // filled from the server's answer
    bool offline;  // a download, playing from the SD card
    unsigned rev;  // bumped when something arrives later (like, saved, SponsorBlock parts)
} PlayerInfo;

// Stats for nerds.
typedef struct {
    int decoded, shown, dropped, stalls, underruns;
    int steps;                       // how often the quality was changed for the connection
    int resumed;                     // segments carried on over a new connection
    float decode_ms, decode_ms_max;  // per frame
    float buffer_s;                  // seconds loaded ahead of the playhead
    float net_kbps;                  // download speed, recent segments
    float fetch_ms;                  // per segment, last
    float media_kbps;                // what the video actually needs
    float av_ms;                     // audio minus picture
    float audio_rate;                // Hz the DSP plays at (servo)
    int epoch, segment;
    unsigned mvd_status;
    int mvd_errors;
    bool hw_video, audio_on;
    int frames_ready;
    float audio_queued_ms;
} PlayerStats;

extern bool g_hw_video;  // the hardware decoder answered at start-up (set by main.c)

bool player_init(void);
void player_exit(void);

// start_s < 0: resume where it was left (the server remembers).
void player_open(const char* video_id, const char* title, const char* channel, const char* quality, float start_s);
// A download from the SD card (its folder): plays with no connection, from where it was left.
bool player_open_offline(const char* dir, const char* video_id, const char* title, const char* channel,
                         const char* quality);
// Playback+: get this video ready before Play (the server's answer and its first segment, kept in
// memory), so player_open starts at once. False when it can't now (Playback+ off, or a video
// still loading): warm the server up instead.
// `next`: the video after it in the list (or ""); the PC looks that one up already.
bool player_prepare(const char* video_id, const char* quality, const char* next);
// How fast the connection was, kbps: at home, and away (0: not known).
void player_speeds(float out[2]);
void player_set_speeds(const float in[2]);
// The video is short of what it needs from the connection: other things can wait.
bool player_hungry(void);
// Change quality mid-video: the last picture stays on screen, playback goes on from the same moment.
void player_switch_quality(const char* quality);
// True from player_switch_quality until the new quality's first picture.
bool player_switching(void);
void player_close(void);
void player_toggle_pause(void);
// The console is about to sleep: pause, and have the decoder start fresh afterwards.
void player_before_sleep(void);
void player_set_paused(bool paused);
void player_seek(float t);

// UI thread, every frame before drawing.
void player_update(void);
// Inside a frame, before anything draws the picture: queues the newest frame's transfer to the
// texture (once a frame; later calls do nothing). True when there was a new frame.
bool player_upload(void);
// The picture as an image (false until there is one, and always for Audio only).
bool player_image(C2D_Image* out);
// Inside a scene: player_upload if this frame hasn't yet, then draws the picture fitted in the rect.
void player_draw(float x, float y, float w, float h, float alpha);

PlayerState player_state(void);
const char* player_error(void);
float player_position(void);
float player_loaded_until(void);  // media seconds downloaded
const PlayerInfo* player_info(void);
void player_stats(PlayerStats* out);
bool player_has_picture(void);
// It has played (a picture shown, or the sound under way), not just opening or loading.
bool player_started(void);
// HOME menu, sleep, applets (from the system's hooks; neither waits on the player's threads):
void player_suspend(void);
void player_resume(void);
bool player_parked(void);  // the video and sound threads have stepped away from the hardware
void player_after_resume(void);  // main loop, every frame: finishes a return from the HOME menu
// Compact JSON fields (no braces) for the periodic stats post; 0 when idle.
int player_stats_json(char* out, int cap);
void player_set_saved(bool saved);
void player_set_subscribed(bool subscribed);
void player_set_like(const char* like);
// Index of the chapter at t seconds, or -1.
int player_chapter_at(float t);

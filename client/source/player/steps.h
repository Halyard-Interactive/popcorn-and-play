// Which quality to load next, and how much to have before playing. Pure C, unit-tested on the laptop
// against connections that slow down and drop out.
//
// The quality chosen is the most a video gets. When the connection can't keep up, the next segments come
// one or more steps lower (the server makes them from the same source, see transcode.py), and later go
// back up. They follow each other without a break, so nothing stops and nothing loaded is thrown away.
// Two things keep it calm: with plenty loaded a slow moment changes nothing, and a step up that didn't
// hold isn't tried again in the same video.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define STEP_N 5
extern const char* const STEP_NAME[STEP_N];  // the server's names, from the least data to the most
int step_index(const char* name);            // -1: not a step (Audio only)

typedef struct {
    int top;         // the quality chosen
    int cap;         // not above this any more: a step up didn't hold
    int cur;         // the step to load next
    float fast, slow;  // download speed, kbps: the last few segments, and the last many (0: not known yet)
    float share;     // what the video needs of its step's most (quiet pictures need less)
    double changed, went_up;  // s, when the step last changed, and last went up
    int stalls;
} Steps;

// known_kbps: the speed seen before this video, or 0. careful: not known, and probably slow (away from home).
void steps_begin(Steps* s, int top, float known_kbps, bool careful, double now);
// A segment arrived: ms is from its first byte to its last, whatever happened in between.
void steps_got(Steps* s, int step, size_t bytes, float ms);
// The step for the next segment. ahead_s: loaded ahead of the picture. full_s: as far ahead as it ever loads.
int steps_next(Steps* s, float ahead_s, float full_s, double now);
// A segment is coming in too slowly to be there in time, and a lower one would be quicker from the
// start: give it up (and cur is the step to load instead).
bool steps_give_up(Steps* s, int step, size_t got, size_t size, float ms, float ahead_s, double now);
float steps_kbps(const Steps* s);  // the speed to count on, 0: not known
bool steps_plenty(const Steps* s);  // far more speed than the current step needs
// ms of video to have loaded before it starts, or goes on after it ran out. most_ms: never ask for more.
float steps_start_ms(const Steps* s, bool ran_out, float most_ms);

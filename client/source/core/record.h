// What you've watched and earned, kept on the SD card (record.txt): the PC's numbers (/stats), this 3DS's own, and
// the sister games' progress, put together for the stats, the achievements (core/awards.h) and the rooms they open.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "awards.h"

typedef struct {
    bool known;  // the PC has answered, now or an earlier time
    uint32_t seconds, week, today, videos, finished, days, run, best_run, best_day, creators;
    uint32_t last7[7];  // seconds a day, today last
    int weekday;        // today's: Monday is 0
    int64_t since;
    char top_id[16], top_title[160], top_channel[80];
    uint32_t top_s;
    char fan[80];
    uint32_t fan_s;
    int fan_videos;
} WatchStats;

void record_init(void);  // reads the card: at start-up, before the first screen
void record_tick(void);  // every frame
void record_refresh(void);  // soon: something was watched
const WatchStats* record_stats(void);
const Tally* record_tally(void);
bool record_has(int award);
int64_t record_when(int award);  // when it was earned (0: not, or not known)
int record_count(void);
bool record_room_open(int room);
// One that was just earned and hasn't been shown yet, or -1. Each comes once.
int record_take_new(void);
int record_waiting(void);  // how many more there are

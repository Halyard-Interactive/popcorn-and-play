// Achievements: one goal each, in plain words, and some of them open a room (ui/rooms.h). Goals are counts that
// only ever grow, so nothing earned is lost. Four come from the sister games: their saves on the SD card are read,
// never written. Pure C, no 3DS headers (tests/test_main.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    // from the PC (server/popcornplay/stats.py)
    AW_VIDEOS, AW_SECONDS, AW_FINISHED, AW_BEST_DAY, AW_LONGEST, AW_DAYS, AW_RUN, AW_CREATORS, AW_FAN, AW_AGAIN,
    AW_NIGHT, AW_EARLY, AW_AUDIO, AW_AWAY,
    // from this 3DS
    AW_DOWNLOADS, AW_ROOMS,
    // from the sister games
    AW_SF_ORDERS, AW_SF_TROPHIES, AW_DD_GAMES, AW_DD_WINS, AW_APPS,
    AW_AWARDS,  // how many of these you have
    AW_STATS
} AwardStat;

typedef enum { METAL_BRONZE, METAL_SILVER, METAL_GOLD } Metal;

typedef struct {
    const char* id;    // how it's saved
    const char* name;
    const char* goal;  // "Watch for 5 hours in all"
    uint8_t stat, metal;
    uint32_t need;
    const char* room;  // what it opens, or NULL
} AwardDef;

extern const AwardDef AWARDS[];
extern const int AWARD_COUNT;

typedef struct {
    uint32_t n[AW_STATS];
} Tally;

int award_find(const char* id);              // -1: none
int award_for_room(const char* room);        // the one that opens it, or -1: open from the start
uint32_t award_have(const Tally* t, int i);  // how far along, at most its need
int awards_count(uint64_t have);
// Those whose goal is met and that aren't in `have` yet: added to it, and listed in out. How many.
int awards_check(Tally* t, uint64_t* have, int* out, int max);
// "3 of 25", "42 min of 5 h": how far along, in the goal's own unit.
void award_progress_text(const Tally* t, int i, char* out, size_t cap);
// "1 h 20 min", "45 min", "30 s".
void time_text(uint32_t seconds, char* out, size_t cap);

// The sister games' saves (false: it isn't one, and t stays as it was).
bool tally_sizzle(Tally* t, const char* text);              // sdmc:/3ds/sizzlefizz/save.bin, "key=value" lines
bool tally_deeds(Tally* t, const uint8_t* data, size_t n);  // sdmc:/3ds/ceasedesist/progress.bin

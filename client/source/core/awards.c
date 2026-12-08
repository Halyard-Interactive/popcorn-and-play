#include "awards.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define H 3600u

// In the order they're listed. Saved by id, so the order can change; at most 64 of them.
const AwardDef AWARDS[] = {
    {"first_showing", "First Showing", "Watch your first video", AW_VIDEOS, METAL_BRONZE, 1, NULL},
    {"warm_seat", "Warm Seat", "Watch for an hour in all", AW_SECONDS, METAL_BRONZE, 1 * H, NULL},
    {"season_ticket", "Season Ticket", "Watch for 5 hours in all", AW_SECONDS, METAL_SILVER, 5 * H, "palace"},
    {"couch_legend", "Couch Legend", "Watch for 25 hours in all", AW_SECONDS, METAL_GOLD, 25 * H, NULL},
    {"lifetime_pass", "Lifetime Pass", "Watch for 100 hours in all", AW_SECONDS, METAL_GOLD, 100 * H, NULL},
    {"roll_credits", "Roll Credits", "Watch 5 videos to the end", AW_FINISHED, METAL_BRONZE, 5, NULL},
    {"regular", "Regular", "Watch 25 different videos", AW_VIDEOS, METAL_SILVER, 25, NULL},
    {"film_buff", "Film Buff", "Watch 100 different videos", AW_VIDEOS, METAL_GOLD, 100, NULL},
    {"feature_length", "Feature Length", "Finish a video longer than an hour", AW_LONGEST, METAL_SILVER, 1 * H, NULL},
    {"matinee", "Matinee", "Watch for 2 hours in one day", AW_BEST_DAY, METAL_SILVER, 2 * H, NULL},
    {"back_again", "Back Again", "Watch on 3 different days", AW_DAYS, METAL_BRONZE, 3, NULL},
    {"same_time", "Same Time Tomorrow", "Watch 5 days in a row", AW_RUN, METAL_SILVER, 5, "snowed_in"},
    {"fixture", "Part of the Furniture", "Watch on 30 different days", AW_DAYS, METAL_GOLD, 30, NULL},
    {"superfan", "Superfan", "Watch 10 videos by one creator", AW_FAN, METAL_SILVER, 10, "basement"},
    {"channel_hopper", "Channel Hopper", "Watch 15 different creators", AW_CREATORS, METAL_SILVER, 15, "beach"},
    {"encore", "Encore", "Watch the same video 3 times", AW_AGAIN, METAL_BRONZE, 3, NULL},
    {"night_owl", "Night Owl", "Watch something after midnight", AW_NIGHT, METAL_BRONZE, 1, NULL},
    {"early_bird", "Early Bird", "Watch something before 7 in the morning", AW_EARLY, METAL_BRONZE, 1, NULL},
    {"eyes_closed", "Eyes Closed", "Listen with Audio only for 30 minutes", AW_AUDIO, METAL_BRONZE, H / 2, NULL},
    {"road_trip", "Road Trip", "Watch for an hour away from home", AW_AWAY, METAL_SILVER, 1 * H, "drive_in"},
    {"packed_lunch", "Packed Lunch", "Watch a video you downloaded", AW_DOWNLOADS, METAL_BRONZE, 1, NULL},
    {"new_curtains", "New Curtains", "Watch in 3 different rooms", AW_ROOMS, METAL_BRONZE, 3, NULL},
    {"order_up", "Order Up", "Serve 50 orders in Sizzle & Fizz", AW_SF_ORDERS, METAL_SILVER, 50, "diner"},
    {"head_chef", "Head Chef", "Win 10 trophies in Sizzle & Fizz", AW_SF_TROPHIES, METAL_GOLD, 10, NULL},
    {"house_rules", "House Rules", "Finish 3 games of Deeds & Dice", AW_DD_GAMES, METAL_SILVER, 3, "game_night"},
    {"landlord", "Landlord", "Win 5 games of Deeds & Dice", AW_DD_WINS, METAL_GOLD, 5, NULL},
    {"triple_bill", "Triple Bill", "Play all three: this, Sizzle & Fizz and Deeds & Dice", AW_APPS, METAL_SILVER, 3, NULL},
    {"final_cut", "Final Cut", "Earn 20 achievements", AW_AWARDS, METAL_GOLD, 20, "orbit"},
};
const int AWARD_COUNT = sizeof AWARDS / sizeof AWARDS[0];

int award_find(const char* id) {
    for (int i = 0; i < AWARD_COUNT; i++)
        if (strcmp(AWARDS[i].id, id) == 0) return i;
    return -1;
}

int award_for_room(const char* room) {
    for (int i = 0; i < AWARD_COUNT; i++)
        if (AWARDS[i].room && strcmp(AWARDS[i].room, room) == 0) return i;
    return -1;
}

uint32_t award_have(const Tally* t, int i) {
    uint32_t v = t->n[AWARDS[i].stat];
    return v < AWARDS[i].need ? v : AWARDS[i].need;
}

int awards_count(uint64_t have) {
    int n = 0;
    for (int i = 0; i < AWARD_COUNT; i++) n += (int)(have >> i & 1);
    return n;
}

int awards_check(Tally* t, uint64_t* have, int* out, int max) {
    int n = 0;
    for (bool more = true; more && n < max;) {  // one can be the twentieth: look again after each round
        more = false;
        t->n[AW_AWARDS] = (uint32_t)awards_count(*have);
        for (int i = 0; i < AWARD_COUNT && n < max; i++) {
            if (*have >> i & 1 || t->n[AWARDS[i].stat] < AWARDS[i].need) continue;
            *have |= 1ULL << i;
            out[n++] = i;
            more = true;
        }
    }
    t->n[AW_AWARDS] = (uint32_t)awards_count(*have);
    return n;
}

void time_text(uint32_t s, char* out, size_t cap) {
    if (s < 60) snprintf(out, cap, "%lu s", (unsigned long)s);
    else if (s < H) snprintf(out, cap, "%lu min", (unsigned long)(s / 60));
    else if (s >= 10 * H || s % H < 60) snprintf(out, cap, "%lu h", (unsigned long)(s / H));
    else snprintf(out, cap, "%lu h %lu min", (unsigned long)(s / H), (unsigned long)(s % H / 60));
}

void award_progress_text(const Tally* t, int i, char* out, size_t cap) {
    uint8_t s = AWARDS[i].stat;
    if (s == AW_SECONDS || s == AW_BEST_DAY || s == AW_LONGEST || s == AW_AUDIO || s == AW_AWAY) {
        char a[24], b[24];
        time_text(award_have(t, i), a, sizeof a);
        time_text(AWARDS[i].need, b, sizeof b);
        snprintf(out, cap, "%s of %s", a, b);
    } else {
        snprintf(out, cap, "%lu of %lu", (unsigned long)award_have(t, i), (unsigned long)AWARDS[i].need);
    }
}

// ---- the sister games ----------------------------------------------------------------------------------

static bool field(const char* text, const char* key, uint32_t* out) {
    size_t n = strlen(key);
    for (const char* p = text; p && *p;) {
        if (strncmp(p, key, n) == 0 && p[n] == '=') {
            *out = (uint32_t)strtoul(p + n + 1, NULL, 10);
            return true;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return false;
}

bool tally_sizzle(Tally* t, const char* text) {
    uint32_t orders, trophies = 0;
    if (!field(text, "orders_served", &orders)) return false;
    field(text, "trophies", &trophies);  // a bit each
    t->n[AW_SF_ORDERS] = orders;
    t->n[AW_SF_TROPHIES] = 0;
    for (int b = 0; b < 32; b++) t->n[AW_SF_TROPHIES] += trophies >> b & 1;
    return true;
}

static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool tally_deeds(Tally* t, const uint8_t* d, size_t n) {
    // "DDPG", a version, how many counts, then the counts: games finished is the first, games won the second.
    if (n < 4 + 2 + 2 * 4 || le32(d) != 0x47504444u || d[4] < 1 || d[5] < 2) return false;
    t->n[AW_DD_GAMES] = le32(d + 6);
    t->n[AW_DD_WINS] = le32(d + 10);
    return true;
}

// Feed data from the server, and how it is written on screen. Pure C, unit-tested on the laptop.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char id[16];
    char title[200];
    char channel[80];
    char channel_id[32];
    int64_t published;  // unix seconds
    int64_t views;
    int duration;  // seconds, 0 = unknown
    int position;  // seconds watched (history), 0 = none
} VideoItem;

typedef struct {
    VideoItem* items;
    int count;
    int next_page;  // -1 when there is no next page
    bool demo;
    bool setup;  // nothing to show until you sign in or subscribe
} FeedPage;

bool feed_parse(const char* json, size_t len, FeedPage* out);
void feed_page_free(FeedPage* page);

// "Kurzgesagt · 3 days ago · 1.2M views" style pieces (Refract content rules:
// numerals, abbreviated units, no exclamation marks).
void format_age(int64_t now, int64_t then, char* out, size_t cap);
void format_views(int64_t views, char* out, size_t cap);
void format_duration(int secs, char* out, size_t cap);

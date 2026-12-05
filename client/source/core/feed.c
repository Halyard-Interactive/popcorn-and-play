#include "feed.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static void copy_str(char* dst, size_t cap, const cJSON* obj, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
    const char* s = cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
    // Truncate on a UTF-8 boundary.
    size_t n = strlen(s);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, s, n);
    dst[n] = 0;
}

static int64_t get_int(const cJSON* obj, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? (int64_t)v->valuedouble : 0;
}

bool feed_parse(const char* json, size_t len, FeedPage* out) {
    memset(out, 0, sizeof(*out));
    out->next_page = -1;
    cJSON* root = cJSON_ParseWithLength(json, len);
    if (!root) return false;
    const cJSON* items = cJSON_GetObjectItemCaseSensitive(root, "items");
    if (!cJSON_IsArray(items)) {
        cJSON_Delete(root);
        return false;
    }
    int n = cJSON_GetArraySize(items);
    out->items = n > 0 ? calloc((size_t)n, sizeof(VideoItem)) : NULL;
    if (n > 0 && !out->items) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON* it;
    cJSON_ArrayForEach(it, items) {
        VideoItem* v = &out->items[out->count];
        copy_str(v->id, sizeof v->id, it, "id");
        if (!v->id[0]) continue;
        copy_str(v->title, sizeof v->title, it, "title");
        copy_str(v->channel, sizeof v->channel, it, "channel");
        copy_str(v->channel_id, sizeof v->channel_id, it, "channel_id");
        v->published = get_int(it, "published");
        v->views = get_int(it, "views");
        v->duration = (int)get_int(it, "duration");
        v->position = (int)get_int(it, "position");
        out->count++;
    }
    const cJSON* next = cJSON_GetObjectItemCaseSensitive(root, "next");
    if (cJSON_IsNumber(next)) out->next_page = next->valueint;
    out->demo = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "demo"));
    out->setup = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "setup"));
    cJSON_Delete(root);
    return true;
}

void feed_page_free(FeedPage* page) {
    free(page->items);
    page->items = NULL;
    page->count = 0;
}

void format_age(int64_t now, int64_t then, char* out, size_t cap) {
    if (then <= 0 || now <= 0) {
        if (cap) out[0] = 0;
        return;
    }
    int64_t d = now - then;
    if (d < 0) d = 0;
    struct { int64_t secs; const char* one; const char* many; } units[] = {
        {365 * 86400, "year", "years"}, {30 * 86400, "month", "months"}, {7 * 86400, "week", "weeks"},
        {86400, "day", "days"}, {3600, "hour", "hours"}, {60, "minute", "minutes"},
    };
    for (size_t i = 0; i < sizeof units / sizeof units[0]; i++) {
        if (d >= units[i].secs) {
            int64_t k = d / units[i].secs;
            snprintf(out, cap, "%lld %s ago", (long long)k, k == 1 ? units[i].one : units[i].many);
            return;
        }
    }
    snprintf(out, cap, "Just now");
}

void format_views(int64_t views, char* out, size_t cap) {
    if (views < 0) views = 0;
    if (views == 1) snprintf(out, cap, "1 view");
    else if (views < 1000) snprintf(out, cap, "%lld views", (long long)views);
    else if (views < 10000) snprintf(out, cap, "%.1fK views", (double)views / 1e3);
    else if (views < 1000000) snprintf(out, cap, "%lldK views", (long long)(views / 1000));
    else if (views < 10000000) snprintf(out, cap, "%.1fM views", (double)views / 1e6);
    else if (views < 1000000000) snprintf(out, cap, "%lldM views", (long long)(views / 1000000));
    else snprintf(out, cap, "%.1fB views", (double)views / 1e9);
    // "1.0K" reads oddly; drop a trailing ".0".
    char* dot = strstr(out, ".0");
    if (dot && (dot[2] == 'K' || dot[2] == 'M' || dot[2] == 'B')) memmove(dot, dot + 2, strlen(dot + 2) + 1);
}

void format_duration(int secs, char* out, size_t cap) {
    if (secs <= 0) {
        if (cap) out[0] = 0;
        return;
    }
    int h = secs / 3600, m = (secs / 60) % 60, s = secs % 60;
    if (h > 0) snprintf(out, cap, "%d:%02d:%02d", h, m, s);
    else snprintf(out, cap, "%d:%02d", m, s);
}

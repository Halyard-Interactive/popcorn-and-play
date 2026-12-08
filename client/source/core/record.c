#include "record.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../app.h"
#include "../player/player.h"
#include "../ui/rooms.h"
#include "cJSON.h"
#include "config.h"
#include "log.h"
#include "worker.h"

#define RECORD APP_DIR "/record.txt"
#define STATS APP_DIR "/stats.json"  // the PC's last answer, for when it's off
#define SIZZLE "sdmc:/3ds/sizzlefizz/save.bin"
#define DEEDS "sdmc:/3ds/ceasedesist/progress.bin"
#define EVERY 300.0f

static WatchStats s_stats;
static Tally s_tally;
static uint64_t s_have;
static int64_t s_when[64];
static uint32_t s_rooms;  // a bit for each room something was watched in
static uint32_t s_downloads;
static int s_new[64], s_new_n;
static float s_next = 1.0f;
static bool s_busy;

const WatchStats* record_stats(void) { return &s_stats; }
const Tally* record_tally(void) { return &s_tally; }
bool record_has(int i) { return i >= 0 && i < AWARD_COUNT && (s_have >> i & 1); }
int64_t record_when(int i) { return record_has(i) ? s_when[i] : 0; }
int record_count(void) { return awards_count(s_have); }

bool record_room_open(int room) {
    if (room < 0 || room >= ROOM_COUNT) return false;
    int a = award_for_room(ROOMS[room].id);
    return a < 0 || record_has(a) || g_config.open_rooms;
}

// ---- the card ----------------------------------------------------------------------------------------

static char* read_file(const char* path, size_t max, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* b = n > 0 && (size_t)n <= max ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) == (size_t)n) {
        b[n] = 0;
        if (len) *len = (size_t)n;
    } else {
        free(b);
        b = NULL;
    }
    fclose(f);
    return b;
}

static void write_run(void* arg, NetCtx* net) {
    (void)net;
    FILE* f = fopen(RECORD ".tmp", "wb");
    if (!f) return;
    size_t n = strlen(arg);
    bool ok = fwrite(arg, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(RECORD);
        rename(RECORD ".tmp", RECORD);
    }
}

static void save(void) {
    size_t cap = 4096, o = 0;
    char* t = malloc(cap);
    if (!t) return;
    o += (size_t)snprintf(t + o, cap - o, "downloads %lu\n", (unsigned long)s_downloads);
    float v[2];
    player_speeds(v);
    o += (size_t)snprintf(t + o, cap - o, "speeds %.0f %.0f\n", (double)v[0], (double)v[1]);
    for (int i = 0; i < ROOM_COUNT; i++)
        if (s_rooms >> i & 1) o += (size_t)snprintf(t + o, cap - o, "room %s\n", ROOMS[i].id);
    for (int i = 0; i < AWARD_COUNT; i++)
        if (record_has(i)) o += (size_t)snprintf(t + o, cap - o, "award %s %lld\n", AWARDS[i].id, (long long)s_when[i]);
    if (!job_submit(Q_BULK, write_run, free, t)) {
        write_run(t, NULL);
        free(t);
    }
}

static void u32_of(uint32_t* out, const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(v) && v->valuedouble >= 0) *out = (uint32_t)v->valuedouble;
}

static void str_of(char* out, size_t cap, const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    snprintf(out, cap, "%s", cJSON_IsString(v) && v->valuestring ? v->valuestring : "");
}

static bool take_stats(const char* text) {
    cJSON* o = cJSON_Parse(text);
    if (!cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(o, "seconds"))) {
        cJSON_Delete(o);
        return false;
    }
    WatchStats s = {.known = true};
    u32_of(&s.seconds, o, "seconds");
    u32_of(&s.week, o, "week_s");
    u32_of(&s.today, o, "today_s");
    u32_of(&s.videos, o, "videos");
    u32_of(&s.finished, o, "finished");
    u32_of(&s.days, o, "days");
    u32_of(&s.run, o, "run");
    u32_of(&s.best_run, o, "best_run");
    u32_of(&s.best_day, o, "best_day_s");
    u32_of(&s.creators, o, "creators");
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(o, "last7"), *v;
    for (int i = 0; i < 7 && i < cJSON_GetArraySize(w); i++) s.last7[i] = (uint32_t)cJSON_GetArrayItem(w, i)->valuedouble;
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(o, "weekday"))) s.weekday = v->valueint % 7;
    if (cJSON_IsNumber(v = cJSON_GetObjectItemCaseSensitive(o, "since"))) s.since = (int64_t)v->valuedouble;
    const cJSON* t = cJSON_GetObjectItemCaseSensitive(o, "top_video");
    if (cJSON_IsObject(t)) {
        str_of(s.top_id, sizeof s.top_id, t, "id");
        str_of(s.top_title, sizeof s.top_title, t, "title");
        str_of(s.top_channel, sizeof s.top_channel, t, "channel");
        u32_of(&s.top_s, t, "seconds");
    }
    t = cJSON_GetObjectItemCaseSensitive(o, "top_creator");
    if (cJSON_IsObject(t)) {
        uint32_t n = 0;
        str_of(s.fan, sizeof s.fan, t, "name");
        u32_of(&s.fan_s, t, "seconds");
        u32_of(&n, t, "videos");
        s.fan_videos = (int)n;
    }
    s_stats = s;
    static const struct {
        uint8_t stat;
        const char* key;
    } FROM[] = {{AW_VIDEOS, "videos"}, {AW_SECONDS, "seconds"}, {AW_FINISHED, "finished"}, {AW_BEST_DAY, "best_day_s"}, {AW_LONGEST, "longest_s"},
                {AW_DAYS, "days"},     {AW_RUN, "best_run"},     {AW_CREATORS, "creators"}, {AW_FAN, "fan"},            {AW_AGAIN, "again"},
                {AW_NIGHT, "night"},   {AW_EARLY, "early"},      {AW_AUDIO, "audio_s"},     {AW_AWAY, "away_s"}};
    for (size_t i = 0; i < sizeof FROM / sizeof FROM[0]; i++) u32_of(&s_tally.n[FROM[i].stat], o, FROM[i].key);
    cJSON_Delete(o);
    return true;
}

static void take_games(const char* sizzle, const uint8_t* deeds, size_t deeds_n) {
    uint32_t apps = 1;
    if (sizzle && tally_sizzle(&s_tally, sizzle)) apps += s_tally.n[AW_SF_ORDERS] > 0;
    if (deeds && tally_deeds(&s_tally, deeds, deeds_n)) apps += s_tally.n[AW_DD_GAMES] > 0;
    s_tally.n[AW_APPS] = apps;
}

// Anything new?
static void check(void) {
    s_tally.n[AW_DOWNLOADS] = s_downloads;
    s_tally.n[AW_ROOMS] = 0;
    for (int i = 0; i < ROOM_COUNT; i++) s_tally.n[AW_ROOMS] += s_rooms >> i & 1;
    int got[64], n = awards_check(&s_tally, &s_have, got, 64);
    for (int i = 0; i < n; i++) {
        s_when[got[i]] = (int64_t)time(NULL);
        if (s_new_n < 64) s_new[s_new_n++] = got[i];
        log_printf("award: %s", AWARDS[got[i]].id);
    }
    if (n) save();
}

void record_init(void) {
    char* t = read_file(RECORD, 8192, NULL);
    for (char* line = t ? strtok(t, "\n") : NULL; line; line = strtok(NULL, "\n")) {
        char id[32];
        long long when = 0;
        unsigned long n;
        if (sscanf(line, "award %31s %lld", id, &when) >= 1) {
            int i = award_find(id);
            if (i >= 0) s_have |= 1ULL << i, s_when[i] = when;
        } else if (sscanf(line, "room %31s", id) == 1) {
            int i = room_find(id);
            if (i >= 0) s_rooms |= 1u << i;
        } else if (sscanf(line, "downloads %lu", &n) == 1) {
            s_downloads = (uint32_t)n;
        } else if (strncmp(line, "speeds ", 7) == 0) {
            float v[2] = {0, 0};
            sscanf(line + 7, "%f %f", &v[0], &v[1]);
            player_set_speeds(v);
        }
    }
    free(t);
    t = read_file(STATS, 8192, NULL);
    if (t) take_stats(t);
    free(t);
    s_tally.n[AW_AWARDS] = (uint32_t)record_count();
    s_tally.n[AW_APPS] = 1;
}

// ---- keeping up ------------------------------------------------------------------------------------------

typedef struct {
    bool ask;
    char *stats, *sizzle, *deeds;
    size_t deeds_n;
} LookJob;

static void look_run(void* arg, NetCtx* net) {
    LookJob* j = arg;
    j->sizzle = read_file(SIZZLE, 65536, NULL);
    j->deeds = read_file(DEEDS, 4096, &j->deeds_n);
    if (!j->ask) return;
    HttpResp r;
    if (net_get(net, "/stats", &r, 8000) && r.data) {  // (a PC program before 1.1 doesn't have it)
        j->stats = r.data;
        r.data = NULL;
        FILE* f = fopen(STATS, "wb");
        if (f) {
            fputs(j->stats, f);
            fclose(f);
        }
    }
    http_resp_free(&r);
}

static void look_done(void* arg) {
    LookJob* j = arg;
    s_busy = false;
    take_games(j->sizzle, (const uint8_t*)j->deeds, j->deeds_n);
    if (j->stats) take_stats(j->stats);
    check();
    free(j->stats);
    free(j->sizzle);
    free(j->deeds);
    free(j);
}

void record_refresh(void) {
    if (s_next > g_time + 2.0f) s_next = g_time + 2.0f;
}

void record_tick(void) {
    // What this 3DS alone knows: in which room, and whether from the card.
    static char counted[16];
    static PlayerState was;
    PlayerState st = player_state();
    const PlayerInfo* in = player_info();
    if (st == PL_PLAYING && player_started() && strcmp(counted, in->id) != 0 && player_position() > 5.0f) {
        snprintf(counted, sizeof counted, "%s", in->id);
        bool news = !(s_rooms >> room_shown() & 1);
        s_rooms |= 1u << room_shown();
        if (in->offline) s_downloads++, news = true;
        check();
        if (news) save();
    }
    if (was != PL_IDLE && st == PL_IDLE) {
        counted[0] = 0;
        record_refresh();
        save();  // how fast the connection was
    }
    was = st;
    if (s_busy || g_time < s_next || player_hungry() || (!g_server.checked && g_time < 20.0f)) return;
    LookJob* j = calloc(1, sizeof *j);
    if (!j) return;
    s_next = g_time + EVERY;
    s_busy = true;
    j->ask = g_server.online && config_is_paired();
    if (!job_submit(Q_BULK, look_run, look_done, j)) {
        s_busy = false;
        free(j);
    }
}

int record_waiting(void) { return s_new_n; }

int record_take_new(void) {
    if (!s_new_n) return -1;
    int i = s_new[0];
    memmove(s_new, s_new + 1, (size_t)--s_new_n * sizeof s_new[0]);
    return i;
}

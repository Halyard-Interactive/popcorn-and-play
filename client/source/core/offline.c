#include "offline.h"

#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../app.h"
#include "../ui/draw.h"
#include "../ui/theme.h"
#include "ui.h"
#include "../player/player.h"
#include "cJSON.h"
#include "log.h"
#include "net.h"
#include "worker.h"

#define NQ 5
static const char* QKEYS[NQ] = {"ultra", "high", "std", "low", "audio"};  // best first
static const char* QNAMES[NQ] = {"Ultra", "High", "Standard", "Data saver", "Audio only"};
static const int QKBPS[NQ] = {2100, 1500, 800, 420, 130};  // typical, picture and sound (the server's KBPS)
#define SPACE_MARGIN (24ull * 1024 * 1024)  // never fill the card to the brim
#define MAX_DELETES 8

typedef struct {
    OffItem it;
    int64_t made;  // when it was made (newest first)
    u64 asked;     // tick it was asked for here (shown until the PC lists it)
} Entry;

static LightLock s_mx;
static Entry s_items[OFFLINE_MAX];
static int s_n;
static volatile unsigned s_rev;
static Thread s_thread;
static volatile bool s_quit, s_poke;
static char s_delete[MAX_DELETES][24];  // "<id>_<quality>" folders for the thread to delete
static bool s_delete_saved[MAX_DELETES]; // it was on the card (tell the PC "removed"), else stop it there ("forget")
static int s_ndelete;
static char s_toast[96];  // a message for the screen (this thread can't show one itself)
static bool s_toast_on;

static void toast_later(const char* msg) {
    LightLock_Lock(&s_mx);
    snprintf(s_toast, sizeof s_toast, "%s", msg);
    s_toast_on = true;
    LightLock_Unlock(&s_mx);
}

bool offline_take_toast(char* out, size_t cap) {
    bool on = false;
    LightLock_Lock(&s_mx);
    if (s_toast_on) {
        snprintf(out, cap, "%s", s_toast);
        s_toast_on = false;
        on = true;
    }
    LightLock_Unlock(&s_mx);
    return on;
}

static int qindex(const char* q) {
    for (int i = 0; i < NQ; i++)
        if (strcmp(q, QKEYS[i]) == 0) return i;
    return -1;
}

const char* offline_quality_name(const char* q) {
    int i = qindex(q);
    return i >= 0 ? QNAMES[i] : q;
}

u64 offline_estimate(float duration_s, const char* quality) {
    int i = qindex(quality);
    return (u64)(duration_s > 0 ? duration_s : 0) * (u64)(i >= 0 ? QKBPS[i] : 800) * 1000ull / 8ull;
}

void offline_dir(const char* id, const char* quality, char* out, size_t cap) {
    snprintf(out, cap, OFFLINE_DIR "/%s_%s", id, quality);
}

static bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static char* read_small(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = n > 0 && n < 256 * 1024 ? malloc((size_t)n + 1) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) {
        buf[n] = 0;
        if (len) *len = (size_t)n;
    } else {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    return buf;
}

static void copy_json_str(char* dst, size_t cap, const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    snprintf(dst, cap, "%s", cJSON_IsString(v) && v->valuestring ? v->valuestring : "");
}

static double json_num(const cJSON* o, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : 0;
}

float offline_position(const char* id, const char* quality) {
    char path[128];
    snprintf(path, sizeof path, OFFLINE_DIR "/%s_%s/pos", id, quality);
    char* s = read_small(path, NULL);
    float pos = s ? (float)atof(s) : 0.0f;
    free(s);
    return pos > 0 ? pos : 0;
}

void offline_save_position(const char* id, const char* quality, float seconds) {
    char path[128];
    snprintf(path, sizeof path, OFFLINE_DIR "/%s_%s/pos", id, quality);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "%.1f", seconds);
    fclose(f);
}

static void remove_tree(const char* dir) {
    DIR* d = opendir(dir);
    if (d) {
        struct dirent* e;
        char path[256];
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            remove(path);
        }
        closedir(d);
    }
    rmdir(dir);
}

// ---- the list --------------------------------------------------------------------------------------

// What's on the card (complete downloads), read fresh; the PC's ones on their way are kept.
static void scan_card(void) {
    static Entry found[OFFLINE_MAX];
    int nf = 0;
    mkdir(OFFLINE_DIR, 0777);
    DIR* d = opendir(OFFLINE_DIR);
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)) != NULL && nf < OFFLINE_MAX) {
            const char* name = e->d_name;
            const char* us = strrchr(name, '_');
            if (name[0] == '.' || !us || strstr(name, ".part") || us - name < 6 || us - name > 15) continue;
            char dir[128], path[160];
            snprintf(dir, sizeof dir, OFFLINE_DIR "/%s", name);
            snprintf(path, sizeof path, "%s/done", dir);
            if (!exists(path)) continue;
            snprintf(path, sizeof path, "%s/info.json", dir);
            size_t len = 0;
            char* text = read_small(path, &len);
            cJSON* root = text ? cJSON_ParseWithLength(text, len) : NULL;
            free(text);
            if (!root) continue;
            Entry* x = &found[nf];
            memset(x, 0, sizeof *x);
            snprintf(x->it.v.id, sizeof x->it.v.id, "%.*s", (int)(us - name), name);
            snprintf(x->it.quality, sizeof x->it.quality, "%s", us + 1);
            copy_json_str(x->it.v.title, sizeof x->it.v.title, root, "title");
            copy_json_str(x->it.v.channel, sizeof x->it.v.channel, root, "channel");
            copy_json_str(x->it.v.channel_id, sizeof x->it.v.channel_id, root, "channel_id");
            x->it.v.duration = (int)json_num(root, "duration");
            x->it.v.published = (int64_t)json_num(root, "published");
            x->it.v.views = (int64_t)json_num(root, "views");
            x->it.size = (u64)json_num(root, "size");
            x->made = (int64_t)json_num(root, "made_at");
            x->it.state = OFF_SAVED;
            x->it.progress = 1.0f;
            cJSON_Delete(root);
            x->it.v.position = (int)offline_position(x->it.v.id, x->it.quality);
            if (qindex(x->it.quality) >= 0) nf++;
        }
        closedir(d);
    }
    // Newest first.
    for (int i = 1; i < nf; i++)
        for (int j = i; j > 0 && found[j].made > found[j - 1].made; j--) {
            Entry t = found[j];
            found[j] = found[j - 1];
            found[j - 1] = t;
        }
    LightLock_Lock(&s_mx);
    static Entry keep[OFFLINE_MAX];
    int nk = 0;
    for (int i = 0; i < s_n; i++)
        if (s_items[i].it.state != OFF_SAVED) keep[nk++] = s_items[i];
    s_n = 0;
    for (int i = 0; i < nk && s_n < OFFLINE_MAX; i++) {
        bool dup = false;
        for (int j = 0; j < nf && !dup; j++)
            dup = !strcmp(found[j].it.v.id, keep[i].it.v.id) && !strcmp(found[j].it.quality, keep[i].it.quality);
        if (!dup) s_items[s_n++] = keep[i];
    }
    for (int j = 0; j < nf && s_n < OFFLINE_MAX; j++) s_items[s_n++] = found[j];
    s_rev++;
    LightLock_Unlock(&s_mx);
}

int offline_list(OffItem* out, int cap) {
    LightLock_Lock(&s_mx);
    int n = s_n < cap ? s_n : cap;
    for (int i = 0; i < n; i++) out[i] = s_items[i].it;
    LightLock_Unlock(&s_mx);
    return n;
}

unsigned offline_rev(void) { return s_rev; }

int offline_saved_count(void) {
    int c = 0;
    LightLock_Lock(&s_mx);
    for (int i = 0; i < s_n; i++) c += s_items[i].it.state == OFF_SAVED;
    LightLock_Unlock(&s_mx);
    return c;
}

static int find_locked(const char* id, const char* quality) {
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_items[i].it.v.id, id) && !strcmp(s_items[i].it.quality, quality)) return i;
    return -1;
}

static bool saved_locked(const char* id, const char* quality) {
    int i = find_locked(id, quality);
    return i >= 0 && s_items[i].it.state == OFF_SAVED;
}

bool offline_find(const char* id, char* quality, size_t cap) {
    bool found = false;
    LightLock_Lock(&s_mx);
    for (int q = 0; q < NQ && !found; q++) {
        if (saved_locked(id, QKEYS[q])) {
            snprintf(quality, cap, "%s", QKEYS[q]);
            found = true;
        }
    }
    LightLock_Unlock(&s_mx);
    return found;
}

bool offline_state(const char* id, OffState* state, float* progress, char* quality, size_t cap) {
    int best = -1;
    LightLock_Lock(&s_mx);
    for (int i = 0; i < s_n; i++) {
        if (strcmp(s_items[i].it.v.id, id) != 0) continue;
        if (best < 0 || s_items[i].it.state < s_items[best].it.state) best = i;  // saved beats on its way
    }
    if (best >= 0) {
        *state = s_items[best].it.state;
        *progress = s_items[best].it.progress;
        snprintf(quality, cap, "%s", s_items[best].it.quality);
    }
    LightLock_Unlock(&s_mx);
    return best >= 0;
}

void offline_storage(u64* free_bytes, u64* total_bytes, u64* used_bytes) {
    FS_ArchiveResource res;
    *free_bytes = *total_bytes = 0;
    if (R_SUCCEEDED(FSUSER_GetArchiveResource(&res, SYSTEM_MEDIATYPE_SD))) {
        *free_bytes = (u64)res.freeClusters * res.clusterSize;
        *total_bytes = (u64)res.totalClusters * res.clusterSize;
    }
    u64 used = 0;
    LightLock_Lock(&s_mx);
    for (int i = 0; i < s_n; i++)
        if (s_items[i].it.state == OFF_SAVED) used += s_items[i].it.size;
    LightLock_Unlock(&s_mx);
    *used_bytes = used;
}

void offline_poke(void) { s_poke = true; }

// ---- asking the PC -----------------------------------------------------------------------------------

static void url_enc(char* out, size_t cap, const char* in) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)in; *p && o + 4 < cap; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
            *p == '.') {
            out[o++] = (char)*p;
        } else {
            out[o++] = '%';
            out[o++] = hex[*p >> 4];
            out[o++] = hex[*p & 15];
        }
    }
    out[o] = 0;
}

typedef struct {
    char path[700];
    bool post, ok;
} AskJob;

static void ask_run(void* arg, NetCtx* net) {
    AskJob* j = arg;
    HttpResp r;
    j->ok = net_post(net, j->path, "text/plain", "", 0, &r, 10000);
    http_resp_free(&r);
}

static void ask_done(void* arg) {
    AskJob* j = arg;
    if (!j->ok) app_toast("Couldn't reach your PC to start the download", ui_ic_alert_idx, TH_INK_WARN);
    offline_poke();
    free(j);
}

bool offline_request(const VideoItem* v, const char* quality) {
    if (qindex(quality) < 0) return false;
    LightLock_Lock(&s_mx);
    int i = find_locked(v->id, quality);
    if (i >= 0 && s_items[i].it.state != OFF_FAILED) {
        LightLock_Unlock(&s_mx);
        return false;  // here already, or on its way
    }
    if (i < 0 && s_n < OFFLINE_MAX) {  // in the list at once, at the top
        memmove(&s_items[1], &s_items[0], sizeof s_items[0] * (size_t)s_n);
        s_n++;
        i = 0;
    }
    if (i >= 0) {
        Entry* x = &s_items[i];
        memset(x, 0, sizeof *x);
        x->it.v = *v;
        x->it.v.position = 0;
        snprintf(x->it.quality, sizeof x->it.quality, "%s", quality);
        x->it.state = OFF_QUEUED;
        x->it.size = offline_estimate((float)v->duration, quality);
        x->made = 1LL << 62;
        x->asked = svcGetSystemTick();
        s_rev++;
    }
    LightLock_Unlock(&s_mx);
    AskJob* j = calloc(1, sizeof *j);
    if (!j) return true;
    char title[400], channel[160];
    url_enc(title, sizeof title, v->title);
    url_enc(channel, sizeof channel, v->channel);
    snprintf(j->path, sizeof j->path, "/offline/%s?quality=%s&title=%s&channel=%s&duration=%d", v->id, quality, title,
             channel, v->duration);
    if (!job_submit(Q_API, ask_run, ask_done, j)) free(j);
    return true;
}

void offline_delete(const char* id, const char* quality) {
    LightLock_Lock(&s_mx);
    int i = find_locked(id, quality);
    bool was_saved = i >= 0 && s_items[i].it.state == OFF_SAVED;
    if (i >= 0) {
        memmove(&s_items[i], &s_items[i + 1], sizeof s_items[0] * (size_t)(s_n - i - 1));
        s_n--;
        s_rev++;
    }
    if (s_ndelete < MAX_DELETES) {
        snprintf(s_delete[s_ndelete], sizeof s_delete[0], "%s_%s", id, quality);
        s_delete_saved[s_ndelete] = was_saved;
        s_ndelete++;
    }
    LightLock_Unlock(&s_mx);
    s_poke = true;
}

// ---- the copier ---------------------------------------------------------------------------------------

typedef struct {
    FILE* f;
    u64 done, total;  // bytes, across the download's files
    int item;         // for progress (index may move: matched again by id)
    char id[16], quality[8];
    u64 last_note;
} Copy;

static void note_progress(const char* id, const char* quality, OffState state, float progress, const char* error) {
    LightLock_Lock(&s_mx);
    int i = find_locked(id, quality);
    if (i >= 0) {
        s_items[i].it.state = state;
        s_items[i].it.progress = progress;
        snprintf(s_items[i].it.error, sizeof s_items[i].it.error, "%s", error ? error : "");
        s_rev++;
    }
    LightLock_Unlock(&s_mx);
}

static bool copy_sink(const void* data, size_t len, void* user) {
    Copy* c = user;
    if (fwrite(data, 1, len, c->f) != len) return false;
    c->done += len;
    u64 now = svcGetSystemTick();
    if (now - c->last_note > SYSCLOCK_ARM11 / 4) {
        c->last_note = now;
        note_progress(c->id, c->quality, OFF_COPYING, c->total ? (float)c->done / (float)c->total : 0, NULL);
    }
    return !s_quit;
}

static void tell_pc(NetCtx* net, const char* id, const char* quality, const char* what) {
    char path[96];
    snprintf(path, sizeof path, "/offline/%s/%s/%s", id, quality, what);
    HttpResp r;
    net_post(net, path, "text/plain", "", 0, &r, 8000);
    http_resp_free(&r);
}

// Copy one ready download to the card. Partial files carry on where they stopped.
static void copy_one(NetCtx* net, const char* id, const char* quality, const cJSON* files) {
    char dir[128], final[128];
    snprintf(final, sizeof final, OFFLINE_DIR "/%s_%s", id, quality);
    snprintf(dir, sizeof dir, "%s.part", final);
    mkdir(OFFLINE_DIR, 0777);
    mkdir(dir, 0777);
    Copy c;
    memset(&c, 0, sizeof c);
    snprintf(c.id, sizeof c.id, "%s", id);
    snprintf(c.quality, sizeof c.quality, "%s", quality);
    u64 need = 0;
    const cJSON* f;
    cJSON_ArrayForEach(f, files) {
        char path[192], name[64];
        copy_json_str(name, sizeof name, f, "name");
        u64 size = (u64)json_num(f, "size");
        c.total += size;
        snprintf(path, sizeof path, "%s/%s", dir, name);
        struct stat st;
        u64 have = stat(path, &st) == 0 ? (u64)st.st_size : 0;
        c.done += have > size ? size : have;
        need += size > have ? size - have : 0;
    }
    u64 freeb, total, used;
    offline_storage(&freeb, &total, &used);
    if (freeb < need + SPACE_MARGIN) {
        char msg[64];
        snprintf(msg, sizeof msg, "Not enough space on the SD card (needs %llu MB)",
                 (unsigned long long)((need + SPACE_MARGIN) >> 20));
        note_progress(id, quality, OFF_READY, 0, msg);
        return;
    }
    cJSON_ArrayForEach(f, files) {
        char path[192], name[64], url[160];
        copy_json_str(name, sizeof name, f, "name");
        u64 size = (u64)json_num(f, "size");
        if (strchr(name, '/') || strchr(name, '\\') || name[0] == '.') return;  // only plain names
        snprintf(path, sizeof path, "%s/%s", dir, name);
        struct stat st;
        u64 have = stat(path, &st) == 0 ? (u64)st.st_size : 0;
        if (have == size) continue;
        if (have > size) {
            remove(path);
            have = 0;
        }
        c.f = fopen(path, have ? "ab" : "wb");
        if (!c.f) {
            note_progress(id, quality, OFF_READY, 0, "Couldn't write to the SD card");
            return;
        }
        setvbuf(c.f, NULL, _IOFBF, 64 * 1024);
        snprintf(url, sizeof url, "/offline/%s/%s/%s", id, quality, name);
        HttpResp r;
        bool ok = net_get_stream_from(net, url, have, copy_sink, &c, &r, 600000);
        fclose(c.f);
        c.f = NULL;
        if (!ok) {
            log_printf("offline: copying %s/%s stopped (HTTP %ld curl %d); carries on later", id, name, r.status, r.curl_code);
            note_progress(id, quality, OFF_READY, c.total ? (float)c.done / (float)c.total : 0, NULL);
            return;
        }
    }
    // Complete: mark it, move it into place, tell the PC (which then deletes its copy).
    char done[160];
    snprintf(done, sizeof done, "%s/done", dir);
    FILE* m = fopen(done, "wb");
    if (m) fclose(m);
    if (exists(final)) remove_tree(final);
    if (rename(dir, final) != 0) {
        note_progress(id, quality, OFF_READY, 0, "Couldn't finish saving on the SD card");
        return;
    }
    log_printf("offline: %s (%s) saved, %llu KB", id, quality, (unsigned long long)(c.total >> 10));
    tell_pc(net, id, quality, "saved");
    scan_card();
    toast_later("Download saved: it plays with no internet");
}

static OffState state_of(const char* s) {
    if (!strcmp(s, "ready")) return OFF_READY;
    if (!strcmp(s, "converting")) return OFF_CONVERTING;
    if (!strcmp(s, "failed")) return OFF_FAILED;
    return OFF_QUEUED;
}

bool offline_streaming(void) {
    PlayerState st = player_state();
    return (st == PL_OPENING || st == PL_BUFFERING || st == PL_PLAYING) && !player_info()->offline;
}

// One look at the PC's list: what to show, delete, copy.
static void sync_pc(NetCtx* net) {
    u64 freeb, total, used;
    offline_storage(&freeb, &total, &used);
    char path[128];
    snprintf(path, sizeof path, "/offline?free=%llu&total=%llu&used=%llu", (unsigned long long)freeb,
             (unsigned long long)total, (unsigned long long)used);
    HttpResp r;
    if (!net_get(net, path, &r, 10000)) {
        http_resp_free(&r);
        return;
    }
    cJSON* root = cJSON_ParseWithLength(r.data, r.len);
    http_resp_free(&r);
    if (!root) return;
    static Entry remote[OFFLINE_MAX];
    int nr = 0;
    bool rescan = false;
    char copy_id[16] = "", copy_q[8] = "";
    cJSON* copy_files = NULL;
    const cJSON* it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(root, "items")) {
        char id[16], q[8], st[16];
        copy_json_str(id, sizeof id, it, "id");
        copy_json_str(q, sizeof q, it, "quality");
        copy_json_str(st, sizeof st, it, "state");
        if (qindex(q) < 0 || !id[0]) continue;
        bool mine = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "saved"));
        bool remove_it = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "remove"));
        LightLock_Lock(&s_mx);
        bool here = saved_locked(id, q);
        LightLock_Unlock(&s_mx);
        char dir[128];
        offline_dir(id, q, dir, sizeof dir);
        if (remove_it) {  // removed on the website
            if (here) {
                remove_tree(dir);
                rescan = true;
                toast_later("A download was removed from the website");
            }
            tell_pc(net, id, q, "removed");
            continue;
        }
        if (here) continue;
        if (mine) {  // the PC thinks this card has it, but it's gone (deleted some other way)
            tell_pc(net, id, q, "removed");
            continue;
        }
        if (!strcmp(st, "saved") || nr >= OFFLINE_MAX) continue;  // on another 3DS
        Entry* x = &remote[nr++];
        memset(x, 0, sizeof *x);
        snprintf(x->it.v.id, sizeof x->it.v.id, "%s", id);
        snprintf(x->it.quality, sizeof x->it.quality, "%s", q);
        copy_json_str(x->it.v.title, sizeof x->it.v.title, it, "title");
        copy_json_str(x->it.v.channel, sizeof x->it.v.channel, it, "channel");
        x->it.v.duration = (int)json_num(it, "duration");
        x->it.state = state_of(st);
        x->it.progress = (float)json_num(it, "progress");
        x->it.size = (u64)json_num(it, "size");
        if (x->it.state != OFF_READY) x->it.size = (u64)json_num(it, "estimate");
        copy_json_str(x->it.error, sizeof x->it.error, it, "error");
        x->made = 1LL << 62;  // on its way: at the top
        if (x->it.state == OFF_READY && !copy_id[0]) {
            snprintf(copy_id, sizeof copy_id, "%s", id);
            snprintf(copy_q, sizeof copy_q, "%s", q);
            copy_files = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(it, "files"), true);
        }
    }
    cJSON_Delete(root);
    // The list: the PC's ones on their way (keeping copy progress shown here), then what's saved.
    LightLock_Lock(&s_mx);
    for (int i = 0; i < nr; i++) {
        int k = find_locked(remote[i].it.v.id, remote[i].it.quality);
        if (k >= 0 && s_items[k].it.state == OFF_COPYING) {
            remote[i].it.state = OFF_COPYING;
            remote[i].it.progress = s_items[k].it.progress;
        }
        if (k >= 0 && remote[i].it.state == OFF_READY && s_items[k].it.error[0])
            snprintf(remote[i].it.error, sizeof remote[i].it.error, "%s", s_items[k].it.error);
    }
    static Entry saved[OFFLINE_MAX];
    int ns = 0;
    for (int i = 0; i < s_n; i++)
        if (s_items[i].it.state == OFF_SAVED) saved[ns++] = s_items[i];
    // Asked for here a moment ago but not on the PC's list yet: keep showing it.
    for (int i = 0; i < s_n && nr < OFFLINE_MAX; i++) {
        if (s_items[i].it.state != OFF_QUEUED) continue;
        bool listed = false;
        for (int j = 0; j < nr && !listed; j++)
            listed = !strcmp(remote[j].it.v.id, s_items[i].it.v.id) && !strcmp(remote[j].it.quality, s_items[i].it.quality);
        if (!listed && s_items[i].asked && svcGetSystemTick() - s_items[i].asked < 30ull * SYSCLOCK_ARM11)
            remote[nr++] = s_items[i];
    }
    s_n = 0;
    for (int i = 0; i < nr; i++) s_items[s_n++] = remote[i];
    for (int i = 0; i < ns && s_n < OFFLINE_MAX; i++) s_items[s_n++] = saved[i];
    s_rev++;
    LightLock_Unlock(&s_mx);
    if (rescan) scan_card();
    // Copy one (not while a video streams: it would take the connection from it).
    if (copy_id[0] && copy_files && !offline_streaming()) copy_one(net, copy_id, copy_q, copy_files);
    cJSON_Delete(copy_files);
}

static void do_deletes(NetCtx* net) {
    for (;;) {
        char name[24];
        bool was_saved;
        LightLock_Lock(&s_mx);
        if (s_ndelete == 0) {
            LightLock_Unlock(&s_mx);
            return;
        }
        s_ndelete--;
        snprintf(name, sizeof name, "%s", s_delete[s_ndelete]);
        was_saved = s_delete_saved[s_ndelete];
        LightLock_Unlock(&s_mx);
        char dir[128];
        snprintf(dir, sizeof dir, OFFLINE_DIR "/%s", name);
        remove_tree(dir);
        snprintf(dir, sizeof dir, OFFLINE_DIR "/%s.part", name);
        remove_tree(dir);
        const char* us = strrchr(name, '_');
        if (us && g_server.online) {
            char id[16], q[8];
            snprintf(id, sizeof id, "%.*s", (int)(us - name), name);
            snprintf(q, sizeof q, "%s", us + 1);
            tell_pc(net, id, q, was_saved ? "removed" : "forget");  // forget: stop it on the PC too
        }
    }
}

static void copier(void* arg) {
    (void)arg;
    NetCtx* net = net_ctx_new();
    scan_card();
    float wait = 1.0f;
    while (!s_quit) {
        do_deletes(net);
        if (!s_poke && wait > 0) {
            svcSleepThread(100 * 1000 * 1000);
            wait -= 0.1f;
            continue;
        }
        s_poke = false;
        wait = 4.0f;
        if (!g_server.online || !net) continue;
        sync_pc(net);
    }
    net_ctx_free(net);
}

void offline_init(void) {
    LightLock_Init(&s_mx);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_thread = threadCreate(copier, NULL, 32 * 1024, prio + 3, 2, false);
    if (!s_thread) s_thread = threadCreate(copier, NULL, 32 * 1024, prio + 3, -2, false);
}

void offline_exit(void) {
    s_quit = true;
    if (s_thread && R_SUCCEEDED(threadJoin(s_thread, 3ULL * 1000 * 1000 * 1000))) threadFree(s_thread);
    s_thread = NULL;
}

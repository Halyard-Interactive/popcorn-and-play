// The lists: Subscriptions, Search, Watch Later, History and Downloads, each its own list on the bottom
// screen; the highlighted video on the living room's television on the top screen.
//   A play   X save to Watch Later (remove, in Later and History)   Y search   B the title screen
//   L/R tabs   SELECT settings   touch: tabs, rows, pull down to refresh
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../core/config.h"
#include "../../core/watchdog.h"
#include "../../core/feed.h"
#include "../../core/offline.h"
#include "../../core/log.h"
#include "../../core/quality.h"
#include "../../core/sfx.h"
#include "../../core/update.h"
#include "../../core/worker.h"
#include "../../player/player.h"
#include "../accent.h"
#include "../anim.h"
#include "../draw.h"
#include "../rooms.h"
#include "../hints.h"
#include "../menu.h"
#include "../pics.h"
#include "../scroll.h"
#include "../tex.h"
#include "../text.h"
#include "screens.h"
#include "ui.h"

#define FEED_CACHE CACHE_DIR "/feed.json"
#define MAX_ITEMS 100

// Bottom screen layout
#define HEADER_H 44.0f
#define LIST_TOP 48.0f
#define SEARCH_H 42.0f  // the search field above the results
#define ROW_H 71.0f     // a card of 64, and the gap to the next: two fill the screen between header and tabs
#define CARD_H 64.0f
#define CARD_W 298.0f
#define FOOTER_H 46.0f
#define THUMB_W 96
#define THUMB_H 54
#define THUMB_X 12.0f
#define TEXT_X 116.0f
#define TEXT_W (8.0f + CARD_W - 8.0f - TEXT_X)
#define TB_Y 190.0f  // the tabs
#define TB_H 44.0f
#define TB_STEP 61.4f
#define TB_W 58.0f
#define LIST_BOTTOM_PAD 60.0f

// Top screen layout: the television (pics.h), the title card under it, the button line
#define HERO_W TV_W
#define HERO_H TV_H
#define CAP_Y 173.0f
#define CAP_H 43.0f
#define HERO_SLOTS 6

enum { TAB_SUBS = HOME_SUBS, TAB_SEARCH, TAB_LATER, TAB_HISTORY, TAB_DOWNLOADS, TAB_N };

typedef struct {
    VideoItem v;
    Label title, meta, length;
    bool labeled;
    float born;  // when it arrived: rows fade and rise in, one after another
} Row;

typedef struct {
    Row rows[MAX_ITEMS];
    Thumb thumb[MAX_ITEMS];
    unsigned thumb_gen[MAX_ITEMS];
    int count;
    C2D_TextBuf buf;
    Scroller scroll;
    int sel;
    Spring hl;
    bool loading, refreshing, loaded;
    int next_page;
    bool demo;
    bool setup;     // Subscriptions: show the sign-in guide
    bool unpaired;  // the server doesn't know this 3DS: show how to pair
    unsigned req;  // bumped to drop answers to older requests (a new search)
    char error[96];
    Label err_sub;
    C2D_TextBuf err_buf;
} List;

typedef struct {
    char id[16];
    Thumb hero;
    unsigned gen;
    float used;
} HeroSlot;

// ---- state ----------------------------------------------------------------------------------------

static List s_lists[TAB_N];
static HeroSlot s_hero[HERO_SLOTS];
static C2D_TextBuf s_hero_buf[2];
static Label s_hero_title[2], s_hero_meta[2];
static VideoItem s_hero_v[2];  // the two heroes (current, outgoing) by label slot
static int s_hero_slot;        // label slot of the current hero
static bool s_hero_has[2];
static Spring s_hero_fade;

static int s_tab, s_tab_prev;
static Spring s_tab_t, s_lens;
static bool s_back_down;
static C2D_TextBuf s_static_buf, s_query_buf;
static Label s_tab_label[TAB_N], s_tab_title[TAB_N];
static Label s_empty_title[TAB_N], s_empty_sub[TAB_N];
static Label s_pair_title, s_pair_sub, s_pair_go, s_guide_title, s_guide_sub, s_guide_go, s_off_title, s_off_sub, s_off_go;
static Label s_err_title, s_pull_hint, s_offline, s_update_pill, s_end, s_end_sub, s_query, s_search_hint;
static char s_query_text[128];

static float s_repeat_at;
static int s_repeat_dir;
static char s_warm_id[16];
static float s_warm_at;
static int s_born_k;  // stagger of rows arriving together
static bool s_dragging_list;
static bool s_prepared;

static const int TAB_ICONS[TAB_N] = {ui_ic_subs_idx, ui_ic_search_idx, ui_ic_later_idx, ui_ic_history_idx,
                                     ui_ic_download_idx};

// Downloads: the list as last built (state, quality per row), what each row says, the card's space.
static OffItem s_dl[MAX_ITEMS];
static char s_dl_meta[MAX_ITEMS][72];
static unsigned s_dl_rev = ~0u;
static Label s_dl_space;
static C2D_TextBuf s_dl_buf;
static char s_del_id[16];  // X once on a download: press again to delete
static float s_del_at;
static bool s_off_switched;  // started with no connection: went to Downloads once

#define L (&s_lists[s_tab])

static float list_top(int tab) { return LIST_TOP + (tab == TAB_SEARCH ? SEARCH_H : 0); }

// ---- rows -----------------------------------------------------------------------------------------

static void make_row_labels(List* l, Row* r) {
    if (l == &s_lists[TAB_DOWNLOADS]) {
        int i = (int)(r - l->rows);
        float tw = TEXT_W;
        label_make(&r->title, l->buf, F_HEAD, r->v.title[0] ? r->v.title : "Getting the details", tw, 2);
        label_make(&r->meta, l->buf, F_META, i >= 0 && i < MAX_ITEMS ? s_dl_meta[i] : "", tw, 1);
        char dur[16];
        format_duration(r->v.duration, dur, sizeof dur);
        if (!dur[0] || !label_make(&r->length, l->buf, F_SMALL, dur, 70, 1)) r->length.valid = false;
        r->labeled = true;
        return;
    }
    char meta[160], age[32], dur[16];
    format_age((int64_t)time(NULL), r->v.published, age, sizeof age);
    format_duration(r->v.duration, dur, sizeof dur);
    const char* parts[2] = {r->v.channel, age};
    meta[0] = 0;
    for (int i = 0; i < 2; i++) {
        if (!parts[i][0]) continue;
        if (meta[0]) strncat(meta, " \xC2\xB7 ", sizeof meta - strlen(meta) - 1);
        strncat(meta, parts[i], sizeof meta - strlen(meta) - 1);
    }
    float tw = TEXT_W;
    label_make(&r->title, l->buf, F_HEAD, r->v.title, tw, 2);
    label_make(&r->meta, l->buf, F_META, meta, tw, 1);
    if (!dur[0] || !label_make(&r->length, l->buf, F_SMALL, dur, 70, 1)) r->length.valid = false;
    r->labeled = true;
}

// Lay out row text within a small time budget per frame, rows on screen first.
static void build_labels(List* l, int tab) {
    u64 start = svcGetSystemTick();
    const u64 budget = (u64)(2.5 * CPU_TICKS_PER_MSEC);
    int first = (int)floorf((l->scroll.pos - list_top(tab)) / ROW_H);
    if (first < 0) first = 0;
    for (int pass = 0; pass < 2; pass++) {
        int from = pass == 0 ? first : 0, to = pass == 0 ? first + 5 : l->count;
        for (int i = from; i < to && i < l->count; i++) {
            if (l->rows[i].labeled) continue;
            make_row_labels(l, &l->rows[i]);
            if (svcGetSystemTick() - start > budget) return;
        }
    }
}

static void release_thumbs(List* l) {
    for (int i = 0; i < MAX_ITEMS; i++) {
        l->thumb_gen[i]++;
        thumb_release(&l->thumb[i]);
    }
}

// Replace the list with a new first page, keeping textures of videos that stay.
static void set_rows(List* l, const FeedPage* page) {
    static Thumb old_thumb[MAX_ITEMS];
    static char old_id[MAX_ITEMS][16];
    int old_count = l->count;
    for (int i = 0; i < old_count; i++) {
        old_thumb[i] = l->thumb[i];
        memcpy(old_id[i], l->rows[i].v.id, sizeof old_id[i]);
    }
    l->count = page->count < MAX_ITEMS ? page->count : MAX_ITEMS;
    for (int i = 0; i < MAX_ITEMS; i++) {
        l->thumb_gen[i]++;
        memset(&l->thumb[i], 0, sizeof l->thumb[i]);
    }
    s_born_k = 0;
    for (int i = 0; i < l->count; i++) {
        l->rows[i].v = page->items[i];
        bool stayed = false;
        for (int j = 0; j < old_count; j++) {
            if (strcmp(old_id[j], l->rows[i].v.id) != 0) continue;
            stayed = true;
            if (old_thumb[j].state == THUMB_READY) {
                l->thumb[i] = old_thumb[j];
                old_thumb[j].state = THUMB_EMPTY;
            }
            break;
        }
        l->rows[i].born = stayed ? -10.0f : g_time + 0.035f * (float)(s_born_k < 8 ? s_born_k++ : 8);
    }
    for (int j = 0; j < old_count; j++) thumb_release(&old_thumb[j]);
    C2D_TextBufClear(l->buf);
    for (int i = 0; i < l->count; i++) l->rows[i].labeled = false;
    if (l->sel >= l->count) l->sel = l->count > 0 ? l->count - 1 : 0;
}

static void append_rows(List* l, const FeedPage* page) {
    for (int i = 0; i < page->count && l->count < MAX_ITEMS; i++) {
        bool dup = false;
        for (int j = 0; j < l->count && !dup; j++) dup = strcmp(l->rows[j].v.id, page->items[i].id) == 0;
        if (dup) continue;
        l->rows[l->count].v = page->items[i];
        l->rows[l->count].born = g_time;
        l->thumb_gen[l->count]++;
        memset(&l->thumb[l->count], 0, sizeof l->thumb[l->count]);
        l->rows[l->count].labeled = false;
        l->count++;
    }
}

static void update_scroll_range(List* l, int tab) {
    float content = list_top(tab) + l->count * ROW_H + FOOTER_H + LIST_BOTTOM_PAD + (player_mini_active() ? 46 : 0);
    scroller_set_range(&l->scroll, 0.0f, fmaxf(0.0f, content - BOT_H));
}

// ---- loading --------------------------------------------------------------------------------------

typedef struct {
    int tab, page;
    unsigned req;
    bool refresh, ok;
    char path[300];
    FeedPage result;
    char error[96];
    long status;
} FeedJob;

static void url_encode(char* out, size_t cap, const char* in) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char* p = (const unsigned char*)in; *p && o + 4 < cap; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
            *p == '_' || *p == '.') {
            out[o++] = (char)*p;
        } else if (*p == ' ') {
            out[o++] = '+';
        } else {
            out[o++] = '%';
            out[o++] = hex[*p >> 4];
            out[o++] = hex[*p & 15];
        }
    }
    out[o] = 0;
}

static void feed_run(void* arg, NetCtx* net) {
    FeedJob* j = arg;
    HttpResp r;
    if (net_get(net, j->path, &r, 25000) && feed_parse(r.data, r.len, &j->result)) {
        j->ok = true;
        if (j->tab == TAB_SUBS && j->page == 0) {  // keep page 0 for an instant start next time
            FILE* f = fopen(FEED_CACHE ".tmp", "wb");
            if (f) {
                bool written = fwrite(r.data, 1, r.len, f) == r.len;
                if (fclose(f) == 0 && written) {
                    remove(FEED_CACHE);
                    rename(FEED_CACHE ".tmp", FEED_CACHE);
                }
            }
        }
    } else {
        snprintf(j->error, sizeof j->error, "%s", net_error_text(&r));
        j->status = r.status;
        log_printf("list %d page %d failed: %s (HTTP %ld, curl %d)", j->tab, j->page, j->error, r.status, r.curl_code);
    }
    http_resp_free(&r);
}

static void hero_select(int item);

static void feed_done(void* arg) {
    FeedJob* j = arg;
    List* l = &s_lists[j->tab];
    if (j->req == l->req) {
        if (j->ok) {
            if (j->page == 0) set_rows(l, &j->result);
            else append_rows(l, &j->result);
            l->next_page = j->result.next_page;
            l->demo = j->result.demo;
            if (j->page == 0) l->setup = j->result.setup;
            l->error[0] = 0;
            l->unpaired = false;
            l->loaded = true;
            update_scroll_range(l, j->tab);
            if (j->page == 0 && j->tab == s_tab && l->count > 0) {
                l->sel = l->sel < l->count ? l->sel : 0;
                hero_select(l->sel);
            }
        } else {
            snprintf(l->error, sizeof l->error, "%s", j->error);
            l->unpaired = j->status == 401;
            if (l->count > 0 && j->tab == s_tab) app_toast(j->error, ui_ic_alert_idx, TH_INK_WARN);
            if (j->tab == s_tab) sfx_play(SFX_ERROR);
        }
        C2D_TextBufClear(l->err_buf);
        label_make(&l->err_sub, l->err_buf, F_META, l->error, 260, 2);
        l->loading = false;
        l->refreshing = false;
    }
    feed_page_free(&j->result);
    free(j);
}

static void size_text(u64 bytes, char* out, size_t cap) {
    if (bytes >= 1000ull * 1024 * 1024) snprintf(out, cap, "%.1f GB", (double)bytes / (1024.0 * 1024 * 1024));
    else snprintf(out, cap, "%llu MB", (unsigned long long)((bytes + (1 << 19)) >> 20));
}

static void load_downloads(void) {
    List* l = &s_lists[TAB_DOWNLOADS];
    static VideoItem vids[MAX_ITEMS];
    int n = offline_list(s_dl, MAX_ITEMS);
    for (int i = 0; i < n; i++) {
        const OffItem* d = &s_dl[i];
        vids[i] = d->v;
        char size[24];
        size_text(d->size, size, sizeof size);
        int pct = (int)(d->progress * 100.0f + 0.5f);
        switch (d->state) {
            case OFF_SAVED:
                snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "%s \xC2\xB7 %s", offline_quality_name(d->quality), size);
                break;
            case OFF_COPYING: snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "Saving to the SD card \xC2\xB7 %d%%", pct); break;
            case OFF_READY:
                snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "%s", d->error[0] ? d->error : "Ready on your PC, copying soon");
                break;
            case OFF_CONVERTING:
                snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "Getting it ready on your PC \xC2\xB7 %d%%", pct);
                break;
            case OFF_QUEUED: snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "Waiting its turn on your PC"); break;
            default:
                snprintf(s_dl_meta[i], sizeof s_dl_meta[i], "%s", d->error[0] ? d->error : "Couldn't download this video");
                break;
        }
    }
    FeedPage page = {vids, n, -1, false, false};
    set_rows(l, &page);
    l->loaded = true;
    l->loading = l->refreshing = false;
    l->next_page = -1;
    l->error[0] = 0;
    update_scroll_range(l, TAB_DOWNLOADS);
    s_dl_rev = offline_rev();
    // The card's space, for the header.
    u64 freeb, total, used;
    offline_storage(&freeb, &total, &used);
    char a[24], b[24], line[64];
    size_text(freeb, a, sizeof a);
    size_text(used, b, sizeof b);
    snprintf(line, sizeof line, "%s used \xC2\xB7 %s free", b, a);
    C2D_TextBufClear(s_dl_buf);
    label_make(&s_dl_space, s_dl_buf, F_SMALL, line, 200, 1);
}

static void load_page(int tab, int page, bool refresh) {
    List* l = &s_lists[tab];
    if (tab == TAB_DOWNLOADS) {
        load_downloads();
        if (refresh) offline_poke();
        return;
    }
    if (l->loading) return;
    if (tab == TAB_SEARCH && !s_query_text[0]) return;
    FeedJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->tab = tab;
    j->page = page;
    j->refresh = refresh;
    j->req = l->req;
    const char* shorts = g_config.hide_shorts ? "" : "&shorts=1";
    switch (tab) {
        case TAB_SUBS:
            snprintf(j->path, sizeof j->path, "/feed/subscriptions?page=%d%s%s", page, refresh ? "&refresh=1" : "",
                     shorts);
            break;
        case TAB_SEARCH: {
            char q[200];
            url_encode(q, sizeof q, s_query_text);
            snprintf(j->path, sizeof j->path, "/search?q=%s&page=%d%s", q, page, shorts);
            break;
        }
        case TAB_LATER: snprintf(j->path, sizeof j->path, "/later?page=%d", page); break;
        default: snprintf(j->path, sizeof j->path, "/history?page=%d", page); break;
    }
    l->loading = true;
    l->refreshing = refresh || page == 0;
    if (!job_submit(Q_API, feed_run, feed_done, j)) {
        l->loading = l->refreshing = false;
        free(j);
    }
}

static void load_cached_feed(void) {
    FILE* f = fopen(FEED_CACHE, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0 && n < 512 * 1024) {
        char* buf = malloc((size_t)n);
        if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) {
            FeedPage page;
            if (feed_parse(buf, (size_t)n, &page) && !page.demo) {  // never the old sample feed
                List* l = &s_lists[TAB_SUBS];
                set_rows(l, &page);
                l->next_page = page.next_page;
                l->demo = page.demo;
                update_scroll_range(l, TAB_SUBS);
                feed_page_free(&page);
            }
        }
        free(buf);
    }
    fclose(f);
}

// ---- Watch Later / history actions -----------------------------------------------------------------

typedef struct {
    char path[64];
    bool ok;
    char msg[48];
} ActJob;

static void act_run(void* arg, NetCtx* net) {
    ActJob* j = arg;
    HttpResp r;
    j->ok = net_post(net, j->path, "text/plain", "", 0, &r, 15000);
    http_resp_free(&r);
}

static void act_done(void* arg) {
    ActJob* j = arg;
    if (j->ok) app_toast(j->msg, ui_ic_later_idx, acc_fill());
    else app_toast("Couldn't reach the server", ui_ic_alert_idx, TH_INK_WARN);
    free(j);
}

static void remove_row(List* l, int i) {
    thumb_release(&l->thumb[i]);
    for (int k = i; k < l->count - 1; k++) {
        l->rows[k] = l->rows[k + 1];
        l->thumb[k] = l->thumb[k + 1];
    }
    // Requests still on their way target the old slots: drop them all (the last slot too), and fetch
    // again anything that was loading.
    for (int k = i; k < l->count; k++) {
        l->thumb_gen[k]++;
        if (l->thumb[k].state == THUMB_LOADING) l->thumb[k].state = THUMB_EMPTY;
    }
    l->count--;
    memset(&l->thumb[l->count], 0, sizeof l->thumb[l->count]);
    if (l->sel >= l->count) l->sel = l->count - 1;
    if (l->sel < 0) l->sel = 0;
    update_scroll_range(l, s_tab);
    if (l->count > 0) hero_select(l->sel);
}

static void x_action(void) {
    List* l = L;
    if (l->count == 0) return;
    const VideoItem* v = &l->rows[l->sel].v;
    ActJob* j = calloc(1, sizeof *j);
    if (!j) return;
    if (s_tab == TAB_LATER) {
        snprintf(j->path, sizeof j->path, "/later/%s/remove", v->id);
        snprintf(j->msg, sizeof j->msg, "Removed from Watch Later");
        remove_row(l, l->sel);
    } else if (s_tab == TAB_HISTORY) {
        snprintf(j->path, sizeof j->path, "/history/%s/remove", v->id);
        snprintf(j->msg, sizeof j->msg, "Removed from history");
        remove_row(l, l->sel);
    } else {
        snprintf(j->path, sizeof j->path, "/later/%s", v->id);
        snprintf(j->msg, sizeof j->msg, "Saved to Watch Later");
        s_lists[TAB_LATER].loaded = false;  // reload when visited
    }
    sfx_play(SFX_SELECT);
    if (!job_submit(Q_API, act_run, act_done, j)) free(j);
}

// ---- search --------------------------------------------------------------------------------------

static void set_query_label(void) {
    C2D_TextBufClear(s_query_buf);
    label_make(&s_query, s_query_buf, F_BODY, s_query_text[0] ? s_query_text : "Search YouTube", BOT_W - 96, 1);
}

static void ask_query(void) {
    SwkbdState kb;
    char out[128];
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, 100);
    swkbdSetHintText(&kb, "Search YouTube");
    swkbdSetInitialText(&kb, s_query_text);
    swkbdSetValidation(&kb, SWKBD_NOTBLANK_NOTEMPTY, 0, 0);
    if (keyboard_input(&kb, out, sizeof out) != SWKBD_BUTTON_CONFIRM) return;
    snprintf(s_query_text, sizeof s_query_text, "%s", out);
    set_query_label();
    List* l = &s_lists[TAB_SEARCH];
    l->req++;  // answers to the old query are dropped
    l->loading = false;
    l->sel = 0;
    l->count = 0;
    release_thumbs(l);
    C2D_TextBufClear(l->buf);
    scroller_init(&l->scroll, BOT_H);
    spring_snap(&l->hl, 0);
    l->error[0] = 0;
    sfx_play(SFX_SELECT);
    load_page(TAB_SEARCH, 0, false);
}

// ---- hero (top screen) ----------------------------------------------------------------------------

static HeroSlot* hero_slot(const char* id, JobQueue q) {
    for (int i = 0; i < HERO_SLOTS; i++) {
        HeroSlot* h = &s_hero[i];
        if (h->id[0] && strcmp(h->id, id) == 0) {
            h->used = g_time;
            return h;
        }
    }
    // Least recently used, but never one on screen right now.
    HeroSlot* lru = NULL;
    for (int i = 0; i < HERO_SLOTS; i++) {
        HeroSlot* h = &s_hero[i];
        bool on_screen = h->id[0] && ((s_hero_has[0] && strcmp(h->id, s_hero_v[0].id) == 0) ||
                                      (s_hero_has[1] && strcmp(h->id, s_hero_v[1].id) == 0));
        if (!on_screen && (!lru || h->used < lru->used)) lru = h;
    }
    if (!lru) lru = &s_hero[0];
    thumb_release(&lru->hero);
    lru->gen++;
    snprintf(lru->id, sizeof lru->id, "%s", id);
    lru->used = g_time;
    ThumbReq req = {&lru->hero, &lru->gen, "", HERO_W, HERO_H, false};
    memcpy(req.id, lru->id, sizeof req.id);
    thumb_fetch_batch(&req, 1, q);
    return lru;
}

static void warm_run(void* arg, NetCtx* net) {
    HttpResp r;
    net_post(net, (const char*)arg, "text/plain", "", 0, &r, 4000);
    http_resp_free(&r);
}

static void hero_select(int item) {
    List* l = L;
    if (item < 0 || item >= l->count) return;
    const VideoItem* v = &l->rows[item].v;
    if (s_hero_has[s_hero_slot] && strcmp(s_hero_v[s_hero_slot].id, v->id) == 0) return;
    spring_init(&s_hero_fade, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_hero_fade, 1.0f);
    hero_slot(v->id, Q_HERO);
    if (item + 1 < l->count) hero_slot(l->rows[item + 1].v.id, Q_PREFETCH);
    if (item > 0) hero_slot(l->rows[item - 1].v.id, Q_PREFETCH);
    s_hero_slot ^= 1;
    int k = s_hero_slot;
    s_hero_v[k] = *v;
    s_hero_has[k] = true;
    C2D_TextBufClear(s_hero_buf[k]);
    char meta[200], age[32], views[32], resume[40] = "";
    format_age((int64_t)time(NULL), v->published, age, sizeof age);
    format_views(v->views, views, sizeof views);
    if (v->position > 20 && (v->duration <= 0 || v->position < v->duration - 15)) {
        char at[16];
        format_duration(v->position, at, sizeof at);
        snprintf(resume, sizeof resume, "Resume at %s \xC2\xB7 ", at);
    }
    snprintf(meta, sizeof meta, "%s%s%s%s%s%s", resume, v->channel, age[0] ? " \xC2\xB7 " : "", age,
             v->views > 0 ? " \xC2\xB7 " : "", v->views > 0 ? views : "");
    label_make(&s_hero_title[k], s_hero_buf[k], F_TITLE, v->title, 350, 1);
    label_make(&s_hero_meta[k], s_hero_buf[k], F_META, meta, 350, 1);
    // Let the server resolve the video so Play starts fast, but only once the
    // highlight rests on it: scrolling past twenty videos shouldn't queue
    // twenty lookups on the server ahead of the one you pick.
    snprintf(s_warm_id, sizeof s_warm_id, "%s", v->id);
    s_warm_at = g_time + 0.35f;
}

static void warm_tick(void) {
    if (!s_warm_id[0] || g_time < s_warm_at) return;
    if (s_tab == TAB_DOWNLOADS) {
        s_warm_id[0] = 0;
        return;
    }
    const char* quality = player_pick_quality();
    // Playback+: the video's details and first segment are fetched now, so Play starts from memory.
    const char* next = L->sel + 1 < L->count ? L->rows[L->sel + 1].v.id : "";
    if (player_prepare(s_warm_id, quality, next)) {
        s_warm_id[0] = 0;
        return;
    }
    // Otherwise, with how it would be played, the server starts converting it: Play is then quick.
    char path[128];
    snprintf(path, sizeof path, "/video/%s/warm?quality=%s&lang=%s&sb=%d", s_warm_id, quality, config_audio_lang(),
             g_config.sb_mode != SB_OFF ? 1 : 0);
    s_warm_id[0] = 0;
    char* job = strdup(path);
    if (job && !job_submit(Q_API, warm_run, (JobDone)free, job)) free(job);
}

// Three quick flicks up on the Circle Pad: back to the top of the list.
static void flick_tick(const Input* in) {
    static bool up;
    static int count;
    static float first;
    bool now_up = in->circle.dy > 110;
    if (now_up && !up) {
        if (count == 0 || g_time - first > 0.9f) {
            count = 0;
            first = g_time;
        }
        if (++count >= 3) {
            count = 0;
            List* l = L;
            if (l->count > 0 && l->sel > 0) {
                sfx_play(SFX_REFRESH);
                l->sel = 0;
                spring_to(&l->hl, 0.0f);
                scroller_scroll_to(&l->scroll, 0.0f);
                hero_select(0);
            }
        }
    }
    up = now_up;
}

static float fade_in(const Thumb* t) {
    float a = (g_time - t->shown_at) / TH_DURATION_FAST;
    return a < 0 ? 0 : (a > 1 ? 1 : a);
}

static const Thumb* list_thumb(const char* id) {
    List* l = L;
    for (int i = 0; i < l->count; i++)
        if (strcmp(l->rows[i].v.id, id) == 0) return &l->thumb[i];
    return NULL;
}

// What's on the television: video k's picture, and how far you watched it.
static void draw_hero_picture(int k, float alpha) {
    if (!s_hero_has[k] || alpha <= 0.01f) return;
    const VideoItem* v = &s_hero_v[k];
    HeroSlot* h = NULL;
    for (int i = 0; i < HERO_SLOTS; i++)
        if (s_hero[i].id[0] && strcmp(s_hero[i].id, v->id) == 0) h = &s_hero[i];
    const Thumb* small = list_thumb(v->id);
    bool have_small = small && small->state == THUMB_READY;
    bool hero_ready = h && h->hero.state == THUMB_READY;
    float old = draw_alpha();
    draw_set_alpha(old * alpha);
    if (have_small && (!hero_ready || fade_in(&h->hero) < 1.0f)) draw_image(thumb_image(small), TV_X, TV_Y, TV_W, TV_H, 1.0f);
    else if (!hero_ready) draw_skeleton(TV_X, TV_Y, TV_W, TV_H, 2, g_time);
    if (hero_ready) draw_image(thumb_image(&h->hero), TV_X, TV_Y, TV_W, TV_H, fade_in(&h->hero));
    if (v->position > 0 && v->duration > 0) {
        float w = TV_W - 36;
        draw_shadow(TV_X + 18, TV_Y + TV_H - 14, w, 5, 0.2f, 0x90000000u);
        draw_track(TV_X + 18, TV_Y + TV_H - 14, w, 5, (float)v->position / v->duration, acc(), false);
    }
    draw_set_alpha(old);
}

// The room is lit by the video you're on.
static void light_tick(void) {
    const Thumb* t = NULL;
    if (L->count > 0 && s_hero_has[s_hero_slot]) {
        const char* id = s_hero_v[s_hero_slot].id;
        for (int i = 0; i < HERO_SLOTS; i++)
            if (s_hero[i].id[0] && strcmp(s_hero[i].id, id) == 0 && s_hero[i].hero.state == THUMB_READY) t = &s_hero[i].hero;
        if (!t) t = list_thumb(id);
        if (t && t->state != THUMB_READY) return;  // not in yet: the light stays as it is
    }
    room_light(t ? t->pal : NULL);
}

static float hero_mix(void) { return s_hero_fade.x > 1 ? 1 : (s_hero_fade.x < 0 ? 0 : s_hero_fade.x); }

static void draw_hero_pictures(void) {
    bool two = s_hero_has[s_hero_slot ^ 1];
    if (two && hero_mix() < 1.0f) draw_hero_picture(s_hero_slot ^ 1, 1.0f);
    draw_hero_picture(s_hero_slot, two ? hero_mix() : 1.0f);
}

static void draw_hero_words(void) {
    draw_card(14, CAP_Y, TOP_W - 28, CAP_H, 10);
    bool two = s_hero_has[s_hero_slot ^ 1];
    float f = two ? hero_mix() : 1.0f, old = draw_alpha();
    for (int i = 0; i < 2; i++) {
        int k = i ? s_hero_slot : s_hero_slot ^ 1;
        float a = i ? fmaxf(0.0f, f * 2 - 1) : fmaxf(0.0f, 1 - f * 2);  // one's words are gone before the other's come
        if (!s_hero_has[k] || a <= 0.01f) continue;
        draw_set_alpha(old * (two ? a : 1.0f));
        label_draw(&s_hero_title[k], 25, CAP_Y + 3, TH_INK);
        label_draw(&s_hero_meta[k], 25, CAP_Y + 22, TH_INK_SOFT);
    }
    draw_set_alpha(old);
}

// ---- labels ---------------------------------------------------------------------------------------

static void build_static_labels(void) {
    static const char* names[TAB_N] = {"Subscriptions", "Search", "Watch Later", "History", "Downloads"};
    static const char* short_names[TAB_N] = {"New", "Search", "Later", "History", "Saved"};
    static const char* empty_t[TAB_N] = {"No videos yet", "Search YouTube", "Nothing saved yet", "Nothing watched yet",
                                         "No downloads yet"};
    static const char* empty_s[TAB_N] = {
        "New uploads from your channels show up here.",
        "Press Y or tap the search bar to find videos.",
        "Press X on a video, or Later in the player, to save it here.",
        "Videos you play show up here and pick up where you left off.",
        "In the player, press Download to watch a video with no internet.",
    };
    C2D_TextBufClear(s_static_buf);
    for (int i = 0; i < TAB_N; i++) {
        label_make(&s_tab_label[i], s_static_buf, F_SMALL, short_names[i], 56, 1);
        label_make(&s_tab_title[i], s_static_buf, F_LARGE, names[i], 210, 1);
        label_make(&s_empty_title[i], s_static_buf, F_TITLE, empty_t[i], 270, 1);
        label_make(&s_empty_sub[i], s_static_buf, F_META, empty_s[i], 262, 3);
    }
    label_make(&s_guide_title, s_static_buf, F_TITLE, "Sign in to YouTube", 270, 1);
    label_make(&s_guide_sub, s_static_buf, F_META, "New videos from your channels show up here. You get a code to enter at google.com/device.", 262, 3);
    label_make(&s_guide_go, s_static_buf, F_TITLE, "Get a code", 200, 1);
    label_make(&s_pair_title, s_static_buf, F_TITLE, "Pair this 3DS with your PC", 270, 1);
    label_make(&s_pair_sub, s_static_buf, F_META, "On the PC, double-click the Popcorn & Play icon by the clock, then click Get a pairing code.", 262, 3);
    label_make(&s_pair_go, s_static_buf, F_TITLE, "Enter the code", 200, 1);
    label_make(&s_off_title, s_static_buf, F_TITLE, "Can't reach your PC", 270, 1);
    label_make(&s_off_sub, s_static_buf, F_META, "Is it on, with Popcorn & Play running by the clock? At home, is this 3DS on the same Wi-Fi?", 262, 3);
    label_make(&s_off_go, s_static_buf, F_TITLE, "Look again", 200, 1);
    label_make(&s_err_title, s_static_buf, F_TITLE, "Can't load this list", 270, 1);
    label_make(&s_pull_hint, s_static_buf, F_META, "Pull down to try again.", 260, 1);
    label_make(&s_offline, s_static_buf, F_SMALL, "PC not found", 120, 1);
    label_make(&s_update_pill, s_static_buf, F_SMALL, "Update ready", 150, 1);
    label_make(&s_end, s_static_buf, F_HEAD, "That's everything", 260, 1);
    label_make(&s_end_sub, s_static_buf, F_META, "Pull down at the top to refresh.", 280, 1);
    label_make(&s_search_hint, s_static_buf, F_SMALL, "Y", 20, 1);
    set_query_label();
}

// ---- input ----------------------------------------------------------------------------------------

static void select_row(int i) {
    List* l = L;
    if (l->count == 0) return;
    if (i < 0) i = 0;
    if (i >= l->count) i = l->count - 1;
    if (i != l->sel) sfx_play(SFX_MOVE);
    l->sel = i;
    spring_to(&l->hl, (float)i * ROW_H);
    hero_select(i);
    float top = list_top(s_tab);
    float row_top = top + i * ROW_H;
    float row_bot = row_top + CARD_H + (i == l->count - 1 ? FOOTER_H : 0);
    // Visible area: below the header (and the search field, which stays put).
    float vis_top = l->scroll.pos + top;
    float edge = TB_Y - 5 - (player_mini_active() ? 45 : 0);  // the tabs, or the Now playing bar over them
    float vis_bot = l->scroll.pos + edge;
    if (row_top < vis_top) scroller_scroll_to(&l->scroll, row_top - (vis_top - l->scroll.pos));
    else if (row_bot > vis_bot) scroller_scroll_to(&l->scroll, row_bot - edge);
    if (l->next_page >= 0 && i >= l->count - 6) load_page(s_tab, l->next_page, false);
}

static void enter_tab(int t) {
    List* l = &s_lists[t];
    if (!l->loaded && !l->loading && (t != TAB_SEARCH || s_query_text[0])) load_page(t, 0, false);
    if (l->count > 0) hero_select(l->sel);
}

static void switch_tab(int t) {
    if (t < 0) t = TAB_N - 1;
    if (t >= TAB_N) t = 0;
    if (t == s_tab) return;
    sfx_play(SFX_TAB);
    s_tab_prev = s_tab;
    s_tab = t;
    spring_init(&s_tab_t, 0.0f, TH_SPRING_SMOOTH);
    spring_to(&s_tab_t, 1.0f);
    spring_set(&s_lens, TH_SPRING_SNAPPY);
    spring_to(&s_lens, (float)t);
    enter_tab(t);
}

static void open_selected(void) {
    List* l = L;
    if (l->count == 0) return;
    if (s_tab == TAB_DOWNLOADS) {
        const OffItem* d = &s_dl[l->sel];
        if (d->state != OFF_SAVED) {
            sfx_play(SFX_ERROR);
            app_toast(d->state == OFF_FAILED ? "This one failed: press X to remove it" : "Not saved yet: it plays once it's here",
                      ui_ic_download_idx, TH_INK_WARN);
            return;
        }
        sfx_play(SFX_SELECT);
        player_screen_open_offline(&l->rows[l->sel].v, d->quality);
        return;
    }
    sfx_play(SFX_SELECT);
    player_screen_open(&l->rows[l->sel].v);
}

// X on a download: press twice to delete it (from the card, and the PC's list).
static void delete_download(void) {
    List* l = &s_lists[TAB_DOWNLOADS];
    if (l->count == 0) return;
    const OffItem* d = &s_dl[l->sel];
    if (strcmp(s_del_id, d->v.id) != 0 || g_time - s_del_at > 3.0f) {
        snprintf(s_del_id, sizeof s_del_id, "%s", d->v.id);
        s_del_at = g_time;
        sfx_play(SFX_MOVE);
        app_toast(d->state == OFF_SAVED ? "Press X again to delete this download" : "Press X again to stop this download",
                  ui_ic_trash_idx, TH_INK_WARN);
        return;
    }
    s_del_id[0] = 0;
    // Playing it right now (in the corner, or paused)? Stop first: its file is in use.
    if (player_info()->offline && strcmp(player_info()->id, d->v.id) == 0) {
        if (player_mini_active()) player_mini_stop();
        else player_close();
    }
    sfx_play(SFX_CLOSE);
    app_toast(d->state == OFF_SAVED ? "Download deleted" : "Download stopped", ui_ic_check_idx, acc_fill());
    offline_delete(d->v.id, d->quality);
    load_downloads();
    if (l->count > 0) hero_select(l->sel);
}

static int dir_from_input(const Input* in) {
    int dir = 0;
    if (in->held & KEY_DUP) dir = -1;
    if (in->held & KEY_DDOWN) dir = 1;
    if (in->circle.dy > 40) dir = -1;
    if (in->circle.dy < -40) dir = 1;
    return dir;
}

static void go_title(void) {
    sfx_play(SFX_BACK);
    app_curtain(&SCREEN_TITLE, NULL);
}

// What the one button of an empty list does.
typedef enum { E_NONE, E_PAIR, E_LOOK, E_SIGN_IN, E_SEARCH } EmptyAction;

static bool is_offline(void) { return g_server.checked && !g_server.online; }

static EmptyAction empty_kind(int tab) {
    const List* l = &s_lists[tab];
    if (tab == TAB_DOWNLOADS) return E_NONE;
    if (l->unpaired) return E_PAIR;
    if (is_offline()) return E_LOOK;
    if (tab == TAB_SUBS && l->setup) return E_SIGN_IN;
    if (tab == TAB_SEARCH && !l->loading && !l->error[0]) return E_SEARCH;
    return E_NONE;
}

static void empty_action(void) {
    switch (empty_kind(s_tab)) {
        case E_PAIR:
            sfx_play(SFX_SELECT);
            setup_open_pairing();
            break;
        case E_LOOK:
            sfx_play(SFX_REFRESH);
            app_check_server();
            load_page(s_tab, 0, true);
            break;
        case E_SIGN_IN:
            sfx_play(SFX_SELECT);
            account_screen_open(&SCREEN_HOME);
            break;
        case E_SEARCH: ask_query(); break;
        default: break;
    }
}

// The button's place on the card an empty list shows.
#define EMPTY_Y(tab) ((tab) == TAB_SEARCH ? 92.0f : 50.0f)
#define EMPTY_BTN_Y 136.0f
#define EMPTY_BTN_H 42.0f

static void update(const Input* in, float dt) {
    List* l = L;
    spring_step(&s_tab_t, dt);
    spring_step(&s_lens, dt);
    spring_step(&s_hero_fade, dt);
    for (int t = 0; t < TAB_N; t++) {
        spring_step(&s_lists[t].hl, dt);
        scroller_step(&s_lists[t].scroll, dt);
    }
    // Textures of lists out of sight go back (the SD cache refills them fast).
    if (s_tab_t.x > 0.99f && s_tab_prev != s_tab) {
        release_thumbs(&s_lists[s_tab_prev]);
        s_tab_prev = s_tab;
    }

    light_tick();
    if (in->down & KEY_SELECT) {
        sfx_play(SFX_OPEN);
        settings_open(&SCREEN_HOME);
        return;
    }
    if (in->down & KEY_B) {
        go_title();
        return;
    }
    if (in->down & KEY_START) {
        if (player_mini_active()) {  // the video playing in the corner, full size again
            player_mini_open();
            return;
        }
        update_restart();
    }
    if (in->down & KEY_L) switch_tab(s_tab - 1);
    if (in->down & KEY_R) switch_tab(s_tab + 1);
    if (in->down & KEY_Y) {
        if (s_tab != TAB_SEARCH) switch_tab(TAB_SEARCH);
        else ask_query();
        return;
    }
    if (in->down & KEY_A) {
        if (l->count == 0) empty_action();
        else open_selected();
        if (app_current_screen() != &SCREEN_HOME) return;
    }
    if (in->down & KEY_X) {
        if (s_tab == TAB_DOWNLOADS) delete_download();
        else x_action();
    }
    // The Downloads list follows the card and the PC (copy progress, new ones, removed ones).
    if (offline_rev() != s_dl_rev) load_downloads();
    // Started (or lost the connection) with downloads on the card: show them, once.
    if (!s_off_switched && g_server.checked && !g_server.online && offline_saved_count() > 0) {
        s_off_switched = true;
        if (s_tab != TAB_DOWNLOADS) switch_tab(TAB_DOWNLOADS);
        app_toast("No connection: your downloads still play", ui_ic_download_idx, acc_fill());
    }

    warm_tick();
    flick_tick(in);
    int dir = dir_from_input(in);
    if (dir == 0) {
        s_repeat_dir = 0;
    } else if (dir != s_repeat_dir) {
        s_repeat_dir = dir;
        s_repeat_at = g_time + 0.32f;
        select_row(l->sel + dir);
    } else if (g_time >= s_repeat_at) {
        float held = g_time - s_repeat_at;
        s_repeat_at = g_time + (held > 0.8f ? 0.05f : 0.085f);
        select_row(l->sel + dir);
    }

    float top = list_top(s_tab);
    update_scroll_range(l, s_tab);  // the Now playing bar comes and goes
    float mini_y = TB_Y - 45;
    bool mini_touch = player_mini_hit(in->start_x, in->start_y, mini_y);
    if (mini_touch && player_mini_touch(in, mini_y) && app_current_screen() != &SCREEN_HOME) return;
    if (in->touch_began) s_back_down = in->tx < BACK_X + BACK_W + 4 && in->ty < BACK_Y + BACK_H + 4;
    if (in->touch_ended && s_back_down) {
        s_back_down = false;
        if (in->tx < BACK_X + BACK_W + 4 && in->ty < BACK_Y + BACK_H + 4) {
            go_title();
            return;
        }
    }
    if (!mini_touch && in->touch_began) {
        bool on_search = s_tab == TAB_SEARCH && in->ty >= LIST_TOP - 2 && in->ty < LIST_TOP + SEARCH_H - 4;
        s_dragging_list = !on_search && in->ty < TB_Y && in->ty >= HEADER_H;
        if (s_dragging_list) scroller_touch_begin(&l->scroll, in->ty);
    }
    if (in->touching && s_dragging_list && in->moved > 5) scroller_touch_move(&l->scroll, in->ty, dt);
    if (!mini_touch && in->touch_ended) {
        if (s_dragging_list) {
            bool pulled = scroller_overscroll_top(&l->scroll) > 44.0f;
            scroller_touch_end(&l->scroll);
            if (pulled && !l->loading && (s_tab != TAB_SEARCH || s_query_text[0])) {
                sfx_play(SFX_REFRESH);
                load_page(s_tab, 0, true);
            }
            if (in->moved <= 5 && l->count == 0) {
                if (in->ty >= EMPTY_BTN_Y && in->ty < EMPTY_BTN_Y + EMPTY_BTN_H) empty_action();
                if (app_current_screen() != &SCREEN_HOME) return;
            } else if (in->moved <= 5) {
                float cy = in->ty + l->scroll.pos - top;
                int row = (int)floorf(cy / ROW_H);
                if (cy >= 0 && row >= 0 && row < l->count) {
                    if (row == l->sel) open_selected();
                    else select_row(row);
                }
            }
        } else if (s_tab == TAB_SEARCH && in->moved <= 8 && in->ty >= LIST_TOP - 2 && in->ty < LIST_TOP + SEARCH_H - 4) {
            ask_query();
        } else if (in->ty >= TB_Y && in->moved <= 8) {
            int t = (int)((in->tx - 6) / TB_STEP);
            if (t >= 0 && t < TAB_N) switch_tab(t);
        }
        s_dragging_list = false;
    }

    build_labels(l, s_tab);

    // Thumbnails for rows on screen, then below, then above: one request.
    int vis = (int)floorf((l->scroll.pos - top) / ROW_H);
    if (vis < 0) vis = 0;
    ThumbReq reqs[THUMB_BATCH_MAX];
    int nr = 0;
    for (int k = 0; k < 14 && nr < 6; k++) {  // small batches: the first ones arrive sooner
        int i = k < 10 ? vis + k : vis - (k - 9);
        if (i < 0 || i >= l->count || l->thumb[i].state != THUMB_EMPTY) continue;
        reqs[nr] = (ThumbReq){&l->thumb[i], &l->thumb_gen[i], "", THUMB_W, THUMB_H, false};
        memcpy(reqs[nr].id, l->rows[i].v.id, sizeof reqs[nr].id);
        nr++;
    }
    thumb_fetch_batch(reqs, nr, Q_BULK);
    if (!s_hero_has[s_hero_slot] && l->count > 0) select_row(l->sel);
}

// ---- drawing --------------------------------------------------------------------------------------

static void draw_search_field(float ox) {
    float y = LIST_TOP + 1;
    draw_row(8 + ox, y, CARD_W, 34, 0);
    draw_icon(ui_ic_search_idx, 18 + ox, y + 8, 18, TH_INK_SOFT);
    label_draw(&s_query, 43 + ox, y + (34 - s_query.h) * 0.5f, s_query_text[0] ? TH_INK : TH_INK_FAINT);
    key_draw(CARD_W - 18 + ox, y + 17, &s_search_hint, true);
}

// A card in place of the list: what's the matter, and the one button that helps.
static void draw_notice(int tab, float ox, int icon, u32 tint, const Label* title, const Label* sub, const Label* go) {
    float y = EMPTY_Y(tab), h = go ? EMPTY_BTN_Y + EMPTY_BTN_H + 4 - y : 50 + sub->h;
    draw_card(12 + ox, y, BOT_W - 24, h, TH_R_CARD);
    float cx = BOT_W * 0.5f + ox, total = 26 + title->w;
    draw_circle(cx - total * 0.5f + 10, y + 19, 11, tint);
    draw_icon(icon, cx - total * 0.5f + 3, y + 12, 14, 0xFFFFFFFFu);
    label_draw(title, cx - total * 0.5f + 26, y + 19 - title->h * 0.5f, TH_INK);
    label_draw_center(sub, cx, y + 35, TH_INK_SOFT);
    if (go) button_draw(60 + ox, EMPTY_BTN_Y, BOT_W - 120, EMPTY_BTN_H, FACE_GREEN, go, NULL, false, 0);
}

static void draw_skeleton_rows(float top, float ox, int n) {
    for (int i = 0; i < n; i++) {
        float y = top + i * ROW_H;
        draw_chip(8 + ox, y, CARD_W, CARD_H, TH_R_ROW);
        draw_skeleton(THUMB_X + ox, y + 5, THUMB_W, THUMB_H, 5, g_time);
        draw_skeleton(TEXT_X + ox, y + 9, 168, 11, 5, g_time + 0.1f);
        draw_skeleton(TEXT_X + ox, y + 27, 112, 9, 4, g_time + 0.2f);
    }
}

static void draw_empty(int tab, float ox, float alpha) {
    List* l = &s_lists[tab];
    float old = draw_alpha();
    draw_set_alpha(old * alpha);
    bool err = l->error[0] != 0;
    EmptyAction e = empty_kind(tab);
    bool loading = !err && e != E_LOOK && (l->loading || (tab == TAB_SUBS && !l->loaded));
    if (e == E_PAIR) draw_notice(tab, ox, ui_ic_server_idx, TH_INK_WARN, &s_pair_title, &s_pair_sub, &s_pair_go);
    else if (e == E_LOOK) draw_notice(tab, ox, ui_ic_server_idx, TH_INK_BAD, &s_off_title, &s_off_sub, &s_off_go);
    else if (loading) draw_skeleton_rows(list_top(tab), ox, 2);
    else if (e == E_SIGN_IN) draw_notice(tab, ox, ui_ic_person_idx, TH_INK_GOOD, &s_guide_title, &s_guide_sub, &s_guide_go);
    else if (err) draw_notice(tab, ox, ui_ic_alert_idx, TH_INK_WARN, &s_err_title, &l->err_sub, NULL);
    else draw_notice(tab, ox, TAB_ICONS[tab], TH_INK_SOFT, &s_empty_title[tab], &s_empty_sub[tab], NULL);
    draw_set_alpha(old);
}

static void draw_footer(List* l, float y, float ox) {
    float cx = BOT_W * 0.5f + ox;
    if (l->next_page >= 0 || l->loading) {
        draw_spinner(cx, y + 20, 7, g_time, TH_LIGHT_SOFT);
        return;
    }
    label_draw_light_center(&s_end, cx, y + 3, TH_LIGHT);
    label_draw_light_center(&s_end_sub, cx, y + 20, TH_LIGHT_SOFT);
}

// How lit row i is: the highlight moves from card to card, and each turns gold as it arrives.
static float row_lit(const List* l, int i) { return fmaxf(0.0f, 1.0f - fabsf(l->hl.x / ROW_H - (float)i)); }

static void draw_list(int tab, float ox, float alpha) {
    List* l = &s_lists[tab];
    if (l->count == 0) {
        draw_empty(tab, ox, alpha);
        return;
    }
    float old = draw_alpha();
    float base = list_top(tab) - l->scroll.pos;
    int first = (int)floorf(-base / ROW_H);
    if (first < 0) first = 0;
    for (int i = first; i < l->count; i++) {
        float y = base + i * ROW_H;
        if (y > BOT_H) break;
        float in = (g_time - l->rows[i].born) / 0.24f;
        in = in < 0 ? 0 : (in > 1 ? 1 : in);
        if (in < 1.0f) {
            float e = ease_bezier(TH_EASE_ENTER, in);
            draw_set_alpha(old * alpha * e);
            if (!g_config.reduce_motion) y += (1.0f - e) * 10.0f;
        } else {
            draw_set_alpha(old * alpha);
        }
        float lit = row_lit(l, i);
        draw_row(8 + ox, y, CARD_W, CARD_H, lit);
        const Thumb* t = &l->thumb[i];
        float tx = THUMB_X + ox, ty = y + (CARD_H - THUMB_H) * 0.5f;
        if (t->state == THUMB_READY) draw_image_rounded(thumb_image(t), tx, ty, THUMB_W, THUMB_H, 5, fade_in(t));
        else draw_skeleton(tx, ty, THUMB_W, THUMB_H, 5, g_time);
        const Row* r = &l->rows[i];
        if (tab == TAB_DOWNLOADS && s_dl[i].state != OFF_SAVED) {  // on its way: how far
            bool failed = s_dl[i].state == OFF_FAILED;
            draw_rrect(tx, ty, THUMB_W, THUMB_H, 5, 0x80000000u);
            draw_icon(failed ? ui_ic_alert_idx : ui_ic_download_idx, tx + THUMB_W * 0.5f - 10, ty + THUMB_H * 0.5f - 14, 20, failed ? TH_WARN : TH_MEDIA);
            draw_track(tx + 6, ty + THUMB_H - 10, THUMB_W - 12, 5, s_dl[i].state == OFF_QUEUED ? 0.0f : s_dl[i].progress, acc(), false);
        } else if (r->v.position > 0 && r->v.duration > 0) {  // watched this far
            draw_track(tx + 6, ty + THUMB_H - 9, THUMB_W - 12, 5, (float)r->v.position / r->v.duration, acc(), false);
        }
        bool going = tab == TAB_DOWNLOADS && s_dl[i].state != OFF_SAVED;
        if (r->labeled && r->length.valid && !going) length_badge(&r->length, tx + THUMB_W - 4, ty + THUMB_H - (r->v.position > 0 ? 13 : 4));
        float lx = TEXT_X + ox;
        if (r->labeled) {
            float th = r->title.h + r->meta.h + 2, top = y + (CARD_H - th) * 0.5f;
            label_draw(&r->title, lx, top, TH_INK);
            label_draw(&r->meta, lx, top + r->title.h + 2, TH_INK_SOFT);
        } else {
            draw_rrect(lx, y + 12, 160, 10, 5, 0x30503C28u);
            draw_rrect(lx, y + 30, 100, 8, 4, 0x24503C28u);
        }
    }
    draw_set_alpha(old * alpha);
    float fy = base + l->count * ROW_H;
    if (fy < BOT_H) draw_footer(l, fy, ox);
    draw_set_alpha(old);
}

static void draw_tab_content(int tab, float ox, float alpha) {
    draw_list(tab, ox, alpha);
    if (tab == TAB_SEARCH) {
        float old = draw_alpha();
        draw_set_alpha(old * alpha);
        // The field stays put above the results.
        room_draw_table(0, HEADER_H, BOT_W, SEARCH_H - 2, 1, 1);
        room_draw_table(0, HEADER_H + SEARCH_H - 2, BOT_W, 6, 1, 0);
        draw_search_field(ox);
        draw_set_alpha(old);
    }
}

static void draw_header(void) {
    List* l = L;
    room_draw_table(0, 0, BOT_W, HEADER_H - 4, 1, 1);
    room_draw_table(0, HEADER_H - 4, BOT_W, 8, 1, 0);
    back_button(s_back_down);
    float p = s_tab_t.x > 1 ? 1 : s_tab_t.x;
    float old = draw_alpha();
    bool space = s_tab == TAB_DOWNLOADS && s_dl_space.valid && l->count > 0;
    if (p < 0.5f) {
        draw_set_alpha(old * (1 - p * 2));
        header_title(&s_tab_title[s_tab_prev], TH_LIGHT);
    } else {
        draw_set_alpha(old * (p * 2 - 1));
        if (space) {  // the card's space goes under the name
            float x0 = BACK_X + BACK_W + 8, cx = x0 + (BOT_W - 8 - x0) * 0.5f;
            label_draw_light_center(&s_tab_title[s_tab], cx, 2, TH_LIGHT);
            label_draw_light_center(&s_dl_space, cx, 23, TH_LIGHT_SOFT);
        } else {
            header_title(&s_tab_title[s_tab], TH_LIGHT);
        }
    }
    draw_set_alpha(old);
    float pull = scroller_overscroll_top(&l->scroll);
    if (l->refreshing && l->loading) {
        draw_spinner(BOT_W - 18, 21, 6, g_time, TH_LIGHT_SOFT);
    } else if (pull > 4) {
        float k = pull / 44.0f;
        draw_set_alpha(old * (k > 1 ? 1 : k));
        draw_spinner(BOT_W - 18, 21, 6, k * 0.4f, k >= 1 ? acc() : TH_LIGHT_SOFT);
        draw_set_alpha(old);
    }
}

// The tabs: cream tiles, the one you're in red.
static void draw_tabbar(void) {
    room_draw_table(0, TB_Y - 12, BOT_W, 12, 0, 1);
    room_draw_table(0, TB_Y, BOT_W, BOT_H - TB_Y, 1, 1);
    for (int i = 0; i < TAB_N; i++) {
        float near = 1.0f - fminf(fabsf(s_lens.x - i), 1.0f), x = 8 + i * TB_STEP;
        float sink = draw_tab(x, TB_Y, TB_W, TB_H, near, false);
        u32 ink = col_mix(TH_INK, 0xFFFFFFFFu, near);
        draw_icon(TAB_ICONS[i], x + TB_W * 0.5f - 10, TB_Y + 3 + sink, 20, ink);
        label_draw_center(&s_tab_label[i], x + TB_W * 0.5f, TB_Y + 23 + sink, ink);
    }
}

static void draw_hints_bar(void) {
    List* l = L;
    Hint h[7];
    int n = 0;
    if (l->count > 0 && s_tab == TAB_DOWNLOADS) {
        if (s_dl[l->sel].state == OFF_SAVED) h[n++] = (Hint){BTN_A, BTN_NONE, "Play"};
        h[n++] = (Hint){BTN_X, BTN_NONE, s_dl[l->sel].state == OFF_SAVED ? "Delete" : "Stop"};
    } else if (l->count > 0) {
        h[n++] = (Hint){BTN_A, BTN_NONE, "Play"};
        h[n++] = (Hint){BTN_X, BTN_NONE, s_tab == TAB_LATER || s_tab == TAB_HISTORY ? "Remove" : "Watch later"};
    } else {
        static const char* const DOES[] = {NULL, "Enter the code", "Look again", "Get a code", "Search"};
        const char* what = DOES[empty_kind(s_tab)];
        if (what) h[n++] = (Hint){BTN_A, BTN_NONE, what};
    }
    if (player_mini_active()) h[n++] = (Hint){BTN_START, BTN_NONE, "Playing"};
    else if (update_info()->state == UPD_READY) h[n++] = (Hint){BTN_START, BTN_NONE, "Update"};
    else if (l->count > 0) h[n++] = (Hint){BTN_Y, BTN_NONE, s_tab == TAB_SEARCH ? "New search" : "Search"};
    h[n++] = (Hint){BTN_B, BTN_NONE, "Back"};
    h[n++] = (Hint){BTN_L, BTN_R, "Tabs"};
    hints_draw(h, n, false);
}

static void pill(const Label* l, int icon, u32 tint) {
    float w = l->w + 34;
    draw_card(8, 8, w, 24, 10);
    draw_icon(icon, 15, 12, 16, tint);
    label_draw(l, 34, 8 + (24 - l->h) * 0.5f, TH_INK);
}

// Nothing to show: the television is on, on an empty channel.
static void draw_no_picture(void) {
    draw_rect_vgrad(TV_X, TV_Y, TV_W, TV_H, 0xFF5A5214u, 0xFF2E240Au);
    draw_shadow(TV_X + 70, TV_Y + 30, TV_W - 140, TV_H - 60, 2.0f, 0x50C8C040u);
    List* l = L;
    bool waiting = l->count == 0 && !l->error[0] && empty_kind(s_tab) == E_NONE && (l->loading || (s_tab == TAB_SUBS && !l->loaded));
    float cx = TV_X + TV_W * 0.5f, cy = TV_Y + TV_H * 0.5f;
    if (waiting) draw_spinner(cx, cy, 12, g_time, 0xE0FFFFFFu);
    else draw_icon(TAB_ICONS[s_tab], cx - 26, cy - 26, 52, 0xE0F4FFE8u);
}

static void draw_top(void) {
    List* l = L;
    bool video = l->count > 0 && s_hero_has[s_hero_slot];
    room_draw_set(video ? draw_hero_pictures : draw_no_picture);
    if (video) draw_hero_words();
    if (is_offline()) pill(&s_offline, ui_ic_alert_idx, TH_INK_BAD);
    else if (update_info()->state == UPD_READY) pill(&s_update_pill, ui_ic_refresh_idx, TH_INK_GOOD);
    draw_hints_bar();
}

static void draw_bottom(void) {
    room_draw_table(0, 0, BOT_W, BOT_H, 1, 1);
    float p = s_tab_t.x > 1 ? 1 : (s_tab_t.x < 0 ? 0 : s_tab_t.x);
    int dir = s_tab > s_tab_prev ? 1 : -1;
    float slide = g_config.reduce_motion ? 0 : 24;
    if (p < 0.5f && s_tab_prev != s_tab) draw_tab_content(s_tab_prev, -dir * slide * p, 1 - p * 2);
    else draw_tab_content(s_tab, dir * slide * (1 - p), s_tab_prev != s_tab ? p * 2 - 1 : 1.0f);
    List* l = L;
    if (l->count > 0) {
        float top = HEADER_H + 4 + (s_tab == TAB_SEARCH ? SEARCH_H : 0);
        draw_scrollbar(BOT_W - 8, top, TB_Y - 8 - top, TB_Y - 8 - top + l->scroll.max, l->scroll.pos);
    }
    draw_header();
    draw_tabbar();
    player_mini_draw_bottom(TB_Y - 45);
}

// ---- lifecycle ------------------------------------------------------------------------------------

void home_prepare(void) {
    if (s_prepared) return;
    s_prepared = true;
    for (int t = 0; t < TAB_N; t++) {
        List* l = &s_lists[t];
        l->buf = C2D_TextBufNew(t == TAB_SUBS ? 12288 : 8192);
        l->err_buf = C2D_TextBufNew(256);
        l->next_page = -1;
        scroller_init(&l->scroll, BOT_H);
        spring_init(&l->hl, 0.0f, TH_SPRING_SNAPPY);
    }
    s_static_buf = C2D_TextBufNew(3200);
    s_dl_buf = C2D_TextBufNew(96);
    s_query_buf = C2D_TextBufNew(160);
    s_hero_buf[0] = C2D_TextBufNew(256);
    s_hero_buf[1] = C2D_TextBufNew(256);
    spring_init(&s_lens, 0.0f, TH_SPRING_SNAPPY);
    spring_init(&s_tab_t, 1.0f, TH_SPRING_SMOOTH);
    spring_init(&s_hero_fade, 1.0f, TH_SPRING_SMOOTH);
    build_static_labels();
    load_cached_feed();
    load_page(TAB_SUBS, 0, false);
}

const VideoItem* home_newest(void) { return s_prepared && s_lists[TAB_SUBS].count > 0 ? &s_lists[TAB_SUBS].rows[0].v : NULL; }

static void opened(void) {  // the curtain is open
    if (s_tab == TAB_SEARCH && !s_query_text[0]) ask_query();
}

void home_open(int tab) {
    home_prepare();
    if (tab == HOME_LAST) {
        app_curtain(&SCREEN_HOME, NULL);
        return;
    }
    if (s_tab != tab) {  // straight there: nobody sees the change
        release_thumbs(&s_lists[s_tab]);
        s_tab = s_tab_prev = tab;
        spring_snap(&s_tab_t, 1.0f);
        spring_snap(&s_lens, (float)tab);
        enter_tab(tab);
    }
    app_curtain(&SCREEN_HOME, opened);
}

static void enter(void) {
    if (!s_prepared) {
        home_prepare();
        return;
    }
    // Back from the player or Settings: what you watched, saved or subscribed
    // to may have changed these lists.
    s_lists[TAB_HISTORY].loaded = false;
    s_lists[TAB_LATER].loaded = false;
    load_downloads();  // where you stopped in a download may have changed
    load_page(TAB_SUBS, 0, false);
    if (s_tab == TAB_HISTORY || s_tab == TAB_LATER) load_page(s_tab, 0, false);
}

static void leave(void) {}

const Screen SCREEN_HOME = {enter, leave, update, draw_top, draw_bottom};

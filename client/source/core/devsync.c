#include "devsync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app.h"
#include "../ui/accent.h"
#include "../ui/theme.h"
#include "cJSON.h"
#include "config.h"
#include "log.h"
#include "worker.h"
#include "ui.h"

#define POLL_PERIOD 120.0f

static float s_next_poll;
static unsigned s_reported_rev = ~0u;
static bool s_busy;

typedef struct {
    char body[900];
    bool poll;        // ask for changes first
    cJSON* changes;   // what the dashboard changed (owned)
} SyncJob;

static void sync_run(void* arg, NetCtx* net) {
    SyncJob* j = arg;
    HttpResp r;
    memset(&r, 0, sizeof r);  // freed below even when no request was made
    if (j->poll && net_get(net, "/device/settings", &r, 6000) && r.data) {
        cJSON* root = cJSON_ParseWithLength(r.data, r.len);
        cJSON* c = cJSON_DetachItemFromObjectCaseSensitive(root, "changes");
        if (cJSON_IsObject(c)) j->changes = c;
        else cJSON_Delete(c);
        cJSON_Delete(root);
    }
    http_resp_free(&r);
    if (j->body[0]) {
        net_post(net, "/device/settings", "application/json", j->body, strlen(j->body), &r, 6000);
        http_resp_free(&r);
    }
}

static void sync_done(void* arg) {
    SyncJob* j = arg;
    s_busy = false;
    if (j->changes) {
        int accent = g_config.accent, theme = g_config.theme;
        if (config_apply_changes(j->changes)) {
            if (g_config.accent != accent) accent_set(g_config.accent);
            if (g_config.theme != theme) theme_set(g_config.theme);
            config_save_async();  // bumps the revision: the new values are reported next
            app_toast("Settings changed from your PC", ui_ic_settings_idx, acc());
            log_printf("settings: changed from the dashboard");
        }
        cJSON_Delete(j->changes);
    }
    free(j);
}

static void submit(bool poll) {
    SyncJob* j = calloc(1, sizeof *j);
    if (!j) return;
    j->poll = poll;
    int n = config_settings_json(j->body + 1, (int)sizeof j->body - 3);
    if (n > 0 && n < (int)sizeof j->body - 3) {
        j->body[0] = '{';
        j->body[n + 1] = '}';
        j->body[n + 2] = 0;
    } else {
        j->body[0] = 0;
    }
    s_reported_rev = g_config_rev;
    s_busy = true;
    if (!job_submit(Q_BULK, sync_run, sync_done, j)) {
        s_busy = false;
        free(j);
    }
}

void devsync_tick(bool online, bool idle) {
    if (!online || !config_is_paired() || s_busy) return;
    if (g_time >= s_next_poll && idle) {
        s_next_poll = g_time + POLL_PERIOD;
        submit(true);
    } else if (g_config_rev != s_reported_rev) {
        submit(false);
    }
}

void devsync_now(void) { s_next_poll = 0; }

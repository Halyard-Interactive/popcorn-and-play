#include "worker.h"
#include "prof.h"

#include <3ds.h>
#include <string.h>

#include "log.h"

#define QUEUE_CAP 128
#define DONE_CAP 256
#define STACK_SIZE (64 * 1024)

typedef struct {
    JobRun run;
    JobDone done;
    void* arg;
} Job;

typedef struct {
    Job jobs[QUEUE_CAP];
    int head, count;
} Ring;

typedef struct {
    const char* name;
    JobQueue queues[2];  // served in this order
    int cores[3];        // tried in this order
    LightSemaphore sem;
    Thread thread;
    int core;
} Worker;

static Worker s_workers[] = {
    {"net", {Q_API, Q_BULK}, {1, 2, -2}, {0}, NULL, -1},
    {"hero", {Q_HERO, Q_PREFETCH}, {2, 1, -2}, {0}, NULL, -1},
};
#define NWORKERS (int)(sizeof s_workers / sizeof s_workers[0])

static Ring s_queues[Q_COUNT];
static Job s_done[DONE_CAP];
static int s_done_head, s_done_count;
static LightLock s_lock;
static volatile bool s_quit;
static bool (*s_busy)(void);

void workers_wait_while(bool (*busy)(void)) { s_busy = busy; }

static Worker* owner(JobQueue q) {
    for (int w = 0; w < NWORKERS; w++)
        for (int i = 0; i < 2; i++)
            if (s_workers[w].queues[i] == q) return &s_workers[w];
    return &s_workers[0];
}

static bool ring_push(Ring* r, Job j) {
    if (r->count == QUEUE_CAP) return false;
    r->jobs[(r->head + r->count) % QUEUE_CAP] = j;
    r->count++;
    return true;
}

static bool ring_pop(Ring* r, Job* j) {
    if (r->count == 0) return false;
    *j = r->jobs[r->head];
    r->head = (r->head + 1) % QUEUE_CAP;
    r->count--;
    return true;
}

static void worker_thread(void* arg) {
    Worker* w = arg;
    NetCtx* net = net_ctx_new();
    while (true) {
        LightSemaphore_Acquire(&w->sem, 1);
        if (s_quit) break;
        Job job;
        bool got = false, more = true;
        while (!got && more && !s_quit) {
            bool wait = s_busy && s_busy();
            LightLock_Lock(&s_lock);
            got = ring_pop(&s_queues[w->queues[0]], &job) || (!wait && ring_pop(&s_queues[w->queues[1]], &job));
            more = s_queues[w->queues[1]].count > 0;
            LightLock_Unlock(&s_lock);
            if (!got && more) svcSleepThread(60 * 1000 * 1000);
        }
        if (!got) continue;
        if (job.run) job.run(job.arg, net);
        if (job.done) {
            LightLock_Lock(&s_lock);
            while (s_done_count == DONE_CAP) {  // UI is far behind: wait for it
                LightLock_Unlock(&s_lock);
                svcSleepThread(2 * 1000 * 1000);
                LightLock_Lock(&s_lock);
            }
            s_done[(s_done_head + s_done_count) % DONE_CAP] = job;
            s_done_count++;
            LightLock_Unlock(&s_lock);
        }
    }
    net_ctx_free(net);
}

bool workers_start(void) {
    LightLock_Init(&s_lock);
    s_quit = false;
    // Core 1 is the "system" core; apps may use a share of it once a limit is set.
    APT_SetAppCpuTimeLimit(30);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    bool ok = true;
    for (int i = 0; i < NWORKERS; i++) {
        Worker* w = &s_workers[i];
        LightSemaphore_Init(&w->sem, 0, QUEUE_CAP * 2);
        for (int c = 0; c < 3 && !w->thread; c++) {
            // One step below the UI thread: work never preempts drawing.
            w->thread = threadCreate(worker_thread, w, STACK_SIZE, prio + 1, w->cores[c], false);
            if (w->thread) w->core = w->cores[c];
        }
        if (w->thread) log_printf("%s worker on core %d", w->name, w->core);
        else {
            log_printf("%s worker: could not start a thread", w->name);
            ok = false;
        }
    }
    return ok;
}

void workers_stop(void) {
    s_quit = true;
    for (int i = 0; i < NWORKERS; i++) {
        Worker* w = &s_workers[i];
        if (!w->thread) continue;
        LightSemaphore_Release(&w->sem, 1);
        threadJoin(w->thread, 3ULL * 1000 * 1000 * 1000);
        threadFree(w->thread);
        w->thread = NULL;
        w->core = -1;
    }
}

bool job_submit(JobQueue q, JobRun run, JobDone done, void* arg) {
    Worker* w = owner(q);
    if (!w->thread) return false;
    LightLock_Lock(&s_lock);
    bool ok = ring_push(&s_queues[q], (Job){run, done, arg});
    LightLock_Unlock(&s_lock);
    if (ok) LightSemaphore_Release(&w->sem, 1);
    return ok;
}

void jobs_poll_done(int max) {
    for (int i = 0; i < max; i++) {
        Job job;
        LightLock_Lock(&s_lock);
        bool got = s_done_count > 0;
        if (got) {
            job = s_done[s_done_head];
            s_done_head = (s_done_head + 1) % DONE_CAP;
            s_done_count--;
        }
        LightLock_Unlock(&s_lock);
        if (!got) return;
        job.done(job.arg);
        prof_mark("a job's result");
    }
}

int workers_net_core(void) { return s_workers[0].core; }

int jobs_pending(JobQueue q) {
    LightLock_Lock(&s_lock);
    int n = s_queues[q].count;
    LightLock_Unlock(&s_lock);
    return n;
}

// Background jobs. The UI thread never waits: it submits a job, a worker
// thread runs it, and the job's `done` callback comes back to the UI thread
// through jobs_poll_done() at the start of the next frame.
//
// Two workers, each with its own connection to the server:
//   net   Q_API, then Q_BULK      (JSON, list thumbnails, uploads)
//   hero  Q_HERO, then Q_PREFETCH (the top-screen picture, then its neighbours)
// so the picture the user is looking at never waits behind a list batch.
#pragma once
#include <stdbool.h>

#include "net.h"

typedef enum {
    Q_API,       // small JSON requests
    Q_BULK,      // list thumbnails, uploads
    Q_HERO,      // the picture the user is looking at right now
    Q_PREFETCH,  // pictures the user is likely to look at next
    Q_COUNT
} JobQueue;

typedef void (*JobRun)(void* arg, NetCtx* net);  // worker thread
typedef void (*JobDone)(void* arg);              // UI thread

bool workers_start(void);
// While this says so, the pictures (Q_BULK, Q_PREFETCH) wait: a video needs the connection.
void workers_wait_while(bool (*busy)(void));
void workers_stop(void);
// Returns false if the queue is full (the caller still owns arg).
bool job_submit(JobQueue q, JobRun run, JobDone done, void* arg);
// Call once per frame on the UI thread. Runs at most `max` done callbacks.
void jobs_poll_done(int max);
// Which core the net worker ended up on (-1 if not running).
int workers_net_core(void);
int jobs_pending(JobQueue q);

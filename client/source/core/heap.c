// The lock around malloc. The C library's own is a plain one: when a thread that isn't urgent holds it and a busier one
// takes the processor from it (working out a secure connection takes a while), the screen had to wait for both. The
// system's mutex lends the waiting thread's urgency to whoever holds it, so it's let go at once.
#include <3ds.h>
#include <sys/reent.h>

static Handle s_mutex;

void __malloc_lock(struct _reent* r);
void __malloc_unlock(struct _reent* r);

void __malloc_lock(struct _reent* r) {
    (void)r;
    if (!s_mutex) svcCreateMutex(&s_mutex, false);  // the very first malloc, long before there's a second thread
    svcWaitSynchronization(s_mutex, U64_MAX);
}

void __malloc_unlock(struct _reent* r) {
    (void)r;
    svcReleaseMutex(s_mutex);
}

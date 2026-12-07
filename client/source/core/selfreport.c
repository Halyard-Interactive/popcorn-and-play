#include "selfreport.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "log.h"

static float bench_ms(void) {
    // A dependent integer chain the compiler can't fold or vectorise.
    volatile u32 sink = 0;
    u32 x = 12345;
    u64 t0 = svcGetSystemTick();
    for (u32 i = 0; i < 4000000; i++) x = x * 1103515245u + 12345u;
    sink = x;
    (void)sink;
    return (float)((svcGetSystemTick() - t0) / CPU_TICKS_PER_MSEC);
}

static volatile int s_ran;
static void noop_thread(void* arg) { s_ran = (int)(intptr_t)arg; }

typedef struct {
    LightEvent done;
    Result rc;
    u32 workbuf;
} MvdProbe;

static void mvd_probe_thread(void* arg) {
    MvdProbe* p = arg;
    MVDSTD_CalculateWorkBufSizeConfig calc;
    memset(&calc, 0, sizeof calc);
    calc.level.enable = 1;
    calc.level.flag = MVD_CALC_WITH_LEVEL_FLAG_ENABLE_CALC | MVD_CALC_WITH_LEVEL_FLAG_ENABLE_EXTRA_OP |
                      MVD_CALC_WITH_LEVEL_FLAG_UNK;
    calc.level.level = MVD_H264_LEVEL_3_0;
    calc.width = 400;
    calc.height = 240;
    u32 size = MVD_DEFAULT_WORKBUF_SIZE;
    if (R_FAILED(mvdstdCalculateBufferSize(&calc, &size))) size = MVD_DEFAULT_WORKBUF_SIZE;
    p->workbuf = size;
    p->rc = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_BGR565, size, NULL);
    if (R_SUCCEEDED(p->rc)) mvdstdExit();
    LightEvent_Signal(&p->done);
}

void selfreport_run(SelfReport* r) {
    memset(r, 0, sizeof *r);
    APT_CheckNew3DS(&r->new3ds);

    osSetSpeedupEnable(false);
    svcSleepThread(10 * 1000 * 1000);
    r->bench_slow_ms = bench_ms();
    osSetSpeedupEnable(true);
    svcSleepThread(10 * 1000 * 1000);
    r->bench_fast_ms = bench_ms();
    log_printf("selfreport: bench %.1f / %.1f ms", r->bench_slow_ms, r->bench_fast_ms);

    // Core 1 needs a CPU time limit before threads may run there.
    APT_SetAppCpuTimeLimit(30);
    u32 limit = 0;
    APT_GetAppCpuTimeLimit(&limit);
    r->cpu_limit = limit;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    for (int core = 0; core < 4; core++) {
        s_ran = -1;
        log_printf("selfreport: thread on core %d", core);
        Thread t = threadCreate(noop_thread, (void*)(intptr_t)core, 4096, prio + 1, core, false);
        if (t) {
            threadJoin(t, 1000ULL * 1000 * 1000);
            threadFree(t);
            r->core_ok[core] = (s_ran == core);
        }
    }

    log_printf("selfreport: cores %d%d%d%d", r->core_ok[0], r->core_ok[1], r->core_ok[2], r->core_ok[3]);
    r->linear_free_kb = linearSpaceFree() / 1024;
    r->app_free_kb = osGetMemRegionFree(MEMREGION_APPLICATION) / 1024;

    // The decoder probe runs on a helper thread with a timeout: emulators
    // (Azahar) don't implement mvd:STD and never answer the request.
    r->mvd_init = 1;
    if (r->new3ds) {
        static MvdProbe probe;  // static: a stuck probe thread may outlive this call
        memset(&probe, 0, sizeof probe);
        LightEvent_Init(&probe.done, RESET_STICKY);
        Thread t = threadCreate(mvd_probe_thread, &probe, 16 * 1024, prio - 1, -2, true);
        if (t && LightEvent_WaitTimeout(&probe.done, 2000LL * 1000 * 1000) == 0) {
            r->mvd_init = probe.rc;
            r->mvd_workbuf_kb = probe.workbuf / 1024;
        } else {
            r->mvd_init = 2;  // timed out: no hardware decoder answered
        }
    }

    log_printf("selfreport: mvd 0x%08lX", (unsigned long)r->mvd_init);
    struct stat st;
    r->dsp_firmware = stat("sdmc:/3ds/dspfirm.cdc", &st) == 0;
    Result nd = ndspInit();
    r->ndsp_init = nd;
    if (R_SUCCEEDED(nd)) ndspExit();

    log_printf("selfreport: ndsp 0x%08lX", (unsigned long)r->ndsp_init);
    r->launched_by_3dslink = __3dslink_host.s_addr != 0;
}

size_t selfreport_json(const SelfReport* r, char* out, size_t cap) {
    float ratio = r->bench_fast_ms > 0 ? r->bench_slow_ms / r->bench_fast_ms : 0.0f;
    int n = snprintf(out, cap,
                     "{\"app\":\"popcornplay\",\"version\":\"" APP_VERSION "\",\"new3ds\":%s,"
                     "\"bench_slow_ms\":%.1f,\"bench_fast_ms\":%.1f,\"speedup_ratio\":%.2f,"
                     "\"speedup_ok\":%s,\"cores\":[%d,%d,%d,%d],\"cpu_limit\":%u,"
                     "\"linear_free_kb\":%u,\"app_free_kb\":%u,\"mvd_init\":\"0x%08lX\",\"mvd_ok\":%s,"
                     "\"mvd_workbuf_kb\":%u,\"dsp_firmware\":%s,\"ndsp_init\":\"0x%08lX\",\"via_3dslink\":%s}",
                     r->new3ds ? "true" : "false", r->bench_slow_ms, r->bench_fast_ms, ratio,
                     ratio > 2.0f ? "true" : "false", r->core_ok[0], r->core_ok[1], r->core_ok[2], r->core_ok[3],
                     r->cpu_limit, r->linear_free_kb, r->app_free_kb, (unsigned long)r->mvd_init,
                     r->mvd_init == 0 ? "true" : "false", r->mvd_workbuf_kb, r->dsp_firmware ? "true" : "false",
                     (unsigned long)r->ndsp_init, r->launched_by_3dslink ? "true" : "false");
    return n < 0 ? 0 : ((size_t)n < cap ? (size_t)n : cap - 1);
}

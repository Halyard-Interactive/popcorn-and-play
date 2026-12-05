// Start-up self-report: proves on real hardware that the app got what it
// needs (804 MHz, extra cores, linear memory, the hardware video decoder,
// DSP firmware). Measured before the UI starts; posted once paired.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    bool new3ds;
    float bench_slow_ms;  // fixed loop with the speed-up off
    float bench_fast_ms;  // same loop with osSetSpeedupEnable(true)
    bool core_ok[4];      // could a thread be created on core n
    unsigned linear_free_kb;
    unsigned app_free_kb;
    long mvd_init;  // Result of mvdstdInit (0 = success), or 1 if skipped
    unsigned mvd_workbuf_kb;
    bool dsp_firmware;  // sdmc:/3ds/dspfirm.cdc exists
    long ndsp_init;     // Result of ndspInit
    unsigned cpu_limit;
    bool launched_by_3dslink;
} SelfReport;

// Runs the checks. Must be called before osSetSpeedupEnable(true) elsewhere;
// leaves the speed-up enabled.
void selfreport_run(SelfReport* r);
size_t selfreport_json(const SelfReport* r, char* out, size_t cap);

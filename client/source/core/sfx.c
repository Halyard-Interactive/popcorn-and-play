#include "sfx.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "log.h"

#define RATE 32000
#define FIRST_CH 16  // channels 0-15 stay free for video audio
#define NCH 4

static const char* NAMES[SFX_COUNT] = {"move", "select", "back",  "tab",  "on",   "off",  "open",
                                       "close", "refresh", "error", "toast", "tick", "intro",
                                       "pop1", "pop2", "pop3", "lamp", "tv"};

static s16* s_pcm[SFX_COUNT];
static u32 s_len[SFX_COUNT];  // samples
static ndspWaveBuf s_buf[NCH];
static int s_next;
static bool s_ok;
static u64 s_last_tick[SFX_COUNT];

static void load(int i) {
    char path[48];
    snprintf(path, sizeof path, "romfs:/sfx/%s.pcm", NAMES[i]);
    FILE* f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0 && n < 256 * 1024) {
        s_pcm[i] = linearAlloc((size_t)n);  // the DSP reads from linear memory
        if (s_pcm[i] && fread(s_pcm[i], 1, (size_t)n, f) == (size_t)n) {
            s_len[i] = (u32)n / 2;
            DSP_FlushDataCache(s_pcm[i], (u32)n);
        } else if (s_pcm[i]) {
            linearFree(s_pcm[i]);
            s_pcm[i] = NULL;
        }
    }
    fclose(f);
}

bool sfx_ready(void) { return s_ok; }

bool sfx_init(void) {
    Result rc = ndspInit();
    if (R_FAILED(rc)) {
        log_printf("sfx: ndspInit 0x%08lX (no DSP firmware?)", (unsigned long)rc);
        return false;
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (int c = 0; c < NCH; c++) {
        int ch = FIRST_CH + c;
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        ndspChnSetRate(ch, RATE);
        ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
    }
    memset(s_buf, 0, sizeof s_buf);
    for (int i = 0; i < SFX_COUNT; i++) load(i);
    s_ok = true;
    return true;
}

void sfx_exit(void) {
    if (!s_ok) return;
    for (int c = 0; c < NCH; c++) ndspChnWaveBufClear(FIRST_CH + c);
    ndspExit();
    for (int i = 0; i < SFX_COUNT; i++) {
        if (s_pcm[i]) linearFree(s_pcm[i]);
        s_pcm[i] = NULL;
    }
    s_ok = false;
}

bool sfx_dsp_ready(void) { return s_ok; }

void sfx_play(Sfx s) {
    if (!s_ok || !g_config.sound_on || (unsigned)s >= SFX_COUNT || !s_pcm[s]) return;
    // The same sound twice within 30 ms would only smear (key repeat, flings).
    u64 now = svcGetSystemTick();
    if (now - s_last_tick[s] < (u64)(30 * CPU_TICKS_PER_MSEC)) return;
    s_last_tick[s] = now;

    int ch = FIRST_CH + s_next;
    ndspChnWaveBufClear(ch);
    float v = (float)g_config.sound_volume / 100.0f;
    float mix[12] = {0};
    mix[0] = mix[1] = v * v;  // perceptual curve
    ndspChnSetMix(ch, mix);
    ndspWaveBuf* b = &s_buf[s_next];
    memset(b, 0, sizeof *b);
    b->data_vaddr = s_pcm[s];
    b->nsamples = s_len[s];
    ndspChnWaveBufAdd(ch, b);
    s_next = (s_next + 1) % NCH;
}


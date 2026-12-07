// UI sound effects through the DSP (ndsp). Short PCM clips from romfs,
// played on a few rotating channels; respects Settings (on/off, volume).
#pragma once
#include <stdbool.h>

typedef enum {
    SFX_MOVE,     // selection steps
    SFX_SELECT,   // confirm / open
    SFX_BACK,     // back / dismiss
    SFX_TAB,      // tab change
    SFX_ON,       // switch on
    SFX_OFF,      // switch off
    SFX_OPEN,     // a screen or sheet opens
    SFX_CLOSE,    // ... and closes
    SFX_REFRESH,  // pull to refresh triggered
    SFX_ERROR,    // something failed
    SFX_TOAST,    // a message appears
    SFX_TICK,     // slider detent
    SFX_INTRO,    // the name lands on the title screen
    SFX_POUR,     // popcorn falling into its bucket
    SFX_LAMP,     // the lamp's switch
    SFX_TV,       // the television's
    SFX_CURTAIN,  // the curtain, closing and opening
    SFX_COUNT
} Sfx;

// Needs the DSP firmware (sdmc:/3ds/dspfirm.cdc); without it, stays silent.
bool sfx_init(void);
bool sfx_ready(void);  // the sound library started (the DSP is in use)
void sfx_exit(void);
void sfx_play(Sfx s);
// The DSP is running (video audio shares it).
bool sfx_dsp_ready(void);

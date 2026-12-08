// UI sound effects through the DSP (ndsp). Short PCM clips from romfs,
// played on a few rotating channels; respects Settings (on/off, volume).
#pragma once
#include <stdbool.h>

typedef enum {
    SFX_MOVE,     // selection steps
    SFX_SELECT,   // confirm / open
    SFX_BACK,     // back / dismiss
    SFX_TAB,      // tab change
    SFX_REFRESH,  // pull to refresh triggered
    SFX_ERROR,    // something failed
    SFX_TOAST,    // a message appears
    SFX_INTRO,    // the name lands on the title screen: popcorn
    SFX_LAMP,     // the lamp's switch
    SFX_TV,       // the television's
    SFX_CURTAIN,  // the curtain, closing and opening
    SFX_AWARD,    // an achievement
    SFX_COUNT,
    // the same sounds for more things, as in the sister games
    SFX_ON = SFX_SELECT, SFX_OFF = SFX_SELECT, SFX_OPEN = SFX_SELECT, SFX_CLOSE = SFX_BACK, SFX_TICK = SFX_MOVE
} Sfx;

// Needs the DSP firmware (sdmc:/3ds/dspfirm.cdc); without it, stays silent.
bool sfx_init(void);
bool sfx_ready(void);  // the sound library started (the DSP is in use)
void sfx_exit(void);
void sfx_play(Sfx s);
// The DSP is running (video audio shares it).
bool sfx_dsp_ready(void);

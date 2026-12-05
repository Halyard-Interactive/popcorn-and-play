// What each quality setting means, shared by Settings and the player.
// The picture always fits the 400x240 top screen (400x225 for widescreen videos);
// the settings differ in frame rate, bitrate and how sharp a source the server starts from.
// Audio only has no picture at all: the top screen shows the video's thumbnail.
#pragma once
#include "config.h"

typedef struct {
    const char* name;
    const char* key;   // what the server calls it
    int fps;           // at most
    float mbps;        // video + sound, at most
    int source;        // the YouTube version the server converts from
    int mb_hour;       // data per hour, at most
} QualityDef;

static const QualityDef QUALITY[QUALITY_COUNT] = {
    [QUALITY_AUTO] = {"Auto", "std", 30, 0.8f, 360, 380},
    [QUALITY_LOW] = {"Data saver", "low", 24, 0.48f, 360, 215},
    [QUALITY_STD] = {"Standard", "std", 30, 0.83f, 360, 375},
    [QUALITY_HIGH] = {"High", "high", 30, 1.56f, 720, 700},
    [QUALITY_ULTRA] = {"Ultra", "ultra", 60, 2.36f, 720, 1060},
    [QUALITY_AUDIO] = {"Audio only", "audio", 0, 0.13f, 0, 60},
    [QUALITY_ULTRAPLUS] = {"Ultra+", "ultraplus", 60, 2.76f, 1080, 1240},
};

// The order the lists show them in (saved settings use the enum's numbers, which never change).
static const int QUALITY_ORDER[QUALITY_COUNT] = {QUALITY_AUTO, QUALITY_LOW, QUALITY_STD, QUALITY_HIGH,
                                                 QUALITY_ULTRA, QUALITY_ULTRAPLUS, QUALITY_AUDIO};
static inline int quality_position(int q) {
    for (int i = 0; i < QUALITY_COUNT; i++)
        if (QUALITY_ORDER[i] == q) return i;
    return 0;
}

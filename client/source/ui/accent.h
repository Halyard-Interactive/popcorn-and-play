// The one accent colour (Refract: "one tinted action per view"), chosen in
// Settings from Refract's spectrum. Blue is Refract's own accent.
//
// Themes go further: a special edition recolours the accent and the
// background together, in palettes that nod to classic games (colours only;
// no names, logos or artwork).
#pragma once
#include <3ds/types.h>

typedef struct {
    const char* name;
    u32 accent;  // text and symbols on dark content
    u32 fill;    // filled controls
    u32 glass;   // tinted glass
} AccentDef;

typedef struct {
    const char* name;
    const char* blurb;  // one line for Settings
    u32 accent, fill, glass;
    u32 bg, raised;
} ThemeDef;

extern const AccentDef ACCENTS[];
extern const int ACCENT_COUNT;
extern const ThemeDef THEMES[];
extern const int THEME_COUNT;

void accent_set(int index);
int accent_index(void);
// 0 = no theme (the accent colour above applies).
void theme_set(int index);
int theme_index(void);
u32 acc(void);
u32 acc_fill(void);
u32 acc_glass(void);

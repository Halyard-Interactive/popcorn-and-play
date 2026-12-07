#include "accent.h"

#include <stdbool.h>

#include "theme.h"

#define CH(c, s) (((c) >> (s)) & 0xFFu)
#define MIXW(v) ((v) + ((255u - (v)) * 45u) / 100u)
#define LIGHTEN(c) (MIXW(CH(c, 0)) | MIXW(CH(c, 8)) << 8 | MIXW(CH(c, 16)) << 16 | 0xFF000000u)
// Packed like C2D_Color32(r, g, b, 255).
#define RGB(r, g, b) (0xFF000000u | (u32)(b) << 16 | (u32)(g) << 8 | (u32)(r))
#define COLOUR(name, fill) {name, fill, LIGHTEN(fill)}

uint32_t g_th_bg = TH_BG_DEFAULT, g_th_bg_raised = TH_BG_RAISED_DEFAULT;

// Saved by index (and the server's dashboard knows this order): new colours go at the end.
const AccentDef ACCENTS[] = {
    {"Gold", RGB(0xF8, 0xB6, 0x36), RGB(0xFF, 0xC4, 0x28)},
    COLOUR("Teal", RGB(0x1C, 0xA8, 0x9E)),
    COLOUR("Green", RGB(0x46, 0xA8, 0x3C)),
    COLOUR("Violet", RGB(0x8E, 0x5C, 0xD8)),
    COLOUR("Rose", RGB(0xE0, 0x4E, 0x8A)),
    COLOUR("Coral", RGB(0xF0, 0x70, 0x4A)),
    COLOUR("Amber", RGB(0xE8, 0x8A, 0x1E)),
    COLOUR("Sky", RGB(0x3C, 0x9C, 0xE0)),
    COLOUR("Indigo", RGB(0x5A, 0x6E, 0xE0)),
    COLOUR("Graphite", RGB(0x8A, 0x90, 0x9C)),
    COLOUR("Blue", RGB(0x2E, 0x78, 0xE8)),
};
const int ACCENT_COUNT = sizeof ACCENTS / sizeof ACCENTS[0];

#define THEME(name, blurb, accent, fill, bg, raised) {name, blurb, accent, fill, bg, raised}

const ThemeDef THEMES[] = {
    {"Living room", "A walnut table, string lights and your own highlight colour.", 0, 0, TH_BG_DEFAULT, TH_BG_RAISED_DEFAULT},
    THEME("Red Cap", "Blue denim with a red glow.", RGB(0xFF, 0x7A, 0x6E), RGB(0xE5, 0x25, 0x21),
          RGB(0x0A, 0x0E, 0x1F), RGB(0x16, 0x1D, 0x38)),
    THEME("Forest Hero", "Gold light falling through leaves.", RGB(0xE9, 0xC4, 0x6A), RGB(0x2E, 0x9E, 0x4A),
          RGB(0x0A, 0x12, 0x0C), RGB(0x16, 0x22, 0x1A)),
    THEME("Capture", "Deep red with a band of light.", RGB(0xFF, 0x86, 0x6C), RGB(0xE3, 0x35, 0x0D),
          RGB(0x12, 0x10, 0x12), RGB(0x24, 0x1B, 0x1D)),
    THEME("Puffball", "Pink bubbles floating up.", RGB(0xFF, 0xA3, 0xCF), RGB(0xE8, 0x55, 0x9A),
          RGB(0x15, 0x0B, 0x13), RGB(0x28, 0x16, 0x22)),
    THEME("Bounty Hunter", "A green visor with a slow scan line.", RGB(0x86, 0xF2, 0x86), RGB(0xE8, 0x74, 0x1E),
          RGB(0x0C, 0x0F, 0x0A), RGB(0x1A, 0x21, 0x16)),
    THEME("Turf Ink", "Splashes of neon ink.", RGB(0xD2, 0xFF, 0x4A), RGB(0x8A, 0x3F, 0xFF),
          RGB(0x0D, 0x0A, 0x14), RGB(0x1B, 0x15, 0x28)),
    THEME("Island", "Sea, sand and slow waves.", RGB(0xF2, 0xE2, 0xA0), RGB(0x4C, 0xAF, 0x6A),
          RGB(0x0D, 0x13, 0x12), RGB(0x1A, 0x24, 0x21)),
    THEME("Dot Matrix", "The green grid of an old pocket screen.", RGB(0xC4, 0xDA, 0x5A), RGB(0x8B, 0xAC, 0x0F),
          RGB(0x0F, 0x26, 0x0F), RGB(0x1E, 0x3C, 0x1E)),
    THEME("Red Visor", "A red grid rolling to the horizon.", RGB(0xFF, 0x5C, 0x5C), RGB(0xD5, 0x00, 0x00),
          RGB(0x00, 0x00, 0x00), RGB(0x1A, 0x03, 0x03)),
    THEME("Starfighter", "Stars drifting past.", RGB(0x9C, 0xC9, 0xFF), RGB(0x2F, 0x7B, 0xE5),
          RGB(0x07, 0x0A, 0x14), RGB(0x12, 0x1B, 0x30)),
    THEME("Retro Red", "Red and cream stripes with faint TV lines.", RGB(0xEA, 0xD8, 0xB5), RGB(0xB7, 0x1C, 0x2C),
          RGB(0x15, 0x11, 0x0E), RGB(0x27, 0x20, 0x1A)),
};
const int THEME_COUNT = sizeof THEMES / sizeof THEMES[0];

static int s_index, s_theme;

void accent_set(int index) { s_index = (index >= 0 && index < ACCENT_COUNT) ? index : 0; }
int accent_index(void) { return s_index; }

void theme_set(int index) {
    s_theme = (index >= 0 && index < THEME_COUNT) ? index : 0;
    g_th_bg = THEMES[s_theme].bg;
    g_th_bg_raised = THEMES[s_theme].raised;
}

int theme_index(void) { return s_theme; }
u32 acc(void) { return s_theme ? THEMES[s_theme].accent : ACCENTS[s_index].accent; }
u32 acc_fill(void) { return s_theme ? THEMES[s_theme].fill : ACCENTS[s_index].fill; }

// Gold is drawn as the sister apps draw it. The other colours get the same steps from their own hue.
static u32 mix(u32 a, u32 b, unsigned t) {  // t of 100: how much b
    u32 out = 0xFF000000u;
    for (int s = 0; s < 24; s += 8) out |= ((CH(a, s) * (100u - t) + CH(b, s) * t) / 100u) << s;
    return out;
}
static bool gold(void) { return s_theme == 0 && s_index == 0; }
u32 lit_top(void) { return gold() ? RGB(0xFF, 0xE6, 0x8A) : mix(acc_fill(), 0xFFFFFFFFu, 72); }
u32 lit_bottom(void) { return gold() ? RGB(0xF8, 0xB6, 0x36) : mix(acc_fill(), 0xFFFFFFFFu, 42); }
u32 lit_edge(void) { return gold() ? RGB(0xCE, 0x8A, 0x18) : mix(acc_fill(), 0xFF000000u, 18); }

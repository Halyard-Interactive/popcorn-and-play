#include "accent.h"

#include "theme.h"

// Spectrum hues carry white glyphs (Refract `on-hue`); the lighter text tint
// is the hue mixed towards white so it reads on the dark content layer.
#define LIGHTEN(c) LIGHTEN_((c))
#define CH(c, s) (((c) >> (s)) & 0xFFu)
#define MIXW(v) ((v) + ((255u - (v)) * 45u) / 100u)
#define LIGHTEN_(c) (MIXW(CH(c, 0)) | MIXW(CH(c, 8)) << 8 | MIXW(CH(c, 16)) << 16 | 0xFF000000u)
#define GLASS(c) (((c) & 0x00FFFFFFu) | 0xF0000000u)
// Packed like C2D_Color32(r, g, b, 255).
#define RGB(r, g, b) (0xFF000000u | (u32)(b) << 16 | (u32)(g) << 8 | (u32)(r))

uint32_t g_th_bg = TH_BG_DEFAULT, g_th_bg_raised = TH_BG_RAISED_DEFAULT;

// Saved by index: new colours go at the end.
const AccentDef ACCENTS[] = {
    {"Blue", TH_ACCENT, TH_ACCENT_FILL, TH_ACCENT_GLASS},
    {"Teal", LIGHTEN(TH_HUE_TEAL), TH_HUE_TEAL, GLASS(TH_HUE_TEAL)},
    {"Green", LIGHTEN(TH_HUE_GREEN), TH_HUE_GREEN, GLASS(TH_HUE_GREEN)},
    {"Violet", LIGHTEN(TH_HUE_VIOLET), TH_HUE_VIOLET, GLASS(TH_HUE_VIOLET)},
    {"Rose", LIGHTEN(TH_HUE_ROSE), TH_HUE_ROSE, GLASS(TH_HUE_ROSE)},
    {"Coral", LIGHTEN(TH_HUE_CORAL), TH_HUE_CORAL, GLASS(TH_HUE_CORAL)},
    {"Amber", LIGHTEN(TH_HUE_AMBER), TH_HUE_AMBER, GLASS(TH_HUE_AMBER)},
    {"Sky", LIGHTEN(TH_HUE_SKY), TH_HUE_SKY, GLASS(TH_HUE_SKY)},
    {"Indigo", LIGHTEN(TH_HUE_INDIGO), TH_HUE_INDIGO, GLASS(TH_HUE_INDIGO)},
    {"Graphite", RGB(0xD8, 0xDB, 0xE2), RGB(0x5A, 0x5E, 0x6A), GLASS(RGB(0x5A, 0x5E, 0x6A))},
};
const int ACCENT_COUNT = sizeof ACCENTS / sizeof ACCENTS[0];

#define THEME(name, blurb, accent, fill, bg, raised) {name, blurb, accent, fill, GLASS(fill), bg, raised}

const ThemeDef THEMES[] = {
    {"None", "Your accent colour on Refract's dark background.", 0, 0, 0, TH_BG_DEFAULT, TH_BG_RAISED_DEFAULT},
    THEME("Red Cap", "Red and blue, like a certain plumber's overalls.", RGB(0xFF, 0x7A, 0x6E), RGB(0xE5, 0x25, 0x21),
          RGB(0x0A, 0x0E, 0x1F), RGB(0x16, 0x1D, 0x38)),
    THEME("Forest Hero", "Tunic green and a golden triangle.", RGB(0xE9, 0xC4, 0x6A), RGB(0x2E, 0x9E, 0x4A),
          RGB(0x0A, 0x12, 0x0C), RGB(0x16, 0x22, 0x1A)),
    THEME("Capture", "Red and white, thrown at small monsters.", RGB(0xFF, 0x86, 0x6C), RGB(0xE3, 0x35, 0x0D),
          RGB(0x12, 0x10, 0x12), RGB(0x24, 0x1B, 0x1D)),
    THEME("Puffball", "Round, pink and always hungry.", RGB(0xFF, 0xA3, 0xCF), RGB(0xE8, 0x55, 0x9A),
          RGB(0x15, 0x0B, 0x13), RGB(0x28, 0x16, 0x22)),
    THEME("Bounty Hunter", "Power-suit orange behind a green visor.", RGB(0x86, 0xF2, 0x86), RGB(0xE8, 0x74, 0x1E),
          RGB(0x0C, 0x0F, 0x0A), RGB(0x1A, 0x21, 0x16)),
    THEME("Turf Ink", "Neon ink, splattered everywhere.", RGB(0xD2, 0xFF, 0x4A), RGB(0x8A, 0x3F, 0xFF),
          RGB(0x0D, 0x0A, 0x14), RGB(0x1B, 0x15, 0x28)),
    THEME("Island", "Slow island days: leaves, sand and sea.", RGB(0xF2, 0xE2, 0xA0), RGB(0x4C, 0xAF, 0x6A),
          RGB(0x0D, 0x13, 0x12), RGB(0x1A, 0x24, 0x21)),
    THEME("Dot Matrix", "Four shades of green on a pocket screen.", RGB(0xC4, 0xDA, 0x5A), RGB(0x8B, 0xAC, 0x0F),
          RGB(0x0F, 0x26, 0x0F), RGB(0x1E, 0x3C, 0x1E)),
    THEME("Red Visor", "Red on black, as seen through a visor.", RGB(0xFF, 0x5C, 0x5C), RGB(0xD5, 0x00, 0x00),
          RGB(0x00, 0x00, 0x00), RGB(0x1A, 0x03, 0x03)),
    THEME("Starfighter", "Deep space blue and silver wings.", RGB(0x9C, 0xC9, 0xFF), RGB(0x2F, 0x7B, 0xE5),
          RGB(0x07, 0x0A, 0x14), RGB(0x12, 0x1B, 0x30)),
    THEME("Retro Red", "The red and cream of a family computer.", RGB(0xEA, 0xD8, 0xB5), RGB(0xB7, 0x1C, 0x2C),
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
u32 acc_glass(void) { return s_theme ? THEMES[s_theme].glass : ACCENTS[s_index].glass; }

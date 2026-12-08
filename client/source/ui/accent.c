#include "accent.h"

#include <stdbool.h>

#include "theme.h"

#define CH(c, s) (((c) >> (s)) & 0xFFu)
#define MIXW(v) ((v) + ((255u - (v)) * 45u) / 100u)
#define LIGHTEN(c) (MIXW(CH(c, 0)) | MIXW(CH(c, 8)) << 8 | MIXW(CH(c, 16)) << 16 | 0xFF000000u)
// Packed like C2D_Color32(r, g, b, 255).
#define RGB(r, g, b) (0xFF000000u | (u32)(b) << 16 | (u32)(g) << 8 | (u32)(r))
#define COLOUR(name, fill) {name, fill, LIGHTEN(fill)}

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

static int s_index;

void accent_set(int index) { s_index = (index >= 0 && index < ACCENT_COUNT) ? index : 0; }
int accent_index(void) { return s_index; }
u32 acc(void) { return ACCENTS[s_index].accent; }
u32 acc_fill(void) { return ACCENTS[s_index].fill; }

// Gold is drawn as the sister apps draw it. The other colours get the same steps from their own hue.
static u32 mix(u32 a, u32 b, unsigned t) {  // t of 100: how much b
    u32 out = 0xFF000000u;
    for (int s = 0; s < 24; s += 8) out |= ((CH(a, s) * (100u - t) + CH(b, s) * t) / 100u) << s;
    return out;
}
static bool gold(void) { return s_index == 0; }
u32 lit_top(void) { return gold() ? RGB(0xFF, 0xE6, 0x8A) : mix(acc_fill(), 0xFFFFFFFFu, 72); }
u32 lit_bottom(void) { return gold() ? RGB(0xF8, 0xB6, 0x36) : mix(acc_fill(), 0xFFFFFFFFu, 42); }
u32 lit_edge(void) { return gold() ? RGB(0xCE, 0x8A, 0x18) : mix(acc_fill(), 0xFF000000u, 18); }

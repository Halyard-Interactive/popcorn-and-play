// Popcorn & Play's look, shared with its sister apps (Deeds & Dice, Sizzle & Fizz): cream cards and
// glossy buttons on a walnut table, the living room behind them on the top screen, one rounded
// typeface (Fredoka). Red is the main thing to press, green the other good ones, cream the rest.
// Whatever you're on turns gold all over (or the colour picked in Settings): never an outline.
//
// Colours are packed like C2D_Color32(r, g, b, a): 0xAABBGGRR.
#pragma once
#include <stdint.h>

extern uint32_t g_th_bg, g_th_bg_raised;  // ui/accent.c: a theme's own background

// Words and symbols on cream.
#define TH_INK 0xFF18243Au
#define TH_INK_SOFT 0xFF4A5A70u
#define TH_INK_FAINT 0xFF7C90A4u
#define TH_INK_VALUE 0xFF0C4E9Eu  // what a setting is set to (a warm brown-orange)
#define TH_INK_LINE 0xFFACC8D8u   // rules
#define TH_INK_GOOD 0xFF2A7A1Eu
#define TH_INK_WARN 0xFF0A5AB4u
#define TH_INK_BAD 0xFF1A22B4u

// Words and symbols straight on the walnut, the room, or dark glass.
#define TH_LIGHT 0xFFEBF8FFu
#define TH_LIGHT_SOFT 0xFFC4DCECu
#define TH_LIGHT_FAINT 0xFF92AEC4u
#define TH_LIGHT_SHADOW 0xB0000000u
#define TH_GOLD 0xFF28C4FFu
#define TH_GOOD 0xFF6AD46Au
#define TH_WARN 0xFF4DB4FFu
#define TH_BAD 0xFF6A72FFu

// Over the video itself.
#define TH_MEDIA 0xFFFFFFFFu
#define TH_MEDIA_SOFT 0xD1FFFFFFu

// Faces: top and bottom of the gradient. The lip under a button is its bottom colour, darkened.
#define TH_CREAM_T 0xFFF8FDFFu
#define TH_CREAM_B 0xFFD8E8F4u
#define TH_CREAM_EDGE 0xFFA4BED0u
#define TH_RED_T 0xFF4450F0u
#define TH_RED_B 0xFF1E22C0u
#define TH_GREEN_T 0xFF5CC44Eu
#define TH_GREEN_B 0xFF328A28u
#define TH_DARK_T 0xFF323A46u
#define TH_DARK_B 0xFF1C2028u
#define TH_GLASS 0xB40E1218u        // smoked glass on the walnut
#define TH_GLASS_RIM 0x30FFFFFFu
#define TH_GROOVE 0x70060A0Eu       // a sunken track
#define TH_GROOVE_CREAM 0xFFB8CAD8u // ...on cream
#define TH_SCRIM 0xB00A101Au        // darkens what a sheet covers

#define TH_BG_DEFAULT 0xFF0A1016u
#define TH_BG_RAISED_DEFAULT 0xFF161E28u
#define TH_BG (g_th_bg)

// Sizes: one system on every screen.
#define TH_M 8.0f          // margin round and between things
#define TH_PRIMARY 60.0f   // the main button
#define TH_SECONDARY 46.0f
#define TH_ROW 40.0f
#define TH_R_CARD 12.0f
#define TH_R_BUTTON 12.0f
#define TH_R_ROW 8.0f

// Durations, seconds.
#define TH_DURATION_FAST 0.160f
#define TH_DURATION_SHIMMER 1.600f

// Cubic-bezier easings: x1, y1, x2, y2.
#define TH_EASE_STANDARD 0.200f, 0.000f, 0.000f, 1.000f
#define TH_EASE_ENTER 0.050f, 0.700f, 0.100f, 1.000f

// Springs: response (s), damping ratio.
#define TH_SPRING_SMOOTH 0.460f, 1.000f
#define TH_SPRING_SNAPPY 0.340f, 0.820f
#define TH_SPRING_BOUNCY 0.420f, 0.620f
#define TH_SPRING_GEL 0.300f, 0.460f
#define TH_SPRING_FOLLOW 0.090f, 1.000f

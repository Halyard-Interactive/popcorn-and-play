#include "text.h"

#include <math.h>
#include <string.h>

#include "../core/log.h"
#include "draw.h"
#include "textfit.h"

static const char* FONT_FILES[F_COUNT] = {
    "romfs:/font/huge.bcfnt",  "romfs:/font/large.bcfnt", "romfs:/font/title.bcfnt", "romfs:/font/head.bcfnt",
    "romfs:/font/body.bcfnt",  "romfs:/font/meta.bcfnt",  "romfs:/font/small.bcfnt",
};

static C2D_Font s_fonts[F_COUNT];
static float s_line[F_COUNT];
static float s_cell[F_COUNT];
static float s_sys_line, s_sys_cell;

// citro2d draws every font as if its glyph cell were 30 px tall
// (textScale = 30 / cellHeight). This undoes that, so a draw scale of
// px_scale gives glyphs px_scale times their native pixel size.
static float c2d_scale(float px_scale, float cell) { return cell > 0 ? px_scale * cell / 30.0f : px_scale; }

typedef struct {
    C2D_Font font;  // NULL = system font
    float scale;
} WidthCtx;

static float glyph_width(void* ctx, uint32_t cp) {
    WidthCtx* w = ctx;
    int idx = C2D_FontGlyphIndexFromCodePoint(w->font, cp);
    charWidthInfo_s* info = C2D_FontGetCharWidthInfo(w->font, idx);
    return info ? (float)info->charWidth * w->scale : 0.0f;
}

// A missing code point maps to the font's replacement glyph. That glyph is
// also a real character ('?' in our fonts), which must not count as missing.
static uint32_t alt_owner(C2D_Font font) {
    int alt = C2D_FontGetInfo(font)->alterCharIndex;
    for (uint32_t cp = 0x20; cp < 0x100; cp++)
        if (C2D_FontGlyphIndexFromCodePoint(font, cp) == alt) return cp;
    return 0;
}

static bool font_has_all(C2D_Font font, const char* s) {
    static C2D_Font cached_font;
    static uint32_t owner;
    if (font != cached_font) {
        cached_font = font;
        owner = alt_owner(font);
    }
    int alt = C2D_FontGetInfo(font)->alterCharIndex;
    uint32_t cp;
    int n;
    while ((n = utf8_next(s, &cp)) > 0) {
        s += n;
        if (cp < 0x20 || cp == owner) continue;
        if (C2D_FontGlyphIndexFromCodePoint(font, cp) == alt) return false;
    }
    return true;
}

// True if the font has a real glyph for cp (not its replacement box).
static bool font_has(C2D_Font font, uint32_t cp, int alt, uint32_t owner) {
    return cp == owner || C2D_FontGlyphIndexFromCodePoint(font, cp) != alt;
}

static int put_utf8(char* out, uint32_t cp) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | cp >> 6); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// Titles are full of emoji and symbols that neither our font nor the 3DS
// system font has; drawn as-is they become "?" boxes. Drop them (and the
// invisible joiners and variation selectors that come with emoji), and tidy
// the spaces left behind.
static void drop_undrawable(const char* in, char* out, size_t cap, C2D_Font ours) {
    static uint32_t sys_owner, our_owner;
    static C2D_Font owner_for;
    static bool sys_ready;
    if (!sys_ready) {
        sys_owner = alt_owner(NULL);
        sys_ready = true;
    }
    if (ours && ours != owner_for) {
        our_owner = alt_owner(ours);
        owner_for = ours;
    }
    int sys_alt = C2D_FontGetInfo(NULL)->alterCharIndex;
    int our_alt = ours ? C2D_FontGetInfo(ours)->alterCharIndex : -1;
    size_t o = 0;
    uint32_t cp;
    int n;
    bool space = true;  // also trims leading spaces
    while ((n = utf8_next(in, &cp)) > 0 && o + 5 < cap) {
        in += n;
        if (cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0x1F3FB && cp <= 0x1F3FF) || cp == 0x20E3)
            continue;
        if (cp == '\n') {  // line breaks stay (textfit lays them out)
            while (o > 0 && out[o - 1] == ' ') o--;
            out[o++] = '\n';
            space = true;
            continue;
        }
        bool drawable = cp >= 0x20 && ((ours && font_has(ours, cp, our_alt, our_owner)) || font_has(NULL, cp, sys_alt, sys_owner));
        if (!drawable) continue;
        bool is_space = cp == ' ';
        if (is_space && space) continue;
        space = is_space;
        o += (size_t)put_utf8(out + o, cp);
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = 0;
}

bool text_init(void) {
    bool ok = true;
    for (int i = 0; i < F_COUNT; i++) {
        s_fonts[i] = C2D_FontLoad(FONT_FILES[i]);
        if (!s_fonts[i]) {
            log_printf("font missing: %s", FONT_FILES[i]);
            ok = false;
            s_line[i] = 14.0f;
            continue;
        }
        // Text is drawn 1:1; nearest filtering keeps glyph edges exactly as rendered.
        C2D_FontSetFilter(s_fonts[i], GPU_NEAREST, GPU_NEAREST);
        s_line[i] = (float)C2D_FontGetInfo(s_fonts[i])->lineFeed;
        s_cell[i] = (float)C2D_FontGetInfo(s_fonts[i])->tglp->cellHeight;
    }
    s_sys_line = (float)C2D_FontGetInfo(NULL)->lineFeed;
    s_sys_cell = (float)C2D_FontGetInfo(NULL)->tglp->cellHeight;
    log_printf("fonts: line %.0f/%.0f/%.0f/%.0f/%.0f/%.0f, system %.0f, alt %u, 'A'->%d", s_line[0], s_line[1], s_line[2],
               s_line[3], s_line[4], s_line[5], s_sys_line, s_fonts[F_BODY] ? C2D_FontGetInfo(s_fonts[F_BODY])->alterCharIndex : 0,
               s_fonts[F_BODY] ? C2D_FontGlyphIndexFromCodePoint(s_fonts[F_BODY], 'A') : -1);
    return ok;
}

void text_exit(void) {
    for (int i = 0; i < F_COUNT; i++) {
        if (s_fonts[i]) C2D_FontFree(s_fonts[i]);
        s_fonts[i] = NULL;
    }
}

float font_line_height(FontId f) { return s_line[f]; }

bool label_make(Label* l, C2D_TextBuf buf, FontId f, const char* utf8, float max_w, int max_lines) {
    memset(l, 0, sizeof *l);
    if (!utf8) utf8 = "";
    static char clean[2600];  // static: labels are only made on the UI thread; descriptions are long
    drop_undrawable(utf8, clean, sizeof clean, s_fonts[f]);
    utf8 = clean;
    WidthCtx ctx = {s_fonts[f], 1.0f};
    if (!ctx.font || !font_has_all(ctx.font, utf8)) {
        // Fall back to the system font, scaled to the same line height.
        static int s_fallback_logs;
        if (s_fallback_logs++ < 3) log_printf("text: system font for \"%.40s\"", utf8);
        ctx.font = NULL;
        ctx.scale = s_sys_line > 0 ? s_line[f] / s_sys_line : 0.5f;
    }
    static char fitted[2600];
    int lines = textfit(utf8, fitted, sizeof fitted, max_w, max_lines, glyph_width, &ctx);
    if (lines == 0) return false;
    const char* end = C2D_TextFontParse(&l->text, ctx.font, buf, fitted);
    if (!end) return false;
    C2D_TextOptimize(&l->text);
    l->scale = c2d_scale(ctx.scale, ctx.font ? s_cell[f] : s_sys_cell);
    C2D_TextGetDimensions(&l->text, l->scale, l->scale, &l->w, &l->h);
    l->several = lines > 1;
    l->valid = true;
    return true;
}

void label_draw(const Label* l, float x, float y, u32 color) {
    if (!l->valid) return;
    C2D_DrawText(&l->text, C2D_WithColor, floorf(x), floorf(y), 0.5f, l->scale, l->scale,
                 col_fade(color, draw_alpha()));
}

void label_draw_right(const Label* l, float right, float y, u32 color) { label_draw(l, right - l->w, y, color); }

void label_draw_center(const Label* l, float cx, float y, u32 color) {
    if (!l->several) {
        label_draw(l, cx - l->w * 0.5f, y, color);
        return;
    }
    if (l->valid)  // each line on its own
        C2D_DrawText(&l->text, C2D_WithColor | C2D_AlignCenter, floorf(cx), floorf(y), 0.5f, l->scale, l->scale, col_fade(color, draw_alpha()));
}

void label_draw_light(const Label* l, float x, float y, u32 color) {
    label_draw(l, x, y + 1, TH_LIGHT_SHADOW);
    label_draw(l, x, y, color);
}

void label_draw_light_center(const Label* l, float cx, float y, u32 color) {
    label_draw_center(l, cx, y + 1, TH_LIGHT_SHADOW);
    label_draw_center(l, cx, y, color);
}

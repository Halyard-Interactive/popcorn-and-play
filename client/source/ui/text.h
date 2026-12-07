// Text: Fredoka at exact pixel sizes, with the 3DS system font standing
// in for any string our font can't show (titles in other scripts).
#pragma once
#include <citro2d.h>
#include <stdbool.h>

typedef enum { F_HUGE, F_LARGE, F_TITLE, F_HEAD, F_BODY, F_META, F_SMALL, F_COUNT } FontId;

typedef struct {
    C2D_Text text;
    float w, h;     // laid-out size in pixels
    float scale;    // citro2d draw scale (see c2d_scale in text.c)
    bool valid;
    bool several;   // more than one line
} Label;

bool text_init(void);
void text_exit(void);
float font_line_height(FontId f);

// Lay out `utf8` into `buf`: wrapped to max_w, at most max_lines, ellipsis on overflow.
bool label_make(Label* l, C2D_TextBuf buf, FontId f, const char* utf8, float max_w, int max_lines);
// Draw with the top-left at (x, y), snapped to whole pixels.
void label_draw(const Label* l, float x, float y, u32 color);
void label_draw_right(const Label* l, float right, float y, u32 color);
void label_draw_center(const Label* l, float cx, float y, u32 color);
// Light words on the walnut or the room, with a dark edge below them to read by.
void label_draw_light(const Label* l, float x, float y, u32 color);
void label_draw_light_center(const Label* l, float cx, float y, u32 color);

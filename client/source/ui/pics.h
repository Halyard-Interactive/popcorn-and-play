// The app's rendered pictures (tools/brand/make_brand.py puts them together): the title screen and its
// opening, the room, the television videos are shown on, the walnut table, the curtain.
// They are read one at a time, so the opening can start while the rest comes in.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

typedef enum {
    PIC_DARK,     // the title's room before the lamp is on
    PIC_WOOD,     // the table, under the bottom screen's things
    PIC_BITS,     // popcorn, the bucket filling up, the name (indices: pic_bits.h)
    PIC_LAMP,     // the lamp on, the television off, the bucket empty
    PIC_ON,       // everything on: the title screen
    PIC_ROOM,     // the same, far out of focus and darker: behind cards
    PIC_SET,      // the room behind the wide television
    PIC_TV,       // that television, its screen cut out
    PIC_CURTAIN,  // one half of the curtain, both screens tall
    PIC_COUNT
} Pic;

// Where the video's picture goes in the wide television.
#define TV_X 54
#define TV_Y 13
#define TV_W 256
#define TV_H 144

// Read the next one (some tens of milliseconds). False once all are in.
bool pics_load_next(void);
bool pics_done(void);
bool pic_ready(Pic p);
void pics_exit(void);
C2D_Image pic_image(Pic p, int index);
// Whole, at its own size.
void pic_draw(Pic p, int index, float x, float y, float alpha);
// The part at (sx, sy, w, h) of a single picture, drawn at (x, y) and that size, alpha a0 at its top edge to
// a1 at its bottom one.
void pic_draw_part(Pic p, float sx, float sy, float w, float h, float x, float y, float a0, float a1);

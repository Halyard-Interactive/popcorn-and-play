// The app's other pictures (tools/brand/make_brand.py puts them together): the name and the popcorn that
// flies when it lands, and the curtain between screens. The rooms are in ui/rooms.h.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

typedef enum {
    PIC_BITS,     // the name, popcorn (indices: pic_bits.h)
    PIC_CURTAIN,  // one half of the curtain, both screens tall
    PIC_COUNT
} Pic;

// Read the next one (some tens of milliseconds). False once all are in.
bool pics_load_next(void);
bool pics_done(void);
bool pic_ready(Pic p);
void pics_exit(void);
C2D_Image pic_image(Pic p, int index);
// Whole, at its own size.
void pic_draw(Pic p, int index, float x, float y, float alpha);

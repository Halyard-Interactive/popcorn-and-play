// A list of rows that scrolls, worked the same everywhere (and as in the sister games): up and down go along it,
// left and right change the row you're on, A presses it; or touch, and drag to scroll.
#pragma once
#include <stdbool.h>

#include "../app.h"
#include "anim.h"
#include "nav.h"
#include "scroll.h"
#include "text.h"

typedef struct {
    float y0, h;         // where it shows on the bottom screen
    float step, row;     // from one row to the next, and how tall a row is
    float tail;          // room under the last row
    int n, focus;
    Scroller scroll;
    Spring hl;           // the highlight, in rows
    StickDir stick;
    Repeat up_down, left_right;
    bool dragging;
    int pressed;         // under the finger, or -1
    // what happened this frame:
    int hit;             // the row pressed, or -1
    float hit_x;         // where it was touched (or -1: with A)
    int side;            // -1 or 1: left or right, on the row you're on
    bool moved;          // another row
} RowList;

void rowlist_init(RowList* l, float y0, float h, float step, float row, float tail);
void rowlist_set(RowList* l, int n, int focus);  // so many rows, this one highlighted and in sight
void rowlist_input(RowList* l, const Input* in, float dt);
float rowlist_y(const RowList* l, int i);        // its place on the screen now
bool rowlist_seen(const RowList* l, int i);
float rowlist_lit(const RowList* l, int i);      // 0..1
void rowlist_bar(const RowList* l);              // where you are in it
// The table again above the rows (where the header is), so they slide under it.
void rowlist_cover(const RowList* l);

// What a row shows at its right end, its middle at cy.
#define ROWS_X 8.0f
#define ROWS_W 298.0f
#define ROWS_RIGHT (ROWS_X + ROWS_W - 12.0f)
// A value, with an arrow at each side while the row is lit: left and right change it.
void row_value(const Label* label, float cy, float lit, float half);
void row_arrow(float x, float cy, int dir, u32 c);

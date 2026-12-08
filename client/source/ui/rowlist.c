#include "rowlist.h"

#include <math.h>
#include <string.h>

#include "../core/sfx.h"
#include "draw.h"
#include "rooms.h"
#include "text.h"

void rowlist_init(RowList* l, float y0, float h, float step, float row, float tail) {
    memset(l, 0, sizeof *l);
    l->y0 = y0, l->h = h, l->step = step, l->row = row, l->tail = tail;
    l->pressed = l->hit = -1;
    scroller_init(&l->scroll, h);
    spring_init(&l->hl, 0, TH_SPRING_SNAPPY);
}

static float content(const RowList* l) { return (float)l->n * l->step - (l->step - l->row) + l->tail; }

static void show(RowList* l, int i, bool now) {
    float top = (float)i * l->step, at = l->scroll.mode == SCROLL_SPRING ? l->scroll.spring.target : l->scroll.pos, to = at;
    float peek = l->step * 0.45f;  // a bit of the next one shows there's more
    if (top - peek < at) to = top - peek;
    else if (top + l->row + peek > at + l->h) to = top + l->row + peek - l->h;
    if (i == l->n - 1) to = l->scroll.max;  // ...and what's under the last one
    to = fmaxf(0, fminf(l->scroll.max, to));
    if (now) l->scroll.pos = to, l->scroll.mode = SCROLL_IDLE;
    else if (to != at) scroller_scroll_to(&l->scroll, to);
}

void rowlist_set(RowList* l, int n, int focus) {
    l->n = n;
    l->focus = focus < 0 ? 0 : focus >= n ? n - 1 : focus;
    scroller_set_range(&l->scroll, 0, fmaxf(0, content(l) - l->h));
    spring_snap(&l->hl, (float)l->focus);
    show(l, l->focus, true);
}

static void go(RowList* l, int i) {
    if (i < 0 || i >= l->n || i == l->focus) return;
    l->focus = i;
    l->moved = true;
    spring_to(&l->hl, (float)i);
    show(l, i, false);
}

static int at(const RowList* l, float x, float y) {
    if (y < l->y0 || y > l->y0 + l->h || x < ROWS_X || x > ROWS_X + ROWS_W) return -1;
    float c = y - l->y0 + l->scroll.pos;
    int i = (int)floorf(c / l->step);
    return i >= 0 && i < l->n && c - (float)i * l->step <= l->row ? i : -1;
}

void rowlist_input(RowList* l, const Input* in, float dt) {
    l->hit = -1, l->hit_x = -1, l->side = 0, l->moved = false;
    spring_step(&l->hl, dt);
    scroller_step(&l->scroll, dt);
    if (l->n <= 0) return;
    if (in->touch_began && in->ty >= l->y0) {
        l->dragging = true;
        l->pressed = at(l, in->tx, in->ty);
        scroller_touch_begin(&l->scroll, in->ty);
    }
    if (l->dragging && in->touching && in->moved > 6) {
        l->pressed = -1;
        scroller_touch_move(&l->scroll, in->ty, dt);
    }
    if (l->dragging && in->touch_ended) {
        l->dragging = false;
        scroller_touch_end(&l->scroll);
        if (l->pressed >= 0 && at(l, in->tx, in->ty) == l->pressed) {
            l->hit = l->pressed, l->hit_x = in->tx;
            if (l->hit != l->focus) {
                l->focus = l->hit;
                l->moved = true;
                spring_to(&l->hl, (float)l->focus);
                show(l, l->focus, false);
            }
        }
        l->pressed = -1;
        return;
    }
    l->stick = stick_dir(l->stick, in->circle.dx, in->circle.dy);
    int v = (in->held & KEY_DUP) || l->stick == STICK_UP ? 1 : (in->held & KEY_DDOWN) || l->stick == STICK_DOWN ? 2 : 0;
    int h = (in->held & KEY_DLEFT) || l->stick == STICK_LEFT ? 3 : (in->held & KEY_DRIGHT) || l->stick == STICK_RIGHT ? 4 : 0;
    if (repeat_step(&l->up_down, v, dt)) {
        int was = l->focus;
        go(l, l->focus + (v == 1 ? -1 : 1));
        if (l->focus != was) sfx_play(SFX_MOVE);
    }
    if (repeat_step(&l->left_right, h, dt)) l->side = h == 3 ? -1 : 1;
    if (in->down & KEY_A) l->hit = l->focus;
}

float rowlist_y(const RowList* l, int i) { return l->y0 + (float)i * l->step - floorf(l->scroll.pos + 0.5f); }

bool rowlist_seen(const RowList* l, int i) {
    float y = rowlist_y(l, i);
    return y < l->y0 + l->h && y + l->row > l->y0 - 8;
}

float rowlist_lit(const RowList* l, int i) { return fmaxf(0, 1 - fabsf(l->hl.x - (float)i)); }

void rowlist_bar(const RowList* l) { draw_scrollbar(BOT_W - 8, l->y0 + 4, l->h - 12, content(l), l->scroll.pos); }

void rowlist_cover(const RowList* l) {
    room_draw_table(0, 0, BOT_W, l->y0 - 4, 1, 1);
    room_draw_table(0, l->y0 - 4, BOT_W, 8, 1, 0);
}

void row_arrow(float x, float cy, int dir, u32 c) {
    c = col_fade(c, draw_alpha());
    float w = 6.0f * (float)dir;
    C2D_DrawTriangle(x - w * 0.5f, cy - 6, c, x + w * 0.5f, cy, c, x - w * 0.5f, cy + 6, c, 0.5f);
}

void row_value(const Label* label, float cy, float lit, float half) {
    const Label* l = label;
    float cx = ROWS_RIGHT - half;
    if (l->valid) label_draw_center(l, cx, cy - l->h * 0.5f, TH_INK);
    if (lit < 0.5f) return;
    row_arrow(cx - half + 4, cy, -1, TH_INK);
    row_arrow(cx + half - 2, cy, 1, TH_INK);
}

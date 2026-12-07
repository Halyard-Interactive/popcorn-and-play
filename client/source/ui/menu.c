#include "menu.h"

#include <math.h>
#include <string.h>

#include "../core/sfx.h"

void menu_init(Menu* m) {
    memset(m, 0, sizeof *m);
    m->pressed = -1;
}

int menu_add(Menu* m, float x, float y, float w, float h) {
    if (m->n >= MENU_MAX) return -1;
    m->r[m->n] = (NavRect){x, y, w, h, true};
    spring_init(&m->lit[m->n], 0.0f, TH_SPRING_SNAPPY);
    return m->n++;
}

int menu_add_touch(Menu* m, float x, float y, float w, float h) {
    int i = menu_add(m, x, y, w, h);
    if (i >= 0) m->touch_only[i] = true;
    return i;
}

static bool can_focus(const Menu* m, int i) { return i >= 0 && i < m->n && m->r[i].ok && !m->touch_only[i]; }

void menu_focus(Menu* m, int i) {
    if (!can_focus(m, i)) return;
    m->focus = i;
    nav_home(m->r, i, &m->goal_x, &m->goal_y);
    for (int k = 0; k < m->n; k++) spring_snap(&m->lit[k], k == i ? 1.0f : 0.0f);
}

static bool inside(const Menu* m, int i, float x, float y) {
    const NavRect* r = &m->r[i];
    return r->ok && x >= r->x && x <= r->x + r->w && y >= r->y && y <= r->y + r->h;
}

static int hit(const Menu* m, float x, float y) {
    for (int i = m->n - 1; i >= 0; i--)
        if (inside(m, i, x, y)) return i;
    return -1;
}

int menu_input(Menu* m, const Input* in, float dt) {
    if (!can_focus(m, m->focus))
        for (int i = 0; i < m->n; i++)
            if (can_focus(m, i)) {
                menu_focus(m, i);
                break;
            }
    for (int i = 0; i < m->n; i++) {
        spring_to(&m->lit[i], i == m->focus ? 1.0f : 0.0f);
        spring_step(&m->lit[i], dt);
    }
    m->tx = in->tx;
    m->ty = in->ty;
    if (in->touch_began) m->pressed = hit(m, in->tx, in->ty);
    if (in->touch_ended) {
        int was = m->pressed;
        m->pressed = -1;
        if (was >= 0 && inside(m, was, in->tx, in->ty)) {
            if (can_focus(m, was)) {
                m->focus = was;
                nav_home(m->r, was, &m->goal_x, &m->goal_y);
            }
            return was;
        }
    }
    m->stick = stick_dir(m->stick, in->circle.dx, in->circle.dy);
    int dir = (in->held & KEY_DUP) || m->stick == STICK_UP       ? 1
              : (in->held & KEY_DDOWN) || m->stick == STICK_DOWN   ? 2
              : (in->held & KEY_DLEFT) || m->stick == STICK_LEFT   ? 3
              : (in->held & KEY_DRIGHT) || m->stick == STICK_RIGHT ? 4
                                                                   : 0;
    if (repeat_step(&m->repeat, dir, dt)) {
        NavRect r[MENU_MAX];
        for (int i = 0; i < m->n; i++) {
            r[i] = m->r[i];
            r[i].ok = can_focus(m, i);
        }
        int to = nav_next(r, m->n, m->focus, dir == 3 ? -1 : dir == 4 ? 1 : 0, dir == 1 ? -1 : dir == 2 ? 1 : 0, &m->goal_x, &m->goal_y);
        if (to >= 0) {
            m->focus = to;
            sfx_play(SFX_MOVE);
        }
    }
    if ((in->down & KEY_A) && can_focus(m, m->focus)) return m->focus;
    return -1;
}

bool menu_down(const Menu* m, int i) { return m->pressed == i && inside(m, i, m->tx, m->ty); }

static void words(const Label* l, float cx, float y, u32 ink, bool shadow) {
    if (shadow) label_draw_center(l, cx, y + 1, 0x70000000u);
    label_draw_center(l, cx, y, ink);
}

void button_draw(float x, float y, float w, float h, Face face, const Label* label, const Label* sub, bool pressed, float lit) {
    float sink = draw_button(x, y, w, h, face, pressed, lit);
    bool white = (face == FACE_RED || face == FACE_GREEN || face == FACE_DARK) && lit < 0.5f;
    u32 ink = button_ink(face, lit);
    float cx = x + w * 0.5f, fh = h - 3;
    if (sub && sub->valid) {
        float total = label->h + sub->h - 3, top = y + sink + (fh - total) * 0.5f;
        words(label, cx, top, ink, white);
        words(sub, cx, top + label->h - 3, white ? col_fade(ink, 0.92f) : col_mix(ink, TH_INK_SOFT, 0.8f), white);
    } else if (label && label->valid) {
        words(label, cx, y + sink + (fh - label->h) * 0.5f, ink, white);
    }
}

void menu_button(const Menu* m, int i, Face face, const Label* label, const Label* sub, float dy) {
    const NavRect* r = &m->r[i];
    float old = draw_alpha();
    if (!r->ok) draw_set_alpha(old * 0.55f);
    button_draw(r->x, r->y + dy, r->w, r->h, face, label, sub, menu_down(m, i), m->lit[i].x < 0 ? 0 : (m->lit[i].x > 1 ? 1 : m->lit[i].x));
    draw_set_alpha(old);
}

float key_draw(float x, float cy, const Label* key, bool dark) {
    float w = key->w > 9 ? key->w + 10 : 17, h = 17;
    draw_rrect(x, cy - h * 0.5f + 1, w, h, h * 0.5f, 0x78080E18u);
    draw_rrect(x, cy - h * 0.5f, w, h, h * 0.5f, dark ? 0xFF2E384Au : 0xFFE0F4FFu);
    label_draw_center(key, x + w * 0.5f, cy - key->h * 0.5f, dark ? TH_LIGHT : TH_INK);
    return w;
}

static Label s_back, s_b;
static C2D_TextBuf s_buf;

void back_button(bool pressed) {
    if (!s_buf) {
        s_buf = C2D_TextBufNew(16);
        label_make(&s_back, s_buf, F_TITLE, "Back", 60, 1);
        label_make(&s_b, s_buf, F_SMALL, "B", 20, 1);
    }
    float sink = draw_button(BACK_X, BACK_Y, BACK_W, BACK_H, FACE_CREAM, pressed, 0);
    float x = BACK_X + (BACK_W - 17 - 5 - s_back.w) * 0.5f, cy = BACK_Y + (BACK_H - 3) * 0.5f + sink;
    key_draw(x, cy, &s_b, true);
    label_draw(&s_back, x + 22, cy - s_back.h * 0.5f, TH_INK);
}

void header_title(const Label* title, u32 colour) {
    float x0 = BACK_X + BACK_W + 8;
    label_draw_light_center(title, x0 + (BOT_W - 8 - x0) * 0.5f, BACK_Y + (BACK_H - 3 - title->h) * 0.5f, colour);
}

void length_badge(const Label* l, float right, float bottom) {
    float w = l->w + 8, h = 14;
    draw_rrect(right - w, bottom - h, w, h, 4, 0xC0000000u);
    label_draw(l, right - w + 4, bottom - h + (h - l->h) * 0.5f, 0xFFFFFFFFu);
}

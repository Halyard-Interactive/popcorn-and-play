// Things to press on the bottom screen, and one way of working them everywhere:
//   Circle Pad or D-pad  move between them     A  press the one you're on
//   touch                press, then lift on the same thing
// The one you're on turns gold (ui/draw.h). Things with a button of their own (Back: B) are for touching
// only, so the stick never wanders off into a corner.
#pragma once
#include <stdbool.h>

#include "../app.h"
#include "anim.h"
#include "draw.h"
#include "nav.h"
#include "text.h"

#define MENU_MAX 12

typedef struct {
    NavRect r[MENU_MAX];  // ok: can be pressed
    bool touch_only[MENU_MAX];
    Spring lit[MENU_MAX];
    int n, focus, pressed;
    float goal_x, goal_y, tx, ty;
    StickDir stick;
    Repeat repeat;
} Menu;

void menu_init(Menu* m);
int menu_add(Menu* m, float x, float y, float w, float h);
int menu_add_touch(Menu* m, float x, float y, float w, float h);
void menu_focus(Menu* m, int i);             // move the highlight there
int menu_input(Menu* m, const Input* in, float dt);  // the one pressed this frame, or -1
bool menu_down(const Menu* m, int i);        // a finger is on it
// Item i as a button, dy lower than its place: its label, and a smaller line under it (or NULL).
void menu_button(const Menu* m, int i, Face face, const Label* label, const Label* sub, float dy);

// A button on its own (for screens that keep their own list of places).
void button_draw(float x, float y, float w, float h, Face face, const Label* label, const Label* sub, bool pressed, float lit);
// "B Back", top left: BACK_* is its place.
#define BACK_X 8.0f
#define BACK_Y 6.0f
#define BACK_W 78.0f
#define BACK_H 32.0f
void back_button(bool pressed);
// A console button's round face ("B"), on cream: dark; on the room: cream. Returns its width.
float key_draw(float x, float cy, const Label* key, bool dark);
// How long a video is, on its picture: its lower right corner at (right, bottom).
void length_badge(const Label* l, float right, float bottom);
// The screen's name beside Back.
void header_title(const Label* title, u32 colour);

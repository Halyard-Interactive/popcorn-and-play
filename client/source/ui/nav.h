/* Moving a highlight about with the Circle Pad or D-pad, the way the sister apps do it.
 * Plain C with no 3DS calls, so the PC tests check it (client/tests/test_main.c). */
#pragma once

#include <stdbool.h>

typedef struct {
    float x, y, w, h;
    bool ok; /* can be landed on */
} NavRect;

/* Where a push goes from `from`: what you would point at. Straight ahead first (something level
 * with where you are), nearest first. Up and down may also go to something off to the side; left
 * and right never jump to another row. -1 when there is nothing that way.
 *
 * goal_x, goal_y remember the column and row you are travelling in, so going down across a wide
 * button and on lands back in the column you came from. Start them with nav_home. */
int nav_next(const NavRect *r, int n, int from, int dx, int dy, float *goal_x, float *goal_y);
void nav_home(const NavRect *r, int i, float *goal_x, float *goal_y);

/* A stick as one direction at a time. A thumb never pushes perfectly straight, so the stronger
 * axis wins and keeps winning until the other is clearly stronger; it has to be pushed properly
 * to count, and let most of the way back to stop. x to the right and y up, as the 3DS reports
 * them (about -156 to 156). */
typedef enum { STICK_NONE, STICK_UP, STICK_DOWN, STICK_LEFT, STICK_RIGHT } StickDir;
StickDir stick_dir(StickDir now, float x, float y);

/* Holding a direction: true on the first frame, then again and again, slowly at first. */
typedef struct {
    int dir;
    float held, next;
    int count;
} Repeat;
bool repeat_step(Repeat *r, int dir, float dt);


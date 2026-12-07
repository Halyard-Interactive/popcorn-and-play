#include "nav.h"

#include <math.h>

static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }

void nav_home(const NavRect *r, int i, float *goal_x, float *goal_y)
{
    *goal_x = r[i].x + r[i].w / 2;
    *goal_y = r[i].y + r[i].h / 2;
}

int nav_next(const NavRect *r, int n, int from, int dx, int dy, float *goal_x, float *goal_y)
{
    if (from < 0 || from >= n || (!dx && !dy))
        return -1;
    if (dx)
        dy = 0; /* one axis at a time */
    const NavRect *a = &r[from];
    float dir = (float)(dx ? dx : dy);
    /* "main" is the axis being travelled, "cross" the other one */
    float am0 = dx ? a->x : a->y, am1 = am0 + (dx ? a->w : a->h);
    float ac0 = dx ? a->y : a->x, ac1 = ac0 + (dx ? a->h : a->w);
    float goal = dx ? *goal_y : *goal_x;
    goal = goal < ac0 ? ac0 : goal > ac1 ? ac1 : goal;
    int best = -1;
    float best_score = 1e9f;
    for (int i = 0; i < n; i++) {
        if (i == from || !r[i].ok)
            continue;
        const NavRect *b = &r[i];
        float bm0 = dx ? b->x : b->y, bm1 = bm0 + (dx ? b->w : b->h);
        float bc0 = dx ? b->y : b->x, bc1 = bc0 + (dx ? b->h : b->w);
        float ahead = ((bm0 + bm1) - (am0 + am1)) / 2 * dir;
        float gap = dir > 0 ? bm0 - am1 : am0 - bm1;
        if (ahead <= 3 || gap < -0.5f * minf(am1 - am0, bm1 - bm0))
            continue; /* behind, or beside rather than ahead */
        float overlap = minf(ac1, bc1) - maxf(ac0, bc0);
        bool level = overlap > 0.3f * minf(ac1 - ac0, bc1 - bc0);
        if (dx && !level)
            continue; /* left and right stay in their row */
        float off = goal < bc0 ? bc0 - goal : goal > bc1 ? goal - bc1 : 0;
        float score = maxf(gap, 0) + off * 1.5f + (level ? 0.0f : 120.0f);
        /* equally near: the one whose middle is closer */
        score += fabsf((bc0 + bc1) / 2 - goal) * 0.01f;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best < 0)
        return -1;
    const NavRect *b = &r[best];
    if (dx) {
        *goal_x = b->x + b->w / 2;
        if (*goal_y < b->y || *goal_y > b->y + b->h)
            *goal_y = b->y + b->h / 2;
    } else {
        *goal_y = b->y + b->h / 2;
        if (b->w < 2 * a->w && (*goal_x < b->x || *goal_x > b->x + b->w)) /* moved to another column for good */
            *goal_x = b->x + b->w / 2;
    }
    return best;
}

StickDir stick_dir(StickDir now, float x, float y)
{
    const float ON = 60.0f, OFF = 36.0f, TURN = 1.4f;
    float ax = fabsf(x), ay = fabsf(y);
    StickDir h = x > 0 ? STICK_RIGHT : STICK_LEFT, v = y > 0 ? STICK_UP : STICK_DOWN;
    if (now != STICK_NONE) {
        bool horizontal = now == STICK_LEFT || now == STICK_RIGHT;
        float own = horizontal ? ax : ay, other = horizontal ? ay : ax;
        if (other > ON && other > own * TURN)
            return horizontal ? v : h;
        if (own < OFF)
            return STICK_NONE;
        StickDir same = horizontal ? h : v;
        return same == now ? now : own > ON ? same : STICK_NONE; /* flicked straight across */
    }
    if (ax < ON && ay < ON)
        return STICK_NONE;
    return ax > ay ? h : v;
}

bool repeat_step(Repeat *r, int dir, float dt)
{
    if (dir != r->dir) {
        r->dir = dir;
        r->held = 0;
        r->count = 0;
        r->next = 0.36f;
        return dir != 0;
    }
    if (!dir)
        return false;
    r->held += dt;
    if (r->held < r->next)
        return false;
    r->count++;
    r->next += r->count < 5 ? 0.16f : 0.1f; /* long lists: quicker once it's clear you mean it */
    return true;
}

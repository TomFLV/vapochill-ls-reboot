#include <string.h>
#include "curve.h"

int curve_lo(const curve *c) { return c->source == CURVE_EVAP ? -60 : 0; }
int curve_hi(const curve *c) { return c->source == CURVE_EVAP ? 40 : 100; }

void curve_preset(curve *c, int which)
{
    static const int warm[3][CURVE_POINTS][2] = {
        { {25,20}, {35,25}, {45,35}, {55,50}, {65,75}, {75,100} },
        { {25,30}, {35,40}, {42,55}, {50,70}, {58,85}, {65,100} },
        { {20,50}, {28,60}, {35,70}, {42,80}, {50,90}, {55,100} } };
    static const int cold[3][CURVE_POINTS][2] = {
        { {-45,20}, {-35,25}, {-25,35}, {-15,50}, {-5,75}, {5,100} },
        { {-50,30}, {-40,40}, {-30,55}, {-20,70}, {-10,85}, {0,100} },
        { {-55,50}, {-45,60}, {-38,70}, {-30,80}, {-22,90}, {-15,100} } };
    memcpy(c->pt, c->source == CURVE_EVAP ? cold[which] : warm[which], sizeof c->pt);
}

void curve_source(curve *c, int source)
{
    int was = curve_lo(c);
    c->source = source;
    if (curve_lo(c) != was) curve_preset(c, 1);
}

void curve_move(curve *c, int k, int temp, int percent)
{
    int a = k ? c->pt[k-1][0] + 1 : curve_lo(c);
    int b = k < CURVE_POINTS-1 ? c->pt[k+1][0] - 1 : curve_hi(c);
    c->pt[k][0] = temp < a ? a : temp > b ? b : temp;
    a = k ? c->pt[k-1][1] : 0;
    b = k < CURVE_POINTS-1 ? c->pt[k+1][1] : 100;
    c->pt[k][1] = percent < a ? a : percent > b ? b : percent;
}

int curve_valid(const curve *c)
{
    int i;
    if (c->source < 0 || c->source >= CURVE_SOURCES || c->drop < 0 || c->drop > 20) return 0;
    for (i = 0; i < CURVE_POINTS; i++) {
        if (c->pt[i][0] < curve_lo(c) || c->pt[i][0] > curve_hi(c)) return 0;
        if (c->pt[i][1] < 0 || c->pt[i][1] > 100) return 0;
        if (i && (c->pt[i][0] <= c->pt[i-1][0] || c->pt[i][1] < c->pt[i-1][1])) return 0;
    }
    return 1;
}

int curve_at(const curve *c, int t)             /* flat outside the points */
{
    int i;
    if (t <= c->pt[0][0] * 10) return c->pt[0][1];
    for (i = 1; i < CURVE_POINTS; i++) if (t <= c->pt[i][0] * 10) {
        int t0 = c->pt[i-1][0] * 10, w = c->pt[i][0] * 10 - t0;
        int rise = c->pt[i][1] - c->pt[i-1][1];
        return c->pt[i-1][1] + ((t - t0) * rise + w / 2) / w;
    }
    return c->pt[CURVE_POINTS-1][1];
}

int curve_reading(const curve *c, const int *temps)
{
    int i, t = CURVE_NONE;
    if (c->source != CURVE_HOTTEST) return temps[c->source];
    for (i = 1; i < 5; i++) if (temps[i] > t) t = temps[i];
    return t;
}

/* Speeds up at once, slows down only after cooling by `drop`.  Without a
 * reading the fan goes to 100 %. */
int curve_step(const curve *c, curve_state *s, int t, unsigned long now)
{
    if (t == CURVE_NONE) {
        if (!s->running || ((now - s->seen) & 0xFFFFFFFFUL) >= CURVE_LOST_MS) {
            s->running = 0;
            return s->last = 100;
        }
        return s->last;
    }
    if (!s->running || t > s->ref) s->ref = t;
    else if (t < s->ref - c->drop * 10) s->ref = t + c->drop * 10;
    s->running = 1;
    s->seen = now;
    return s->last = curve_at(c, s->ref);
}

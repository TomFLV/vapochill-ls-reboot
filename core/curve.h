/* curve.h - fan speed from temperature.  Plain C89, no OS calls. */
#ifndef CURVE_H
#define CURVE_H
#define CURVE_POINTS 6
#define CURVE_NONE (-32768)     /* no sensor reading */
#define CURVE_LOST_MS 3000      /* a sensor may be silent this long */

enum { CURVE_EVAP = 0, CURVE_HOTTEST = 5, CURVE_SOURCES = 6 };  /* 1-4 = Temp 2-5 */

typedef struct {
    int on;                     /* 0 = fixed speed set by hand */
    int source;
    int drop;                   /* C it has to cool before the fan slows down */
    int pt[CURVE_POINTS][2];    /* C, percent; both rise from left to right */
} curve;

typedef struct { int running, ref, last; unsigned long seen; } curve_state;

int  curve_lo(const curve *c);                  /* temperature range */
int  curve_hi(const curve *c);
void curve_preset(curve *c, int which);         /* 0 quiet, 1 balanced, 2 cool */
void curve_source(curve *c, int source);        /* new points if the range changes */
void curve_move(curve *c, int k, int temp, int percent);    /* stays between its neighbours */
int  curve_valid(const curve *c);
int  curve_at(const curve *c, int tenths);      /* percent */
int  curve_reading(const curve *c, const int *temps);       /* tenths of the five inputs */
int  curve_step(const curve *c, curve_state *s, int tenths, unsigned long now);
#endif

#include <stdio.h>
#include <string.h>
#include "../core/curve.h"
static int n, bad;
#define CHECK(x) do { n++; if (!(x)) { bad++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

int main(void)
{
    curve c, d; curve_state s; int i, j, t, last; int temps[5];
    memset(&c, 0, sizeof c); c.source = 1; c.drop = 3;
    for (j = 0; j < CURVE_SOURCES; j++) for (i = 0; i < 3; i++) {
        c.source = j; curve_preset(&c, i); CHECK(curve_valid(&c)); CHECK(c.pt[5][1] == 100);
        for (last = 0, t = -1000; t <= 1200; t++) { int p = curve_at(&c, t); CHECK(p >= last && p <= 100); last = p; }
        for (t = 0; t < 6; t++) CHECK(curve_at(&c, c.pt[t][0] * 10) == c.pt[t][1]);
    }
    c.source = 1; curve_preset(&c, 1);
    CHECK(curve_at(&c, 300) == 35); CHECK(curve_at(&c, -500) == 30); CHECK(curve_at(&c, 990) == 100);

    /* points can not cross or leave the range */
    curve_move(&c, 2, 5, 0);     CHECK(c.pt[2][0] == 36 && c.pt[2][1] == 40);
    curve_move(&c, 2, 99, 100);  CHECK(c.pt[2][0] == 49 && c.pt[2][1] == 70);
    curve_move(&c, 0, -99, -9);  CHECK(c.pt[0][0] == 0 && c.pt[0][1] == 0);
    curve_move(&c, 5, 999, 999); CHECK(c.pt[5][0] == 100 && c.pt[5][1] == 100);
    CHECK(curve_valid(&c));
    for (i = 0; i < 20000; i++) {               /* any drag leaves a valid curve */
        static unsigned long r = 1; r = (r * 1103515245UL + 12345) & 0x7FFFFFFFUL;
        curve_move(&c, (int)(r >> 8) % 6, (int)(r >> 12) % 200 - 50, (int)(r >> 4) % 160 - 30);
        if (!curve_valid(&c)) { CHECK(!"valid after a move"); break; }
    }

    /* changing the sensor keeps the points unless the scale is different */
    d = c; curve_source(&c, 3); CHECK(!memcmp(c.pt, d.pt, sizeof c.pt));
    curve_source(&c, CURVE_EVAP); CHECK(curve_valid(&c) && c.pt[0][0] < 0);
    curve_source(&c, CURVE_HOTTEST); CHECK(curve_valid(&c) && c.pt[0][0] > 0);

    /* damaged settings are noticed */
    d = c; d.pt[3][0] = d.pt[2][0]; CHECK(!curve_valid(&d));
    d = c; d.pt[3][1] = d.pt[2][1] - 1; CHECK(!curve_valid(&d));
    d = c; d.pt[5][1] = 101; CHECK(!curve_valid(&d));
    d = c; d.source = 9; CHECK(!curve_valid(&d));
    d = c; d.drop = -1; CHECK(!curve_valid(&d));

    /* hottest looks at Temp 2-5 only */
    temps[0] = 900; temps[1] = 200; temps[2] = CURVE_NONE; temps[3] = 410; temps[4] = 100;
    CHECK(curve_reading(&c, temps) == 410);
    c.source = 0; CHECK(curve_reading(&c, temps) == 900);
    c.source = 2; CHECK(curve_reading(&c, temps) == CURVE_NONE);
    c.source = 5; for (i = 0; i < 5; i++) temps[i] = CURVE_NONE;
    CHECK(curve_reading(&c, temps) == CURVE_NONE);

    /* up at once, down only after the drop */
    c.source = 1; curve_preset(&c, 1); memset(&s, 0, sizeof s);
    CHECK(curve_step(&c, &s, 350, 1000) == 40); CHECK(curve_step(&c, &s, 500, 1200) == 70);
    CHECK(curve_step(&c, &s, 475, 1400) == 70); CHECK(curve_step(&c, &s, 470, 1600) == 70);
    CHECK(curve_step(&c, &s, 450, 1800) == curve_at(&c, 480));
    CHECK(curve_step(&c, &s, 490, 2000) == curve_at(&c, 490));

    /* sensor lost: short gaps are ignored, then full speed, then back */
    t = s.last;
    CHECK(curve_step(&c, &s, CURVE_NONE, 4900) == t); CHECK(curve_step(&c, &s, CURVE_NONE, 5000) == 100);
    CHECK(curve_step(&c, &s, CURVE_NONE, 5200) == 100); CHECK(curve_step(&c, &s, 350, 5400) == 40);
    memset(&s, 0, sizeof s); CHECK(curve_step(&c, &s, CURVE_NONE, 1) == 100);
    memset(&s, 0, sizeof s); curve_step(&c, &s, 350, 0xFFFFFF00UL);          /* clock wraps */
    CHECK(curve_step(&c, &s, CURVE_NONE, 100) == 40);
    printf("curve: %d checks, %d failed\n", n, bad);
    return bad != 0;
}

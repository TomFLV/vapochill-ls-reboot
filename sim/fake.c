#include <math.h>
#include <string.h>
#include "fake.h"

void fake_init(fake *f)
{
    memset(f, 0, sizeof *f);
    f->lim[0] = 0xA7; f->lim[1] = 0x8C; f->lim[2] = 0x59;    /* -10, 0, 20 C */
    f->light = 200; f->tag = 1;
}

void fake_packet(fake *f, const u8 *p)
{
    int i;
    for (i = 0; i < CHILL_OUT; i += CHILL_REC) {
        if (p[i] == 7) { memcpy(f->fan, p + i + 1, 4); f->light = p[i + 5]; f->contrast = p[i + 6]; }
        if (p[i] == 8) { memcpy(f->heat, p + i + 1, 4); memcpy(f->lim, p + i + 5, 3); }
    }
}

static void adc(u8 *r, double v) { int a = (int)v; r[0] = (u8)(a >> 2); r[1] = (u8)((a & 3) << 6); }

void fake_record(fake *f, u8 *r)
{
    double w = sin(f->step++ / 700.0);           /* readings drift slowly */
    int i;
    memset(r, 0, CHILL_REC);
    r[0] = (u8)f->tag;
    switch (f->tag) {
    case 1: adc(r + 1, 900 + 12 * w); adc(r + 3, 385 + 9 * w); adc(r + 5, 341 - 6 * w); break;
    case 2: adc(r + 1, 280 + 14 * w); r[3] = r[4] = 0xFF; break;     /* 5 is open */
    case 3: for (i = 0; i < 4; i++) {
            f->tacho[i] += ((f->fan[i] >= 10 ? 21 + f->fan[i] * 0.71 : 0) - f->tacho[i]) * 0.3;
            r[1 + i] = (u8)(f->tacho[i] + 0.5);
        } break;
    case 4: memcpy(r + 1, f->fan, 4); r[5] = f->light; r[6] = f->contrast; break;
    case 5: memcpy(r + 1, f->heat, 4); memcpy(r + 5, f->lim, 3); break;
    }
    f->tag = f->tag % 5 + 1;
}

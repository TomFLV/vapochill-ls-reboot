#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "chill.h"

#define RETRY_MS   2500         /* resend gap while a change is unconfirmed; */
#define HOLD_MS 1000            /* a change must be reported this long to count */
#define RETRY_MAX  4            /* Linux needs over 1 s to read it all back */
#define STALE_MS   3000         /* no report for this long: data is old */
#define TAG(n)     (1 << (n))
#define ALL_TAGS   (TAG(1) | TAG(2) | TAG(3) | TAG(4) | TAG(5))

/* ---- conversions ------------------------------------------------------ */

/* NTC 10k on a 22k divider from 3.3 V, 10-bit reading, Steinhart-Hart. */
int chill_temp10(const u8 *raw, int *tenths)
{
    int adc = raw[0] * 4 + (raw[1] >> 6);
    double v, l, t;
    /* Open or shorted input.  Open ones were seen as low as 1019 on a real
     * board, which would read as -94 C; 1012 is about -79 C. */
    if (adc >= 1012 || adc <= 3) return 0;
    v = adc / 1023.0 * 3.3 + 0.001;
    l = log(22.0 * v / (3.3 - v));
    t = 1.0 / (0.0026815759 + 0.00028962019 * l + 5.8005651e-07 * l * l * l) - 273.15;
    t *= 10.0;
    *tenths = (int)(t < 0 ? t - 0.5 : t + 0.5);
    return 1;
}

/* Set point bytes for -50..50 C, as sent by the original 2.0 software
 * (every slider step captured on a controller with firmware 3.21). */
static const u8 setpoint[101] = {
    240,239,238,237,236,235,234,232,231,230,229,227,226,225,223,222,220,
    218,217,215,213,211,210,208,206,204,202,199,197,195,193,190,188,186,
    183,181,178,176,173,171,168,165,163,160,157,155,152,149,146,144,141,
    138,135,133,130,127,125,122,119,117,114,112,109,107,104,102, 99, 97,
     95, 92, 90, 88, 86, 84, 82, 80, 78, 76, 74, 72, 70, 68, 66, 65, 63,
     61, 60, 58, 57, 55, 54, 52, 51, 50, 48, 47, 46, 45, 43, 42, 41 };

int chill_set2c(u8 raw)                         /* nearest; the lower one if in between */
{
    int i, best = 0;
    for (i = 1; i < 101; i++)
        if (abs(setpoint[i] - raw) < abs(setpoint[best] - raw)) best = i;
    return best - 50;
}

u8 chill_c2set(int c)
{
    return setpoint[c < -50 ? 0 : c > 50 ? 100 : c + 50];
}

/* 100 % is byte 0; the original 2.0 software never goes beyond 80 */
int chill_contrast(u8 raw) { return raw >= 80 ? 0 : 100 - (raw * 5 + 2) / 4; }
u8 chill_contrast_raw(int percent) { return (u8)(((100 - percent) * 4 + 2) / 5); }

/* ---- controller side -------------------------------------------------- */

void chill_init(chill *c)
{
    memset(c, 0, sizeof *c);
    memset(c->text, ' ', sizeof c->text);
}

void chill_disconnect(chill *c)
{
    c->connected = c->supported = c->seeded = 0;
    c->dirty = c->tries = c->sync_failed = 0;
    c->seen = 0;
}

void chill_connect(chill *c, unsigned bcd_device, u32 now)
{
    chill_disconnect(c);
    c->connected = 1;
    c->fw = bcd_device;
    c->supported = bcd_device < 0x0400;
    c->last_rx = c->last_tx = now;
}

/* Records arrive in any order and some are skipped: go by the tag only. */
void chill_record(chill *c, const u8 *r, u32 now)
{
    if (!c->connected || !c->supported) return;
    switch (r[0]) {
    case 1: memcpy(c->temp[0], r + 1, 6); break;
    case 2: memcpy(c->temp[3], r + 1, 4); break;
    case 3: memcpy(c->tacho, r + 1, 4); break;
    case 4: memcpy(c->now.fan, r + 1, 4);
            c->now.light = r[5]; c->now.contrast = r[6]; break;
    case 5: memcpy(c->now.heat, r + 1, 4);
            memcpy(c->now.limit, r + 5, 3); break;
    default: return;
    }
    c->seen |= (u8)TAG(r[0]);
    c->fresh |= (u8)TAG(r[0]);
    c->last_rx = now;
    /* Every packet carries all settings, so start from the controller's own
     * values.  Nothing may be sent before both records are in. */
    if (!c->seeded && (c->seen & TAG(4)) && (c->seen & TAG(5))) {
        c->want = c->now;
        c->seeded = 1;
    }
}

static u8 pct(u8 v) { return v > 100 ? 100 : v; }

void chill_packet(const chill *c, u8 *o)
{
    static const u8 len[6] = { 7, 7, 6, 7, 7, 6 };
    int i, j, n;
    const char *t = c->text[0];
    memset(o, 0, CHILL_OUT);
    for (i = 0; i < 6; i++, o += CHILL_REC) {    /* tags 1-6: 2 x 20 chars */
        n = len[i];
        o[0] = (u8)(i + 1);                      /* 6-char records: 0 first */
        for (j = 0; j < n; j++) o[8 - n + j] = (u8)*t++;
    }
    o[0] = 7;                                    /* over 100 misbehaves */
    for (i = 0; i < 4; i++) o[1 + i] = pct(c->want.fan[i]);
    o[5] = c->want.light; o[6] = c->want.contrast;
    o += CHILL_REC;
    o[0] = 8;
    for (i = 0; i < 4; i++) o[1 + i] = pct(c->want.heat[i]);
    memcpy(o + 5, c->want.limit, 3);
    o += CHILL_REC;
    o[0] = 9; o[1] = 0x7B;
}

static void change(chill *c)
{
    c->dirty = 1; c->tries = 0; c->sync_failed = 0;
}

int chill_poll(chill *c, u32 now, u8 *out)
{
    int i;
    if (c->fs_secs && !c->fs_tripped && now - c->last_cmd >= c->fs_secs * 1000UL
        && c->seeded) {
        c->fs_tripped = 1;
        for (i = 0; i < 4; i++) c->want.fan[i] = c->fs_pct;
        change(c);
    }
    if (!c->seeded || !c->dirty) return 0;
    if (c->tries) {
        /* only settings reported after the packet went out can confirm it */
        if ((c->fresh & TAG(4)) && (c->fresh & TAG(5))
            && memcmp(&c->now, &c->want, sizeof c->now) == 0) {
            /* the board can show a value for one report and then drop it,
               so the match has to last across further reports */
            if (!c->ok) { c->ok = 1; c->ok_since = c->last_rx; }
            else if (c->last_rx - c->ok_since >= HOLD_MS) c->dirty = 0;
            return 0;
        }
        c->ok = 0;
        if (now - c->last_tx < RETRY_MS) return 0;
        if (c->tries >= RETRY_MAX) { c->dirty = 0; c->sync_failed = 1; return 0; }
    }
    c->tries++;
    chill_sent(c, now);
    chill_packet(c, out);
    return 1;
}

void chill_sent(chill *c, u32 now)
{
    c->ok = 0;
    c->last_tx = now;
    c->fresh = 0;
}

/* ---- text commands ---------------------------------------------------- */

static int ieq(const char *a, const char *b)     /* b is upper case */
{
    for (; *a && *b; a++, b++)
        if ((*a >= 'a' && *a <= 'z' ? *a - 32 : *a) != *b) return 0;
    return *a == *b;
}

static int number(const char *s, int lo, int hi, int *out)
{
    int neg = 0, v = 0, digits = 0;
    if (*s == '-') { neg = 1; s++; }
    for (; *s >= '0' && *s <= '9'; s++) {
        if (++digits > 4) return 0;
        v = v * 10 + (*s - '0');
    }
    if (*s || !digits) return 0;
    if (neg) v = -v;
    if (v < lo || v > hi) return 0;
    *out = v;
    return 1;
}

static void status(chill *c, u32 now, chill_print print, void *ctx)
{
    char b[64];
    int i, t;
    unsigned long age = (unsigned long)(now - c->last_rx);
    const char *st = !c->connected ? "NONE" : !c->supported ? "UNSUPPORTED"
        : c->seen != ALL_TAGS ? "WAIT" : age > STALE_MS ? "STALE" : "OK";
    sprintf(b, "DEV %s", st); print(ctx, b);
    if (c->connected) {
        sprintf(b, " %x.%02x", c->fw >> 8, c->fw & 0xff); print(ctx, b);
    }
    print(ctx, "\r\n");
    if (c->supported && c->seen == ALL_TAGS) {
        print(ctx, "TEMP");
        for (i = 0; i < 5; i++) {
            if (!chill_temp10(c->temp[i], &t)) { print(ctx, " --"); continue; }
            sprintf(b, " %s%d.%d", t < 0 ? "-" : "", (t < 0 ? -t : t) / 10,
                (t < 0 ? -t : t) % 10);
            print(ctx, b);
        }
        sprintf(b, "\r\nTACHO %d %d %d %d\r\n", c->tacho[0], c->tacho[1],
            c->tacho[2], c->tacho[3]); print(ctx, b);
        sprintf(b, "FAN %d %d %d %d\r\n", c->now.fan[0], c->now.fan[1],
            c->now.fan[2], c->now.fan[3]); print(ctx, b);
        sprintf(b, "HEAT %d %d %d %d\r\n", c->now.heat[0], c->now.heat[1],
            c->now.heat[2], c->now.heat[3]); print(ctx, b);
        sprintf(b, "LIMIT %d %d %d\r\n", chill_set2c(c->now.limit[0]),
            chill_set2c(c->now.limit[1]), chill_set2c(c->now.limit[2])); print(ctx, b);
        sprintf(b, "LCD %d %d\r\n", c->now.light / 2,
            chill_contrast(c->now.contrast)); print(ctx, b);
        sprintf(b, "SYNC %s\r\n", c->sync_failed ? "FAILED" : c->dirty ? "BUSY" : "OK");
        print(ctx, b);
    }
    if (!c->fs_secs) print(ctx, "FAILSAFE OFF\r\n");
    else {
        sprintf(b, "FAILSAFE %u %d%s\r\n", c->fs_secs, c->fs_pct,
            c->fs_tripped ? " TRIPPED" : "");
        print(ctx, b);
    }
    print(ctx, "OK\r\n");
}

static const char help[] =
    "STATUS\r\n"
    "FAN 1-4|ALL 0-100\r\n"
    "HEAT 1-4|ALL 0-100\r\n"
    "LIMIT startup warning shutdown  (-50 to 50 C, rising)\r\n"
    "LIGHT 0-100\r\n"
    "CONTRAST 0-100\r\n"
    "TEXT 1-2 [up to 20 characters]\r\n"
    "FAILSAFE OFF | seconds percent\r\n"
    "VER\r\n"
    "OK\r\n";

void chill_command(chill *c, const char *line, u32 now, chill_print print, void *ctx)
{
    char buf[CHILL_LINE], *arg[5] = { 0 }, *p = buf;
    const char *err = 0;
    int n = 0, i, a, b, d;

    strncpy(buf, line, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    while (*p == ' ') p++;
    if (!*p) return;
    while (*p && n < 5) {
        arg[n++] = p;
        while (*p && *p != ' ') p++;
        while (*p == ' ') *p++ = 0;
    }
    if (*p && !ieq(arg[0], "TEXT")) { print(ctx, "ERR too many values\r\n"); return; }

    if (ieq(arg[0], "HELP") && n == 1) print(ctx, help);
    else if (ieq(arg[0], "VER") && n == 1) print(ctx, "CHILLBRIDGE 1\r\nOK\r\n");
    else if (ieq(arg[0], "STATUS") && n == 1) status(c, now, print, ctx);
    else if (ieq(arg[0], "FAILSAFE")) {
        if (n == 2 && ieq(arg[1], "OFF")) c->fs_secs = 0;
        else if (n == 3 && number(arg[1], 5, 3600, &a) && number(arg[2], 0, 100, &b)) {
            c->fs_secs = (unsigned)a; c->fs_pct = (u8)b;
        } else err = "use FAILSAFE OFF or FAILSAFE 5-3600 0-100";
        if (!err) print(ctx, "OK\r\n");
    }
    else if (ieq(arg[0], "FAN") || ieq(arg[0], "HEAT") || ieq(arg[0], "LIMIT")
          || ieq(arg[0], "LIGHT") || ieq(arg[0], "CONTRAST") || ieq(arg[0], "TEXT")) {
        if (!c->connected) err = "no controller";
        else if (!c->supported) err = "controller firmware not supported";
        else if (!c->seeded) err = "controller settings not read yet";
        else if (now - c->last_rx > STALE_MS) err = "controller stopped reporting";
        else if (ieq(arg[0], "FAN") || ieq(arg[0], "HEAT")) {
            u8 *v = ieq(arg[0], "FAN") ? c->want.fan : c->want.heat;
            int all = n == 3 && ieq(arg[1], "ALL");
            if (n != 3 || (!all && !number(arg[1], 1, 4, &a)) || !number(arg[2], 0, 100, &b))
                err = "use FAN or HEAT, 1-4 or ALL, 0-100";
            else if (all) for (i = 0; i < 4; i++) v[i] = (u8)b;
            else v[a - 1] = (u8)b;
        }
        else if (ieq(arg[0], "LIMIT")) {
            if (n != 4 || !number(arg[1], -50, 50, &a) || !number(arg[2], -50, 50, &b)
                || !number(arg[3], -50, 50, &d) || a >= b || b >= d)
                err = "use LIMIT startup warning shutdown, -50 to 50, rising";
            else {
                c->want.limit[0] = chill_c2set(a);
                c->want.limit[1] = chill_c2set(b);
                c->want.limit[2] = chill_c2set(d);
            }
        }
        else if (ieq(arg[0], "TEXT")) {
            if (n < 2 || !number(arg[1], 1, 2, &a)) err = "use TEXT 1-2 text";
            else {                               /* keep the spaces typed */
                const char *s = line;
                while (*s == ' ') s++;
                while (*s && *s != ' ') s++;
                while (*s == ' ') s++;
                while (*s && *s != ' ') s++;
                if (*s) s++;
                if (strlen(s) > 20) err = "text is longer than 20 characters";
                else {
                    memset(c->text[a - 1], ' ', 20);
                    memcpy(c->text[a - 1], s, strlen(s));
                }
            }
        }
        else if (n != 2 || !number(arg[1], 0, 100, &a)) err = "use 0-100";
        else if (ieq(arg[0], "LIGHT")) c->want.light = (u8)(a * 2);
        else c->want.contrast = chill_contrast_raw(a);
        if (!err) { change(c); print(ctx, "OK\r\n"); }
    }
    else err = "unknown command, try HELP";

    if (err) { print(ctx, "ERR "); print(ctx, err); print(ctx, "\r\n"); return; }
    c->last_cmd = now;                           /* any valid command counts */
    c->fs_tripped = 0;
}

void chill_char(chill *c, char ch, u32 now, chill_print print, void *ctx)
{
    if (ch == '\r' || ch == '\n') {
        c->line[c->len] = 0;
        if (c->overflow) print(ctx, "ERR line too long\r\n");
        else if (c->len) chill_command(c, c->line, now, print, ctx);
        c->len = c->overflow = 0;
    } else if (ch == 8 || ch == 127) { if (c->len) c->len--; }
    else if ((u8)ch < 32 || (u8)ch > 126) return;                    /* noise */
    else if (c->len < CHILL_LINE - 1) c->line[c->len++] = ch;
    else c->overflow = 1;
}

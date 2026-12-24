/* CHILL.EXE - control a VapoChill ChillControl through the serial bridge.
 * Real-mode DOS, any PC with a COM port.  Open Watcom: wcl -ms -0 -os chill.c
 *   CHILL [/C1../C4] [/R24|/R30]              full screen
 *   CHILL [/C1../C4] FAN 3 50                 one command, for batch files
 * Exit codes: 0 OK, 1 refused, 2 no answer, 3 no such port or bad option. */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- serial port, receiving by interrupt ------------------------------ */
#define RXN 1024
static unsigned base;
static int irq;
static volatile unsigned char rx[RXN];
static volatile unsigned rx_in;
static unsigned rx_out;
static void (__interrupt __far *old_isr)(void);
static unsigned char old_mask, old_ier, old_lcr, old_mcr;

static void __interrupt __far isr(void)
{
    unsigned n;
    while (inp(base + 5) & 1) {
        unsigned char ch = (unsigned char)inp(base);
        n = (rx_in + 1) % RXN;
        if (n != rx_out) { rx[rx_in] = ch; rx_in = n; }
    }
    inp(base + 2);
    outp(0x20, 0x20);
}

static int com_open(int port)
{
    base = *(unsigned __far *)MK_FP(0x40, (port - 1) * 2);
    if (!base) return 0;
    irq = (port & 1) ? 4 : 3;
    old_ier = (unsigned char)inp(base + 1);
    old_lcr = (unsigned char)inp(base + 3);
    old_mcr = (unsigned char)inp(base + 4);
    outp(base + 1, 0);
    outp(base + 3, 0x80); outp(base, 12); outp(base + 1, 0);   /* 9600 */
    outp(base + 3, 3);                                         /* 8N1 */
    outp(base + 2, 7);                                         /* FIFO if any */
    while (inp(base + 5) & 1) inp(base);
    old_isr = _dos_getvect(8 + irq);
    _dos_setvect(8 + irq, isr);
    _disable();
    old_mask = (unsigned char)inp(0x21);
    outp(0x21, old_mask & ~(1 << irq));
    outp(base + 4, 0x0B);                                      /* DTR RTS OUT2 */
    outp(base + 1, 1);
    _enable();
    return 1;
}

static void com_close(void)
{
    _disable();
    outp(base + 1, 0);
    outp(0x21, (inp(0x21) & ~(1 << irq)) | (old_mask & (1 << irq)));
    _dos_setvect(8 + irq, old_isr);
    outp(base + 4, old_mcr); outp(base + 3, old_lcr); outp(base + 1, old_ier);
    _enable();
}

static unsigned long ticks(void)                               /* 18.2 a second */
{
    unsigned long t;
    _disable(); t = *(unsigned long __far *)MK_FP(0x40, 0x6C); _enable();
    return t;
}
static unsigned long since(unsigned long t0)                   /* survives midnight */
{
    unsigned long t = ticks();
    return t >= t0 ? t - t0 : t + 0x1800B0UL - t0;
}

static void com_puts(const char *s)
{
    unsigned long t0 = ticks();
    for (; *s; s++) {
        while (!(inp(base + 5) & 0x20)) if (since(t0) > 36) return;
        outp(base, *s);
    }
}

static char line[82];
static int line_len;
static int com_line(void)                                      /* 1 = line ready */
{
    while (rx_out != rx_in) {
        char ch = (char)rx[rx_out];
        rx_out = (rx_out + 1) % RXN;
        if (ch == '\r') continue;
        if (ch == '\n') { line[line_len] = 0; line_len = 0; return 1; }
        if (line_len < 80) line[line_len++] = ch;
    }
    return 0;
}

/* ---- one command and out ---------------------------------------------- */
static int one_shot(const char *cmd)
{
    unsigned long t0;
    com_puts("\r"); com_puts(cmd); com_puts("\r");
    for (t0 = ticks(); since(t0) < 55; )
        if (com_line()) {
            t0 = ticks();
            puts(line);
            if (!strcmp(line, "OK")) return 0;
            if (!strncmp(line, "ERR", 3)) return 1;
        }
    puts("No answer from the bridge.");
    return 2;
}

/* ---- full screen ------------------------------------------------------ */
enum { FAN = 0, HEAT = 4, LIMIT = 8, LIGHT = 11, CONTRAST = 12, ROWS = 13 };
static const char *name[ROWS] = { "Fan 1", "Fan 2", "Fan 3", "Fan 4",
    "Heater 1", "Heater 2", "Heater 3", "Heater 4",
    "Startup temp", "Warning temp", "Shutdown temp", "LCD backlight", "LCD contrast" };
static int cur[ROWS], ed[ROWS], known, sel, scale = 30, edited;
static char dev[40], temp[5][8], sync[12], fsafe[40], msg[81];
static int tacho[4];
static char q[8][82];                                          /* commands to send */
static int qn, busy;                     /* 1 status, 2 command */
static unsigned long asked, polled, heard;
static unsigned char __far *vid;
static unsigned char NORM = 0x07, HEAD = 0x1F, KEY = 0x0E, SELA = 0x70, DIRTY = 0x0C;

static void put(int x, int y, int w, unsigned char at, const char *s)
{
    unsigned char __far *p = vid + (y * 80 + x) * 2;
    for (; w > 0; w--, p += 2) { p[0] = *s ? *s++ : ' '; p[1] = at; }
}
static void cursor(int on, int x, int y)
{
    union REGS r;
    r.h.ah = 2; r.h.bh = 0; r.h.dh = (unsigned char)(on ? y : 25); r.h.dl = (unsigned char)x;
    int86(0x10, &r, &r);
}

static void draw(void)
{
    char b[82];
    int i, alive = known && since(heard) < 91;
    put(0, 0, 80, HEAD, " VapoChill ChillControl");
    sprintf(b, "%s", !alive ? "no answer from bridge" : dev);
    put(50, 0, 30, HEAD, b);
    put(2, 2, 36, KEY, "Setting          now    new");
    put(44, 2, 30, KEY, "Readings");
    for (i = 0; i < ROWS; i++) {
        const char *unit = i >= LIMIT && i < LIGHT ? "C" : "%";
        int y = 3 + i + (i >= HEAT) + (i >= LIMIT) + (i >= LIGHT);
        if (!alive || !*sync) sprintf(b, " %-14s   --", name[i]);
        else if (ed[i] != cur[i]) sprintf(b, " %-14s %4d %s %4d %s", name[i], cur[i], unit, ed[i], unit);
        else sprintf(b, " %-14s %4d %s", name[i], cur[i], unit);
        put(1, y, 34, i == sel ? SELA : ed[i] != cur[i] ? DIRTY : NORM, b);
    }
    for (i = 0; i < 5; i++) {
        sprintf(b, "Temperature %d%s %6s C", i + 1, i ? "             " : " (evaporator)",
            alive && *sync ? temp[i] : "--");
        put(44, 3 + i, 35, NORM, b);
    }
    for (i = 0; i < 4; i++) {
        if (alive && *sync) sprintf(b, "Fan %d speed   %5d RPM", i + 1, tacho[i] * scale);
        else sprintf(b, "Fan %d speed      --", i + 1);
        put(44, 9 + i, 35, NORM, b);
    }
    sprintf(b, "Last change   %s", !alive || !*sync ? "--" : !strcmp(sync, "FAILED") ?
        "NOT ACCEPTED" : !strcmp(sync, "BUSY") ? "sending" : "ok");
    put(44, 14, 35, strcmp(sync, "FAILED") ? NORM : DIRTY, b);
    sprintf(b, "Fail-safe     %s", alive ? fsafe : "--");
    put(44, 15, 35, NORM, b);
    put(44, 18, 35, KEY, "Inspired by Beaver's Electric Dam");
    put(44, 19, 35, NORM, "YouTube: @BeaversElectricDam");
    put(0, 22, 80, strncmp(msg, "ERR", 3) ? NORM : DIRTY, msg);
    put(0, 24, 80, HEAD, " Up/Dn pick  Lt/Rt 1  PgUp/Dn 10  Enter send  Esc undo  : command  Q quit");
}

static void parse(void)                                        /* one reply line */
{
    char *p = strchr(line, ' ');
    int i;
    if (p) p++; else p = line + strlen(line);
    heard = ticks(); known = 1;
    if (!strncmp(line, "DEV ", 4)) {

        sprintf(dev, "%.30s", !strncmp(p, "NONE", 4) ? "controller not connected" : p);
        *sync = 0;                         /* set again only when values follow */
        if (!strncmp(p, "OK", 2)) sprintf(dev, "connected, firmware %.8s", p + 3);
    } else if (!strncmp(line, "TEMP ", 5))
        sscanf(p, "%7s %7s %7s %7s %7s", temp[0], temp[1], temp[2], temp[3], temp[4]);
    else if (!strncmp(line, "TACHO ", 6))
        sscanf(p, "%d %d %d %d", tacho, tacho + 1, tacho + 2, tacho + 3);
    else {
        int at = !strncmp(line, "FAN ", 4) ? FAN : !strncmp(line, "HEAT ", 5) ? HEAT :
                 !strncmp(line, "LIMIT ", 6) ? LIMIT : !strncmp(line, "LCD ", 4) ? LIGHT : -1;
        if (at >= 0) {
            int v[4], n = sscanf(p, "%d %d %d %d", v, v + 1, v + 2, v + 3);
            for (i = 0; i < n && at + i < ROWS; i++) {
                if (!edited) ed[at + i] = v[i];
                cur[at + i] = v[i];
            }
        } else if (!strncmp(line, "SYNC ", 5)) sprintf(sync, "%.10s", p);
        else if (!strncmp(line, "FAILSAFE ", 9)) sprintf(fsafe, "%.30s", p);
    }
    if (!strcmp(line, "OK") || !strncmp(line, "ERR", 3)) {
        if (busy == 2) {
            sprintf(msg, "%.78s", line);
            if (*line == 'E') qn = 0;
            else if (!qn) edited = 0;
        }
        busy = 0;
    }
}

static void enqueue(const char *s) { if (qn < 8) strcpy(q[qn++], s); }

static void send_changes(void)
{
    char b[82]; int i;
    if (busy == 2 || qn) return;
    for (i = 0; i < LIMIT; i++) if (ed[i] != cur[i]) {
        sprintf(b, "%s %d %d", i < HEAT ? "FAN" : "HEAT", i % 4 + 1, ed[i]); enqueue(b);
    }
    if (ed[8] != cur[8] || ed[9] != cur[9] || ed[10] != cur[10]) {
        sprintf(b, "LIMIT %d %d %d", ed[8], ed[9], ed[10]); enqueue(b);
    }
    if (ed[LIGHT] != cur[LIGHT]) { sprintf(b, "LIGHT %d", ed[LIGHT]); enqueue(b); }
    if (ed[CONTRAST] != cur[CONTRAST]) { sprintf(b, "CONTRAST %d", ed[CONTRAST]); enqueue(b); }
}

static void adjust(int by)
{
    int lo = sel >= LIMIT && sel < LIGHT ? -50 : 0, hi = lo ? 50 : 100;
    if (!*sync || qn || busy == 2) return;
    ed[sel] += by;
    if (ed[sel] < lo) ed[sel] = lo;
    if (ed[sel] > hi) ed[sel] = hi;
    edited = memcmp(ed, cur, sizeof ed) != 0;
}

static void screen(void)
{
    union REGS r;
    char cmd[60];
    int typing = 0, n = 0, ch, i;
    r.h.ah = 0x0F; int86(0x10, &r, &r);
    if (r.h.al == 7) { vid = MK_FP(0xB000, 0); HEAD = SELA = 0x70; KEY = DIRTY = 0x0F; }
    else {
        if (r.h.al != 3 && r.h.al != 2) { r.w.ax = 3; int86(0x10, &r, &r); }
        vid = MK_FP(0xB800, 0);
    }
    for (i = 0; i < 25; i++) put(0, i, 80, NORM, "");
    strcpy(fsafe, "--"); for (i = 0; i < 5; i++) strcpy(temp[i], "--");
    com_puts("\r");
    polled = ticks() - 18;
    for (;;) {
        int dirty = 0;
        while (com_line()) { parse(); dirty = 1; }
        if (busy && since(asked) > 55) {                       /* lost: start over */
            if (busy == 2) { strcpy(msg, "ERR no answer from the bridge"); qn = 0; }
            busy = 0; dirty = 1;
        }
        if (!busy && qn) {
            com_puts(q[0]); com_puts("\r");
            for (i = 1; i < qn; i++) strcpy(q[i - 1], q[i]);
            qn--; busy = 2; asked = ticks();
        } else if (!busy && since(polled) >= 18) {
            com_puts("STATUS\r"); busy = 1; asked = polled = ticks(); dirty = 1;
        }
        if (kbhit()) {
            ch = getch();
            if (!ch || ch == 0xE0) ch = 256 + getch();
            dirty = 1;
            if (typing) {
                if (ch == 27) typing = 0;
                else if (ch == 13) { typing = 0; if (n) { cmd[n] = 0; enqueue(cmd); } }
                else if (ch == 8) { if (n) n--; }
                else if (ch >= 32 && ch < 127 && n < (int)sizeof cmd - 1) cmd[n++] = (char)ch;
                cmd[n] = 0;
                sprintf(msg, typing ? "Command: %s" : "%s", typing ? cmd : "");
                cursor(typing, 9 + n, 22);
            } else switch (ch) {
                case 'q': case 'Q': case 3: goto done;
                case 27: memcpy(ed, cur, sizeof ed); edited = 0; *msg = 0; break;
                case 13: send_changes(); break;
                case ':': typing = 1; n = 0; strcpy(msg, "Command: "); cursor(1, 9, 22); break;
                case 256 + 72: sel = (sel + ROWS - 1) % ROWS; break;
                case 256 + 80: sel = (sel + 1) % ROWS; break;
                case 256 + 75: adjust(-1); break;
                case 256 + 77: adjust(1); break;
                case 256 + 81: adjust(-10); break;
                case 256 + 73: adjust(10); break;
            }
        }
        if (dirty) { draw(); if (!typing) cursor(0, 0, 0); }
    }
done:
    for (i = 0; i < 25; i++) put(0, i, 80, 0x07, "");
    cursor(1, 0, 0);
}

int main(int argc, char **argv)
{
    char cmd[82] = "";
    int port = 1, i, rc = 0;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!*cmd && *a == '/') {
            if ((a[1] == 'c' || a[1] == 'C') && a[2] >= '1' && a[2] <= '4' && !a[3]) port = a[2] - '0';
            else if ((a[1] == 'r' || a[1] == 'R') && (!strcmp(a + 2, "24") || !strcmp(a + 2, "30"))) scale = atoi(a + 2);
            else {
                puts("CHILL [/C1../C4] [/R24|/R30] [command]\n"
                     "  /Cn     serial port, COM1 unless given\n"
                     "  /Rnn    RPM per tacho count, 30 unless given\n"
                     "  command e.g. STATUS, FAN 3 50, HELP; without one the screen opens");
                return a[1] == '?' ? 0 : 3;
            }
        } else {
            if (strlen(cmd) + strlen(a) > 76) { puts("Command too long."); return 3; }
            if (*cmd) strcat(cmd, " ");
            strcat(cmd, a);
        }
    }
    if (!com_open(port)) { printf("This PC has no COM%d.\n", port); return 3; }
    signal(SIGINT, SIG_IGN);                   /* the port must be put back */
    signal(SIGBREAK, SIG_IGN);
    if (*cmd) rc = one_shot(cmd); else screen();
    com_close();
    return rc;
}

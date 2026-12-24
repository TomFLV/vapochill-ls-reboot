/* ChillControl.exe - portable Windows control panel for the VapoChill LS.
 * One window, drawn with GDI.  Settings live in ChillControl.ini beside the
 * program.  Run with --demo to use a simulated controller. */
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "usb.h"
#include "../core/curve.h"

/* ---- what is on screen ------------------------------------------------ */
enum { FAN = 0, HEAT = 4, LIMIT = 8, LIGHT = 11, CONTRAST = 12, SLIDERS = 13,
       APPLY = 13, UNDO, SEND, LINE1, LINE2, RESET,
       PICK, MODE = PICK + 4, SOURCE, PRESET, PLOT = PRESET + 3, COPY, XOC, DAM, LOG, MAIL, SHOW, ITEMS };
static const wchar_t *name[SLIDERS] = { L"Fan 1", L"Fan 2", L"Fan 3", L"Fan 4",
    L"Heater 1", L"Heater 2", L"Heater 3", L"Heater 4",
    L"Startup", L"Warning", L"Shutdown", L"Backlight", L"Contrast" };
#define T_MIN (-600)                            /* coldest reading shown, tenths of a C */
#define T_SURE (-500)                           /* colder readings are rough */
#define NONE (-32768)

static COLORREF BG, CARD, LINE, TEXT, DIM, BLUE, AMBER, RED, GREEN;     /* set by skin() */
static const COLORREF series[5] = { RGB(64,156,255), RGB(255,184,77), RGB(82,204,137),
    RGB(214,130,255), RGB(255,120,150) };

static chill st;                                /* copy taken by the timer */
static int live, cur[SLIDERS], ed[SLIDERS], applying, have;
static int temps[5];
static int focus = FAN, drag = -1, rpm = 30, demo;
static curve act[4], dft[4];                    /* in use, and being edited */
static curve_state cs[4];
static int fan_sel = 2, pt_sel = 2, pt_drag, closing, fan_new[4], fan_busy;
static DWORD auto_at, auto_wait, close_at, touched;
static wchar_t msg[160], ini[MAX_PATH];
static int msg_bad;
static wchar_t logfile[MAX_PATH], saved[MAX_PATH];   /* the open debug log, and the last finished one */
static int tryit[4], test_t = 300, t_drag;        /* curve tried at a made-up temperature */
static int xoc;                                 /* extreme overclocking profile is on */
static HWND win, edit[2];
static HFONT f_small, f_text, f_bold, f_big;
static HBRUSH b_card;
static int dpi = 96;
#define S(v) MulDiv(v, dpi, 96)

/* ---- layout, in 96-dpi units ------------------------------------------ */
#define W 980
#define H 706
static RECT box(int x, int y, int w, int h)
{
    RECT r = { S(x), S(y), S(x + w), S(y + h) };
    return r;
}
static int slider_y(int i)
{
    return 98 + i * 32 + (i >= HEAT) * 32 + (i >= LIMIT) * 32 + (i >= LIGHT) * 32;
}
static RECT item(int i)
{
    if (i < SLIDERS) return box(628, slider_y(i), 332, 30);
    if (i == APPLY) return box(740, 622, 106, 32);
    if (i == UNDO)  return box(854, 622, 106, 32);
    if (i == SEND)  return box(508, 622, 94, 32);
    if (i == LINE1 || i == LINE2) return box(i == LINE1 ? 80 : 296, 622, 204, 32);
    if (i == RESET) return box(628, 622, 104, 32);
    if (i < MODE) return box(32 + (i - PICK) * 66, 256, 62, 28);
    if (i == MODE) return box(32, 292, 116, 28);
    if (i == SOURCE) return box(154, 292, 206, 28);
    if (i < PLOT) return box(372 + (i - PRESET) * 73, 256, 71, 28);
    if (i == PLOT) return box(70, 336, 518, 212);
    if (i == XOC) return box(222, 16, 96, 30);
    if (i == LOG) return box(854, 663, 106, 32);
    if (i == MAIL) return box(740, 663, 106, 32);
    if (i == SHOW) return box(628, 663, 104, 32);
    if (i == DAM) return box(20, 658, 390, 42);
    return box(452, 292, 136, 28);
}
#define TRACK_X 724
#define TRACK_W 140
static int lo(int i) { return i >= LIMIT && i < LIGHT ? -50 : 0; }
static int hi(int i) { return i >= LIMIT && i < LIGHT ? 50 : 100; }
/* Fans act at once.  Heaters, limits and the LCD wait for Apply. */
static int moved(void) { return memcmp(ed + HEAT, cur + HEAT, sizeof ed - HEAT * sizeof *ed) != 0; }
static int bent(void) { return memcmp(dft, act, sizeof dft) != 0; }
static int reading(int i, const curve *c)       /* a real sensor always wins */
{
    int t = live ? curve_reading(c, temps) : NONE;
    if (t != NONE || !tryit[i]) return t;
    return max(curve_lo(c) * 10, min(curve_hi(c) * 10, test_t));
}
static int is_auto(int i) { return i < HEAT && dft[i].on; }
static int curves_on(void) { return act[0].on || act[1].on || act[2].on || act[3].on; }
static int unprotected(void) { return have && cur[LIMIT + 1] >= 49 && cur[LIMIT + 2] >= 50; }
static int can_edit(void) { return live && have && !applying && !closing; }
static int can_apply(void) { return moved() && can_edit(); }

/* ---- drawing ---------------------------------------------------------- */
static void fill(HDC d, RECT r, COLORREF c)
{
    SetBkColor(d, c);
    ExtTextOutW(d, 0, 0, ETO_OPAQUE, &r, L"", 0, NULL);
}
static void text(HDC d, RECT r, HFONT f, COLORREF c, UINT how, const wchar_t *s)
{
    SelectObject(d, f); SetTextColor(d, c); SetBkMode(d, TRANSPARENT);
    DrawTextW(d, s, -1, &r, how | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static void card(HDC d, RECT r, COLORREF fillc, COLORREF edge)
{
    HGDIOBJ p = SelectObject(d, CreatePen(PS_SOLID, 1, edge));
    HGDIOBJ b = SelectObject(d, CreateSolidBrush(fillc));
    RoundRect(d, r.left, r.top, r.right, r.bottom, xoc ? 0 : S(8), xoc ? 0 : S(8));
    DeleteObject(SelectObject(d, p)); DeleteObject(SelectObject(d, b));
}
static void ring(HDC d, RECT r)                 /* keyboard focus */
{
    HGDIOBJ p = SelectObject(d, CreatePen(PS_SOLID, S(1), BLUE));
    HGDIOBJ b = SelectObject(d, GetStockObject(NULL_BRUSH));
    RoundRect(d, r.left, r.top, r.right, r.bottom, xoc ? 0 : S(8), xoc ? 0 : S(8));
    DeleteObject(SelectObject(d, p)); SelectObject(d, b);
}
static void temp_str(wchar_t *s, int t)
{
    if (t == NONE) wcscpy(s, L"\x2013");
    else if (t < T_MIN) wcscpy(s, L"< \x2212" L"60\x00B0");
    else swprintf(s, 24, L"%ls%ls%d.%d\x00B0", t < T_SURE ? L"~" : L"", t < 0 ? L"\x2212" : L"",
        abs(t) / 10, abs(t) % 10);
}

static void draw_button(HDC d, int i, const wchar_t *s, int on, int strong);
static const wchar_t *source_name(int i)
{
    static const wchar_t *n[] = { L"Evaporator", L"Temp 2", L"Temp 3", L"Temp 4", L"Temp 5", L"Hottest of 2\x2013" L"5" };
    return n[i];
}
static int px_t(const curve *c, int tenths)     /* C/10 -> x, percent -> y */
{
    RECT g = item(PLOT);
    int a = curve_lo(c) * 10, b = curve_hi(c) * 10;
    return g.left + MulDiv(max(a, min(b, tenths)) - a, g.right - g.left, b - a);
}
static int px_p(int percent)
{
    RECT g = item(PLOT);
    return g.bottom - MulDiv(percent, g.bottom - g.top, 100);
}
static void dot(HDC d, int x, int y, int r, COLORREF c, COLORREF edge)
{
    HGDIOBJ p = SelectObject(d, CreatePen(PS_SOLID, S(2), edge)), b = SelectObject(d, CreateSolidBrush(c));
    Ellipse(d, x - r, y - r, x + r + 1, y + r + 1);
    DeleteObject(SelectObject(d, b)); DeleteObject(SelectObject(d, p));
}
static void draw_curve(HDC d)
{
    const curve *c = &dft[fan_sel];
    static const wchar_t *preset[3] = { L"Quiet", L"Balanced", L"Cool" };
    COLORREF ink = c->on || xoc ? BLUE : DIM;
    RECT g = item(PLOT), q;
    int trial = tryit[fan_sel], t = reading(fan_sel, c);
    wchar_t s[120], v[24];
    HGDIOBJ p;
    for (int i = 0; i < 4; i++) {
        swprintf(s, 120, L"Fan %d", i + 1);
        draw_button(d, PICK + i, s, 1, i == fan_sel);
    }
    draw_button(d, MODE, trial ? L"Testing" : c->on ? L"Curve: on" : t == NONE ? L"Test curve" : L"Curve: off", 1, c->on);
    swprintf(s, 120, L"Follows %ls  \x25BE", source_name(c->source));
    draw_button(d, SOURCE, s, 1, 0);
    for (int i = 0; i < 3; i++) draw_button(d, PRESET + i, preset[i], 1, 0);

    for (int i = 0; i <= 100; i += 25) {
        int y = px_p(i);
        RECT l = { g.left, y, g.right, y + 1 };
        SetRect(&q, S(22), y - S(9), g.left - S(8), y + S(9));
        fill(d, l, LINE);
        swprintf(s, 120, L"%d%%", i); text(d, q, f_small, DIM, DT_RIGHT, s);
    }
    for (int i = curve_lo(c); i <= curve_hi(c); i += 20) {
        int x = px_t(c, i * 10);
        RECT l = { x, g.top, x + 1, g.bottom };
        SetRect(&q, x - S(24), g.bottom + S(5), x + S(24), g.bottom + S(23));
        fill(d, l, LINE);
        swprintf(s, 120, L"%ls%d\x00B0", i < 0 ? L"\x2212" : L"", abs(i)); text(d, q, f_small, DIM, DT_CENTER, s);
    }
    if (t != NONE) {                            /* where the sensor is now */
        int x = px_t(c, t);
        RECT l = { x, g.top, x + S(2), g.bottom };
        fill(d, l, trial ? AMBER : GREEN);
        if (trial) dot(d, x, g.bottom, S(7), AMBER, CARD);
    }
    p = SelectObject(d, CreatePen(PS_SOLID, S(3), ink));
    MoveToEx(d, g.left, px_p(c->pt[0][1]), NULL);
    for (int i = 0; i < CURVE_POINTS; i++) LineTo(d, px_t(c, c->pt[i][0] * 10), px_p(c->pt[i][1]));
    LineTo(d, g.right, px_p(c->pt[CURVE_POINTS - 1][1]));
    DeleteObject(SelectObject(d, p));
    for (int i = 0; i < CURVE_POINTS; i++)
        dot(d, px_t(c, c->pt[i][0] * 10), px_p(c->pt[i][1]), S(i == pt_sel ? 9 : 7), i == pt_sel ? TEXT : ink,
            i == pt_sel ? ink : CARD);
    {                                           /* value beside the chosen point */
        const int *k = c->pt[pt_sel];
        int x = px_t(c, k[0] * 10), y = px_p(k[1]) + (k[1] > 85 ? S(14) : -S(34));
        x = max(g.left, min(g.right - S(104), x - S(52)));
        SetRect(&q, x, y, x + S(104), y + S(22));
        card(d, q, BG, LINE);
        swprintf(s, 120, L"%ls%d\x00B0" L"C  %d %%", k[0] < 0 ? L"\x2212" : L"", abs(k[0]), k[1]);
        text(d, q, f_small, TEXT, DT_CENTER, s);
    }
    if (focus == PLOT) { q = g; InflateRect(&q, S(3), S(3)); ring(d, q); }
    draw_button(d, COPY, L"Copy to all fans", 1, 0);
    text(d, box(32, 576, 290, 24), f_small, DIM, DT_LEFT, trial ? L"Drag the yellow line to change the temperature"
        : c->on ? L"Drag a point. Changes work at once." : xoc && live && cur[fan_sel] == 100 ? L"XOC: this fan is fixed at 100 %"
        : L"Curve is off. The slider sets this fan.");
    if (t == NONE) swprintf(s, 120, c->on ? L"%ls has no sensor: fan at 100 %%" : L"%ls has no sensor", source_name(c->source));
    else { temp_str(v, t); swprintf(s, 120, L"%ls %ls  \x2192  %d %%", trial ? L"Test" : L"Now", v, curve_at(c, t)); }
    text(d, box(322, 576, 266, 24), f_text, trial ? AMBER : t != NONE ? GREEN : c->on ? AMBER : DIM, DT_RIGHT, s);
}

static void draw_button(HDC d, int i, const wchar_t *s, int on, int strong)
{
    RECT r = item(i);
    card(d, r, on && strong ? BLUE : CARD, on && strong ? BLUE : LINE);
    text(d, r, f_bold, !on ? RGB(105,115,131) : strong ? RGB(8,20,36) : TEXT, DT_CENTER, s);
    if (focus == i) ring(d, r);
}

/* The project exists because of the VapoChill videos on Beaver's Electric Dam. */
#define DAM_URL L"https://www.youtube.com/@BeaversElectricDam"
static void draw_dam(HDC d)
{
    static HICON icon;
    static int size;
    RECT r = item(DAM);
    if (size != S(40)) {                        /* reload after a change of screen scale */
        if (icon) DestroyIcon(icon);
        size = S(40);
        icon = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(2), IMAGE_ICON, size, size, 0);
    }
    if (icon) DrawIconEx(d, S(24), S(659), icon, size, size, 0, NULL, DI_NORMAL);
    text(d, box(74, 658, 330, 42), f_text, BLUE, DT_LEFT, L"Inspired by Beaver's Electric Dam on YouTube");
    if (focus == DAM) ring(d, r);
}

static void draw_xoc(HDC d)                     /* carbon weave and hazard tape */
{
    RECT all = { 0, 0, S(W), S(H) }, tape = { 0, 0, S(W), S(7) };
    HBRUSH h = CreateHatchBrush(HS_BDIAGONAL, RGB(20,21,25));
    HGDIOBJ p, b;
    SetBkColor(d, BG); SetBkMode(d, OPAQUE);
    FillRect(d, &all, h);
    DeleteObject(h);
    fill(d, tape, RGB(0,0,0));
    p = SelectObject(d, GetStockObject(NULL_PEN));
    b = SelectObject(d, CreateSolidBrush(BLUE));
    for (int x = -20; x < W; x += 28) {
        POINT q[4] = { { S(x + 7), 0 }, { S(x + 21), 0 }, { S(x + 14), S(7) }, { S(x), S(7) } };
        Polygon(d, q, 4);
    }
    DeleteObject(SelectObject(d, b)); SelectObject(d, p);
}

static void draw(HDC d)
{
    RECT all = { 0, 0, S(W), S(H) }, r;
    wchar_t s[160];
    const wchar_t *state;
    COLORREF sc;
    if (xoc) draw_xoc(d); else fill(d, all, BG);

    /* header */
    text(d, box(20, 12, 300, 36), f_big, xoc ? BLUE : TEXT, DT_LEFT, xoc ? L"VAPOCHILL XOC" : L"VapoChill LS");
    draw_button(d, XOC, xoc ? L"XOC: on" : L"XOC", can_edit(), xoc);
    if (!st.connected) { state = L"Controller not connected"; sc = DIM; }
    else if (!st.supported) { state = L"Firmware not supported, nothing will be sent"; sc = RED; }
    else if (!have) { state = L"Reading settings\x2026"; sc = AMBER; }
    else if (!live) { state = L"Controller stopped reporting"; sc = RED; }
    else { state = demo ? L"Demo, simulated controller" : L"Connected"; sc = demo ? AMBER : GREEN; }
    if (st.connected && !demo) swprintf(s, 160, L"%ls  \x00B7  firmware %x.%02x", state, st.fw >> 8, st.fw & 255);
    else wcscpy(s, state);
    text(d, box(400, 12, 560, 36), f_text, sc, DT_RIGHT, s);

    /* readings */
    for (int i = 0; i < 5; i++) {               /* all five, plugged in or not */
        int x = 20 + i * 118, there = live && temps[i] != NONE;
        card(d, box(x, 62, 110, 84), CARD, CARD);
        fill(d, box(x + 12, 76, 8, 8), there ? series[i] : LINE);
        swprintf(s, 160, i ? L"Temp %d" : L"Evaporator", i + 1);
        text(d, box(x + 26, 70, 80, 20), f_small, DIM, DT_LEFT, s);
        temp_str(s, there ? temps[i] : NONE);
        text(d, box(x + 12, 94, 94, 42), there ? f_big : f_small, there ? TEXT : DIM, DT_LEFT,
            there ? s : live ? L"Not plugged in" : s);
    }
    for (int i = 0; i < 4; i++) {
        r = box(20 + i * 147, 158, 141, 76);
        card(d, r, CARD, CARD);
        swprintf(s, 160, L"Fan %d speed", i + 1);
        text(d, box(32 + i * 147, 166, 120, 20), f_small, DIM, DT_LEFT, s);
        if (live) swprintf(s, 160, L"%d RPM", st.tacho[i] * rpm); else wcscpy(s, L"\x2013");
        text(d, box(32 + i * 147, 190, 122, 36), f_bold, TEXT, DT_LEFT, s);
        if (xoc) for (int k = 0; k < 13; k++)   /* fan setting as a light bar */
            fill(d, box(32 + i * 147 + k * 9, 224, 7, 4), live && have && cur[i] * 13 > k * 100 ? BLUE : LINE);
    }
    card(d, box(20, 246, 582, 362), CARD, CARD);
    draw_curve(d);

    /* settings */
    card(d, box(614, 62, 350, 548), CARD, CARD);
    text(d, box(628, 72, 300, 24), f_bold, TEXT, DT_LEFT, L"Fans");
    text(d, box(780, 72, 174, 24), f_small, DIM, DT_RIGHT, L"change at once");
    text(d, box(780, slider_y(HEAT) - 26, 174, 24), f_small, DIM, DT_RIGHT, L"press Apply");
    text(d, box(780, slider_y(LIGHT) - 26, 174, 24), f_small, DIM, DT_RIGHT, L"press Apply");
    text(d, box(628, slider_y(HEAT) - 26, 300, 24), f_bold, TEXT, DT_LEFT, L"Heaters");
    text(d, box(628, slider_y(LIMIT) - 26, 330, 24), f_bold, TEXT, DT_LEFT, L"Evaporator limits");
    if (live && unprotected()) text(d, box(780, slider_y(LIMIT) - 26, 174, 24), f_bold, RED, DT_RIGHT, L"Protection off");
    else if (live && have && xoc && !applying)
        text(d, box(780, slider_y(LIMIT) - 26, 174, 24), f_bold, AMBER, DT_RIGHT, L"Protection still on");
    else text(d, box(780, slider_y(LIMIT) - 26, 174, 24), f_small, DIM, DT_RIGHT, L"press Apply");
    text(d, box(628, slider_y(LIGHT) - 26, 300, 24), f_bold, TEXT, DT_LEFT, L"LCD");
    for (int i = 0; i < SLIDERS; i++) {
        int y = slider_y(i), n = have && live, v = ed[i], self = is_auto(i), mod = n && i >= HEAT && ed[i] != cur[i];
        int x = MulDiv(v - lo(i), TRACK_W, hi(i) - lo(i));
        COLORREF c = self ? GREEN : !can_edit() ? DIM : mod ? AMBER : BLUE;
        text(d, box(636, y, 86, 30), f_text, n ? TEXT : DIM, DT_LEFT, name[i]);
        fill(d, box(TRACK_X, y + 13, TRACK_W, 4), LINE);
        if (n) {
            RECT k = box(TRACK_X + x - 7, y + 8, 14, 14);
            HGDIOBJ p = SelectObject(d, GetStockObject(NULL_PEN)), b = SelectObject(d, CreateSolidBrush(c));
            fill(d, box(TRACK_X, y + 13, x, 4), c);
            Ellipse(d, k.left, k.top, k.right + 1, k.bottom + 1);
            DeleteObject(SelectObject(d, b)); SelectObject(d, p);
        }
        if (!n) wcscpy(s, L"\x2013");
        else if (self) swprintf(s, 160, reading(i, &dft[i]) == NONE ? L"No sensor" : tryit[i] ? L"Test %d %%" : L"Auto %d %%", v);
        else if (mod) swprintf(s, 160, L"%d \x2192 %d", cur[i], v);
        else swprintf(s, 160, i >= LIMIT && i < LIGHT ? L"%d \x00B0" L"C" : L"%d %%", v);
        text(d, box(870, y, 84, 30), f_text, !n ? DIM : mod ? AMBER : self ? GREEN : TEXT, DT_RIGHT, s);
        if (focus == i) ring(d, item(i));
    }

    /* bottom row */
    text(d, box(20, 622, 60, 32), f_text, DIM, DT_LEFT, L"LCD text");
    for (int i = LINE1; i <= LINE2; i++) {
        card(d, item(i), CARD, focus == i ? BLUE : LINE);
    }
    draw_button(d, SEND, L"Send text", can_edit(), 0);
    draw_button(d, APPLY, applying ? L"Sending\x2026" : L"Apply", can_apply(), 1);
    draw_button(d, RESET, L"Reset\x2026", can_edit(), 0);
    draw_button(d, UNDO, L"Undo", can_apply(), 0);
    draw_dam(d);
    draw_button(d, LOG, *logfile ? L"Stop log" : L"Debug log", 1, *logfile != 0);
    if (*logfile) text(d, box(500, 663, 344, 32), f_small, AMBER, DT_RIGHT, L"Recording. Repeat the problem, then press Stop log.");
    else if (*saved) {
        draw_button(d, MAIL, L"Report", 1, 1);
        draw_button(d, SHOW, L"Show file", 1, 0);
        text(d, box(430, 663, 186, 32), f_small, DIM, DT_RIGHT, L"Log saved.");
    }
    if (*msg) text(d, box(330, 12, 330, 36), f_text, msg_bad ? RED : GREEN, DT_LEFT, msg);
}

/* ---- behaviour -------------------------------------------------------- */
static void say(int bad, const wchar_t *s)
{
    if (wcscmp(msg, s)) log_line("say", "%s%ls", bad ? "ERROR: " : "", s);
    msg_bad = bad; lstrcpynW(msg, s, 160);
}

/* ---- debug log -------------------------------------------------------- */
static void log_status(const char *why)
{
    char b[400];
    int n = sprintf(b, "%s: %s%s%s, temps", why, !st.connected ? "not connected" : !st.supported ? "unsupported firmware"
        : live ? "live" : "silent", st.dirty ? ", change pending" : "", st.sync_failed ? ", LAST CHANGE REFUSED" : "");
    for (int i = 0; i < 5; i++) n += temps[i] == NONE ? sprintf(b + n, " -") : sprintf(b + n, " %.1f", temps[i] / 10.0);
    n += sprintf(b + n, ", tacho");
    for (int i = 0; i < 4; i++) n += sprintf(b + n, " %d", st.tacho[i]);
    n += sprintf(b + n, ", settings");
    for (int i = 0; i < SLIDERS; i++) n += sprintf(b + n, "%s%d", i == HEAT || i == LIMIT || i == LIGHT ? " | " : " ", cur[i]);
    n += sprintf(b + n, ", curves");
    for (int i = 0; i < 4; i++) n += sprintf(b + n, " %s", tryit[i] ? "test" : act[i].on ? "on" : "off");
    sprintf(b + n, ", XOC %s", xoc ? "on" : "off");
    log_line("state", "%s", b);
}
static int log_start(void)                      /* a new file each time */
{
    typedef LONG (WINAPI *ver)(OSVERSIONINFOW *);
    OSVERSIONINFOW v = { .dwOSVersionInfoSize = sizeof v };
    ver get = (ver)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    SYSTEMTIME t;
    wchar_t dir[MAX_PATH], f[MAX_PATH + 48];
    GetLocalTime(&t);
    wcscpy(dir, ini);
    if (wcsrchr(dir, L'\\')) wcsrchr(dir, L'\\')[1] = 0; else *dir = 0;
    for (int k = 0; k < 2; k++) {
        swprintf(f, MAX_PATH + 48, L"%lsChillControl-log-%04d-%02d-%02d-%02d%02d%02d.txt", dir, t.wYear, t.wMonth, t.wDay,
            t.wHour, t.wMinute, t.wSecond);
        if (wcslen(f) < MAX_PATH && log_open(f)) {
            wcscpy(logfile, f);
            if (get) get(&v);
            log_line("app", "VapoChill LS Reboot 0.2.2 beta, built %s, %04d-%02d-%02d", __DATE__, t.wYear, t.wMonth, t.wDay);
            log_line("app", "Windows %lu.%lu.%lu, screen scale %d %%, RPM per count %d%s", v.dwMajorVersion,
                v.dwMinorVersion, v.dwBuildNumber, dpi * 100 / 96, rpm, demo ? ", DEMO" : "");
            for (int i = 0; i < 4; i++) {
                const int (*p)[2] = act[i].pt;
                log_line("app", "fan %d curve %s, sensor %d, %d:%d %d:%d %d:%d %d:%d %d:%d %d:%d", i + 1,
                    act[i].on ? "on" : "off", act[i].source, p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1],
                    p[3][0], p[3][1], p[4][0], p[4][1], p[5][0], p[5][1]);
            }
            return 1;
        }
        GetTempPathW(MAX_PATH, dir);            /* read-only folder: use the temp one */
    }
    say(1, L"The debug log could not be created");
    return 0;
}
static void log_toggle(void)
{
    if (!*logfile) {
        if (log_start()) { *saved = 0; WritePrivateProfileStringW(L"debug", L"log", L"1", ini); log_status("start"); }
        return;
    }
    log_status("stop");
    log_close();
    WritePrivateProfileStringW(L"debug", L"log", L"0", ini);
    wcscpy(saved, logfile);
    *logfile = 0;
}
static void log_show(void)
{
    wchar_t a[MAX_PATH + 16];
    swprintf(a, MAX_PATH + 16, L"/select,\"%ls\"", saved);
    ShellExecuteW(win, L"open", L"explorer.exe", a, NULL, SW_SHOWNORMAL);
}
static int log_copy(void)                       /* the file itself, ready to paste */
{
    size_t n = (wcslen(saved) + 2) * sizeof *saved;     /* the list ends with an extra zero */
    HGLOBAL g = GlobalAlloc(GHND, sizeof(DROPFILES) + n);
    DROPFILES *f = g ? GlobalLock(g) : NULL;
    if (!f) return 0;
    f->pFiles = sizeof *f; f->fWide = TRUE;
    memcpy(f + 1, saved, wcslen(saved) * sizeof *saved);
    GlobalUnlock(g);
    if (OpenClipboard(win)) {
        EmptyClipboard();
        if (SetClipboardData(CF_HDROP, g)) { CloseClipboard(); return 1; }
        CloseClipboard();
    }
    GlobalFree(g);
    return 0;
}
/* No link can attach a file, so the log goes on the clipboard and the user pastes it. */
static void log_report(void)
{
    if (!log_copy()) { log_show(); say(1, L"Not copied. Attach the shown file yourself"); }
    else say(0, L"Log copied: press Ctrl+V in the report");
    if ((INT_PTR)ShellExecuteW(win, L"open", L"https://github.com/TomFLV/vapochill-ls-reboot/issues/new?title=Problem%20report%20(0.2.2%20beta)"
            L"&body=What%20went%20wrong%3A%0A%0AAbout%20what%20time%3A%0A%0APress%20Ctrl%2BV%20here%20to%20attach%20the%20log.%20It%20is%20already%20copied.%0A",
            NULL, NULL, SW_SHOWNORMAL) <= 32) say(1, L"The browser could not be opened");
}
static LONG WINAPI crashed(EXCEPTION_POINTERS *e)
{
    log_crash(e->ExceptionRecord->ExceptionCode, (unsigned long long)((char *)e->ExceptionRecord->ExceptionAddress
        - (char *)GetModuleHandleW(NULL)));
    return EXCEPTION_CONTINUE_SEARCH;
}

static char reply[256];
static void collect(void *ctx, const char *s)
{
    (void)ctx;
    strncat(reply, s, sizeof reply - 1 - strlen(reply));
}
static int command(const char *s)               /* the core checks every value */
{
    wchar_t m[160];
    *reply = 0;
    chill_command(&usb_chill, s, GetTickCount(), collect, NULL);
    log_line("send", "%s -> %.60s", s, strncmp(reply, "ERR", 3) ? "ok" : reply);
    if (strncmp(reply, "ERR", 3)) return 1;
    reply[strcspn(reply, "\r\n")] = 0;
    swprintf(m, 160, L"Not sent: %hs", reply + 4);
    say(1, m);
    return 0;
}

static void set(int i, int v)
{
    if (!can_edit() || i < 0 || i >= SLIDERS) return;
    ed[i] = max(lo(i), min(hi(i), v));
    if (i < HEAT) { act[i].on = dft[i].on = tryit[i] = 0; fan_new[i] = 1; fan_sel = i; touched = GetTickCount(); }
    if (i >= LIMIT && i < LIGHT) {              /* keep startup < warning < shutdown */
        int *e = ed + LIMIT, k = i - LIMIT;
        e[k] = max(-50 + k, min(48 + k, e[k]));
        for (int j = k + 1; j < 3; j++) if (e[j] <= e[j - 1]) e[j] = e[j - 1] + 1;
        for (int j = k - 1; j >= 0; j--) if (e[j] >= e[j + 1]) e[j] = e[j + 1] - 1;
    }
    *msg = 0;
}

/* ---- fan curves ------------------------------------------------------- */
static void points_out(wchar_t v[128], const curve *c)
{
    int n = 0;
    for (int k = 0; k < CURVE_POINTS; k++) n += swprintf(v + n, 128 - n, L"%ls%d:%d", k ? L" " : L"", c->pt[k][0], c->pt[k][1]);
}
static int points_in(const wchar_t *v, curve *c)
{
    int *q = &c->pt[0][0];
    return swscanf(v, L"%d:%d %d:%d %d:%d %d:%d %d:%d %d:%d", q, q+1, q+2, q+3, q+4, q+5, q+6, q+7, q+8,
        q+9, q+10, q+11) == 12 && curve_valid(c);
}
static void curves_load(void)
{
    for (int i = 0; i < 4; i++) {
        curve c = { .source = 1, .drop = 3 }, k;
        wchar_t sec[24], v[128];
        curve_preset(&c, 1);
        swprintf(sec, 24, demo ? L"demo fan %d" : L"fan %d", i + 1);
        k.on = GetPrivateProfileIntW(sec, L"curve", 0, ini) == 1;
        k.source = (int)GetPrivateProfileIntW(sec, L"sensor", 1, ini);
        k.drop = (int)GetPrivateProfileIntW(sec, L"drop", 3, ini);
        GetPrivateProfileStringW(sec, L"points", L"", v, 128, ini);
        if (points_in(v, &k)) c = k;
        else if (k.on) {                        /* damaged file: keep the fan safe */
            c.on = 1;
            say(1, L"A saved fan curve was damaged and was reset");
        }
        act[i] = c;
    }
    memcpy(dft, act, sizeof dft);
}
static int curves_save(void)
{
    int ok = 1;
    for (int i = 0; i < 4; i++) {
        const curve *c = &act[i];
        wchar_t sec[24], v[128];
        swprintf(sec, 24, demo ? L"demo fan %d" : L"fan %d", i + 1);
        points_out(v, c);
        ok &= WritePrivateProfileStringW(sec, L"points", v, ini);
        swprintf(v, 128, L"%d", c->source); ok &= WritePrivateProfileStringW(sec, L"sensor", v, ini);
        swprintf(v, 128, L"%d", c->drop);   ok &= WritePrivateProfileStringW(sec, L"drop", v, ini);
        ok &= WritePrivateProfileStringW(sec, L"curve", c->on && !tryit[i] ? L"1" : L"0", ini);
    }
    return ok;
}
static void curves_run(DWORD now)               /* called five times a second */
{
    int want[4], go_now = 0;
    for (int i = 0; i < 4; i++) {
        int was = cs[i].running;
        want[i] = cur[i];
        if (!act[i].on) { cs[i].running = 0; continue; }
        if (tryit[i] && curve_reading(&act[i], temps) != NONE) tryit[i] = 0, touched = now;   /* sensor plugged in */
        want[i] = curve_step(&act[i], &cs[i], reading(i, &act[i]), now);
        if (was && !cs[i].running) {
            wchar_t m[120];
            swprintf(m, 120, L"Fan %d lost its sensor, going to 100 %%", i + 1);
            say(1, m);
        }
        /* ignore 1 % steps, except to reach the ends */
        if (abs(want[i] - cur[i]) >= 2 || (want[i] != cur[i] && (want[i] == 0 || want[i] == 100))) go_now = 1;
    }
    if (!go_now || st.dirty || applying || now - auto_at < 1000 || (int)(now - auto_wait) < 0) return;
    auto_at = now;
    EnterCriticalSection(&usb_lock);
    for (int i = 0; i < 4; i++) if (act[i].on && want[i] != cur[i]) {
        char b[24];
        sprintf(b, "FAN %d %d", i + 1, want[i]);
        command(b);
    }
    LeaveCriticalSection(&usb_lock);
}
static void pick_source(void)
{
    HMENU m = CreatePopupMenu();
    RECT r = item(SOURCE);
    POINT p = { r.left, r.bottom };
    int k;
    for (int i = 0; i < CURVE_SOURCES; i++) {
        curve c = { .source = i };
        wchar_t s[64], v[24];
        temp_str(v, live ? curve_reading(&c, temps) : NONE);
        swprintf(s, 64, L"%ls\t%ls", source_name(i), v);
        AppendMenuW(m, MF_STRING | (i == dft[fan_sel].source ? MF_CHECKED : 0), (UINT_PTR)i + 1, s);
    }
    ClientToScreen(win, &p);
    k = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, win, NULL);
    DestroyMenu(m);
    if (k) curve_source(&dft[fan_sel], k - 1);
}
static void fans_send(DWORD now)                /* after the last slider move */
{
    if (drag >= 0 || pt_drag || t_drag || now - touched < 250) return;
    if (bent()) {
        for (int i = 0; i < 4; i++) if (memcmp(&act[i], &dft[i], sizeof *act)) memset(&cs[i], 0, sizeof *cs);
        if (!act[fan_sel].on && !dft[fan_sel].on && !*msg)
            say(0, live && curve_reading(&dft[fan_sel], temps) == NONE ? L"Curve saved. Press Test curve to try it"
                : L"Curve saved. Turn it on to use it");
        memcpy(act, dft, sizeof act);
        auto_wait = now;
    }
    if (touched) {
        touched = 0;
        if (!curves_save()) say(1, L"Fan curves could not be saved here");
    }
    EnterCriticalSection(&usb_lock);
    for (int i = 0; i < 4; i++) if (fan_new[i]) {
        char b[24];
        sprintf(b, "FAN %d %d", i + 1, ed[i]);
        if (command(b)) { fan_busy = 1; st.dirty = 1; }
        fan_new[i] = 0;
    }
    LeaveCriticalSection(&usb_lock);
}
static void xoc_clear(void);
static void reset_all(void)
{
    static const char *line[] = { "FAN ALL 75", "HEAT ALL 0", "LIMIT -10 0 20", "LIGHT 100", "CONTRAST 100" };
    int ok = 1;
    if (!can_edit()) return;
    if (MessageBoxW(win, L"Put everything back to the defaults?\n\n"
            L"Fans 75 %, heaters 0 %\nLimits -10 / 0 / 20 \x00B0" L"C\nLCD backlight and contrast 100 %\n"
            L"All fan curves off and back to Balanced, XOC off", L"Reset", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    for (int i = 0; i < 4; i++) {
        curve c = { .source = 1, .drop = 3 };
        curve_preset(&c, 1);
        act[i] = dft[i] = c;
        fan_new[i] = tryit[i] = 0;
    }
    memset(cs, 0, sizeof cs);
    curves_save();
    EnterCriticalSection(&usb_lock);
    for (int i = 0; ok && i < 5; i++) ok = command(line[i]);
    LeaveCriticalSection(&usb_lock);
    if (ok) { applying = 1; *msg = 0; xoc_clear(); }
}
static void fonts(void);
static void skin(void)
{
    COLORREF bar = 0xFFFFFFFF;                  /* default title bar */
    if (xoc) {
        BG = RGB(9,10,12); CARD = RGB(20,21,25); LINE = RGB(62,60,62); TEXT = RGB(248,244,238);
        DIM = RGB(166,160,156); BLUE = RGB(255,98,20); AMBER = RGB(255,222,60);
        RED = RGB(255,92,110); GREEN = RGB(90,226,255);
        bar = RGB(0,0,0);
    } else {
        BG = RGB(18,22,29); CARD = RGB(29,35,45); LINE = RGB(52,61,76); TEXT = RGB(232,237,244);
        DIM = RGB(150,161,178); BLUE = RGB(64,156,255); AMBER = RGB(255,184,77);
        RED = RGB(255,107,107); GREEN = RGB(82,204,137);
    }
    if (b_card) DeleteObject(b_card);
    b_card = CreateSolidBrush(CARD);
    if (!win) return;
    DwmSetWindowAttribute(win, 35 /* title bar colour, Windows 11 */, &bar, sizeof bar);
    fonts();
    RedrawWindow(win, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}
/* The setup from before XOC is kept in the ini file, so it survives a restart. */
static const wchar_t *xoc_sec(void) { return demo ? L"demo xoc" : L"xoc"; }
static int xoc_put(const wchar_t *k, int v)
{
    wchar_t b[16];
    swprintf(b, 16, L"%d", v);
    return WritePrivateProfileStringW(xoc_sec(), k, b, ini);
}
static void xoc_clear(void) { if (xoc) { xoc = 0; xoc_put(L"on", 0); skin(); } }
static void xoc_on(void)
{
    static const wchar_t *lim[3] = { L"startup", L"warning", L"shutdown" };
    int ok = 1;
    wchar_t k[16], v[128];
    if (!can_edit() || MessageBoxW(win, L"XOC turns off the cooler's own protection.\n\n"
            L"\x2022 All fans 100 %, fan graphs at maximum\n"
            L"\x2022 Startup \x2212" L"50 \x00B0" L"C: the PC may not start until the evaporator is that cold\n"
            L"\x2022 Warning 49 and shutdown 50 \x00B0" L"C, the highest the controller takes. "
            L"It will not step in while the evaporator is below that.\n"
            L"\x2022 Heaters stay as they are\n\n"
            L"Watch the temperatures yourself. Press XOC again to put your old settings back.",
            L"XOC", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK || !can_edit()) return;
    for (int i = 0; i < 4; i++) {
        swprintf(k, 16, L"fan%d", i + 1);   ok &= xoc_put(k, cur[i]);
        swprintf(k, 16, L"curve%d", i + 1); ok &= xoc_put(k, act[i].on && !tryit[i]);
        swprintf(k, 16, L"sensor%d", i + 1); ok &= xoc_put(k, act[i].source);
        swprintf(k, 16, L"points%d", i + 1); points_out(v, &act[i]);
        ok &= WritePrivateProfileStringW(xoc_sec(), k, v, ini);
    }
    for (int i = 0; i < 3; i++) ok &= xoc_put(lim[i], cur[LIMIT + i]);
    if (!ok || !xoc_put(L"on", 1)) {
        say(1, L"XOC not started: old settings can't be saved"); return;
    }
    EnterCriticalSection(&usb_lock);
    ok = command("FAN ALL 100") && command("LIMIT -50 49 50");
    LeaveCriticalSection(&usb_lock);
    if (!ok) { xoc_put(L"on", 0); return; }
    for (int i = 0; i < 4; i++) { 
        act[i].on = tryit[i] = fan_new[i] = 0;
        for (int n = 0; n < CURVE_POINTS; n++) act[i].pt[n][1] = 100;   /* the graph at full */
        dft[i] = act[i];
    }
    memset(cs, 0, sizeof cs);
    curves_save();
    xoc = 1; applying = 1; *msg = 0;
    skin();
}
static int xoc_off(void)                        /* back to the setup from before */
{
    int l[3], ok = 1;
    char b[48];
    wchar_t k[16];
    if (!can_edit()) return 0;
    l[0] = (int)GetPrivateProfileIntW(xoc_sec(), L"startup", -10, ini);
    l[1] = (int)GetPrivateProfileIntW(xoc_sec(), L"warning", 0, ini);
    l[2] = (int)GetPrivateProfileIntW(xoc_sec(), L"shutdown", 20, ini);
    if (l[0] < -50 || l[0] >= l[1] || l[1] >= l[2] || l[2] > 50) { l[0] = -10; l[1] = 0; l[2] = 20; }
    EnterCriticalSection(&usb_lock);
    sprintf(b, "LIMIT %d %d %d", l[0], l[1], l[2]);
    ok = command(b);
    for (int i = 0; ok && i < 4; i++) {
        int v;
        swprintf(k, 16, L"fan%d", i + 1);
        v = (int)GetPrivateProfileIntW(xoc_sec(), k, 100, ini);
        sprintf(b, "FAN %d %d", i + 1, v < 0 || v > 100 ? 100 : v);
        ok = command(b);
    }
    LeaveCriticalSection(&usb_lock);
    if (!ok) return 0;
    for (int i = 0; i < 4; i++) {
        curve c = act[i];
        wchar_t v[128];
        swprintf(k, 16, L"curve%d", i + 1);
        c.on = GetPrivateProfileIntW(xoc_sec(), k, 0, ini) == 1;
        swprintf(k, 16, L"sensor%d", i + 1);
        c.source = (int)GetPrivateProfileIntW(xoc_sec(), k, act[i].source, ini);
        swprintf(k, 16, L"points%d", i + 1);
        GetPrivateProfileStringW(xoc_sec(), k, L"", v, 128, ini);
        if (!points_in(v, &c)) { c.source = 1; curve_preset(&c, 1); }
        act[i] = dft[i] = c;
        fan_new[i] = tryit[i] = 0;
    }
    memset(cs, 0, sizeof cs);
    curves_save();
    applying = 1; *msg = 0;
    xoc_clear();
    return 1;
}
static void curve_press(int i)
{
    curve *c = &dft[fan_sel];
    *msg = 0;
    if (i >= PICK && i < MODE) { fan_sel = i - PICK; return; }
    if (i == MODE && !can_edit()) return;
    if (i == MODE) tryit[fan_sel] = !c->on && curve_reading(c, temps) == NONE;
    if (i == MODE) { c->on = !c->on; if (tryit[fan_sel]) test_t = 300; fan_new[fan_sel] = 0; }
    else if (i == SOURCE) pick_source();
    else if (i >= PRESET && i < PLOT) curve_preset(c, i - PRESET);
    else if (i == COPY) {
        curve from = *c;                        /* the curve, on or off, and the speed */
        wchar_t m[80];
        if (!can_edit()) return;
        for (int k = 0; k < 4; k++) {
            dft[k] = from; tryit[k] = tryit[fan_sel];
            fan_new[k] = !from.on;
            ed[k] = ed[fan_sel];
        }
        if (from.on) swprintf(m, 80, L"All fans now use Fan %d's curve", fan_sel + 1);
        else swprintf(m, 80, L"All fans copied from Fan %d: %d %%, curve off", fan_sel + 1, ed[fan_sel]);
        say(0, m);
    }
    touched = GetTickCount();
}
static void grab(int x, int y)                  /* nearest point under the mouse */
{
    const curve *c = &dft[fan_sel];
    int best = S(22) * S(22);
    pt_drag = 0;
    for (int i = 0; i < CURVE_POINTS; i++) {
        int dx = px_t(c, c->pt[i][0] * 10) - x, dy = px_p(c->pt[i][1]) - y;
        if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; pt_sel = i; pt_drag = 1; }
    }
}
static void pull(int x, int y)
{
    curve *c = &dft[fan_sel];
    RECT g = item(PLOT);
    double t = (double)(x - g.left) * (curve_hi(c) - curve_lo(c)) / (g.right - g.left) + curve_lo(c);
    double v = (double)(g.bottom - y) * 100 / (g.bottom - g.top);
    curve_move(c, pt_sel, (int)floor(t + 0.5), (int)floor(v + 0.5));
    touched = GetTickCount();
    *msg = 0;
}
static void warm(int x)                         /* drag the test temperature */
{
    const curve *c = &dft[fan_sel];
    RECT g = item(PLOT);
    int a = curve_lo(c) * 10, b = curve_hi(c) * 10;
    test_t = max(a, min(b, a + MulDiv(x - g.left, b - a, g.right - g.left)));
    *msg = 0;
}
static void curves_stop(void)                   /* nobody will watch the fans */
{
    EnterCriticalSection(&usb_lock);
    for (int i = 0; i < 4; i++) if (act[i].on) {
        char b[24];
        sprintf(b, "FAN %d 100", i + 1);
        command(b);
    }
    LeaveCriticalSection(&usb_lock);
}

static void apply(void)
{
    char b[80];
    int ok = 1;
    if (!can_apply()) return;
    if (temps[0] != NONE && memcmp(ed + LIMIT, cur + LIMIT, 3 * sizeof *ed)
        && (ed[9] * 10 - temps[0] < 50 || ed[10] * 10 - temps[0] < 50)
        && MessageBoxW(win, L"The warning or shutdown limit is within 5 \x00B0" L"C of the evaporator "
            L"temperature, or below it.\n\nSend it anyway?", L"Check the limits",
            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    EnterCriticalSection(&usb_lock);            /* all changes go in one packet */
    for (int i = HEAT; ok && i < LIMIT; i++) if (ed[i] != cur[i]) {
        sprintf(b, "HEAT %d %d", i - HEAT + 1, ed[i]); ok = command(b);
    }
    if (ok && memcmp(ed + LIMIT, cur + LIMIT, 3 * sizeof *ed)) {
        sprintf(b, "LIMIT %d %d %d", ed[8], ed[9], ed[10]); ok = command(b);
    }
    if (ok && ed[LIGHT] != cur[LIGHT]) { sprintf(b, "LIGHT %d", ed[LIGHT]); ok = command(b); }
    if (ok && ed[CONTRAST] != cur[CONTRAST]) { sprintf(b, "CONTRAST %d", ed[CONTRAST]); ok = command(b); }
    LeaveCriticalSection(&usb_lock);
    if (ok) { applying = 1; *msg = 0; }
}

static void send_text(void)
{
    int ok = 1;
    if (!can_edit()) return;
    EnterCriticalSection(&usb_lock);
    for (int k = 0; ok && k < 2; k++) {
        wchar_t t[32]; char b[40];
        GetWindowTextW(edit[k], t, 21);
        for (wchar_t *p = t; *p; p++) if (*p < 32 || *p > 126) {
            say(1, L"The LCD text can only use plain English characters"); ok = 0; break;
        }
        if (ok) { sprintf(b, "TEXT %d %ls", k + 1, t); ok = command(b); }
    }
    LeaveCriticalSection(&usb_lock);
    if (ok) say(0, L"Text sent");               /* it cannot be read back */
}

static void press(int i)
{
    static const char *n[] = { "Apply", "Undo", "Send text", "", "", "Reset", "Pick fan 1", "Pick fan 2", "Pick fan 3",
        "Pick fan 4", "Curve on/off/test", "Sensor menu", "Quiet", "Balanced", "Cool", "Graph", "Copy to all fans", "XOC",
        "YouTube link", "Debug log", "Report", "Show file" };
    _Static_assert(sizeof n / sizeof *n == ITEMS - APPLY, "one name for each button");
    if (i >= APPLY && *n[i - APPLY]) log_line("click", "%s (fan %d)", n[i - APPLY], fan_sel + 1);
    if (i == LOG) { log_toggle(); return; }
    if (i == MAIL || i == SHOW) { if (*saved && !*logfile) { if (i == MAIL) log_report(); else log_show(); } return; }
    if (i == APPLY) apply();
    else if (i == SEND) send_text();
    else if (i == UNDO && can_apply()) { memcpy(ed + HEAT, cur + HEAT, sizeof ed - HEAT * sizeof *ed); *msg = 0; }
    else if (i == RESET) reset_all();
    else if (i == DAM) ShellExecuteW(win, L"open", DAM_URL, NULL, NULL, SW_SHOWNORMAL);
    else if (i == XOC) { if (xoc) xoc_off(); else xoc_on(); }
    else if (i >= PICK) curve_press(i);
}

static void tick(void)
{
    DWORD now = GetTickCount();
    int v[SLIDERS], keep = moved() || drag >= 0;
    EnterCriticalSection(&usb_lock);
    st = usb_chill;
    LeaveCriticalSection(&usb_lock);
    live = st.connected && st.supported && now - st.last_rx <= 3000;
    if (!st.connected || !st.seeded) { have = applying = 0; drag = -1; }
    for (int i = 0; i < 5; i++)
        if (!live || !(st.seen & (i < 3 ? 2 : 4)) || !chill_temp10(st.temp[i], &temps[i])) temps[i] = NONE;
    if (st.seeded) {
        for (int i = 0; i < 4; i++) { v[i] = min(100, st.now.fan[i]); v[HEAT + i] = min(100, st.now.heat[i]); }
        for (int i = 0; i < 3; i++) v[LIMIT + i] = chill_set2c(st.now.limit[i]);
        v[LIGHT] = max(0, min(100, st.now.light / 2));
        v[CONTRAST] = chill_contrast(st.now.contrast);
        if (applying && !st.dirty) {
            applying = fan_busy = 0; keep = 0;
            /* without 12 V the board drops fan and heater settings at once */
            if (st.sync_failed) say(1, memcmp(ed, v, LIMIT * sizeof *ed)
                ? L"Fans/heaters refused. Connect 12 V, then USB"
                : L"The controller did not keep the change");
            else say(0, xoc ? L"XOC confirmed. Have a dam cold run!" : L"Settings confirmed");
        }
        if (fan_busy && !st.dirty) {            /* a slider change has been answered */
            fan_busy = 0;
            if (st.sync_failed) say(1, L"Fans/heaters refused. Connect 12 V, then USB");
            else if (msg_bad) *msg = 0;
        }
        memcpy(cur, v, sizeof cur);
        if (!have || !keep) memcpy(ed + HEAT, cur + HEAT, sizeof ed - HEAT * sizeof *ed);
        for (int i = 0; i < 4; i++) if (is_auto(i) || (!fan_new[i] && !fan_busy && drag != i)) ed[i] = cur[i];
        have = 1;
        if (st.sync_failed && curves_on() && !st.dirty && auto_at && (int)(now - auto_wait) >= 0) {
            auto_wait = now + 10000;            /* refused: try again later */
            say(1, L"Fans/heaters refused. Connect 12 V, then USB");
        }
    }
    if (closing) {
        if (!st.dirty || !live || now - close_at > 12000) {
            closing = 0;
            if (live && st.sync_failed) MessageBoxW(win, L"The controller did not accept the last change. Check the "
                L"fans and limits before you leave it alone.", L"VapoChill LS", MB_OK | MB_ICONWARNING);
            DestroyWindow(win);
            return;
        }
    } else if (live && have) { fans_send(now); curves_run(now); }
    else memset(cs, 0, sizeof cs);
    {
        static DWORD at; static int was = -1;
        int is = live | st.connected << 1 | (st.sync_failed != 0) << 2 | have << 3;
        if (is != was || now - at >= 10000) { log_status(is != was ? "change" : "every 10 s"); was = is; at = now; }
    }
    InvalidateRect(win, NULL, FALSE);
}

static void go(int i)                           /* move the keyboard focus */
{
    focus = (i + ITEMS) % ITEMS;
    i = focus == LINE1 || focus == LINE2;
    SetFocus(i ? edit[focus - LINE1] : win);
    if (i) SendMessageW(edit[focus - LINE1], EM_SETSEL, 0, -1);
    InvalidateRect(win, NULL, FALSE);
}

static void fonts(void)
{
    HFONT *f[4] = { &f_small, &f_text, &f_bold, &f_big };
    static const int px[4] = { 13, 15, 16, 26 }, wt[4] = { 400, 400, 600, 600 };
    for (int i = 0; i < 4; i++) {
        if (*f[i]) DeleteObject(*f[i]);
        *f[i] = CreateFontW(-S(px[i]), 0, 0, 0, xoc && i > 1 ? 700 : wt[i], xoc && i == 3, 0, 0, DEFAULT_CHARSET, 0, 0,
            CLEARTYPE_QUALITY, 0, xoc && i > 1 ? L"Bahnschrift" : L"Segoe UI");
    }
    for (int k = 0; k < 2; k++) {
        RECT r = item(LINE1 + k);
        SendMessageW(edit[k], WM_SETFONT, (WPARAM)f_text, TRUE);
        MoveWindow(edit[k], r.left + S(8), r.top + S(6), r.right - r.left - S(16), S(20), TRUE);
    }
}

static int hit(int x, int y)
{
    POINT p = { x, y };
    for (int i = 0; i < ITEMS; i++) { RECT r = item(i); if (i == PLOT) InflateRect(&r, S(12), S(12)); if (PtInRect(&r, p)) return i; }
    return -1;
}
static void drag_to(int x)
{
    int w = S(TRACK_W);
    set(drag, lo(drag) + (int)floor((double)(x - S(TRACK_X)) * (hi(drag) - lo(drag)) / w + 0.5));
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; RECT r;
        HDC d = BeginPaint(h, &ps), mem = CreateCompatibleDC(d);
        HBITMAP bm; HGDIOBJ old, font;
        GetClientRect(h, &r);
        bm = CreateCompatibleBitmap(d, r.right, r.bottom);
        old = SelectObject(mem, bm); font = GetCurrentObject(mem, OBJ_FONT);
        draw(mem);
        BitBlt(d, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, font); SelectObject(mem, old);
        DeleteObject(bm); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0; }
    case WM_TIMER: tick(); return 0;
    case WM_SETCURSOR: {                        /* a hand over the link */
        POINT q; RECT k = item(DAM);
        GetCursorPos(&q); ScreenToClient(h, &q);
        if (LOWORD(l) != HTCLIENT || (HWND)w != h || !PtInRect(&k, q)) break;
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE; }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, TEXT); SetBkColor((HDC)w, CARD);
        return (LRESULT)b_card;
    case WM_COMMAND:
        if (HIWORD(w) == EN_SETFOCUS) { focus = LINE1 + LOWORD(w) - 1; InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_LBUTTONDOWN: {
        int i = hit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (i < 0) return 0;
        go(i);
        if (i < HEAT) fan_sel = i;
        if (i == PLOT) {
            grab(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (!pt_drag && tryit[fan_sel]) { t_drag = 1; warm(GET_X_LPARAM(l)); }
            if (pt_drag || t_drag) SetCapture(h);
        } else if (i >= SLIDERS) {
            press(i);
            InvalidateRect(h, NULL, FALSE);
        }
        else if (can_edit() && GET_X_LPARAM(l) >= S(TRACK_X - 8) && GET_X_LPARAM(l) <= S(TRACK_X + TRACK_W + 8)) {
            drag = i; SetCapture(h); drag_to(GET_X_LPARAM(l));
        }
        return 0; }
    case WM_MOUSEMOVE:
        if (drag >= 0) { drag_to(GET_X_LPARAM(l)); InvalidateRect(h, NULL, FALSE); }
        if (t_drag) { warm(GET_X_LPARAM(l)); InvalidateRect(h, NULL, FALSE); }
        if (pt_drag) { pull(GET_X_LPARAM(l), GET_Y_LPARAM(l)); InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_LBUTTONUP: if (drag >= 0 || pt_drag || t_drag) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: drag = -1; pt_drag = t_drag = 0; return 0;
    case WM_KEYDOWN: {
        int page = (focus >= LIMIT && focus < LIGHT) ? 5 : 10;
        if (focus < SLIDERS) switch (w) {
            case VK_LEFT:  set(focus, ed[focus] - 1); break;
            case VK_RIGHT: set(focus, ed[focus] + 1); break;
            case VK_NEXT:  set(focus, ed[focus] - page); break;
            case VK_PRIOR: set(focus, ed[focus] + page); break;
            case VK_HOME:  set(focus, lo(focus)); break;
            case VK_END:   set(focus, hi(focus)); break;
        }
        if (focus == PLOT) {                  /* arrows move the point */
            curve *c = &dft[fan_sel];
            int *q = c->pt[pt_sel];
            *msg = 0;
            switch (w) {
            case VK_LEFT:  curve_move(c, pt_sel, q[0] - 1, q[1]); break;
            case VK_RIGHT: curve_move(c, pt_sel, q[0] + 1, q[1]); break;
            case VK_UP:    curve_move(c, pt_sel, q[0], q[1] + 1); break;
            case VK_DOWN:  curve_move(c, pt_sel, q[0], q[1] - 1); break;
            case VK_PRIOR: pt_sel = max(0, pt_sel - 1); break;
            case VK_NEXT:  pt_sel = min(CURVE_POINTS - 1, pt_sel + 1); break;
            }
            touched = GetTickCount();
        } else if (w == VK_UP) go(focus - 1);
        else if (w == VK_DOWN) go(focus + 1);
        if (w == VK_RETURN) press(focus < SLIDERS || focus == PLOT ? APPLY : focus);
        if (w == VK_SPACE) press(focus);
        if (w == VK_ESCAPE) press(UNDO);
        InvalidateRect(h, NULL, FALSE);
        return 0; }
    case WM_DPICHANGED: {
        RECT *r = (RECT *)l;
        dpi = LOWORD(w);
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        fonts();
        return 0; }
    case WM_CLOSE: {
        WINDOWPLACEMENT p = { .length = sizeof p };
        wchar_t b[16];
        if (closing) return 0;
        if (can_apply() && MessageBoxW(h, L"Heater, limit or LCD changes were not applied. Close anyway?",
            L"VapoChill LS", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        GetWindowPlacement(h, &p);
        swprintf(b, 16, L"%ld", p.rcNormalPosition.left); WritePrivateProfileStringW(L"window", L"x", b, ini);
        swprintf(b, 16, L"%ld", p.rcNormalPosition.top);  WritePrivateProfileStringW(L"window", L"y", b, ini);
        if (xoc && live && have) {
            int a = MessageBoxW(h, L"XOC is still on, so the cooler's protection is off.\n\n"
                L"Yes: put your old settings back, then close. Fans on a curve go to 100 %.\n"
                L"No: close and leave XOC running on the controller.", L"XOC", MB_YESNOCANCEL | MB_ICONWARNING);
            if (a == IDCANCEL) return 0;
            if (a == IDYES) {
                if (!xoc_off()) { say(1, L"Old settings not restored, try again"); return 0; }
                curves_stop();
                closing = 1; close_at = GetTickCount(); st.dirty = 1;
                say(0, L"Restoring your settings\x2026");
                return 0;
            }
        }
        if (curves_on() && live && have) {
            if (MessageBoxW(h, L"The fan curves only work while this program is running.\n\nFans on a curve "
                L"will go to 100 % now. To keep the curves working, minimize the window instead.",
                L"VapoChill LS", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return 0;
            curves_stop();
            closing = 1; close_at = GetTickCount(); st.dirty = 1;
            say(0, L"Setting fans to 100 %\x2026");
            return 0;
        }
        DestroyWindow(h);
        return 0; }
    case WM_ENDSESSION:                         /* Windows is shutting down */
        if (w && curves_on() && live && have) { curves_stop(); Sleep(1000); }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show)
{
    WNDCLASSW wc = { .lpfnWndProc = proc, .hInstance = inst, .lpszClassName = L"VapoChillReboot",
        .hCursor = LoadCursorW(NULL, IDC_ARROW), .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r;
    BOOL dark = TRUE;
    MSG m;
    int x, y;
    wchar_t *dot;
    (void)prev;
    demo = wcsstr(args, L"--demo") != NULL;
    GetModuleFileNameW(NULL, ini, MAX_PATH - 4);
    dot = wcsrchr(ini, L'.');
    wcscpy(dot ? dot : ini + wcslen(ini), L".ini");
    x = (int)GetPrivateProfileIntW(L"window", L"x", CW_USEDEFAULT, ini);
    y = (int)GetPrivateProfileIntW(L"window", L"y", CW_USEDEFAULT, ini);
    if (GetPrivateProfileIntW(L"display", L"rpm_per_count", 30, ini) == 24) rpm = 24;
    if (x != CW_USEDEFAULT) {                   /* the monitor may be gone */
        POINT p = { x + 60, y + 10 };
        if (!MonitorFromPoint(p, MONITOR_DEFAULTTONULL)) x = y = CW_USEDEFAULT;
    }
    curves_load();
    xoc = GetPrivateProfileIntW(xoc_sec(), L"on", 0, ini) == 1;
    skin();
    RegisterClassW(&wc);
    win = CreateWindowExW(0, wc.lpszClassName, demo ? L"VapoChill LS 0.2.2 beta (demo)" : L"VapoChill LS 0.2.2 beta",
        style, x, y, 100, 100, NULL, NULL, inst, NULL);
    if (!win) return 1;
    dpi = (int)GetDpiForWindow(win);
    SetRect(&r, 0, 0, S(W), S(H));
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, (UINT)dpi);
    SetWindowPos(win, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
    DwmSetWindowAttribute(win, 20 /* dark title bar */, &dark, sizeof dark);
    for (int k = 0; k < 2; k++) {
        edit[k] = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 10, 10, win, (HMENU)(INT_PTR)(k + 1), inst, NULL);
        SendMessageW(edit[k], EM_SETLIMITTEXT, 20, 0);
    }
    skin();
    SetUnhandledExceptionFilter(crashed);
    if (wcsstr(args, L"--log") || GetPrivateProfileIntW(L"debug", L"log", 0, ini) == 1) log_start();
    usb_start(demo);
    tick();
    SetTimer(win, 1, 200, NULL);
    ShowWindow(win, show);
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) {
            go(focus + (GetKeyState(VK_SHIFT) < 0 ? -1 : 1)); continue;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && m.hwnd != win) { send_text(); continue; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    usb_stop();
    log_line("app", "closed normally");
    log_close();
    return 0;
}

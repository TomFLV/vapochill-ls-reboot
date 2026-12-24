/* USB HID link to the controller through the standard Windows driver.
 * Uses only the report pipe and what Windows already has cached: asking this
 * controller for missing strings or for a report by request can hang it. */
#include "usb.h"
#include <setupapi.h>
#include <hidsdi.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../sim/fake.h"

CRITICAL_SECTION usb_lock;
chill usb_chill;
static HANDLE thread, quit;
static FILE *trace;             /* the debug log, off unless the user turns it on */
static SRWLOCK log_lock = SRWLOCK_INIT;
static long lines;
static char ident[96];          /* what the controller said about itself */
#define RAW_MAX 100000          /* raw reports kept: about 15 MB, 4 hours */
#define IN_LEN  41              /* report ID + 5 records */
#define OUT_LEN 73              /* report ID + 9 records */

/* Every line: local time, a kind, then the text.  Kinds: app, click, send, say,
 * state, usb, and in / out for raw reports. */
static void stamp(const char *kind)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(trace, "%02d:%02d:%02d.%03d %-5s ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, kind);
}
static void note(const char *kind, const u8 *p, int n)
{
    AcquireSRWLockExclusive(&log_lock);
    if (trace && lines <= RAW_MAX) {
        stamp(kind);
        for (int i = 0; i < n; i++) fprintf(trace, "%02x ", p[i]);
        if (++lines > RAW_MAX) fputs("\n(raw data limit reached, only events from here)", trace);
        fputc('\n', trace);
        if (lines % 16 == 0) fflush(trace);
    }
    ReleaseSRWLockExclusive(&log_lock);
}
void log_line(const char *kind, const char *f, ...)
{
    va_list a;
    AcquireSRWLockExclusive(&log_lock);
    if (trace) {
        stamp(kind);
        va_start(a, f); vfprintf(trace, f, a); va_end(a);
        fputc('\n', trace);
        fflush(trace);
    }
    ReleaseSRWLockExclusive(&log_lock);
}
int log_open(const wchar_t *file)
{
    FILE *f;
    if (GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) return 0;   /* never over an older log */
    if (!(f = _wfopen(file, L"w"))) return 0;
    log_close();
    AcquireSRWLockExclusive(&log_lock);
    trace = f; lines = 0;
    ReleaseSRWLockExclusive(&log_lock);
    if (*ident) log_line("usb", "%s", ident);
    return 1;
}
void log_close(void)
{
    AcquireSRWLockExclusive(&log_lock);
    if (trace) fclose(trace);
    trace = NULL;
    ReleaseSRWLockExclusive(&log_lock);
}
void log_crash(unsigned long code, unsigned long long at)
{
    if (!TryAcquireSRWLockExclusive(&log_lock)) return;
    if (trace) { stamp("CRASH"); fprintf(trace, "code %08lx at offset %llx\n", code, at); fflush(trace); }
    ReleaseSRWLockExclusive(&log_lock);
}

static HANDLE find(USHORT *version)
{
    GUID g;
    HDEVINFO set;
    SP_DEVICE_INTERFACE_DATA it = { .cbSize = sizeof it };
    HANDLE found = INVALID_HANDLE_VALUE;
    HidD_GetHidGuid(&g);
    set = SetupDiGetClassDevsW(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return found;
    for (DWORD i = 0; found == INVALID_HANDLE_VALUE
            && SetupDiEnumDeviceInterfaces(set, NULL, &g, i, &it); i++) {
        union { SP_DEVICE_INTERFACE_DETAIL_DATA_W d; BYTE room[2048]; } u;
        HIDD_ATTRIBUTES a = { .Size = sizeof a };
        PHIDP_PREPARSED_DATA pp;
        HIDP_CAPS caps;
        HANDLE h;
        int ok;
        u.d.cbSize = sizeof u.d;
        if (!SetupDiGetDeviceInterfaceDetailW(set, &it, &u.d, sizeof u, NULL, NULL)) continue;
        /* no access rights needed just to identify it */
        h = CreateFileW(u.d.DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        ok = HidD_GetAttributes(h, &a) && a.VendorID == CHILL_VID && a.ProductID == CHILL_PID;
        if (ok && (ok = HidD_GetPreparsedData(h, &pp))) {
            ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS;
            if (ok) {
                char b[96];
                sprintf(b, "controller found: firmware %x, reports in %u out %u", a.VersionNumber,
                    caps.InputReportByteLength, caps.OutputReportByteLength);
                if (strcmp(b, ident)) { strcpy(ident, b); log_line("usb", "%s", b); }
            } else log_line("usb", "controller found, but its report sizes could not be read");
            ok = ok && caps.InputReportByteLength == IN_LEN && caps.OutputReportByteLength == OUT_LEN;
            HidD_FreePreparsedData(pp);
        }
        CloseHandle(h);
        if (!ok) continue;
        *version = a.VersionNumber;
        found = CreateFileW(u.d.DevicePath, GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (found == INVALID_HANDLE_VALUE) log_line("usb", "controller could not be opened, Windows error %lu", GetLastError());
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

static int due(u8 *pkt)         /* is there a packet to send? */
{
    int r;
    EnterCriticalSection(&usb_lock);
    r = chill_poll(&usb_chill, GetTickCount(), pkt);
    LeaveCriticalSection(&usb_lock);
    return r;
}
static void took(const u8 *rec)
{
    EnterCriticalSection(&usb_lock);
    chill_record(&usb_chill, rec, GetTickCount());
    LeaveCriticalSection(&usb_lock);
}
static void link_state(int on, unsigned version)
{
    EnterCriticalSection(&usb_lock);
    if (on) chill_connect(&usb_chill, version, GetTickCount());
    else chill_disconnect(&usb_chill);
    LeaveCriticalSection(&usb_lock);
}

static int finish(HANDLE h, OVERLAPPED *o, DWORD ms, DWORD *n)  /* 0 = failed */
{
    if (WaitForSingleObject(o->hEvent, ms) != WAIT_OBJECT_0) CancelIoEx(h, o);
    return GetOverlappedResult(h, o, n, TRUE);
}

static void talk(HANDLE h)
{
    OVERLAPPED r = { 0 }, w = { 0 };
    static u8 in[IN_LEN], out[OUT_LEN];
    DWORD n;
    int reading = 0;
    r.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    w.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    while (WaitForSingleObject(quit, 0) != WAIT_OBJECT_0) {
        if (!reading) {
            if (!ReadFile(h, in, IN_LEN, NULL, &r) && GetLastError() != ERROR_IO_PENDING) {
                log_line("usb", "read failed, Windows error %lu", GetLastError()); break;
            }
            reading = 1;
        }
        if (WaitForSingleObject(r.hEvent, 50) == WAIT_OBJECT_0) {
            reading = 0;
            if (!GetOverlappedResult(h, &r, &n, FALSE)) {
                log_line("usb", "read ended, Windows error %lu", GetLastError()); break;
            }
            note("in", in, (int)n);
            if (n == IN_LEN) for (int i = 1; i < IN_LEN; i += CHILL_REC) took(in + i);
        }
        if (due(out + 1)) {
            out[0] = 0;
            note("out", out, OUT_LEN);
            if (!WriteFile(h, out, OUT_LEN, NULL, &w) && GetLastError() != ERROR_IO_PENDING) {
                log_line("usb", "write failed, Windows error %lu", GetLastError()); break;
            }
            if (!finish(h, &w, 2000, &n))       /* a lost packet is resent by the core */
                log_line("usb", "packet not taken, Windows error %lu", GetLastError());
            EnterCriticalSection(&usb_lock);
            chill_sent(&usb_chill, GetTickCount());
            LeaveCriticalSection(&usb_lock);
        }
    }
    if (reading) finish(h, &r, 0, &n);
    CloseHandle(r.hEvent); CloseHandle(w.hEvent);
}

static DWORD WINAPI worker(void *demo)
{
    if (demo) {
        fake f; u8 rec[CHILL_REC], pkt[CHILL_OUT];
        fake_init(&f);
        link_state(1, 0x321);
        while (WaitForSingleObject(quit, 32) != WAIT_OBJECT_0) {
            if (due(pkt)) fake_packet(&f, pkt);
            fake_record(&f, rec); took(rec);
        }
        return 0;
    }
    do {
        USHORT v = 0;
        HANDLE h = find(&v);
        if (h == INVALID_HANDLE_VALUE) continue;
        log_line("usb", "connected");
        link_state(1, v);
        talk(h);
        link_state(0, 0);
        log_line("usb", "disconnected");
        CloseHandle(h);
    } while (WaitForSingleObject(quit, 1000) != WAIT_OBJECT_0);
    return 0;
}

void usb_start(int demo)
{
    InitializeCriticalSection(&usb_lock);
    chill_init(&usb_chill);
    quit = CreateEventW(NULL, TRUE, FALSE, NULL);
    thread = CreateThread(NULL, 0, worker, demo ? (void *)1 : NULL, 0, NULL);
}

void usb_stop(void)
{
    SetEvent(quit);
    WaitForSingleObject(thread, 4000);
}

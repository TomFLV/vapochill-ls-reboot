/* chillweb - web page and small HTTP interface for the VapoChill LS.
 *   chillweb [--demo] [--port 8267]
 * GET / page, GET /api/status, GET /api/history, POST /api/command (text
 * commands, one per line, sent to the controller as a single update).
 * There is no login: whoever can reach the port can control the cooler. */
#include <arpa/inet.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "usb.h"

__asm__(".section .rodata\n.global page\n.global page_end\npage: .incbin \"linux/index.html\"\npage_end:\n.previous\n");
extern const char page[], page_end[];

#define NONE (-32768)
#define HIST 600                                /* one sample a second */
static int hist[HIST][5], hist_n, demo;         /* under usb_lock */

static int temperature(int i)                   /* with usb_lock held */
{
    int t;
    chill *c = &usb_chill;
    if (!c->connected || !(c->seen & (i < 3 ? 2 : 4)) || now_ms() - c->last_rx > 3000
        || !chill_temp10(c->temp[i], &t)) return NONE;
    return t;
}

static void *sampler(void *x)
{
    (void)x;
    for (;; sleep(1)) {
        pthread_mutex_lock(&usb_lock);
        if (hist_n == HIST) { memmove(hist, hist + 1, sizeof hist[0] * (HIST - 1)); hist_n--; }
        for (int i = 0; i < 5; i++) hist[hist_n][i] = temperature(i);
        hist_n++;
        pthread_mutex_unlock(&usb_lock);
    }
    return 0;
}

/* ---- replies ---------------------------------------------------------- */
static char body[32768];
static size_t len;
static void add(const char *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = vsnprintf(body + len, sizeof body - len, f, a);
    va_end(a);
    if (n > 0) len = len + (size_t)n < sizeof body ? len + (size_t)n : sizeof body - 1;
}
static void collect(void *ctx, const char *s) { (void)ctx; add("%s", s); }

static void list(const char *name, const u8 *v)
{
    add("\"%s\":[%d,%d,%d,%d],", name, v[0], v[1], v[2], v[3]);
}
static void temps(const int *t)
{
    for (int i = 0; i < 5; i++)
        if (t[i] == NONE) add("%snull", i ? "," : "");
        else add("%s%s%d.%d", i ? "," : "", t[i] < 0 ? "-" : "", abs(t[i]) / 10, abs(t[i]) % 10);
}

static void status(void)
{
    chill *c = &usb_chill;
    int t[5], live;
    pthread_mutex_lock(&usb_lock);
    live = c->connected && c->supported && c->seeded && now_ms() - c->last_rx <= 3000;
    for (int i = 0; i < 5; i++) t[i] = temperature(i);
    add("{\"demo\":%s,\"state\":\"%s\",\"firmware\":", demo ? "true" : "false",
        !c->connected ? "none" : !c->supported ? "unsupported" : live ? "ok" : c->seeded ? "stale" : "wait");
    if (c->connected) add("\"%x.%02x\"", c->fw >> 8, c->fw & 255); else add("null");
    if (c->seeded) {
        add(",\"temps\":["); temps(t); add("],");
        list("tacho", c->tacho); list("fan", c->now.fan); list("heat", c->now.heat);
        add("\"limit\":[%d,%d,%d],\"light\":%d,\"contrast\":%d,\"sync\":\"%s\"",
            chill_set2c(c->now.limit[0]), chill_set2c(c->now.limit[1]), chill_set2c(c->now.limit[2]),
            c->now.light / 2, chill_contrast(c->now.contrast),
            c->sync_failed ? "failed" : c->dirty ? "busy" : "ok");
    }
    add("}");
    pthread_mutex_unlock(&usb_lock);
}

static void history(void)
{
    pthread_mutex_lock(&usb_lock);
    add("[");
    for (int i = 0; i < hist_n; i++) { add("%s[", i ? "," : ""); temps(hist[i]); add("]"); }
    add("]");
    pthread_mutex_unlock(&usb_lock);
}

static int commands(char *s)                    /* 1 = all accepted */
{
    int ok = 1;
    char *save, *l;
    chill before;
    pthread_mutex_lock(&usb_lock);
    before = usb_chill;
    for (l = strtok_r(s, "\r\n", &save); l && ok; l = strtok_r(0, "\r\n", &save)) {
        size_t at = len;
        if (strlen(l) >= CHILL_LINE) add("ERR line too long\r\n");
        else chill_command(&usb_chill, l, now_ms(), collect, 0);
        ok = strncmp(body + at, "ERR", 3) != 0;
    }
    if (!ok) usb_chill = before;                /* all of them or none */
    pthread_mutex_unlock(&usb_lock);
    return ok;
}

/* ---- HTTP ------------------------------------------------------------- */
static void send_all(int s, const char *b, size_t n)
{
    while (n) {
        ssize_t k = send(s, b, n, MSG_NOSIGNAL);
        if (k <= 0) return;
        b += k; n -= (size_t)k;
    }
}
static void answer(int s, const char *code, const char *type, const char *b, size_t n)
{
    char h[512];
    int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
        "style-src 'unsafe-inline'; img-src data:; connect-src 'self'\r\n\r\n", code, type, n);
    send_all(s, h, (size_t)k);
    send_all(s, b, n);
}
static const char *header(const char *req, const char *name, char *out, size_t max)
{
    size_t n = strlen(name), k;
    const char *l;
    for (l = strstr(req, "\r\n"); l; l = strstr(l, "\r\n")) {
        l += 2;
        if (strncasecmp(l, name, n) || l[n] != ':') continue;
        for (l += n + 1; *l == ' '; l++) { }
        k = strcspn(l, "\r\n");
        if (k >= max) return 0;
        memcpy(out, l, k); out[k] = 0;
        return out;
    }
    return 0;
}

/* Other web sites must not reach this through a visitor's browser.  A plain
 * address or localhost cannot be faked by DNS; other names need CHILL_HOSTS. */
static int host_ok(const char *req)
{
    char h[256], *p;
    const char *extra = getenv("CHILL_HOSTS");
    struct in_addr a;
    size_t n;
    if (!header(req, "Host", h, sizeof h) || !*h) return 0;
    if (*h == '[') return 1;                    /* IPv6 address */
    if ((p = strchr(h, ':'))) *p = 0;
    if (!strcasecmp(h, "localhost") || inet_pton(AF_INET, h, &a) == 1) return 1;
    for (n = strlen(h); extra && *extra; extra += strcspn(extra, ", "), extra += strspn(extra, ", "))
        if (strcspn(extra, ", ") == n && !strncasecmp(extra, h, n)) return 1;
    return 0;
}

static void serve(int s)
{
    static char req[8192];
    char v[32], *b = 0;
    size_t n = 0, want = 0;
    time_t give_up = time(0) + 5;
    *req = 0;
#define SAY(code, msg) do { answer(s, code, "text/plain", msg "\n", sizeof msg); return; } while (0)
    for (;;) {                                  /* headers, then body */
        ssize_t k;
        if (!b && (b = strstr(req, "\r\n\r\n"))) {
            b += 4;
            if (header(req, "Content-Length", v, sizeof v)) want = strtoul(v, 0, 10);
            if (want > 2048) SAY("413 Too Large", "too large");
        }
        if (b && n - (size_t)(b - req) >= want) break;
        if (n >= sizeof req - 1 || time(0) > give_up) return;
        k = recv(s, req + n, sizeof req - 1 - n, 0);
        if (k <= 0) return;
        n += (size_t)k; req[n] = 0;
    }
    len = 0; *body = 0;
    if (!host_ok(req)) SAY("403 Forbidden", "unknown host name, see CHILL_HOSTS");
    if (!strncmp(req, "GET / ", 6)) answer(s, "200 OK", "text/html; charset=utf-8", page, (size_t)(page_end - page));
    else if (!strncmp(req, "GET /api/status ", 16)) { status(); answer(s, "200 OK", "application/json", body, len); }
    else if (!strncmp(req, "GET /api/history ", 17)) { history(); answer(s, "200 OK", "application/json", body, len); }
    else if (!strncmp(req, "POST /api/command ", 18)) {
        int ok;
        /* a foreign page cannot add this header without permission */
        if (!header(req, "X-Chill", v, sizeof v)) SAY("403 Forbidden", "X-Chill header missing");
        b[want] = 0;
        ok = commands(b);
        answer(s, ok ? "200 OK" : "400 Bad Request", "text/plain", body, len);
    }
    else SAY("404 Not Found", "not found");
}

int main(int argc, char **argv)
{
    int port = 8267, l, on = 1, off = 0;
    struct sockaddr_in6 a = { .sin6_family = AF_INET6, .sin6_addr = IN6ADDR_ANY_INIT };
    pthread_t t;
    const char *e = getenv("CHILL_DEMO");
    demo = e && !strcmp(e, "1");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else { fprintf(stderr, "chillweb [--demo] [--port 8267]\n"); return 2; }
    }
    signal(SIGTERM, _exit); signal(SIGINT, _exit);  /* also needed as PID 1 */
    signal(SIGPIPE, SIG_IGN);
    a.sin6_port = htons((unsigned short)port);
    l = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (l >= 0) {
        setsockopt(l, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
        setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        if (bind(l, (struct sockaddr *)&a, sizeof a)) { close(l); l = -1; }
    }
    if (l < 0) {                                /* no IPv6 here */
        struct sockaddr_in b = { .sin_family = AF_INET, .sin_port = htons((unsigned short)port) };
        l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        if (bind(l, (struct sockaddr *)&b, sizeof b)) { perror("bind"); return 1; }
    }
    if (listen(l, 16)) { perror("listen"); return 1; }
    if (!usb_start(demo) || pthread_create(&t, 0, sampler, 0)) { fprintf(stderr, "cannot start\n"); return 1; }
    printf("chillweb on port %d%s\n", port, demo ? ", simulated controller" : "");
    fflush(stdout);
    for (;;) {
        struct timeval to = { 2, 0 };
        int s = accept(l, 0, 0);
        if (s < 0) { usleep(100000); continue; }
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
        serve(s);
        shutdown(s, SHUT_WR);
        close(s);
    }
}

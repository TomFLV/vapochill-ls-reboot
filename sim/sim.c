/* Simulated controller plus the real command interface, on stdin/stdout.
 * Lets the DOS program and the serial protocol be tested without hardware.
 *   chillsim [firmware, hex, default 321]
 * Join it to a serial port or TCP socket with socat. */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../core/chill.h"
#include "fake.h"

static u32 ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (u32)(t.tv_sec * 1000UL + t.tv_nsec / 1000000);
}
static void out(void *ctx, const char *s)
{
    (void)ctx;
    if (write(1, s, strlen(s)) < 0) exit(1);
}

int main(int argc, char **argv)
{
    u8 pkt[CHILL_OUT], rec[CHILL_REC];
    fake f;
    int i;
    u32 next = ms();
    chill c;
    fake_init(&f);
    chill_init(&c);
    chill_connect(&c, argc > 1 ? (unsigned)strtoul(argv[1], 0, 16) : 0x321, ms());
    for (;;) {
        struct pollfd p; p.fd = 0; p.events = POLLIN;
        if (poll(&p, 1, 5) > 0) {
            char b[64]; int n = (int)read(0, b, sizeof b);
            if (n <= 0) return 0;
            for (i = 0; i < n; i++) chill_char(&c, b[i], ms(), out, 0);
        }
        if (chill_poll(&c, ms(), pkt)) { fake_packet(&f, pkt); chill_sent(&c, ms()); }
        if ((long)(ms() - next) >= 0) {          /* one record every 32 ms */
            next += 32;
            fake_record(&f, rec);
            chill_record(&c, rec, ms());
        }
    }
}

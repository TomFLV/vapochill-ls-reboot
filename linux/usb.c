/* USB link through the kernel's usbfs, no libraries.  Finds the controller in
 * sysfs, so nothing is asked of the device itself: requests for missing
 * strings or for a report over the control pipe can hang it. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "usb.h"
#include "../sim/fake.h"

pthread_mutex_t usb_lock = PTHREAD_MUTEX_INITIALIZER;
chill usb_chill;
#define EP_IN  0x81
#define EP_OUT 0x02
#define SYS "/sys/bus/usb/devices"

u32 now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u32)(t.tv_sec * 1000UL + t.tv_nsec / 1000000);
}

static int attr(const char *dev, const char *what, const char *fmt)
{
    char p[512];
    unsigned v;
    int ok;
    FILE *f;
    snprintf(p, sizeof p, SYS "/%s/%s", dev, what);
    if (!(f = fopen(p, "r"))) return -1;
    ok = fscanf(f, fmt, &v) == 1;
    fclose(f);
    return ok ? (int)v : -1;
}

static void complain(const char *what)          /* once per kind of trouble */
{
    static char last[160];
    char m[160];
    snprintf(m, sizeof m, "%s: %s", what, strerror(errno));
    if (strcmp(m, last)) { strcpy(last, m); fprintf(stderr, "%s\n", m); }
}

static int find(int *version)                   /* open usbfs file, or -1 */
{
    DIR *d = opendir(SYS);
    struct dirent *e;
    int fd = -1;
    if (!d) return -1;
    while (fd < 0 && (e = readdir(d))) {
        char p[64];
        struct usbdevfs_disconnect_claim dc = { .interface = 0 };
        if (e->d_name[0] == '.' || strchr(e->d_name, ':')) continue;
        if (attr(e->d_name, "idVendor", "%x") != CHILL_VID
            || attr(e->d_name, "idProduct", "%x") != CHILL_PID) continue;
        *version = attr(e->d_name, "bcdDevice", "%x");
        if (*version < 0) continue;
        snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d",
            attr(e->d_name, "busnum", "%u"), attr(e->d_name, "devnum", "%u"));
        if ((fd = open(p, O_RDWR | O_CLOEXEC)) < 0) { complain("cannot open the controller"); continue; }
        /* take it from the kernel's HID driver, if that has it */
        if (ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &dc) < 0) {
            complain("cannot claim the controller");
            close(fd); fd = -1;
        }
    }
    closedir(d);
    return fd;
}

static int xfer(int fd, unsigned ep, u8 *b, unsigned n, unsigned ms)
{
    struct usbdevfs_bulktransfer t = { .ep = ep, .len = n, .timeout = ms, .data = b };
    return ioctl(fd, USBDEVFS_BULK, &t);        /* does interrupt endpoints too */
}

static int due(u8 *pkt)
{
    int r;
    pthread_mutex_lock(&usb_lock);
    r = chill_poll(&usb_chill, now_ms(), pkt);
    pthread_mutex_unlock(&usb_lock);
    return r;
}
static void sent(void)
{
    pthread_mutex_lock(&usb_lock);
    chill_sent(&usb_chill, now_ms());
    pthread_mutex_unlock(&usb_lock);
}
static void took(const u8 *rec)
{
    pthread_mutex_lock(&usb_lock);
    chill_record(&usb_chill, rec, now_ms());
    pthread_mutex_unlock(&usb_lock);
}
static void link_state(int on, unsigned version)
{
    pthread_mutex_lock(&usb_lock);
    if (on) chill_connect(&usb_chill, version, now_ms());
    else chill_disconnect(&usb_chill);
    pthread_mutex_unlock(&usb_lock);
    if (on) printf("controller connected, firmware %x.%02x\n", version >> 8, version & 255);
    else printf("controller disconnected\n");
    fflush(stdout);
}

static void *worker(void *demo)
{
    u8 rec[CHILL_REC], pkt[CHILL_OUT];
    if (demo) {
        fake f;
        struct timespec t = { 0, 32000000 };
        fake_init(&f);
        link_state(1, 0x321);
        for (;; nanosleep(&t, 0)) {
            if (due(pkt)) { fake_packet(&f, pkt); sent(); }
            fake_record(&f, rec); took(rec);
        }
    }
    for (;; sleep(1)) {
        int version, errors = 0, fd = find(&version);
        if (fd < 0) continue;
        link_state(1, (unsigned)version);
        while (errors < 5) {
            int n = xfer(fd, EP_IN, rec, CHILL_REC, 1000);
            if (n == CHILL_REC) { took(rec); errors = 0; }
            else if (n < 0 && (errno == ENODEV || errno == ESHUTDOWN)) break;
            else if (n < 0 && errno != ETIMEDOUT) errors++;
            if (due(pkt)) {                     /* the core resends lost ones */
                if (xfer(fd, EP_OUT, pkt, CHILL_OUT, 4000) < 0) complain("sending failed");
                sent();
            }
        }
        link_state(0, 0);
        close(fd);
    }
    return 0;
}

int usb_start(int demo)
{
    static int yes = 1;
    pthread_t t;
    chill_init(&usb_chill);
    return pthread_create(&t, 0, worker, demo ? &yes : 0) == 0;
}

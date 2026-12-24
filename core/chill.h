/* chill.h - VapoChill ChillControl protocol (firmware below 4.00) and the
 * text command interface used over the serial port.  Plain C89, no OS calls. */
#ifndef CHILL_H
#define CHILL_H

#define CHILL_VID 0x1267
#define CHILL_PID 0xB101        /* VapoChill LS */
#define CHILL_REC 8             /* one record = one USB packet */
#define CHILL_OUT 72            /* nine records, without the report ID byte */
#define CHILL_LINE 80           /* longest command line, with the final 0 */

typedef unsigned char u8;
typedef unsigned long u32;      /* at least 32 bits; times are milliseconds */

typedef struct {
    u8 fan[4];                  /* 0..100 % */
    u8 light, contrast;         /* raw: light*2, see chill_contrast */
    u8 heat[4];                 /* 0..100 % */
    u8 limit[3];                /* raw set points: startup, warning, shutdown */
} chill_set;

typedef struct {
    int connected;              /* a controller is attached */
    int supported;              /* its firmware uses the protocol we know */
    unsigned fw;                /* bcdDevice, 0x0321 = 3.21 */
    u8 seen;                    /* bit n = record tag n received */
    u8 fresh;                   /* same, since the last packet was sent */
    u32 last_rx;
    u8 temp[5][2];
    u8 tacho[4];
    chill_set now;              /* what the controller reports */
    chill_set want;             /* what we ask for */
    int seeded;                 /* want was filled from the controller */
    int dirty, tries;           /* a change still has to be sent / confirmed */
    int sync_failed;            /* controller did not accept the last change */
    u32 last_tx;
    int ok;                     /* reports match `want` since ok_since */
    u32 ok_since;
    char text[2][20];
    u32 last_cmd;               /* fail-safe: last valid command */
    unsigned fs_secs;           /* 0 = off */
    u8 fs_pct;
    int fs_tripped;
    char line[CHILL_LINE];      /* serial input being collected */
    int len, overflow;
} chill;

typedef void (*chill_print)(void *ctx, const char *s);

void chill_init(chill *c);
void chill_connect(chill *c, unsigned bcd_device, u32 now);
void chill_disconnect(chill *c);
void chill_record(chill *c, const u8 *rec, u32 now);        /* 8 bytes in */
int  chill_poll(chill *c, u32 now, u8 *out);     /* 1 = send out[72] now */
void chill_sent(chill *c, u32 now);      /* call when it has all gone out */
void chill_char(chill *c, char ch, u32 now, chill_print print, void *ctx);
void chill_command(chill *c, const char *line, u32 now, chill_print print, void *ctx);

int  chill_temp10(const u8 *raw, int *tenths);   /* 0 = no sensor */
int  chill_set2c(u8 raw);                        /* set point byte -> C */
u8   chill_c2set(int c);                         /* -50..50 C -> byte */
int  chill_contrast(u8 raw);                     /* byte -> percent */
u8   chill_contrast_raw(int percent);
void chill_packet(const chill *c, u8 *out);
#endif

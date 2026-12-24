/* A made-up controller for tests and demo modes. */
#ifndef FAKE_H
#define FAKE_H
#include "../core/chill.h"
typedef struct { u8 fan[4], heat[4], lim[3], light, contrast; double tacho[4]; int tag; unsigned step; } fake;
void fake_init(fake *f);
void fake_packet(fake *f, const u8 *pkt);       /* 72 bytes from the PC */
void fake_record(fake *f, u8 *rec);             /* next 8 bytes; call every 32 ms */
#endif

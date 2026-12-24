#ifndef USB_H
#define USB_H
#include <windows.h>
#include "../core/chill.h"
/* A worker thread owns the controller.  Hold usb_lock to touch usb_chill. */
extern CRITICAL_SECTION usb_lock;
extern chill usb_chill;
void usb_start(int demo);
void usb_stop(void);
/* The debug log.  Safe from any thread; does nothing while no log is open. */
int log_open(const wchar_t *file);
void log_close(void);
void log_line(const char *kind, const char *format, ...) __attribute__((format(gnu_printf, 2, 3)));
void log_crash(unsigned long code, unsigned long long offset);
#endif

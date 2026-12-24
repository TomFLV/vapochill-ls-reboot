#ifndef USB_H
#define USB_H
#include <pthread.h>
#include "../core/chill.h"
/* A thread owns the controller.  Hold usb_lock to touch usb_chill. */
extern pthread_mutex_t usb_lock;
extern chill usb_chill;
u32 now_ms(void);
int usb_start(int demo);
#endif

#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H
#define CFG_TUSB_RHPORT0_MODE   OPT_MODE_HOST
#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS             OPT_OS_PICO
#endif
#define CFG_TUSB_DEBUG          0
#define CFG_TUH_ENUMERATION_BUFSIZE 256
#define CFG_TUH_DEVICE_MAX      1
#define CFG_TUH_HUB             0
#define CFG_TUH_HID             0       /* our own driver, see usb_chill.c */
#endif

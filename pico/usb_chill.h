#ifndef USB_CHILL_H
#define USB_CHILL_H
#include <stdbool.h>
#include <stdint.h>
/* The controller hangs until power-cycled if it is asked for text strings it
 * does not have or for a report over the control pipe.  Never add either. */
bool usb_chill_send(const uint8_t *data72);     /* false = still busy */
void usb_chill_poll(void);                      /* call from the main loop */
/* called back from tuh_task(): */
void usb_chill_connected(uint16_t bcd_device);
void usb_chill_disconnected(void);
void usb_chill_received(const uint8_t *rec8);
void usb_chill_sent(void);
#endif

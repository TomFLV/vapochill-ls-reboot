/* TinyUSB host driver for the ChillControl: interrupt IN and OUT endpoints,
 * 8-byte packets, one protocol record per packet. */
#include <string.h>
#include "tusb.h"
#include "host/usbh.h"
#include "host/usbh_pvt.h"
#include "../core/chill.h"
#include "usb_chill.h"

/* The device asks for 250 ms between packets.  PCs poll it every 32 ms, which
 * is what it was used with; 250 ms would make one update take over a second. */
#define POLL_MS 32

static struct {
    uint8_t addr, itf, ep_in, ep_out, in_len;
    bool ready, sending, rearm;
    uint8_t sent;                       /* bytes of out[] already sent */
    uint8_t out[CHILL_OUT];
} d;
CFG_TUH_MEM_SECTION CFG_TUH_MEM_ALIGN static uint8_t in_buf[CHILL_REC];
CFG_TUH_MEM_SECTION CFG_TUH_MEM_ALIGN static uint8_t out_buf[CHILL_REC];
CFG_TUH_MEM_SECTION CFG_TUH_MEM_ALIGN static tusb_desc_device_t dev_desc;

static bool start(uint8_t ep, uint8_t *buf)
{
    if (!usbh_edpt_claim(d.addr, ep)) return false;
    if (usbh_edpt_xfer(d.addr, ep, buf, CHILL_REC)) return true;
    usbh_edpt_release(d.addr, ep);
    return false;
}

static bool drv_init(void)   { memset(&d, 0, sizeof d); return true; }
static bool drv_deinit(void) { return true; }

static bool drv_open(uint8_t rhport, uint8_t addr, tusb_desc_interface_t const *itf, uint16_t max_len)
{
    uint16_t vid, pid;
    uint8_t const *p = (uint8_t const *)itf, *end = p + max_len;
    (void)rhport;
    TU_VERIFY(!d.addr && itf->bInterfaceClass == TUSB_CLASS_HID);
    TU_VERIFY(tuh_vid_pid_get(addr, &vid, &pid) && vid == CHILL_VID && pid == CHILL_PID);
    memset(&d, 0, sizeof d);
    for (p = tu_desc_next(p); p < end && tu_desc_len(p); p = tu_desc_next(p)) {
        tusb_desc_endpoint_t ep;
        if (tu_desc_type(p) != TUSB_DESC_ENDPOINT) continue;
        memcpy(&ep, p, sizeof ep);
        if (ep.bmAttributes.xfer != TUSB_XFER_INTERRUPT || tu_edpt_packet_size(&ep) != CHILL_REC) continue;
        ep.bInterval = POLL_MS;
        TU_VERIFY(tuh_edpt_open(addr, &ep));
        if (tu_edpt_dir(ep.bEndpointAddress) == TUSB_DIR_IN) d.ep_in = ep.bEndpointAddress;
        else d.ep_out = ep.bEndpointAddress;
    }
    TU_VERIFY(d.ep_in && d.ep_out);
    d.addr = addr;
    d.itf = itf->bInterfaceNumber;
    return true;
}

static void idle_done(tuh_xfer_t *x)    /* a refusal is allowed by the HID spec */
{
    if (x->daddr != d.addr) return;
    d.ready = true;
    usb_chill_connected(tu_le16toh(dev_desc.bcdDevice));
    usbh_driver_set_config_complete(d.addr, d.itf);
    d.rearm = !start(d.ep_in, in_buf);
}

static void desc_done(tuh_xfer_t *x)
{
    static tusb_control_request_t rq;
    if (x->daddr != d.addr) return;
    if (x->result != XFER_RESULT_SUCCESS) dev_desc.bcdDevice = 0xFFFF; /* unknown: no writes */
    rq = (tusb_control_request_t){
        .bmRequestType = 0x21, .bRequest = 0x0A /* SET_IDLE */,
        .wValue = 0, .wIndex = tu_htole16(d.itf), .wLength = 0 };
    tuh_xfer_t next = { .daddr = d.addr, .ep_addr = 0, .setup = &rq,
                        .buffer = NULL, .complete_cb = idle_done, .user_data = 0 };
    if (!tuh_control_xfer(&next)) usbh_driver_set_config_complete(d.addr, d.itf);
}

static bool drv_set_config(uint8_t addr, uint8_t itf)
{
    (void)itf;
    return tuh_descriptor_get_device(addr, &dev_desc, sizeof dev_desc, desc_done, 0);
}

static bool next_out(void)
{
    memcpy(out_buf, d.out + d.sent, CHILL_REC);
    return start(d.ep_out, out_buf);
}

static bool drv_xfer(uint8_t addr, uint8_t ep, xfer_result_t res, uint32_t len)
{
    if (addr != d.addr) return false;
    if (ep == d.ep_in) {
        if (res == XFER_RESULT_SUCCESS && len == CHILL_REC) usb_chill_received(in_buf);
        d.rearm = true;                 /* main loop asks for the next one */
    } else if (ep == d.ep_out) {
        if (res != XFER_RESULT_SUCCESS) { d.sending = false; return true; }
        d.sent += CHILL_REC;            /* a failed update is retried by the core */
        if (d.sent >= CHILL_OUT) { d.sending = false; usb_chill_sent(); }
        else if (!next_out()) d.sending = false;
    }
    return true;
}

static void drv_close(uint8_t addr)
{
    if (addr != d.addr) return;
    memset(&d, 0, sizeof d);
    usb_chill_disconnected();
}

usbh_class_driver_t const *usbh_app_driver_get_cb(uint8_t *count)
{
    static usbh_class_driver_t const drv = {
        .name = "CHILL", .init = drv_init, .deinit = drv_deinit, .open = drv_open,
        .set_config = drv_set_config, .xfer_cb = drv_xfer, .close = drv_close };
    *count = 1;
    return &drv;
}

bool usb_chill_send(const uint8_t *data)
{
    if (!d.ready || d.sending) return false;
    memcpy(d.out, data, CHILL_OUT);
    d.sent = 0;
    d.sending = next_out();
    return d.sending;
}

void usb_chill_poll(void)
{
    if (d.ready && d.rearm && start(d.ep_in, in_buf)) d.rearm = false;
}

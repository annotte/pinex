#include "usb_mouse.h"
#include "input.h"
#include "mouse.h"
#include <vga.h>
#include <string.h>

typedef struct {
    usb_device_t *dev;
    bool active;
    u8   toggle;
    u8   fail_count;
} usb_mouse_slot_t;

static usb_mouse_slot_t g_mice[USB_MOUSE_MAX_DEVICES];
static int g_mice_count = 0;

static bool looks_like_hid_mouse(usb_device_t *dev) {
    /* Device-level или Interface-level HID Boot Mouse / touchpad в boot-режиме */
    bool dev_level =
        (dev->class_code == USB_CLASS_HID &&
         dev->protocol   == USB_HID_PROTO_MOUSE);

    bool iface_level =
        (dev->iface.bInterfaceClass    == USB_CLASS_HID &&
         (dev->iface.bInterfaceProtocol == USB_HID_PROTO_MOUSE ||
          /* многие тачпады в boot protocol тоже protocol=2 */
          (dev->iface.bInterfaceSubClass == USB_HID_SUBCLASS_BOOT &&
           dev->iface.bInterfaceProtocol == USB_HID_PROTO_MOUSE)));

    return dev_level || iface_level;
}

int usb_mouse_probe(usb_device_t *dev) {
    if (!dev || !dev->configured) return -1;
    if (!looks_like_hid_mouse(dev)) return -1;
    if (dev->num_endpoints == 0) return -1;
    if (!(dev->ep_in.bEndpointAddress & 0x80)) return -1; /* нужен IN */
    if (g_mice_count >= USB_MOUSE_MAX_DEVICES) return -1;

    /* Boot protocol → фиксированный 3–4 байтный отчёт */
    usb_setup_packet_t sp = USB_MAKE_SETUP(
        USB_DIR_OUT, USB_TYPE_CLASS, USB_RECIP_INTERFACE,
        HID_REQ_SET_PROTOCOL, HID_BOOT_PROTOCOL,
        dev->iface.bInterfaceNumber, 0);
    if (usb_control_transfer(dev, &sp, NULL, 0) < 0)
        return -1;

    /* SET_IDLE 0 = отчёт только при изменении */
    usb_setup_packet_t sp2 = USB_MAKE_SETUP(
        USB_DIR_OUT, USB_TYPE_CLASS, USB_RECIP_INTERFACE,
        HID_REQ_SET_IDLE, 0, dev->iface.bInterfaceNumber, 0);
    usb_control_transfer(dev, &sp2, NULL, 0);

    g_mice[g_mice_count].dev        = dev;
    g_mice[g_mice_count].active     = true;
    g_mice[g_mice_count].toggle     = 0;
    g_mice[g_mice_count].fail_count = 0;
    g_mice_count++;

    vga_putln("[USB HID] Boot mouse / touchpad ready", ATTR_DEFAULT);
    return 0;
}

void usb_mouse_detach(usb_device_t *dev) {
    for (int i = 0; i < g_mice_count; i++) {
        if (g_mice[i].dev == dev)
            g_mice[i].active = false;
    }
}

/* Boot mouse report:
 *  byte0 = buttons (bit0=L,1=R,2=M)
 *  byte1 = dx (signed)
 *  byte2 = dy (signed)
 *  byte3 = wheel (signed, optional)
 */
static void parse_report(u8 *buf, int len) {
    if (len < 3) return;

    int wheel = (len >= 4) ? (int)(signed char)buf[3] : 0;

    input_mouse_report_ex(
        (int)(signed char)buf[1],
        (int)(signed char)buf[2],
        wheel,
        (buf[0] & 0x01 ? 0x01 : 0) |
        (buf[0] & 0x02 ? 0x02 : 0) |
        (buf[0] & 0x04 ? 0x04 : 0),
        INPUT_SRC_USB
    );
}

void usb_mouse_poll_all(void) {
    static u8 buf[8];
    /* прореживаем опрос до ~1/8 таймера (~125 Гц при 1000 Гц):
       мышь быстрее всё равно не шлёт (sampling rate ~100 Гц),
       зато xHCI не долбится doorbell-ом и не is-м в кольцо на каждый тик */
    static u32 s_clock = 0;
    if ((s_clock++ & 7) != 0)
        return;

    for (int i = 0; i < g_mice_count; i++) {
        if (!g_mice[i].active) continue;

        usb_device_t *dev = g_mice[i].dev;
        int len = dev->ep_in.wMaxPacketSize;
        if (len <= 0 || len > (int)sizeof(buf)) len = 4;

        int ep  = dev->ep_in.bEndpointAddress;
        int ret = usb_bulk_transfer(dev, ep, buf, len, g_mice[i].toggle);

        if (ret > 0) {
            parse_report(buf, ret);
            g_mice[i].toggle ^= 1;
            g_mice[i].fail_count = 0;
        } else if (ret < 0) {
            /* timeout/NAK — нормально для idle interrupt EP.
               Не отключаем устройство из‑за этого. */
            g_mice[i].fail_count = 0;
        }
        /* ret == 0 — тоже idle */
    }
}

/* точка входа из timer_tick / mouse.h */
void mouse_poll_usb(void) {
    usb_mouse_poll_all();
}
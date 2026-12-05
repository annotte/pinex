#ifndef USB_MOUSE_H
#define USB_MOUSE_H

#include "usb_hci.h"

#define USB_CLASS_HID          0x03
#define USB_HID_SUBCLASS_BOOT  0x01
#define USB_HID_PROTO_MOUSE    0x02

#define HID_REQ_SET_PROTOCOL   0x0B
#define HID_REQ_SET_IDLE       0x0A
#define HID_BOOT_PROTOCOL      0x00

#define USB_MOUSE_MAX_DEVICES  4

int  usb_mouse_probe(usb_device_t *dev);
void usb_mouse_poll_all(void);
void usb_mouse_detach(usb_device_t *dev);

#endif
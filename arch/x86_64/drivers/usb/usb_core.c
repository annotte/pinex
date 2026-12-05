#include "usb_hci.h"
#include "uhci.h"
#include "ehci.h"
#include "xhci.h"
#include "usb_mouse.h"
#include "../../include/io.h"
#include <mm.h>
#include <vga.h>
#include <string.h>
#include <pci.h>

#ifdef USB_DEBUG
static void u_serial(char c) {
    int t = 100000; while (!(inb(0x3F8 + 5) & 0x20) && t--);
    if (t >= 0) outb(0x3F8, c);
}
#endif
#ifndef USB_DEBUG
#define u_dbg(...) ((void)0)
#define u_dbg_hex(v) ((void)0)
#else
static void u_dbg(const char *s) {
    while (*s) u_serial(*s++);
}
static void u_dbg_hex(u64 v) {
    char buf[19]; buf[0]='0'; buf[1]='x';
    for (int i=15;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[18]=0; u_dbg(buf);
}
#endif

static usb_hci_t g_usb_hci;
static usb_hci_t g_companion_hci;
static bool g_companion_active = false;
static usb_device_t g_usb_devices[8];
static int g_num_usb_devices = 0;

static bool pci_is_usb_controller(const pci_device_t *d) {
    return d->class_code == 0x0C && d->subclass == 0x03;
}

static pci_device_t *pci_find_usb(pci_device_t *list, int n, u8 prog_if) {
    for (int i = 0; i < n; i++) {
        if (pci_is_usb_controller(&list[i]) && list[i].prog_if == prog_if)
            return &list[i];
    }
    return NULL;
}

static pci_device_t *pci_find_uhci_companion(pci_device_t *list, int n, const pci_device_t *ehci) {
    for (int i = 0; i < n; i++) {
        pci_device_t *d = &list[i];
        if (!pci_is_usb_controller(d) || d->prog_if != 0x00)
            continue;
        if (d->bus == ehci->bus && d->dev == ehci->dev)
            return d;
    }
    return NULL;
}

usb_hci_t* usb_get_hci(void) {
    return g_usb_hci.active ? &g_usb_hci : NULL;
}

int usb_device_count(void) { return g_num_usb_devices; }

usb_device_t* usb_get_device(int index) {
    if (index < 0 || index >= g_num_usb_devices) return NULL;
    return &g_usb_devices[index];
}

usb_hci_t* usb_hci_detect(void) {
    static pci_device_t pci_devices[PCI_SCAN_MAX_DEVICES];
    int num_dev = pci_scan(pci_devices, PCI_SCAN_MAX_DEVICES);

    u_dbg("[USB] PCI scan done, devices="); u_dbg_hex(num_dev); u_dbg("\r\n");

    kmemset(&g_usb_hci, 0, sizeof(g_usb_hci));
    kmemset(&g_companion_hci, 0, sizeof(g_companion_hci));
    g_companion_active = false;

    for (int i = 0; i < num_dev; i++) {
        pci_device_t *d = &pci_devices[i];
        if (!pci_is_usb_controller(d)) continue;
        u_dbg("[USB] PCI "); u_dbg_hex(d->bus); u_dbg("."); u_dbg_hex(d->dev);
        u_dbg("."); u_dbg_hex(d->func); u_dbg(" prog_if="); u_dbg_hex(d->prog_if);
        u_dbg("\r\n");
    }

    /* Prefer xHCI when present: the test image and modern machines attach
     * their USB devices to the xHCI root hub.  Selecting an unrelated legacy
     * UHCI controller first made the xHCI-attached flash drive invisible. */
    pci_device_t *xhci_pci = pci_find_usb(pci_devices, num_dev, 0x30);
    if (xhci_pci && xhci_probe(&g_usb_hci, xhci_pci) == 0) {
        g_usb_hci.active = true;
        u_dbg("[USB] xHCI initialized\r\n");
        return &g_usb_hci;
    }

    pci_device_t *ehci_pci = pci_find_usb(pci_devices, num_dev, 0x20);
    if (ehci_pci && ehci_probe(&g_usb_hci, ehci_pci) == 0) {
        g_usb_hci.active = true;
        u_dbg("[USB] EHCI initialized\r\n");
        pci_device_t *uhci_pci = pci_find_uhci_companion(pci_devices, num_dev, ehci_pci);
        if (uhci_pci && uhci_probe(&g_companion_hci, uhci_pci) == 0) {
            g_companion_hci.active = true;
            g_companion_active = true;
            u_dbg("[USB] UHCI companion initialized\r\n");
        }
        return &g_usb_hci;
    }

    pci_device_t *uhci_pci = pci_find_usb(pci_devices, num_dev, 0x00);
    if (uhci_pci && uhci_probe(&g_usb_hci, uhci_pci) == 0) {
        g_usb_hci.active = true;
        u_dbg("[USB] UHCI initialized\r\n");
        return &g_usb_hci;
    }

    u_dbg("[USB] No compatible USB controller found\r\n");
    return NULL;
}

static int usb_get_device_descriptor(usb_device_t *dev, usb_device_descriptor_t *desc) {
    usb_setup_packet_t setup = USB_MAKE_SETUP(
        USB_DIR_IN, USB_TYPE_STANDARD, USB_RECIP_DEVICE,
        USB_REQ_GET_DESCRIPTOR, (USB_DESC_DEVICE << 8), 0,
        sizeof(usb_device_descriptor_t));
    return usb_control_transfer(dev, &setup, desc, sizeof(usb_device_descriptor_t));
}

static int usb_set_address(usb_device_t *dev, u8 addr) {
    usb_setup_packet_t setup = USB_MAKE_SETUP(
        USB_DIR_OUT, USB_TYPE_STANDARD, USB_RECIP_DEVICE,
        USB_REQ_SET_ADDRESS, addr, 0, 0);
    int ret = usb_control_transfer(dev, &setup, NULL, 0);
    if (ret == 0) dev->address = addr;
    return ret;
}

static int usb_get_config_descriptor(usb_device_t *dev, void *buf, int len) {
    usb_setup_packet_t setup = USB_MAKE_SETUP(
        USB_DIR_IN, USB_TYPE_STANDARD, USB_RECIP_DEVICE,
        USB_REQ_GET_DESCRIPTOR, (USB_DESC_CONFIG << 8), 0, len);
    return usb_control_transfer(dev, &setup, buf, len);
}

static int usb_set_configuration(usb_device_t *dev, u8 config) {
    usb_setup_packet_t setup = USB_MAKE_SETUP(
        USB_DIR_OUT, USB_TYPE_STANDARD, USB_RECIP_DEVICE,
        USB_REQ_SET_CONFIGURATION, config, 0, 0);
    return usb_control_transfer(dev, &setup, NULL, 0);
}

int usb_enumerate_device(usb_hci_t *hc, int port) {
    if (!hc || !hc->active) return -1;
    if (g_num_usb_devices >= 8) return -1;
    usb_device_t *dev = &g_usb_devices[g_num_usb_devices];
    kmemset(dev, 0, sizeof(usb_device_t));
    dev->hc = hc;
    dev->port = port;
    dev->address = 0;

    u_dbg("[USB] Getting device descriptor...\r\n");
    usb_device_descriptor_t dd;
    kmemset(&dd, 0, sizeof(dd));
    if (usb_get_device_descriptor(dev, &dd) < 0) {
        u_dbg("[USB] Failed device descriptor\r\n"); return -1;
    }
    u_dbg("[USB] Device descriptor OK max_pkt="); u_dbg_hex(dd.bMaxPacketSize0);
    u_dbg("\r\n");

    dev->max_packet0 = dd.bMaxPacketSize0;
    dev->vendor_id = dd.idVendor;
    dev->product_id = dd.idProduct;
    dev->class_code = dd.bDeviceClass;
    dev->subclass = dd.bDeviceSubClass;
    dev->protocol = dd.bDeviceProtocol;
    dev->num_configs = dd.bNumConfigurations;

    u_dbg("[USB] Setting address...\r\n");
    u8 new_addr = g_num_usb_devices + 1;
    if (usb_set_address(dev, new_addr) < 0) {
        u_dbg("[USB] Set address failed\r\n"); return -1;
    }
    u_dbg("[USB] Address set OK\r\n");
    for (volatile int d=0;d<1000000;d++);

    u_dbg("[USB] Getting full descriptor...\r\n");
    kmemset(&dd, 0, sizeof(dd));
    if (usb_get_device_descriptor(dev, &dd) < 0) {
        u_dbg("[USB] Full descriptor failed\r\n"); return -1;
    }

    u_dbg("[USB] Getting config descriptor...\r\n");
    u8 config_buf[256];
    kmemset(config_buf, 0, 256);
    if (usb_get_config_descriptor(dev, config_buf, 256) < 0) {
        u_dbg("[USB] Config desc failed\r\n"); return -1;
    }

    usb_config_descriptor_t *cfg = (usb_config_descriptor_t*)config_buf;
    int offset = cfg->bLength;
    dev->num_endpoints = 0;

    while (offset < cfg->wTotalLength && offset < 256) {
        u8 desc_len = config_buf[offset];
        u8 desc_type = config_buf[offset + 1];
        if (desc_len == 0) break;
        if (desc_type == USB_DESC_INTERFACE) {
            usb_interface_descriptor_t *iface = (usb_interface_descriptor_t*)&config_buf[offset];
            dev->iface = *iface;
        } else if (desc_type == USB_DESC_ENDPOINT && dev->num_endpoints < 2) {
            usb_endpoint_descriptor_t *ep = (usb_endpoint_descriptor_t*)&config_buf[offset];
            if (ep->bEndpointAddress & 0x80) dev->ep_in = *ep;
            else dev->ep_out = *ep;
            dev->num_endpoints++;
        }
        offset += desc_len;
    }

    u_dbg("[USB] Setting configuration...\r\n");
    if (usb_set_configuration(dev, cfg->bConfigurationValue) < 0) {
        u_dbg("[USB] Set config failed\r\n"); return -1;
    }
    dev->configured = true;
    g_num_usb_devices++;
    u_dbg("[USB] Device configured\r\n");

    usb_mouse_probe(dev);

    return g_num_usb_devices - 1;
}

int usb_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len) {
    if (!dev || !dev->hc || !dev->hc->active) return -1;
    usb_hci_t *hc = dev->hc;
    switch (hc->type) {
        case HCI_UHCI: return uhci_control_transfer(dev, setup, data, len);
        case HCI_EHCI: return ehci_control_transfer(dev, setup, data, len);
        case HCI_XHCI: return xhci_control_transfer(dev, setup, data, len);
        default: return -1;
    }
}

int usb_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle) {
    if (!dev || !dev->hc || !dev->hc->active) return -1;
    usb_hci_t *hc = dev->hc;
    switch (hc->type) {
        case HCI_UHCI: return uhci_bulk_transfer(dev, ep, data, len, toggle);
        case HCI_EHCI: return ehci_bulk_transfer(dev, ep, data, len, toggle);
        case HCI_XHCI: return xhci_bulk_transfer(dev, ep, data, len, toggle);
        default: return -1;
    }
}

int usb_init(void) {
    u_dbg("[USB] Initializing USB...\r\n");

    usb_hci_t *hc = usb_hci_detect();
    if (!hc) {
        u_dbg("[USB] No USB controller found\r\n");
        return -1;
    }

    for (int port = 0; port < hc->num_ports; port++) {
        u_dbg("[USB] Port "); u_dbg_hex(port); u_dbg("\r\n");
        int ok = 0;
        int speed = USB_SPEED_FULL;
        usb_hci_t *enum_hc = hc;

        switch (hc->type) {
            case HCI_UHCI:
                ok = (uhci_reset_port(hc, port) == 0);
                speed = USB_SPEED_FULL;
                break;
            case HCI_EHCI:
                ok = (ehci_reset_port(hc, port) == 0);
                speed = ehci_port_speed(hc, port);
                if (ok && g_companion_active && ehci_port_use_companion(hc, port)) {
                    u_dbg("[USB] Port on companion UHCI\r\n");
                    if (port < g_companion_hci.num_ports)
                        ok = (uhci_reset_port(&g_companion_hci, port) == 0);
                    enum_hc = &g_companion_hci;
                    if (speed == USB_SPEED_HIGH)
                        speed = USB_SPEED_FULL;
                }
                break;
            case HCI_XHCI:
                ok = (xhci_reset_port(hc, port) == 0);
                if (ok) {
                    speed = xhci_port_speed(hc, port);
                    if (speed == 0xFFu) ok = 0;
                }
                break;
            default:
                break;
        }
        if (ok) {
            int idx = usb_enumerate_device(enum_hc, port);
            if (idx >= 0)
                g_usb_devices[idx].speed = speed;
        }
    }

    /* The kernel storage-init sequence calls usb_msd_init() once, after all
     * host-controller enumeration has completed. */
    return 0;
}

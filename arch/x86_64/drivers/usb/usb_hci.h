#ifndef USB_HCI_H
#define USB_HCI_H

#include <types.h>
#include <pci.h>

typedef enum {
    HCI_UNKNOWN = 0,
    HCI_UHCI    = 1,
    HCI_EHCI    = 2,
    HCI_XHCI    = 3,
} hci_type_t;

struct usb_device;
struct usb_setup_packet;

static inline void usb_wmb(void) { __asm__ volatile("mfence" ::: "memory"); }
static inline void usb_rmb(void) { __asm__ volatile("lfence" ::: "memory"); }
static inline void usb_mb(void)  { __asm__ volatile("mfence" ::: "memory"); }

typedef struct hci_ops {
    
    int (*init)(void *hc);
    
    int (*reset_port)(void *hc, int port);
    
    int (*control_transfer)(struct usb_device *dev, struct usb_setup_packet *setup, void *data, int len);
    
    int (*bulk_transfer)(struct usb_device *dev, int ep, void *data, int len, int toggle);
    
    const char *name;
} hci_ops_t;

typedef struct usb_hci {
    hci_type_t type;
    hci_ops_t *ops;
    void *priv;             
    u16 io_base;            
    u64 mmio_base;          
    void *mmio_virt;        
    u8 bus, dev, func;      
    u8 irq;
    int num_ports;          
    bool active;
} usb_hci_t;

typedef struct usb_device_descriptor {
    u8 bLength;
    u8 bDescriptorType;
    u16 bcdUSB;
    u8 bDeviceClass;
    u8 bDeviceSubClass;
    u8 bDeviceProtocol;
    u8 bMaxPacketSize0;
    u16 idVendor;
    u16 idProduct;
    u16 bcdDevice;
    u8 iManufacturer;
    u8 iProduct;
    u8 iSerialNumber;
    u8 bNumConfigurations;
} usb_device_descriptor_t;

typedef struct usb_config_descriptor {
    u8 bLength;
    u8 bDescriptorType;
    u16 wTotalLength;
    u8 bNumInterfaces;
    u8 bConfigurationValue;
    u8 iConfiguration;
    u8 bmAttributes;
    u8 bMaxPower;
} usb_config_descriptor_t;

typedef struct usb_interface_descriptor {
    u8 bLength;
    u8 bDescriptorType;
    u8 bInterfaceNumber;
    u8 bAlternateSetting;
    u8 bNumEndpoints;
    u8 bInterfaceClass;
    u8 bInterfaceSubClass;
    u8 bInterfaceProtocol;
    u8 iInterface;
} usb_interface_descriptor_t;

typedef struct usb_endpoint_descriptor {
    u8 bLength;
    u8 bDescriptorType;
    u8 bEndpointAddress;
    u8 bmAttributes;
    u16 wMaxPacketSize;
    u8 bInterval;
} usb_endpoint_descriptor_t;

typedef struct usb_setup_packet {
    u8 bmRequestType;
    u8 bRequest;
    u16 wValue;
    u16 wIndex;
    u16 wLength;
} usb_setup_packet_t;

typedef struct usb_device {
    usb_hci_t *hc;
    u8 address;
    u8 port;
    u8 speed;       
    u8 max_packet0;
    u8 hci_slot;    
    u16 vendor_id;
    u16 product_id;
    u8 class_code;
    u8 subclass;
    u8 protocol;
    int num_configs;
    usb_interface_descriptor_t iface;
    usb_endpoint_descriptor_t ep_in;
    usb_endpoint_descriptor_t ep_out;
    int num_endpoints;
    bool configured;
    u8 bulk_in_toggle;
    u8 bulk_out_toggle;
} usb_device_t;

#define USB_DIR_OUT       0
#define USB_DIR_IN        (1 << 7)
#define USB_TYPE_STANDARD (0 << 5)
#define USB_TYPE_CLASS    (1 << 5)
#define USB_RECIP_DEVICE  0
#define USB_RECIP_INTERFACE 1
#define USB_RECIP_ENDPOINT 2

#define USB_MAKE_SETUP(dir, type, recip, req, val, idx, len) \
    (usb_setup_packet_t){ .bmRequestType = (dir) | (type) | (recip), \
                          .bRequest = (req), \
                          .wValue = (val), \
                          .wIndex = (idx), \
                          .wLength = (len) }

#define USB_REQ_GET_DESCRIPTOR    0x06
#define USB_REQ_SET_ADDRESS       0x05
#define USB_REQ_SET_CONFIGURATION 0x09
#define USB_REQ_GET_CONFIGURATION 0x08

#define USB_DESC_DEVICE      1
#define USB_DESC_CONFIG      2
#define USB_DESC_STRING      3
#define USB_DESC_INTERFACE   4
#define USB_DESC_ENDPOINT    5

#define USB_CLASS_MASS_STORAGE  0x08

#define USB_SPEED_FULL  0
#define USB_SPEED_LOW   1
#define USB_SPEED_HIGH  2
#define USB_SPEED_SUPER 3

usb_hci_t* usb_hci_detect(void);

usb_hci_t* usb_get_hci(void);
int usb_device_count(void);
usb_device_t* usb_get_device(int index);

int usb_enumerate_device(usb_hci_t *hc, int port);

int usb_init(void);

int uhci_probe(usb_hci_t *hc, pci_device_t *pci);
int ehci_probe(usb_hci_t *hc, pci_device_t *pci);
int xhci_probe(usb_hci_t *hc, pci_device_t *pci);

int usb_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len);
int usb_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle);

#endif

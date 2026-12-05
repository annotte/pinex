#ifndef UHCI_H
#define UHCI_H

#include "usb_hci.h"

#define UHCI_USBCMD       0x00
#define UHCI_USBSTS       0x02
#define UHCI_USBINTR      0x04
#define UHCI_FRNUM        0x06
#define UHCI_FLBASEADD    0x08
#define UHCI_SOFMOD       0x0C
#define UHCI_PORTSC1      0x10
#define UHCI_PORTSC2      0x12

#define UHCI_CMD_RUN       (1 << 0)
#define UHCI_CMD_HCRESET   (1 << 1)
#define UHCI_CMD_GRESET    (1 << 2)
#define UHCI_CMD_EGSM      (1 << 3)
#define UHCI_CMD_FGR       (1 << 4)
#define UHCI_CMD_SWDBG     (1 << 5)
#define UHCI_CMD_CF        (1 << 6)
#define UHCI_CMD_MAXP      0x80

#define UHCI_STS_USBINT    (1 << 0)
#define UHCI_STS_ERROR     (1 << 1)
#define UHCI_STS_RD        (1 << 2)
#define UHCI_STS_HSE       (1 << 3)
#define UHCI_STS_HCPE      (1 << 4)
#define UHCI_STS_HCH       (1 << 5)

#define UHCI_PORTSC_CCS        (1 << 0)
#define UHCI_PORTSC_CSC        (1 << 1)
#define UHCI_PORTSC_PE         (1 << 2)
#define UHCI_PORTSC_EC         (1 << 3)
#define UHCI_PORTSC_OC         (1 << 4)
#define UHCI_PORTSC_LSDA       (1 << 8)
#define UHCI_PORTSC_RESET      (1 << 9)
#define UHCI_PORTSC_LS1        (1 << 10)
#define UHCI_PORTSC_LS0        (1 << 11)

#define USB_PID_OUT     0xE1
#define USB_PID_IN      0x69
#define USB_PID_SETUP   0x2D
#define USB_PID_ACK     0xD2
#define USB_PID_NAK     0x5A
#define USB_PID_STALL   0x1E
#define USB_PID_DATA0   0xC3
#define USB_PID_DATA1   0x4B

#define UHCI_TOKEN_DATA0      (0 << 19)
#define UHCI_TOKEN_DATA1      (1 << 19)
#define UHCI_TOKEN_TOGGLE     (1 << 19)

#define UHCI_TD_ACTIVE        (1 << 23)
#define UHCI_TD_STALLED       (1 << 24)
#define UHCI_TD_BUFERR        (1 << 25)
#define UHCI_TD_BABBLE        (1 << 26)
#define UHCI_TD_NAK           (1 << 27)
#define UHCI_TD_TIMEOUT       (1 << 28)
#define UHCI_TD_SPD           (1 << 29)

#define UHCI_LINK_TERM        (1 << 0)
#define UHCI_LINK_QH          (1 << 1)
#define UHCI_LINK_DEPTH       (1 << 2)

#define UHCI_NUM_FRAMES       1024

#pragma pack(push, 1)
typedef struct {
    u32 link;
    u32 status;
    u32 token;
    u32 buffer;
} uhci_td_t;

typedef struct {
    u32 link;
    u32 element;
} uhci_qh_t;
#pragma pack(pop)

typedef struct {
    u32 *frame_list_phys;
    uhci_qh_t *bulk_qh;
    void *frame_list_virt;
} uhci_priv_t;

int uhci_probe(usb_hci_t *hc, pci_device_t *pci);
int uhci_init(usb_hci_t *hc);
int uhci_reset_port(usb_hci_t *hc, int port);
int uhci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len);
int uhci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle);

int usb_msd_init(void);
int usb_msd_read(u32 lba, u32 count, void *buffer);
int usb_msd_write(u32 lba, u32 count, const void *buffer);
int usb_msd_sync(void);
bool usb_msd_present(void);
u32 usb_msd_sector_count(void);
int usb_msd_register_block(void);
struct ext2_block_dev* usb_msd_get_ext2_bdev(void);

#define SCSI_CMD_TEST_UNIT_READY  0x00
#define SCSI_CMD_REQUEST_SENSE    0x03
#define SCSI_CMD_INQUIRY          0x12
#define SCSI_CMD_READ_CAPACITY10  0x25
#define SCSI_CMD_READ10           0x28
#define SCSI_CMD_WRITE10          0x2A
#define SCSI_CMD_SYNCHRONIZE_CACHE10 0x35

#define US_BOT_CLASS     0x08
#define US_BOT_SUBCLASS  0x06
#define US_BOT_PROTOCOL  0x50

#define CBW_SIGNATURE   0x43425355
#define CSW_SIGNATURE   0x53425355

#pragma pack(push, 1)
typedef struct {
    u32 dCBWSignature;
    u32 dCBWTag;
    u32 dCBWDataTransferLength;
    u8 bmCBWFlags;
    u8 bCBWLUN;
    u8 bCBWCBLength;
    u8 CBWCB[16];
} cbw_t;

typedef struct {
    u32 dCSWSignature;
    u32 dCSWTag;
    u32 dCSWDataResidue;
    u8 bCSWStatus;
} csw_t;

typedef struct {
    u8 opcode;
    u8 flags;
    u8 reserved1;
    u8 reserved2;
    u8 reserved3;
    u8 reserved4;
} scsi_test_unit_ready_t;

typedef struct {
    u8 opcode;
    u8 flags;
    u8 reserved[2];
    u8 allocation_length;
    u8 control;
} scsi_inquiry_cmd_t;

typedef struct {
    u8 peripheral_type;
    u8 removable;
    u8 version;
    u8 response_data_format;
    u8 additional_length;
    u8 reserved[3];
    u8 vendor_id[8];
    u8 product_id[16];
    u8 product_rev[4];
} scsi_inquiry_response_t;

typedef struct {
    u8 opcode;
    u8 flags;
    u8 lba[4];
    u8 reserved;
    u8 padding[2];
    u8 control;
} scsi_read_capacity10_cmd_t;

typedef struct {
    u32 lba;
    u32 block_length;
} scsi_read_capacity10_response_t;

typedef struct {
    u8 opcode;
    u8 flags;
    u8 lba[4];
    u8 reserved;
    u16 transfer_length;
    u8 control;
} scsi_read10_cmd_t;
#pragma pack(pop)

#endif

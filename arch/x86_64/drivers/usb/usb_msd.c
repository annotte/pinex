#include "uhci.h"
#include "scsi_rw10.h"
#include "../../include/io.h"
#include <vga.h>
#include <mm.h>
#include <string.h>

#ifndef USB_DEBUG
#define msd_dbg(...) ((void)0)
#define msd_dbg_hex(v) ((void)0)
#else
static void msd_dbg(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}
static void msd_dbg_hex(u64 v) {
    char buf[19]; buf[0]='0'; buf[1]='x';
    for (int i=15;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[18]=0; msd_dbg(buf);
}
#endif

static usb_device_t *g_msd_dev = NULL;
static u32 g_msd_sectors = 0;
static u32 g_msd_tag = 1;

#define USB_MSD_SUBCLASS_SCSI       0x06u
#define USB_MSD_PROTOCOL_BULK_ONLY  0x50u
#define USB_MSD_MAX_TRANSFER_BLOCKS 8u /* one xHCI DMA page per bulk TD */

bool usb_msd_present(void) {
    return g_msd_dev != NULL;
}

u32 usb_msd_sector_count(void) {
    return g_msd_sectors;
}

static int usb_msd_send_cbw(usb_device_t *dev, cbw_t *cbw) {
    return usb_bulk_transfer(dev, dev->ep_out.bEndpointAddress, cbw, sizeof(cbw_t), dev->bulk_out_toggle);
}

static int usb_msd_recv_csw(usb_device_t *dev, csw_t *csw) {
    return usb_bulk_transfer(dev, dev->ep_in.bEndpointAddress, csw, sizeof(csw_t), dev->bulk_in_toggle);
}

static int usb_msd_scsi_cmd(usb_device_t *dev, u8 *cmd, int cmd_len,
                             void *data, int data_len, int dir_in) {
    cbw_t cbw;
    csw_t csw;
    int ret;

    kmemset(&cbw, 0, sizeof(cbw));
    cbw.dCBWSignature = CBW_SIGNATURE;
    cbw.dCBWTag = (u32)g_msd_tag++;
    cbw.dCBWDataTransferLength = data_len;
    cbw.bmCBWFlags = dir_in ? 0x80 : 0;
    cbw.bCBWLUN = 0;
    cbw.bCBWCBLength = cmd_len;
    kmemcpy(cbw.CBWCB, cmd, cmd_len);

    
    ret = usb_msd_send_cbw(dev, &cbw);
    if (ret != (int)sizeof(cbw_t)) {
        vga_putln("[USB MSD] CBW send failed", ATTR_DEFAULT);
        return -1;
    }

    
    if (data_len > 0 && data) {
        if (dir_in)
            ret = usb_bulk_transfer(dev, dev->ep_in.bEndpointAddress, data, data_len, dev->bulk_in_toggle);
        else
            ret = usb_bulk_transfer(dev, dev->ep_out.bEndpointAddress, data, data_len, dev->bulk_out_toggle);
        if (ret < 0 || ret != data_len) {
            vga_putln("[USB MSD] Data transfer failed", ATTR_DEFAULT);
            return -1;
        }
    }

    
    ret = usb_msd_recv_csw(dev, &csw);
    if (ret != (int)sizeof(csw)) {
        vga_putln("[USB MSD] CSW recv failed", ATTR_DEFAULT);
        return -1;
    }

    if (csw.dCSWSignature != CSW_SIGNATURE) {
        vga_putln("[USB MSD] Invalid CSW signature", ATTR_DEFAULT);
        return -1;
    }

    if (csw.dCSWTag != cbw.dCBWTag || csw.dCSWDataResidue != 0 ||
        csw.bCSWStatus != 0) {
        return -1;
    }

    return 0;
}

static int usb_msd_inquiry(usb_device_t *dev) {
    scsi_inquiry_cmd_t cmd;
    scsi_inquiry_response_t resp;

    kmemset(&cmd, 0, sizeof(cmd));
    cmd.opcode = SCSI_CMD_INQUIRY;
    cmd.allocation_length = sizeof(resp);

    kmemset(&resp, 0, sizeof(resp));
    if (usb_msd_scsi_cmd(dev, (u8*)&cmd, sizeof(cmd), &resp, sizeof(resp), 1) < 0) {
        vga_putln("[USB MSD] INQUIRY failed", ATTR_DEFAULT);
        return -1;
    }

    vga_puts("[USB MSD] Vendor: ", ATTR_DEFAULT);
    for (int i = 0; i < 8; i++) vga_putc(resp.vendor_id[i], ATTR_DEFAULT);
    vga_puts("  Product: ", ATTR_DEFAULT);
    for (int i = 0; i < 16; i++) vga_putc(resp.product_id[i], ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);

    return 0;
}

static int usb_msd_read_capacity(usb_device_t *dev) {
    scsi_read_capacity10_cmd_t cmd;
    scsi_read_capacity10_response_t resp;

    kmemset(&cmd, 0, sizeof(cmd));
    cmd.opcode = SCSI_CMD_READ_CAPACITY10;

    kmemset(&resp, 0, sizeof(resp));
    if (usb_msd_scsi_cmd(dev, (u8*)&cmd, sizeof(cmd), &resp, sizeof(resp), 1) < 0) {
        vga_putln("[USB MSD] READ CAPACITY failed", ATTR_DEFAULT);
        return -1;
    }

    
    u32 lba = (resp.lba << 24) | ((resp.lba >> 8) & 0x0000FF00) |
              ((resp.lba << 8) & 0x00FF0000) | (resp.lba >> 24);
    u32 blklen = (resp.block_length << 24) | ((resp.block_length >> 8) & 0x0000FF00) |
                 ((resp.block_length << 8) & 0x00FF0000) | (resp.block_length >> 24);

    if (blklen != 512u || lba == 0xFFFFFFFFu) {
        vga_putln("[USB MSD] Unsupported logical block size/capacity", ATTR_DEFAULT);
        return -1;
    }
    g_msd_sectors = lba + 1u;
    vga_puts("[USB MSD] Capacity: ", ATTR_DEFAULT);
    vga_put_u64(g_msd_sectors, ATTR_DEFAULT);
    vga_puts(" sectors x ", ATTR_DEFAULT);
    vga_put_u64(blklen, ATTR_DEFAULT);
    vga_putln(" bytes", ATTR_DEFAULT);

    return 0;
}

static int usb_msd_test_ready(usb_device_t *dev) {
    scsi_test_unit_ready_t cmd;
    kmemset(&cmd, 0, sizeof(cmd));
    cmd.opcode = SCSI_CMD_TEST_UNIT_READY;
    return usb_msd_scsi_cmd(dev, (u8*)&cmd, sizeof(cmd), NULL, 0, 0);
}

int usb_msd_init(void) {
    g_msd_dev = NULL;
    g_msd_sectors = 0;
    msd_dbg("[MSD] init\r\n");
    int count = usb_device_count();
    msd_dbg("[MSD] enumerated devices="); msd_dbg_hex((u64)count); msd_dbg("\r\n");
    msd_dbg("[MSD] devices="); msd_dbg_hex(count); msd_dbg("\r\n");
    for (int i = 0; i < count; i++) {
        usb_device_t *dev = usb_get_device(i);
        if (!dev || !dev->configured) continue;

        msd_dbg("[MSD] dev addr="); msd_dbg_hex(dev->address);
        msd_dbg(" class="); msd_dbg_hex(dev->iface.bInterfaceClass);
        msd_dbg("\r\n");

        if (dev->iface.bInterfaceClass != USB_CLASS_MASS_STORAGE ||
            dev->iface.bInterfaceSubClass != USB_MSD_SUBCLASS_SCSI ||
            dev->iface.bInterfaceProtocol != USB_MSD_PROTOCOL_BULK_ONLY ||
            (dev->ep_in.bEndpointAddress & 0x80u) == 0 ||
            (dev->ep_out.bEndpointAddress & 0x80u) != 0 ||
            (dev->ep_in.bmAttributes & 0x03u) != 0x02u ||
            (dev->ep_out.bmAttributes & 0x03u) != 0x02u)
            continue;

        msd_dbg("[MSD] Found SCSI transparent / Bulk-Only device\r\n");
        g_msd_dev = dev;

        msd_dbg("[MSD] Test ready...\r\n");
        bool ready = false;
        for (int retry = 0; retry < 10; retry++) {
            if (usb_msd_test_ready(dev) == 0) { ready = true; break; }
            msd_dbg("[MSD] Not ready\r\n");
            for (volatile int d = 0; d < 1000000; d++);
        }
        if (!ready) {
            msd_dbg("[MSD] Device did not become ready\r\n");
            g_msd_dev = NULL;
            continue;
        }

        msd_dbg("[MSD] Inquiry...\r\n");
        if (usb_msd_inquiry(dev) < 0) {
            msd_dbg("[MSD] Inquiry failed\r\n");
            g_msd_dev = NULL;
            return -1;
        }
        msd_dbg("[MSD] Inquiry OK\r\n");

        msd_dbg("[MSD] Read capacity...\r\n");
        if (usb_msd_read_capacity(dev) < 0) {
            msd_dbg("[MSD] Read capacity failed\r\n");
            g_msd_dev = NULL;
            return -1;
        }
        msd_dbg("[MSD] Capacity OK\r\n");

        msd_dbg("[MSD] Ready\r\n");

        return 0;
    }

    msd_dbg("[MSD] No MSD device found\r\n");
    return -1;
}

#include <block.h>
#include <device_manager.h>

static struct block_device g_usb_block_dev;
static struct block_dev_ops g_usb_block_ops;

static int usb_block_read(void *dev, u64 sector, u32 count, void *buffer) {
    (void)dev;
    if (sector > 0xFFFFFFFFULL || (u64)count > 0x100000000ULL - sector) return -1;
    return usb_msd_read((u32)sector, count, buffer) == (int)count ? 0 : -1;
}

static int usb_block_write(void *dev, u64 sector, u32 count, const void *buffer) {
    (void)dev;
    if (sector > 0xFFFFFFFFULL || (u64)count > 0x100000000ULL - sector) return -1;
    return usb_msd_write((u32)sector, count, buffer) == (int)count ? 0 : -1;
}

static int usb_block_read_timed(void *dev, u64 sector, u32 count, void *buffer, u32 timeout_ms) {
    (void)timeout_ms;
    return usb_block_read(dev, sector, count, buffer);
}

static int usb_block_write_timed(void *dev, u64 sector, u32 count, const void *buffer, u32 timeout_ms) {
    (void)timeout_ms;
    return usb_block_write(dev, sector, count, buffer);
}

static int usb_block_ioctl(void *dev, int cmd, void *arg) {
    (void)dev;
    (void)arg;
    if (cmd == BLOCK_IOCTL_FLUSH) return usb_msd_sync();
    return -1;
}

int usb_msd_register_block(void) {
    if (!g_msd_dev) return -1;

    kmemset(&g_usb_block_dev, 0, sizeof(g_usb_block_dev));
    kstrcpy(g_usb_block_dev.name, "sda");
    g_usb_block_dev.sector_count = (u64)g_msd_sectors;
    g_usb_block_dev.sector_size = 512;
    g_usb_block_dev.private = NULL;

    g_usb_block_ops.read = usb_block_read;
    g_usb_block_ops.write = usb_block_write;
    g_usb_block_ops.ioctl = usb_block_ioctl;
    g_usb_block_ops.read_timed = usb_block_read_timed;
    g_usb_block_ops.write_timed = usb_block_write_timed;
    g_usb_block_dev.ops = &g_usb_block_ops;

    int ret = device_manager_register_block(&g_usb_block_dev);
    if (ret == 0) {
        vga_puts("[USB] Registered block device sda: ", ATTR_DEFAULT);
        vga_put_u64(g_msd_sectors, ATTR_DEFAULT);
        vga_puts(" sectors", ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
    }


    return ret;
}

int usb_msd_read(u32 lba, u32 count, void *buffer) {
    if (!g_msd_dev || !buffer || count == 0 ||
        (u64)lba + count > g_msd_sectors) return -1;

    u8 *buf = (u8*)buffer;
    u32 total = 0;
    while (total < count) {
        u32 chunk = count - total;
        if (chunk > USB_MSD_MAX_TRANSFER_BLOCKS) chunk = USB_MSD_MAX_TRANSFER_BLOCKS;

        scsi_rw10_cdb_t cmd;
        scsi_rw10_init(&cmd, SCSI_CMD_READ10, lba + total, (u16)chunk);
        int data_len = (int)(chunk * 512U);
        if (usb_msd_scsi_cmd(g_msd_dev, (u8*)&cmd, sizeof(cmd),
                             buf + (usize)total * 512U, data_len, 1) < 0)
            return (int)total;
        total += chunk;
    }
    return (int)total;
}

int usb_msd_write(u32 lba, u32 count, const void *buffer) {
    if (!g_msd_dev || !buffer || count == 0 ||
        (u64)lba + count > g_msd_sectors) return -1;

    const u8 *buf = (const u8*)buffer;
    u32 total = 0;
    while (total < count) {
        u32 chunk = count - total;
        if (chunk > USB_MSD_MAX_TRANSFER_BLOCKS) chunk = USB_MSD_MAX_TRANSFER_BLOCKS;

        scsi_rw10_cdb_t cmd;
        scsi_rw10_init(&cmd, SCSI_CMD_WRITE10, lba + total, (u16)chunk);
        int data_len = (int)(chunk * 512U);
        if (usb_msd_scsi_cmd(g_msd_dev, (u8*)&cmd, sizeof(cmd),
                             (void*)(buf + (usize)total * 512U), data_len, 0) < 0)
            return (int)total;
        total += chunk;
    }
    return (int)total;
}

int usb_msd_sync(void) {
    if (!g_msd_dev) return -1;
    u8 cmd[10];
    kmemset(cmd, 0, sizeof(cmd));
    cmd[0] = SCSI_CMD_SYNCHRONIZE_CACHE10;
    return usb_msd_scsi_cmd(g_msd_dev, cmd, sizeof(cmd), NULL, 0, 0);
}

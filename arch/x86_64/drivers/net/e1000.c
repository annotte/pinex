
// Pinex - Intel e1000 / e1000e (8254x, 8257x, I217/I218/I219) driver
// Polling mode (RX drained from the timer tick), MMIO registers.
#include <types.h>
#include <string.h>
#include <mm.h>
#include <paging.h>
#include <pci.h>
#include <timer.h>
#include <vga.h>
#include "e1000.h"

#define E1000_MMIO_VADDR 0xFFFF830000000000ULL
#define E1000_MMIO_PAGES 32      /* BAR0 is 128 KiB on e1000e */

#define E1000_RING_SZ  (E1000_NUM_DESC * 16)

static int  g_ok = 0;
static int  g_e1000e = 0;
static int  g_link = 0;
static u8   g_mac[6];

static volatile u8 *g_regs = NULL;

static u64 g_rx_desc_phys = 0;
static u64 g_tx_desc_phys = 0;
static volatile e1000_rx_desc_t *g_rx_desc = NULL;
static volatile e1000_tx_desc_t *g_tx_desc = NULL;

static u64  g_rx_buf_phys[E1000_NUM_DESC];
static u8  *g_rx_buf[E1000_NUM_DESC];
static u64  g_tx_buf_phys[E1000_NUM_DESC];
static u8  *g_tx_buf[E1000_NUM_DESC];
static bool g_tx_inflight[E1000_NUM_DESC];

static u16 g_rx_cur = 0;

static void (*g_rx_cb)(const u8 *, u16) = NULL;

static u64 g_rx_pkts = 0, g_tx_pkts = 0, g_rx_bytes = 0, g_tx_bytes = 0;

#define REG(off) (*(volatile u32 *)(g_regs + (off)))

static inline u64 irq_save(void) {
    u64 f;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}
static inline void irq_restore(u64 f) {
    __asm__ volatile("push %0; popfq" : : "r"(f) : "memory", "cc");
}

/* ---- Intel Gigabit device id detection (e1000 + e1000e families) ---- */
static int in_range(u16 dev, u16 lo, u16 hi) { return dev >= lo && dev <= hi; }

static int e1000_supported(u16 dev) {
    if (in_range(dev, 0x1000, 0x10E8)) return 1;   /* 82540..82574 (e1000 + early e1000e) */
    if (in_range(dev, 0x1502, 0x153B)) return 1;   /* 82579 / I217 / I218 / I210 / I211 */
    if (in_range(dev, 0x1559, 0x155D)) return 1;   /* I218 */
    if (in_range(dev, 0x1560, 0x15FF)) return 1;   /* I219-LM / I219-V */
    if (in_range(dev, 0x0D4F, 0x0D55)) return 1;   /* I219 (early ids) */
    if (in_range(dev, 0x1F40, 0x1F49)) return 1;   /* I350 */
    if (in_range(dev, 0x294C, 0x2953)) return 1;   /* I350 v2 */
    if (in_range(dev, 0x320C, 0x320F)) return 1;
    if (in_range(dev, 0x324A, 0x325F)) return 1;
    if (in_range(dev, 0x3400, 0x34FF)) return 1;   /* I354 */
    if (in_range(dev, 0x3500, 0x35FF)) return 1;   /* I211 family */
    if (in_range(dev, 0x3610, 0x361F)) return 1;
    if (in_range(dev, 0x37A0, 0x37AF)) return 1;
    if (in_range(dev, 0x38A0, 0x38AF)) return 1;
    if (in_range(dev, 0x39A0, 0x39AF)) return 1;
    if (in_range(dev, 0x3A00, 0x3BFF)) return 1;
    if (in_range(dev, 0x3C00, 0x3FFF)) return 1;
    return 0;
}

static void e1000_log(const char *s) {
    vga_puts("  [E1000] ", ATTR_DEFAULT);
    vga_putln(s, ATTR_DEFAULT);
}

static void e1000_wait_ms(u32 ms) {
    u64 start = timer_ticks();
    u64 end = start + ms;
    while (timer_ticks() < end) {
        __asm__ volatile("pause");
    }
}

static void e1000_read_mac(void) {
    u32 ral = REG(E1000_RAL);
    u32 rah = REG(E1000_RAH);
    g_mac[0] = (u8)(ral & 0xFF);
    g_mac[1] = (u8)((ral >> 8) & 0xFF);
    g_mac[2] = (u8)((ral >> 16) & 0xFF);
    g_mac[3] = (u8)((ral >> 24) & 0xFF);
    g_mac[4] = (u8)(rah & 0xFF);
    g_mac[5] = (u8)((rah >> 8) & 0xFF);
}

static int mac_valid(const u8 *mac) {
    int nonzero = 0;
    for (int i = 0; i < 6; i++) {
        if (mac[i] != 0) nonzero = 1;
        if (mac[i] != 0xFF) return 1;   /* not all-ones */
    }
    return nonzero;
}

void e1000_set_rx_cb(void (*cb)(const u8 *, u16)) {
    g_rx_cb = cb;
}

int e1000_link_up(void) {
    return g_link;
}

const u8 *e1000_mac(void) {
    return g_mac;
}

void e1000_get_stats(u64 *rxp, u64 *txp, u64 *rxb, u64 *txb) {
    *rxp = g_rx_pkts; *txp = g_tx_pkts; *rxb = g_rx_bytes; *txb = g_tx_bytes;
}

static int e1000_alloc_buffers(void) {
    for (int i = 0; i < E1000_NUM_DESC; i++) {
        g_rx_buf_phys[i] = phys_alloc_page();
        if (!g_rx_buf_phys[i]) return -1;
        g_rx_buf[i] = (u8 *)PHYS_TO_VIRT(g_rx_buf_phys[i]);
        kmemset(g_rx_buf[i], 0, PAGE_SIZE);

        g_tx_buf_phys[i] = phys_alloc_page();
        if (!g_tx_buf_phys[i]) return -1;
        g_tx_buf[i] = (u8 *)PHYS_TO_VIRT(g_tx_buf_phys[i]);
        kmemset(g_tx_buf[i], 0, PAGE_SIZE);

        if (g_rx_buf_phys[i] >= 0x100000000ULL || g_tx_buf_phys[i] >= 0x100000000ULL) {
            e1000_log("DMA buffer above 4 GiB (legacy descriptors)");
            return -1;
        }
    }

    g_rx_desc_phys = phys_alloc_page();
    g_tx_desc_phys = phys_alloc_page();
    if (!g_rx_desc_phys || !g_tx_desc_phys) return -1;
    if (g_rx_desc_phys >= 0x100000000ULL || g_tx_desc_phys >= 0x100000000ULL) {
        e1000_log("descriptor ring above 4 GiB");
        return -1;
    }

    g_rx_desc = (volatile e1000_rx_desc_t *)PHYS_TO_VIRT(g_rx_desc_phys);
    g_tx_desc = (volatile e1000_tx_desc_t *)PHYS_TO_VIRT(g_tx_desc_phys);
    kmemset((void *)g_rx_desc, 0, PAGE_SIZE);
    kmemset((void *)g_tx_desc, 0, PAGE_SIZE);
    return 0;
}

static void e1000_setup_rings(void) {
    /* RX ring */
    for (int i = 0; i < E1000_NUM_DESC; i++) {
        g_rx_desc[i].addr = g_rx_buf_phys[i];
        g_rx_desc[i].status = 0;
        g_rx_desc[i].errors = 0;
        g_rx_desc[i].length = 0;
        g_rx_desc[i].checksum = 0;
        g_rx_desc[i].special = 0;
    }
    __asm__ volatile("mfence" ::: "memory");

    REG(E1000_RDBAL) = (u32)(g_rx_desc_phys & 0xFFFFFFFF);
    REG(E1000_RDBAH) = (u32)(g_rx_desc_phys >> 32);
    REG(E1000_RDLEN) = E1000_RING_SZ;
    REG(E1000_RDH) = 0;
    REG(E1000_RDT) = E1000_NUM_DESC - 1;

    /* TX ring */
    for (int i = 0; i < E1000_NUM_DESC; i++) {
        g_tx_desc[i].addr = g_tx_buf_phys[i];
        g_tx_desc[i].cmd = 0;
        g_tx_desc[i].status = 0;
        g_tx_inflight[i] = false;
    }
    __asm__ volatile("mfence" ::: "memory");

    REG(E1000_TDBAL) = (u32)(g_tx_desc_phys & 0xFFFFFFFF);
    REG(E1000_TDBAH) = (u32)(g_tx_desc_phys >> 32);
    REG(E1000_TDLEN) = E1000_RING_SZ;
    REG(E1000_TDH) = 0;
    REG(E1000_TDT) = 0;
}

static void e1000_program_mac(void) {
    u32 ral = (u32)g_mac[0] | ((u32)g_mac[1] << 8) |
              ((u32)g_mac[2] << 16) | ((u32)g_mac[3] << 24);
    u32 rah = (u32)g_mac[4] | ((u32)g_mac[5] << 8) | E1000_RAH_AV;
    REG(E1000_RAL) = ral;
    REG(E1000_RAH) = rah;

    for (int i = 0; i < 128; i++)
        REG(E1000_MTA + i * 4) = 0;
}

static void e1000_enable_rxtx(void) {
    u32 rctl = E1000_RCTL_EN | E1000_RCTL_BAM | E1000_RCTL_SBP |
               E1000_RCTL_UPE | E1000_RCTL_MPE | E1000_RCTL_SECRC;
    REG(E1000_RCTL) = rctl;

    if (g_e1000e)
        REG(E1000_RXDCTL0) = E1000_RXDCTL_QUEUE_ENABLE | 0x00000001; /* PTHRESH=1 */

    u32 tctl = E1000_TCTL_EN | E1000_TCTL_PSP |
               (15u << E1000_TCTL_CT_SHIFT) |
               (64u << E1000_TCTL_COLD_SHIFT);
    REG(E1000_TCTL) = tctl;
    REG(E1000_TIPG) = 0x0060200A;
}

static void e1000_wait_link(void) {
    g_link = (REG(E1000_STATUS) & E1000_STATUS_LU) ? 1 : 0;

    /* Give autoneg up to ~150 ms */
    for (int i = 0; i < 15 && !g_link; i++) {
        e1000_wait_ms(10);
        g_link = (REG(E1000_STATUS) & E1000_STATUS_LU) ? 1 : 0;
    }

    /* Link still down: force it up (bypasses a stuck PHY/ME autoneg). */
    if (!g_link) {
        u32 ctrl = REG(E1000_CTRL);
        ctrl |= E1000_CTRL_SLU | E1000_CTRL_SPD_1000 | E1000_CTRL_FD | E1000_CTRL_ASDE;
        REG(E1000_CTRL) = ctrl;
        e1000_wait_ms(50);
        g_link = (REG(E1000_STATUS) & E1000_STATUS_LU) ? 1 : 0;
    }
}

int e1000_init(void) {
    static pci_device_t devs[PCI_SCAN_MAX_DEVICES];
    int n = pci_scan(devs, PCI_SCAN_MAX_DEVICES);
    pci_device_t *nic = NULL;

    for (int i = 0; i < n; i++) {
        pci_device_t *d = &devs[i];
        if (d->class_code == PCI_CLASS_NETWORK && d->subclass == 0x00 &&
            d->vendor_id == 0x8086 && e1000_supported(d->device_id)) {
            nic = d;
            break;
        }
    }
    if (!nic) {
        return -1;
    }

    g_e1000e = (nic->device_id >= 0x10A4);

    u32 bar = nic->bar[0];
    if (!bar || (bar & 1)) return -1;
    bar &= ~0x0FULL;

    /* Enable bus mastering + MMIO decode */
    u32 cmd = pci_read_config(nic->bus, nic->dev, nic->func, PCI_REG_COMMAND);
    cmd |= 2 | 4;
    pci_write_config(nic->bus, nic->dev, nic->func, PCI_REG_COMMAND, cmd);

    u64 cr3 = paging_get_cr3();
    for (int i = 0; i < E1000_MMIO_PAGES; i++)
        paging_map_page(cr3, E1000_MMIO_VADDR + (u64)i * PAGE_SIZE,
                        bar + (u64)i * PAGE_SIZE, PAGE_PRESENT | PAGE_WRITE);
    g_regs = (volatile u8 *)E1000_MMIO_VADDR;

    e1000_read_mac();
    if (!mac_valid(g_mac)) {
        e1000_log("invalid MAC from RAL0/RAH0");
        return -1;
    }

    if (e1000_alloc_buffers() != 0) {
        e1000_log("buffer allocation failed");
        return -1;
    }

    e1000_setup_rings();
    e1000_program_mac();
    e1000_enable_rxtx();
    e1000_wait_link();

    g_rx_cur = 0;
    g_ok = 1;
    return 0;
}

int e1000_transmit(const void *data, u16 len) {
    if (!g_ok || len == 0 || len > E1000_TX_BUF_SIZE) return -1;

    u64 iflags = irq_save();

    u32 tail = REG(E1000_TDT);
    u32 idx = tail & (E1000_NUM_DESC - 1);

    if (g_tx_inflight[idx]) {
        if (!(g_tx_desc[idx].status & E1000_TXD_STAT_DD)) {
            irq_restore(iflags);
            return -1;   /* ring full */
        }
        g_tx_inflight[idx] = false;
    }

    kmemcpy(g_tx_buf[idx], data, len);

    g_tx_desc[idx].addr = g_tx_buf_phys[idx];
    g_tx_desc[idx].length = len;
    g_tx_desc[idx].cso = 0;
    g_tx_desc[idx].cmd = E1000_TXD_CMD_EOP | E1000_TXD_CMD_IFCS | E1000_TXD_CMD_RS;
    g_tx_desc[idx].status = 0;
    g_tx_desc[idx].css = 0;
    g_tx_desc[idx].special = 0;
    g_tx_inflight[idx] = true;

    __asm__ volatile("mfence" ::: "memory");
    REG(E1000_TDT) = (tail + 1) & (E1000_NUM_DESC - 1);

    g_tx_pkts++;
    g_tx_bytes += len;
    irq_restore(iflags);
    return 0;
}

void e1000_rx_poll(void) {
    if (!g_ok) return;

    u64 iflags = irq_save();

    while (1) {
        volatile e1000_rx_desc_t *d = &g_rx_desc[g_rx_cur];
        if (!(d->status & E1000_RXD_STAT_DD)) break;

        u16 len = d->length;
        if (len > E1000_RX_BUF_SIZE) len = E1000_RX_BUF_SIZE;

        g_rx_pkts++;
        g_rx_bytes += len;

        if (len > 0 && g_rx_cb) {
            g_rx_cb(g_rx_buf[g_rx_cur], len);
        }

        d->status = 0;
        d->errors = 0;
        d->length = 0;
        d->checksum = 0;
        d->special = 0;
        __asm__ volatile("mfence" ::: "memory");
        REG(E1000_RDT) = g_rx_cur;

        g_rx_cur = (g_rx_cur + 1) & (E1000_NUM_DESC - 1);
    }

    irq_restore(iflags);
}

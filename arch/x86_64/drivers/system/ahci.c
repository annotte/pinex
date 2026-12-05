// Pinex - AHCI/SATA driver (polling DMA, 48-bit LBA, multiple ports)
#include <vga.h>
#include <types.h>
#include <io.h>
#include <string.h>
#include <mm.h>
#include <timer.h>
#include "paging.h"
#include "block.h"
#include <device_manager.h>
#include "pci.h"

/* Keep AHCI MMIO separate from xHCI (0xFFFF8200...) and e1000
 * (0xFFFF8300...). Reusing the xHCI virtual window corrupted later MMIO. */
#define AHCI_ABAR_VADDR 0xFFFF840000000000ULL
#define AHCI_ABAR_PAGES 2u /* Global registers + all 32 port registers fit in 0x1100 bytes. */

#define AHCI_CAP  0x00
#define AHCI_GHC  0x04
#define AHCI_IS   0x08
#define AHCI_PI   0x0C

#define P_CLB   0x00
#define P_CLBU  0x04
#define P_FB    0x08
#define P_FBU   0x0C
#define P_IS    0x10
#define P_IE    0x14
#define P_CMD   0x18
#define P_TFD   0x20
#define P_SIG   0x24
#define P_SSTS  0x28
#define P_SCTL  0x2C
#define P_SERR  0x30
#define P_CI    0x38

#define GHC_AE (1u << 31)
#define GHC_IE (1u << 1)
#define GHC_HR (1u << 0)

#define CMD_ST  (1u << 0)
#define CMD_SUD (1u << 1)
#define CMD_POD (1u << 2)
#define CMD_FRE (1u << 4)
#define CMD_CR  (1u << 15)
#define CMD_FR  (1u << 14)

#define TFD_BSY (1u << 7)
#define TFD_DRQ (1u << 3)
#define TFD_ERR (1u << 0)

#define ATA_CMD_IDENTIFY         0xEC
#define ATA_CMD_READ_DMA          0xC8
#define ATA_CMD_WRITE_DMA         0xCA
#define ATA_CMD_READ_DMA_EXT     0x25
#define ATA_CMD_WRITE_DMA_EXT    0x35

#define AHCI_CHUNK_SECTORS 256u
#define AHCI_DMA_BYTES (AHCI_CHUNK_SECTORS * 512u)
#define AHCI_DMA_PAGES (AHCI_DMA_BYTES / 4096u)
#define AHCI_MAX_DRIVES 8

static volatile u8 *g_ahci_base;
static u32 g_ahci_cap;
static int g_ahci_count;

typedef struct ahci_port_ctx {
    int port;
    int active;
    u64 sectors;
    u32 sector_size;
    int lba48;
    u8 flush_cmd;
    u64 clb_phys;
    u64 fb_phys;
    u64 ctb_phys;
    u64 dma_phys;
    void *dma_virt;
    char name[32];
    struct block_device bdev;
    struct block_dev_ops ops;
} ahci_port_ctx_t;

static ahci_port_ctx_t g_ahci_drives[AHCI_MAX_DRIVES];

#define A_REG(off) (*(volatile u32 *)(g_ahci_base + (off)))
#define A_PREG(ctx, off) \
    (*(volatile u32 *)(g_ahci_base + 0x100u + (u32)(ctx)->port * 0x80u + (off)))

typedef struct __attribute__((packed)) {
    u16 flags;
    u16 prdtl;
    u32 prdbc;
    u32 ctba;
    u32 ctbau;
    u32 rsvd[4];
} cmd_header_t;

typedef struct __attribute__((packed)) {
    u8  fis_type;
    u8  flags;
    u8  command;
    u8  features;
    u8  lba0, lba1, lba2;
    u8  device;
    u8  lba3, lba4, lba5;
    u8  features_hi;
    u8  count0, count1;
    u8  icw;
    u8  control;
    u8  rsvd0, rsvd1, rsvd2, rsvd3;
} h2d_fis_t;

typedef struct __attribute__((packed)) {
    u32 dba;
    u32 dbau;
    u32 rsvd;
    u32 dbc;
} prd_t;

typedef struct __attribute__((packed)) {
    u8  cfis[64];
    u8  acmd[16];
    u8  reserved[48];
    prd_t prds[64];
} cmd_table_t;

_Static_assert(sizeof(cmd_table_t) == 0x480,
               "AHCI command table layout must place PRDT at offset 0x80");

static void ahci_delay_ms(u32 ms) {
    u64 end = timer_ticks() + ms;
    u32 guard = 0;
    while (timer_ticks() < end) {
        if (++guard > 200000000UL) break;
    }
}

static void ahci_release_port(ahci_port_ctx_t *ctx) {
    if (!ctx) return;
    if (ctx->clb_phys) phys_free_page(ctx->clb_phys);
    if (ctx->fb_phys) phys_free_page(ctx->fb_phys);
    if (ctx->ctb_phys) phys_free_page(ctx->ctb_phys);
    if (ctx->dma_phys) phys_free_pages(ctx->dma_phys, AHCI_DMA_PAGES);
    ctx->clb_phys = ctx->fb_phys = ctx->ctb_phys = ctx->dma_phys = 0;
    ctx->dma_virt = NULL;
    ctx->active = 0;
}

static int ahci_alloc_port(ahci_port_ctx_t *ctx) {
    ctx->clb_phys = phys_alloc_page();
    ctx->fb_phys = phys_alloc_page();
    ctx->ctb_phys = phys_alloc_page();
    ctx->dma_phys = phys_alloc_pages(AHCI_DMA_PAGES);
    if (!ctx->clb_phys || !ctx->fb_phys || !ctx->ctb_phys || !ctx->dma_phys) {
        ahci_release_port(ctx);
        return -1;
    }
    ctx->dma_virt = PHYS_TO_VIRT(ctx->dma_phys);
    kmemset(ctx->dma_virt, 0, AHCI_DMA_BYTES);
    return 0;
}

static int ahci_port_issue_cmd(ahci_port_ctx_t *ctx, u64 lba, u32 count,
                               u32 bytes, int write, u32 timeout_ms) {
    if (!ctx || !ctx->active || !count || !bytes || bytes > AHCI_DMA_BYTES)
        return -1;

    cmd_header_t *cl = (cmd_header_t *)PHYS_TO_VIRT(ctx->clb_phys);
    cmd_table_t *ct = (cmd_table_t *)PHYS_TO_VIRT(ctx->ctb_phys);
    h2d_fis_t *fis = (h2d_fis_t *)ct->cfis;
    u32 guard = 0;

    kmemset(cl, 0, sizeof(*cl));
    kmemset(ct, 0, sizeof(*ct));

    cl->flags = 0x05u | (write ? (1u << 6) : 0u);
    cl->prdtl = 1;
    cl->ctba = (u32)(ctx->ctb_phys & 0xFFFFFFFFu);
    cl->ctbau = (u32)(ctx->ctb_phys >> 32);

    fis->fis_type = 0x27;
    fis->flags = 0x80;
    if (ctx->lba48) {
        fis->command = write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT;
        fis->device = 0x40;
        fis->lba0 = (u8)(lba >> 0);
        fis->lba1 = (u8)(lba >> 8);
        fis->lba2 = (u8)(lba >> 16);
        fis->lba3 = (u8)(lba >> 24);
        fis->lba4 = (u8)(lba >> 32);
        fis->lba5 = (u8)(lba >> 40);
        fis->count0 = (u8)(count & 0xFFu);
        fis->count1 = (u8)((count >> 8) & 0xFFu);
    } else {
        /* Legacy LBA28 DMA remains useful for older SATA/IDE devices.
         * ATA encodes LBA[27:24] in Device[3:0], not in LBA3. */
        if (lba >= 0x10000000ULL || (u64)count > 0x10000000ULL - lba)
            return -1;
        fis->command = write ? ATA_CMD_WRITE_DMA : ATA_CMD_READ_DMA;
        fis->device = (u8)(0x40u | ((lba >> 24) & 0x0Fu));
        fis->lba0 = (u8)(lba >> 0);
        fis->lba1 = (u8)(lba >> 8);
        fis->lba2 = (u8)(lba >> 16);
        fis->lba3 = 0;
        fis->lba4 = 0;
        fis->lba5 = 0;
        /* A sector count of zero means 256 sectors for DMA commands. */
        fis->count0 = (u8)(count & 0xFFu);
        fis->count1 = 0;
    }

    ct->prds[0].dba = (u32)(ctx->dma_phys & 0xFFFFFFFFu);
    ct->prds[0].dbau = (u32)(ctx->dma_phys >> 32);
    ct->prds[0].dbc = ((bytes - 1u) & 0x3FFFFFu) | (1u << 31);

    __asm__ volatile("mfence" ::: "memory");
    A_PREG(ctx, P_IS) = 0xFFFFFFFFu;
    A_PREG(ctx, P_SERR) = 0xFFFFFFFFu;
    A_PREG(ctx, P_CI) = 1u;

    u64 start_ms = timer_uptime_ms();
    while (A_PREG(ctx, P_CI) & 1u) {
        if (timeout_ms && timer_uptime_ms() - start_ms >= timeout_ms)
            return -1;
        if (++guard >= 50000000UL && !timeout_ms)
            return -1;
    }
    __asm__ volatile("mfence" ::: "memory");
    if ((A_PREG(ctx, P_IS) & (1u << 30)) || (A_PREG(ctx, P_TFD) & TFD_ERR))
        return -2;
    return 0;
}

static int ahci_identify(ahci_port_ctx_t *ctx) {
    cmd_header_t *cl = (cmd_header_t *)PHYS_TO_VIRT(ctx->clb_phys);
    cmd_table_t *ct = (cmd_table_t *)PHYS_TO_VIRT(ctx->ctb_phys);
    h2d_fis_t *fis = (h2d_fis_t *)ct->cfis;
    u16 *id = (u16 *)ctx->dma_virt;
    u32 guard = 0;

    kmemset(cl, 0, sizeof(*cl));
    kmemset(ct, 0, sizeof(*ct));
    kmemset(ctx->dma_virt, 0, 512);

    cl->flags = 0x05;
    cl->prdtl = 1;
    cl->ctba = (u32)(ctx->ctb_phys & 0xFFFFFFFFu);
    cl->ctbau = (u32)(ctx->ctb_phys >> 32);

    fis->fis_type = 0x27;
    fis->flags = 0x80;
    fis->command = ATA_CMD_IDENTIFY;
    fis->device = 0;
    ct->prds[0].dba = (u32)(ctx->dma_phys & 0xFFFFFFFFu);
    ct->prds[0].dbau = (u32)(ctx->dma_phys >> 32);
    ct->prds[0].dbc = 511u | (1u << 31);

    __asm__ volatile("mfence" ::: "memory");
    A_PREG(ctx, P_IS) = 0xFFFFFFFFu;
    A_PREG(ctx, P_SERR) = 0xFFFFFFFFu;
    A_PREG(ctx, P_CI) = 1u;

    u64 start_ms = timer_uptime_ms();
    while (A_PREG(ctx, P_CI) & 1u) {
        if (A_PREG(ctx, P_TFD) & TFD_ERR) break;
        if (timer_uptime_ms() - start_ms >= 2000) return -1;
        if (++guard >= 50000000UL) return -1;
    }
    __asm__ volatile("mfence" ::: "memory");

    u32 is = A_PREG(ctx, P_IS);
    u32 tfd = A_PREG(ctx, P_TFD);
    if ((is & (1u << 30)) || (tfd & TFD_ERR) || cl->prdbc != 512 ||
        id[0] == 0xFFFF || id[0] == 0x0000)
        return -1;

    int command_sets_valid = (id[83] & 0xC000u) == 0x4000u;
    ctx->lba48 = command_sets_valid && (id[83] & (1u << 10)) &&
                 (id[86] & (1u << 10));

    if (command_sets_valid && ctx->lba48 && (id[83] & (1u << 12)))
        ctx->flush_cmd = 0xEA; /* FLUSH CACHE EXT */
    else if (command_sets_valid && (id[82] & (1u << 12)))
        ctx->flush_cmd = 0xE7; /* FLUSH CACHE */
    else
        ctx->flush_cmd = 0;

    if (ctx->lba48) {
        ctx->sectors = (u64)id[100] | ((u64)id[101] << 16) |
                       ((u64)id[102] << 32) | ((u64)id[103] << 48);
    } else {
        ctx->sectors = (u32)id[60] | ((u32)id[61] << 16);
    }
    ctx->sector_size = 512;
    if ((id[106] >> 14) == 3 && (id[106] & (1u << 12))) {
        u32 logical_words = (u32)id[117] | ((u32)id[118] << 16);
        if (logical_words >= 256u) ctx->sector_size = logical_words * 2u;
    }

    /* The current DMA buffer is sized for 256 x 512-byte sectors.  Avoid
     * advertising a 4K-sector disk until the corresponding larger PRDT buffer
     * path is allocated and validated. */
    if (!ctx->sectors || ctx->sector_size != 512u) return -1;

    vga_puts("  [AHCI] port ", ATTR_DEFAULT);
    vga_put_u64((u64)ctx->port, ATTR_DEFAULT);
    vga_puts(ctx->lba48 ? " IDENTIFY ok (LBA48), sectors=" :
                            " IDENTIFY ok (LBA28), sectors=", ATTR_DEFAULT);
    vga_put_u64(ctx->sectors, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    return 0;
}

static int ahci_stop_engine(ahci_port_ctx_t *ctx) {
    u32 guard = 0;
    A_PREG(ctx, P_CMD) &= ~CMD_ST;
    while ((A_PREG(ctx, P_CMD) & CMD_CR) && ++guard < 2000000UL) ;
    if (A_PREG(ctx, P_CMD) & CMD_CR) return -1;

    guard = 0;
    A_PREG(ctx, P_CMD) &= ~CMD_FRE;
    while ((A_PREG(ctx, P_CMD) & CMD_FR) && ++guard < 2000000UL) ;
    if (A_PREG(ctx, P_CMD) & CMD_FR) return -1;
    return 0;
}

static int ahci_port_init(ahci_port_ctx_t *ctx, int port) {
    ctx->port = port;
    u32 ssts = A_PREG(ctx, P_SSTS);
    if ((ssts & 0x0Fu) != 3u) {
        A_PREG(ctx, P_SCTL) = 1u;
        ahci_delay_ms(10);
        A_PREG(ctx, P_SCTL) = 0u;
        ahci_delay_ms(20);
        ssts = A_PREG(ctx, P_SSTS);
        if ((ssts & 0x0Fu) != 3u) return -1;
    }

    if (ahci_stop_engine(ctx) < 0) {
        vga_puts("  [AHCI] port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
        vga_putln(" command engine would not stop", ATTR_WARN);
        return -1;
    }

    A_PREG(ctx, P_CLB) = (u32)(ctx->clb_phys & 0xFFFFFFFFu);
    A_PREG(ctx, P_CLBU) = (u32)(ctx->clb_phys >> 32);
    A_PREG(ctx, P_FB) = (u32)(ctx->fb_phys & 0xFFFFFFFFu);
    A_PREG(ctx, P_FBU) = (u32)(ctx->fb_phys >> 32);
    A_PREG(ctx, P_IE) = 0;
    A_PREG(ctx, P_IS) = 0xFFFFFFFFu;
    A_PREG(ctx, P_SERR) = 0xFFFFFFFFu;

    A_PREG(ctx, P_CMD) |= CMD_POD | CMD_SUD;
    ahci_delay_ms(10);
    A_PREG(ctx, P_CMD) |= CMD_FRE;
    u32 guard = 0;
    while (!(A_PREG(ctx, P_CMD) & CMD_FR) && ++guard < 2000000UL) ;
    if (!(A_PREG(ctx, P_CMD) & CMD_FR)) {
        vga_puts("  [AHCI] port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
        vga_putln(" FIS receive engine did not start", ATTR_WARN);
        return -1;
    }

    A_PREG(ctx, P_CMD) |= CMD_ST;
    guard = 0;
    while (!(A_PREG(ctx, P_CMD) & CMD_CR) && ++guard < 2000000UL) ;
    if (!(A_PREG(ctx, P_CMD) & CMD_CR)) {
        vga_puts("  [AHCI] port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
        vga_putln(" command engine did not start", ATTR_WARN);
        return -1;
    }
    return 0;
}

static int ahci_read_dma(ahci_port_ctx_t *ctx, u64 sector, u32 count, void *buffer) {
    u32 left = count;
    u64 lba = sector;
    u8 *out = (u8 *)buffer;
    while (left) {
        u32 n = left > AHCI_CHUNK_SECTORS ? AHCI_CHUNK_SECTORS : left;
        u32 bytes = n * ctx->sector_size;
        if (ahci_port_issue_cmd(ctx, lba, n, bytes, 0, 2000) != 0) return -1;
        kmemcpy(out, ctx->dma_virt, bytes);
        lba += n;
        left -= n;
        out += bytes;
    }
    return (int)count;
}

static int ahci_write_dma(ahci_port_ctx_t *ctx, u64 sector, u32 count, const void *buffer) {
    u32 left = count;
    u64 lba = sector;
    const u8 *in = (const u8 *)buffer;
    while (left) {
        u32 n = left > AHCI_CHUNK_SECTORS ? AHCI_CHUNK_SECTORS : left;
        u32 bytes = n * ctx->sector_size;
        kmemcpy(ctx->dma_virt, in, bytes);
        if (ahci_port_issue_cmd(ctx, lba, n, bytes, 1, 2000) != 0) return -1;
        lba += n;
        left -= n;
        in += bytes;
    }
    return (int)count;
}

static int ahci_port_flush_cache(ahci_port_ctx_t *ctx, u32 timeout_ms) {
    if (!ctx->flush_cmd) return 0; /* Drive does not advertise a cache flush. */

    cmd_header_t *cl = (cmd_header_t *)PHYS_TO_VIRT(ctx->clb_phys);
    cmd_table_t *ct = (cmd_table_t *)PHYS_TO_VIRT(ctx->ctb_phys);
    h2d_fis_t *fis = (h2d_fis_t *)ct->cfis;
    u64 start = timer_uptime_ms();
    u32 guard = 0;

    while ((A_PREG(ctx, P_CI) & 1u) ||
           (A_PREG(ctx, P_TFD) & (TFD_BSY | TFD_DRQ))) {
        if (timeout_ms && timer_uptime_ms() - start >= timeout_ms) return -1;
        if (++guard >= 50000000UL) return -1;
    }

    kmemset(cl, 0, sizeof(*cl));
    kmemset(ct, 0, sizeof(*ct));
    cl->flags = 0x05;
    cl->ctba = (u32)(ctx->ctb_phys & 0xFFFFFFFFu);
    cl->ctbau = (u32)(ctx->ctb_phys >> 32);
    fis->fis_type = 0x27;
    fis->flags = 0x80;
    fis->command = ctx->flush_cmd;
    fis->device = 0x40;

    __asm__ volatile("mfence" ::: "memory");
    A_PREG(ctx, P_IS) = 0xFFFFFFFFu;
    A_PREG(ctx, P_SERR) = 0xFFFFFFFFu;
    A_PREG(ctx, P_CI) = 1u;

    guard = 0;
    while (A_PREG(ctx, P_CI) & 1u) {
        if (timeout_ms && timer_uptime_ms() - start >= timeout_ms) return -1;
        if (++guard >= 50000000UL) return -1;
    }
    __asm__ volatile("mfence" ::: "memory");
    if ((A_PREG(ctx, P_IS) & (1u << 30)) || (A_PREG(ctx, P_TFD) & TFD_ERR))
        return -1;
    return 0;
}

static int ahci_block_read_timed(void *priv, u64 sector, u32 count,
                                 void *buffer, u32 timeout_ms) {
    ahci_port_ctx_t *ctx = (ahci_port_ctx_t *)priv;
    if (!ctx || !ctx->active || !buffer || !count) return -1;
    u32 left = count;
    u64 lba = sector;
    u8 *out = (u8 *)buffer;
    u64 start = timer_uptime_ms();
    while (left) {
        u32 n = left > AHCI_CHUNK_SECTORS ? AHCI_CHUNK_SECTORS : left;
        u32 bytes = n * ctx->sector_size;
        u64 elapsed = timer_uptime_ms() - start;
        if (timeout_ms && elapsed >= timeout_ms) return -1;
        u32 remain = timeout_ms ? (u32)(timeout_ms - elapsed) : timeout_ms;
        if (ahci_port_issue_cmd(ctx, lba, n, bytes, 0, remain) != 0) return -1;
        kmemcpy(out, ctx->dma_virt, bytes);
        lba += n; left -= n; out += bytes;
    }
    return 0;
}

static int ahci_block_write_timed(void *priv, u64 sector, u32 count,
                                  const void *buffer, u32 timeout_ms) {
    ahci_port_ctx_t *ctx = (ahci_port_ctx_t *)priv;
    if (!ctx || !ctx->active || !buffer || !count) return -1;
    u32 left = count;
    u64 lba = sector;
    const u8 *in = (const u8 *)buffer;
    u64 start = timer_uptime_ms();
    while (left) {
        u32 n = left > AHCI_CHUNK_SECTORS ? AHCI_CHUNK_SECTORS : left;
        u32 bytes = n * ctx->sector_size;
        u64 elapsed = timer_uptime_ms() - start;
        if (timeout_ms && elapsed >= timeout_ms) return -1;
        u32 remain = timeout_ms ? (u32)(timeout_ms - elapsed) : timeout_ms;
        kmemcpy(ctx->dma_virt, in, bytes);
        if (ahci_port_issue_cmd(ctx, lba, n, bytes, 1, remain) != 0) return -1;
        lba += n; left -= n; in += bytes;
    }
    return 0;
}

static int ahci_block_read(void *priv, u64 sector, u32 count, void *buffer) {
    return ahci_block_read_timed(priv, sector, count, buffer, 2000);
}

static int ahci_block_write(void *priv, u64 sector, u32 count, const void *buffer) {
    return ahci_block_write_timed(priv, sector, count, buffer, 2000);
}

static int ahci_block_ioctl(void *priv, int cmd, void *arg) {
    (void)arg;
    ahci_port_ctx_t *ctx = (ahci_port_ctx_t *)priv;
    if (!ctx || !ctx->active) return -1;
    if (cmd == BLOCK_IOCTL_FLUSH) return ahci_port_flush_cache(ctx, 5000);
    return -1;
}

static void ahci_log_reg(const char *label, u32 value) {
    vga_puts("  [AHCI] ", ATTR_DEFAULT);
    vga_puts(label, ATTR_DEFAULT);
    vga_puts("=0x", ATTR_DEFAULT);
    vga_put_hex(value, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

static int ahci_map_abar(u32 abar_raw) {
    /* BAR5 is the final BAR in a type-0 header and therefore cannot be the
     * low half of a 64-bit BAR. It must describe a 32-bit memory BAR. */
    if (!abar_raw || (abar_raw & 1u)) return -1;
    if (((abar_raw >> 1) & 3u) == 2u) return -1;

    u64 abar_phys = (u64)(abar_raw & ~0x0Fu);
    if (!abar_phys) return -1;
    u64 page_phys = abar_phys & ~0xFFFULL;
    u64 page_off = abar_phys & 0xFFFULL;
    u64 cr3 = paging_get_cr3() & ~0xFFFULL;
    if (!cr3) return -1;

    for (u32 i = 0; i < AHCI_ABAR_PAGES; i++) {
        u64 va = AHCI_ABAR_VADDR + (u64)i * 0x1000u;
        u64 pa = page_phys + (u64)i * 0x1000u;
        paging_map_page(cr3, va, pa, PAGE_PRESENT | PAGE_WRITE | (1ULL << 4));
        if (paging_virt_to_phys(cr3, va) != pa) {
            vga_puts("  [AHCI] MMIO page mapping failed at index ", ATTR_WARN);
            vga_put_u64(i, ATTR_WARN);
            vga_putln("", ATTR_WARN);
            return -1;
        }
    }
    g_ahci_base = (volatile u8 *)(AHCI_ABAR_VADDR + page_off);
    return 0;
}

int ahci_init(void) {
    static pci_device_t pci_devices[PCI_SCAN_MAX_DEVICES];
    int num_dev = pci_scan(pci_devices, PCI_SCAN_MAX_DEVICES);
    pci_device_t *ahci_pci = NULL;

    g_ahci_count = 0;
    kmemset(g_ahci_drives, 0, sizeof(g_ahci_drives));

    for (int i = 0; i < num_dev; i++) {
        if (pci_devices[i].class_code == PCI_CLASS_MASS_STORAGE &&
            pci_devices[i].subclass == 0x06 && pci_devices[i].prog_if == 0x01) {
            ahci_pci = &pci_devices[i];
            break;
        }
    }
    if (!ahci_pci) {
        vga_puts("  [AHCI] No AHCI PCI controller found (scanned ", ATTR_WARN);
        vga_put_u64((u64)num_dev, ATTR_WARN);
        vga_putln(" PCI devices)", ATTR_WARN);
        return -1;
    }

    vga_puts("  [AHCI] Controller found at PCI ", ATTR_DEFAULT);
    vga_put_u64((u64)ahci_pci->bus, ATTR_DEFAULT);
    vga_puts(":", ATTR_DEFAULT);
    vga_put_u64((u64)ahci_pci->dev, ATTR_DEFAULT);
    vga_puts(".", ATTR_DEFAULT);
    vga_put_u64((u64)ahci_pci->func, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    ahci_log_reg("BAR5", ahci_pci->bar[5]);

    u32 cmd = pci_read_config(ahci_pci->bus, ahci_pci->dev,
                              ahci_pci->func, PCI_REG_COMMAND);
    cmd |= 2u | 4u; /* PCI Memory Space + Bus Master */
    pci_write_config(ahci_pci->bus, ahci_pci->dev, ahci_pci->func,
                     PCI_REG_COMMAND, cmd);
    ahci_log_reg("PCI COMMAND", pci_read_config(ahci_pci->bus,
                 ahci_pci->dev, ahci_pci->func, PCI_REG_COMMAND));

    if (ahci_map_abar(ahci_pci->bar[5]) < 0) {
        vga_putln("  [AHCI] ABAR mapping failed", ATTR_WARN);
        return -1;
    }

    /* Read the HBA before changing it. A full HBA reset is not required for
     * ordinary OS hand-off and can reset links already trained by firmware. */
    u32 cap_before = A_REG(AHCI_CAP);
    u32 ghc_before = A_REG(AHCI_GHC);
    u32 pi_before = A_REG(AHCI_PI);
    ahci_log_reg("CAP before enable", cap_before);
    ahci_log_reg("GHC before enable", ghc_before);
    ahci_log_reg("PI before enable", pi_before);

    if (cap_before == 0xFFFFFFFFu || ghc_before == 0xFFFFFFFFu ||
        pi_before == 0xFFFFFFFFu) {
        vga_putln("  [AHCI] ABAR reads as all-ones; BAR/MMIO is not usable", ATTR_WARN);
        return -1;
    }
    if (cap_before == 0 && ghc_before == 0 && pi_before == 0) {
        vga_putln("  [AHCI] ABAR reads as zero; BAR/MMIO mapping is likely wrong", ATTR_WARN);
        return -1;
    }

    /* Wait out a reset only if firmware left one in progress; do not initiate
     * a global reset here. */
    u32 guard = 0;
    while ((A_REG(AHCI_GHC) & GHC_HR) && ++guard < 10000000UL) ;
    if (A_REG(AHCI_GHC) & GHC_HR) {
        ahci_log_reg("GHC stuck in reset", A_REG(AHCI_GHC));
        return -1;
    }

    A_REG(AHCI_GHC) = A_REG(AHCI_GHC) | GHC_AE;
    guard = 0;
    while (!(A_REG(AHCI_GHC) & GHC_AE) && ++guard < 1000000UL) ;
    if (!(A_REG(AHCI_GHC) & GHC_AE)) {
        ahci_log_reg("GHC could not enable AHCI mode", A_REG(AHCI_GHC));
        return -1;
    }

    g_ahci_cap = A_REG(AHCI_CAP);
    u32 pi = A_REG(AHCI_PI);
    ahci_log_reg("CAP", g_ahci_cap);
    ahci_log_reg("GHC", A_REG(AHCI_GHC));
    ahci_log_reg("PI", pi);
    if (!pi) {
        vga_putln("  [AHCI] HBA reports no implemented ports (PI=0)", ATTR_WARN);
        return -1;
    }

    for (int port = 0; port < 32 && g_ahci_count < AHCI_MAX_DRIVES; port++) {
        if (!(pi & (1u << port))) continue;

        u32 port_base = 0x100u + (u32)port * 0x80u;
        u32 ssts = *(volatile u32 *)(g_ahci_base + port_base + P_SSTS);
        u32 sig  = *(volatile u32 *)(g_ahci_base + port_base + P_SIG);
        u32 tfd  = *(volatile u32 *)(g_ahci_base + port_base + P_TFD);
        vga_puts("  [AHCI] Port ", ATTR_DEFAULT); vga_put_u64((u64)port, ATTR_DEFAULT);
        vga_puts(" SSTS=0x", ATTR_DEFAULT); vga_put_hex(ssts, ATTR_DEFAULT);
        vga_puts(" SIG=0x", ATTR_DEFAULT); vga_put_hex(sig, ATTR_DEFAULT);
        vga_puts(" TFD=0x", ATTR_DEFAULT); vga_put_hex(tfd, ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);

        ahci_port_ctx_t *ctx = &g_ahci_drives[g_ahci_count];
        kmemset(ctx, 0, sizeof(*ctx));
        ctx->port = port;
        if (ahci_alloc_port(ctx) < 0) {
            vga_puts("  [AHCI] Port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
            vga_putln(" DMA allocation failed", ATTR_WARN);
            continue;
        }
        if (ahci_port_init(ctx, port) < 0) {
            vga_puts("  [AHCI] Port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
            vga_putln(" initialization failed", ATTR_WARN);
            ahci_release_port(ctx);
            continue;
        }
        u32 signature = A_PREG(ctx, P_SIG) & 0xFFFFFFu;
        if (signature != 0x000101u) {
            vga_puts("  [AHCI] Port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
            vga_puts(" is not ATA (SIG=0x", ATTR_WARN); vga_put_hex(signature, ATTR_WARN);
            vga_putln(")", ATTR_WARN);
            ahci_release_port(ctx);
            continue;
        }
        if (ahci_identify(ctx) < 0) {
            vga_puts("  [AHCI] Port ", ATTR_WARN); vga_put_u64((u64)port, ATTR_WARN);
            vga_putln(" IDENTIFY failed", ATTR_WARN);
            ahci_release_port(ctx);
            continue;
        }
        if (!(g_ahci_cap & (1u << 31)) &&
            (ctx->clb_phys >= 0x100000000ULL ||
             ctx->fb_phys >= 0x100000000ULL ||
             ctx->ctb_phys >= 0x100000000ULL ||
             ctx->dma_phys >= 0x100000000ULL)) {
            vga_putln("  [AHCI] 32-bit DMA controller cannot address buffers above 4G", ATTR_WARN);
            ahci_release_port(ctx);
            continue;
        }

        ctx->name[0] = 'h';
        ctx->name[1] = 'd';
        ctx->name[2] = (char)('a' + g_ahci_count);
        ctx->name[3] = 0;
        ctx->active = 1;
        vga_puts("  [AHCI] Registered candidate ", ATTR_DEFAULT);
        vga_puts(ctx->name, ATTR_DEFAULT);
        vga_puts(" on port ", ATTR_DEFAULT);
        vga_put_u64((u64)port, ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        g_ahci_count++;
    }

    if (!g_ahci_count) {
        vga_putln("  [AHCI] No ATA disks found on implemented ports", ATTR_WARN);
        return -1;
    }
    vga_puts("  [AHCI] SATA drives detected: ", ATTR_DEFAULT);
    vga_put_u64((u64)g_ahci_count, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
    return 0;
}

int ahci_present(void) { return g_ahci_count > 0; }
u64 ahci_sectors(void) { return g_ahci_count ? g_ahci_drives[0].sectors : 0; }
u32 ahci_sector_size(void) { return g_ahci_count ? g_ahci_drives[0].sector_size : 0; }

int ahci_read(u64 sector, u32 count, void *buffer) {
    if (!g_ahci_count || sector > g_ahci_drives[0].sectors ||
        (u64)count > g_ahci_drives[0].sectors - sector) return -1;
    return ahci_read_dma(&g_ahci_drives[0], sector, count, buffer);
}

int ahci_write(u64 sector, u32 count, const void *buffer) {
    if (!g_ahci_count || sector > g_ahci_drives[0].sectors ||
        (u64)count > g_ahci_drives[0].sectors - sector) return -1;
    return ahci_write_dma(&g_ahci_drives[0], sector, count, buffer);
}

void ahci_register_block(void) {
    for (int i = 0; i < g_ahci_count; i++) {
        ahci_port_ctx_t *ctx = &g_ahci_drives[i];
        if (!ctx->active) continue;

        kmemset(&ctx->bdev, 0, sizeof(ctx->bdev));
        kmemset(&ctx->ops, 0, sizeof(ctx->ops));
        kstrcpy(ctx->bdev.name, ctx->name);
        ctx->bdev.sector_count = ctx->sectors;
        ctx->bdev.sector_size = ctx->sector_size;
        ctx->bdev.private = ctx;
        ctx->ops.read = ahci_block_read;
        ctx->ops.write = ahci_block_write;
        ctx->ops.ioctl = ahci_block_ioctl;
        ctx->ops.read_timed = ahci_block_read_timed;
        ctx->ops.write_timed = ahci_block_write_timed;
        ctx->bdev.ops = &ctx->ops;

        if (device_manager_register_block(&ctx->bdev) == 0) {
            vga_puts("  [AHCI] Block device ready: ", ATTR_DEFAULT);
            vga_putln(ctx->name, ATTR_DEFAULT);
        } else {
            vga_puts("  [AHCI] Failed to register ", ATTR_WARN);
            vga_putln(ctx->name, ATTR_WARN);
        }
    }
}

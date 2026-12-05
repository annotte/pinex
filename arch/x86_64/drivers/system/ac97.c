// arch/x86_64/drivers/system/ac97.c
// Intel ICH AC97 audio driver (native bus mastering).
// - PCM out (stereo 16-bit) playback through the AC-link.
// - Mixer reset + master volume.
// - Demonstrates the generic device-IRQ path (IRQ5).
#include <types.h>
#include <mm.h>
#include <paging.h>
#include <pci.h>
#include <timer.h>
#include <vga.h>
#include <io.h>
#include <string.h>
#include "ac97.h"
#include "irq.h"

#define AC97_NABM_VADDR  0xFFFF850000000000ULL
#define AC97_NACM_VADDR  0xFFFF851000000000ULL

/* Supported Intel ICH/82801 AC97 device ids (vendor 0x8086). */
static const u16 ac97_devs[] = {
    0x2415, 0x2425, 0x2445, 0x2455, 0x2668,
    0x2698, 0x27DE, 0x7195,
    0x262A, 0x266A, 0x27E8,
};

static int  g_ok = 0;
static u8   g_irq = 0;
static int  g_io_access = 1;   /* 1 = port I/O, 0 = MMIO */

static u16 g_nam_base = 0;     /* NACM (mixer) port or MMIO base */
static u16 g_nabm_base = 0;    /* NABM (bus mastering) port or MMIO base */
static volatile u16 *g_nam_mmio  = NULL;
static volatile u16 *g_nabm_mmio = NULL;

/* Buffer descriptor list: N entries of {lo, hi(+flags)} in the NABM space. */
static u64   g_bdl_phys = 0;
static volatile u32 *g_bdl = NULL;
static u64   g_buf_phys = 0;      /* base phys of contiguous DMA region */
static volatile u8  *g_buf = NULL;

#define AC97_CHUNK_FRAMES AC97_BUF_SAMPLES          /* frames per buffer */
#define AC97_CHUNK_BYTES  (AC97_CHUNK_FRAMES * 4)   /* 4096 bytes */

static int ac97_supported(u16 dev) {
    for (unsigned i = 0; i < sizeof(ac97_devs)/sizeof(ac97_devs[0]); i++)
        if (ac97_devs[i] == dev) return 1;
    return 0;
}

static void ac97_log(const char *s) {
    vga_puts("  [AC97] ", ATTR_DEFAULT);
    vga_putln(s, ATTR_DEFAULT);
    /* Duplicate to COM1 so it shows in the serial console too. */
    for (const char *p = s; *p; p++) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *p);
    }
    outb(0x3F8, '\n');
}

/* ---- Unified 16-bit register access (port I/O or MMIO) ---- */
static u16 ac97_nam_read(u8 reg) {
    if (g_io_access) return inw(g_nam_base + reg);
    return g_nam_mmio[reg / 2];
}
static void ac97_nam_write(u8 reg, u16 v) {
    if (g_io_access) { outw(g_nam_base + reg, v); io_wait(); }
    else g_nam_mmio[reg / 2] = v;
}
static u16 ac97_nabm_read(u8 reg) {
    if (g_io_access) return inw(g_nabm_base + reg);
    return g_nabm_mmio[reg / 2];
}
static void ac97_nabm_write(u8 reg, u16 v) {
    if (g_io_access) { outw(g_nabm_base + reg, v); io_wait(); }
    else g_nabm_mmio[reg / 2] = v;
}

/* QEMU/ICH routing depends on access *width*: BDBAR is a 32-bit reg,
   CR/LVI/CIV are bytes, SR/PICB are words. */
static void ac97_nabm_write8(u8 reg, u8 v) {
    if (g_io_access) { outb(g_nabm_base + reg, v); io_wait(); }
    else *(volatile u8*)((u8*)(void*)g_nabm_mmio + reg) = v;
}
static void ac97_nabm_write32(u8 reg, u32 v) {
    if (g_io_access) { outl(g_nabm_base + reg, v); io_wait(); }
    else g_nabm_mmio[reg / 2] = (u16)v, g_nabm_mmio[reg / 2 + 1] = (u16)(v >> 16);
}

/* --- Mixer --- */
static void ac97_mixer_reset(void) {
    u32 t = 0;
    ac97_nam_write(AC97_MIX_RESET, 0x0000);   /* write=0 triggers reset in QEMU */
    io_wait();
    while ((ac97_nam_read(AC97_MIX_RESET) != 0x0000) && t < 100000) { t++; }

    /* Enable variable-rate audio (VRA) so the DAC rate register works. */
    ac97_nam_write(AC97_EXT_AUDIO_CTRL, EACS_VRA);

    /* Unmute + max volume on both master and PCM-out paths. */
    ac97_nam_write(AC97_MIX_MASTER, 0x0000);  /* master: unmuted, max */
    ac97_nam_write(AC97_MIX_PCMOUT, 0x0000);  /* PCM out: unmuted, max */
    ac97_nam_write(AC97_MIX_PCMRATE, 48000);
}

static void ac97_set_master_volume(int vol) {
    int i = 63 - ((vol & 0x3F) > 63 ? 63 : (vol & 0x3F));
    if (i < 0) i = 0;
    u16 v = (u16)((i & 0x3F) | ((i & 0x3F) << 8));
    ac97_nam_write(AC97_MIX_MASTER, v);
}

static void ac97_set_sample_rate(int rate) {
    ac97_nam_write(AC97_MIX_PCMRATE, (u16)rate);
}

/* --- DMA / BDL --- */
static int ac97_setup_dma(void) {
    g_bdl_phys = phys_alloc_page();
    if (!g_bdl_phys) return -1;
    g_bdl = (volatile u32*)PHYS_TO_VIRT(g_bdl_phys);

    /* Contiguous region of AC97_MAX_BUFS pages for the PCM samples. */
    g_buf_phys = phys_alloc_pages(AC97_MAX_BUFS);
    if (!g_buf_phys) return -1;
    g_buf = (volatile u8*)PHYS_TO_VIRT(g_buf_phys);

    /* Program the PCM-out BDL base (32-bit physical address). */
   // ac97_setup_bdl_base();

    return 0;
}

/* Fill BDL entry `idx` (8 bytes): {addr, ctl_len}. Length is in 16-bit
   words; IOC sets the interrupt-on-completion flag. */
static void ac97_set_desc(u32 idx, u64 phys, u32 words) {
    g_bdl[idx * 2]     = (u32)(phys & 0xFFFFFFFFu) & ~3u;
    g_bdl[idx * 2 + 1] = (words & 0xFFFFu) | AC97_BD_IOC;
}

/* Re-program the PCM-out BDL base (reset clears it). 32-bit access. */
static void ac97_setup_bdl_base(void) {
    ac97_nabm_write32(AC97_NA_PO_BDBAR, (u32)g_bdl_phys);
}

/* Reset the PCM-out bus master. */
static void ac97_dma_reset(void) {
    ac97_nabm_write8(AC97_NA_PO_CR, AC97_PO_CR_RR);   /* write asserts reset */
    u32 t = 0;
    while ((ac97_nabm_read(AC97_NA_PO_SR) & AC97_PO_SR_DCH) == 0 && t < 100000) { t++; }
    ac97_nabm_write8(AC97_NA_PO_CR, 0);
}

/* Start playback: set LVI, then assert run (RPBM). Byte accesses. */
static void ac97_dma_start(u8 lvi) {
    ac97_nabm_write8(AC97_NA_PO_LVI, lvi);
    ac97_nabm_write8(AC97_NA_PO_CR, AC97_PO_CR_RPBM);
}

static void ac97_dma_stop(void) {
    ac97_nabm_write8(AC97_NA_PO_CR, 0);
}

/* IRQ handler: called from the generic device-IRQ stub. Blocking playback
   is polled via DCH and IOCE is off, so completion IRQs never fire;
   clear any stray status just in case. */
static void ac97_irq_handler(void) {
    u16 sr = ac97_nabm_read(AC97_NA_PO_SR);
    if (sr & AC97_PO_SR_LVBCI) {
        ac97_dma_stop();
        ac97_nabm_write(AC97_NA_PO_SR, sr);   /* write-1-to-clear */
    }
}

int ac97_init(void) {
    if (g_ok) return 0;
    static pci_device_t devs[PCI_SCAN_MAX_DEVICES];
    int n = pci_scan(devs, PCI_SCAN_MAX_DEVICES);
    pci_device_t *aud = NULL;

    for (int i = 0; i < n; i++) {
        pci_device_t *d = &devs[i];
        if (d->class_code == PCI_CLASS_MULTIMEDIA && d->subclass == 0x01 &&
            (d->vendor_id == 0x8086 && ac97_supported(d->device_id))) {
            aud = d;
            break;
        }
    }
    if (!aud) {
        ac97_log("no Intel AC97 controller found");
        return -1;
    }

    u32 bar0 = aud->bar[0];
    u32 bar1 = aud->bar[1];
    if (!bar0 || !bar1) {
        ac97_log("missing AC97 BARs");
        return -1;
    }

    /* Enable bus mastering + I/O decode (MMIO decode too, just in case). */
    u32 cmd = pci_read_config(aud->bus, aud->dev, aud->func, PCI_REG_COMMAND);
    cmd |= 1 | 2 | 4;                        /* IO + bus master + MMIO */
    pci_write_config(aud->bus, aud->dev, aud->func, PCI_REG_COMMAND, cmd);

    g_irq = aud->irq_line;

    if (bar0 & 1) {  /* I/O BAR */
        g_io_access = 1;
        g_nam_base  = (u16)(bar0 & ~0x3u);
        g_nabm_base = (u16)(bar1 & ~0x3u);
    } else {         /* MEM BAR */
        g_io_access = 0;
        u32 nam_mem = bar0 & ~0xFu;
        u32 nabm_mem = bar1 & ~0xFu;
        u64 cr3 = paging_get_cr3();
        paging_map_page(cr3, AC97_NACM_VADDR, nam_mem & ~0xFFFu,
                        PAGE_PRESENT | PAGE_WRITE);
        paging_map_page(cr3, AC97_NABM_VADDR, nabm_mem & ~0xFFFu,
                        PAGE_PRESENT | PAGE_WRITE);
        g_nam_mmio  = (volatile u16*)(AC97_NACM_VADDR + (nam_mem & 0xFFF));
        g_nabm_mmio = (volatile u16*)(AC97_NABM_VADDR + (nabm_mem & 0xFFF));
    }

    ac97_mixer_reset();
    ac97_set_master_volume(0);
    ac97_set_sample_rate(48000);

    if (ac97_setup_dma() != 0) {
        ac97_log("DMA setup failed");
        return -1;
    }
    ac97_dma_reset();

    /* Register the device IRQ and route it through the I/O APIC. */
    int irq = (g_irq >= 2 && g_irq <= 15 && g_irq != 12) ? g_irq : 5;
    irq_register(irq, ac97_irq_handler);
    irq_route_ioapic(irq);
    irq_unmask_pic(irq);
    g_irq = (u8)irq;

    g_ok = 1;
    ac97_log("Intel AC97 controller initialized");
    return 0;
}

int ac97_available(void) {
    return g_ok;
}

int ac97_probe(void) {
    static pci_device_t devs[PCI_SCAN_MAX_DEVICES];
    int n = pci_scan(devs, PCI_SCAN_MAX_DEVICES);
    for (int i = 0; i < n; i++) {
        pci_device_t *d = &devs[i];
        if (d->class_code == PCI_CLASS_MULTIMEDIA && d->subclass == 0x01)
            return 1;
    }
    return 0;
}

/* Play a stereo 16-bit PCM buffer chained across BDL buffers (blocking). */
int ac97_play_pcm(const void *data, u32 bytes, int rate) {
    if (!g_ok || !g_buf) return -1;

    u32 frames = bytes / 4;
    if (frames == 0 || frames > AC97_MAX_BUFS * AC97_CHUNK_FRAMES) return -1;

    ac97_set_sample_rate(rate);

    /* Copy the samples into the chained DMA buffers. */
    const u8 *src = (const u8*)data;
    u32 nbuf = (frames + AC97_CHUNK_FRAMES - 1) / AC97_CHUNK_FRAMES;
    for (u32 b = 0; b < nbuf; b++) {
        u32 bf = frames - b * AC97_CHUNK_FRAMES;   /* frames in this buffer */
        if (bf > AC97_CHUNK_FRAMES) bf = AC97_CHUNK_FRAMES;
        u32 bbytes = bf * 4;
        u8 *dst = (u8*)(g_buf + b * AC97_CHUNK_BYTES);
        for (u32 i = 0; i < bbytes; i++) dst[i] = src[b * AC97_CHUNK_BYTES + i];
        /* Descriptor length is in 16-bit stereo words = 2 per frame. */
        ac97_set_desc(b, g_buf_phys + b * 0x1000, bf * 2);
    }

    ac97_dma_reset();               /* halt, arm with SR.DCH set */
    ac97_setup_bdl_base();          /* (re)point BDBAR in case it was reset */
    ac97_dma_start((u8)(nbuf - 1)); /* set LVI, assert run */

    /* Wait until the DMA halts after reaching LVI (SR.DCH set). */
    u32 timeout = 0;
    while ((ac97_nabm_read(AC97_NA_PO_SR) & AC97_PO_SR_DCH) == 0) {
        if (++timeout > 400000000) {
            ac97_dma_stop();
            return -1;
        }
        __asm__ volatile("pause");
    }
    return 0;
}

/* Play a monophonic square-wave tone, converted to stereo 16-bit. */
int ac97_play_tone(int freq, int ms) {
    if (!g_ok || !g_buf) return -1;
    if (freq <= 0) freq = 440;
    if (ms <= 0 || ms > 10000) ms = 200;

    int rate = 48000;
    u32 max_frames = AC97_MAX_BUFS * AC97_CHUNK_FRAMES;
    u32 frames = (u32)((u64)rate * (u64)ms / 1000);
    if (frames > max_frames) frames = max_frames;

    const i16 amp = 12000;
    i16 *stereo = (i16*)g_buf;
    u32 half = (u32)(rate / (2 * freq));
    if (half == 0) half = 1;
    for (u32 i = 0; i < frames; i++) {
        i16 s = (i16)(((i / half) & 1) ? amp : -amp);
        stereo[i * 2]     = (u16)s;   /* left  */
        stereo[i * 2 + 1] = (u16)s;   /* right */
    }
    u32 bytes = frames * 4;
    int r = ac97_play_pcm((const void*)g_buf, bytes, rate);
    ac97_log(r == 0 ? "beep played OK" : "beep failed");
    return r;
}

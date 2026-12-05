#include "boot.h"
#include <paging.h>
#include <mm.h>
#include <string.h>

/* g_boot_proto / g_mb2_mbi are defined in boot.c and set by kernel_entry.asm
   (g_boot_proto = 1 for multiboot2, g_mb2_mbi = the physical mbi pointer
   passed in rsi by the boot32 stub). */

static boot_memmap_t g_mb2_memmap;
static boot_framebuffer_t g_mb2_fb;
static int g_mb2_has_fb = 0;
static u64 g_mb2_heap_phys = 0;
static const void *g_mb2_initrd = NULL;
static u64 g_mb2_initrd_size = 0;

extern u8 __bss_start[];
extern u8 __bss_end[];
extern u8 boot32_data_start[];
extern u8 boot32_data_end[];

/* ---- multiboot2 info structs (all in the mbi, low physical memory) ---- */

typedef struct {
    u32 total_size;
    u32 reserved;
} __attribute__((packed)) mb2_info_t;

typedef struct {
    u32 type;
    u32 size;
} __attribute__((packed)) mb2_tag_t;

typedef struct {
    u32 type;
    u32 size;
    u32 mod_start;
    u32 mod_end;
    char cmdline[0];
} __attribute__((packed)) mb2_module_tag_t;

typedef struct {
    u32 type;
    u32 size;
    u32 entry_size;
    u32 entry_version;
} __attribute__((packed)) mb2_mmap_tag_t;

typedef struct {
    u64 base;
    u64 length;
    u32 type;
    u32 reserved;
} __attribute__((packed)) mb2_mmap_entry_t;

typedef struct {
    u32 type;
    u32 size;
    u64 fb_addr;
    u32 fb_pitch;
    u32 fb_width;
    u32 fb_height;
    u8  fb_bpp;
    u8  fb_type;
    u8  reserved;
} __attribute__((packed)) mb2_fb_tag_t;

static void mb2_init(void) {
    if (g_boot_proto != 1)
        return;

    g_hhdm_offset = MB2_PHYSMAP_BASE;

    if (g_mb2_mbi < 0x1000)
        return;

    mb2_info_t *info = (mb2_info_t*)(u64)g_mb2_mbi;
    u8 *info_end = (u8*)info + info->total_size;
    mb2_tag_t *tag = (mb2_tag_t*)((u8*)info + 8);

    while ((u8*)tag + 8 <= info_end && tag->type != 0) {
        switch (tag->type) {
        case 6: { /* memory map */
            mb2_mmap_tag_t *mt = (mb2_mmap_tag_t*)tag;
            u32 esz = mt->entry_size;
            if (esz < sizeof(mb2_mmap_entry_t)) break;
            u32 n = (mt->size - sizeof(mb2_mmap_tag_t)) / esz;
            mb2_mmap_entry_t *e = (mb2_mmap_entry_t*)((u8*)mt + sizeof(mb2_mmap_tag_t));
            for (u32 i = 0; i < n; i++) {
                if (g_mb2_memmap.entry_count >= BOOT_MAX_MEMMAP) break;
                boot_memmap_entry_t *d = &g_mb2_memmap.entries[g_mb2_memmap.entry_count++];
                d->base = e->base;
                d->length = e->length;
                switch (e->type) {
                case 1: d->type = BOOT_MEMMAP_USABLE; break;
                case 2: d->type = BOOT_MEMMAP_RESERVED; break;
                case 3: d->type = BOOT_MEMMAP_ACPI_RECLAIMABLE; break;
                case 4: d->type = BOOT_MEMMAP_ACPI_NVS; break;
                case 5: d->type = BOOT_MEMMAP_BAD; break;
                default: d->type = BOOT_MEMMAP_RESERVED; break;
                }
                e = (mb2_mmap_entry_t*)((u8*)e + esz);
            }
            break;
        }
        case 3: { /* module */
            mb2_module_tag_t *mt = (mb2_module_tag_t*)tag;
            if (mt->mod_end > mt->mod_start) {
                const char *cmd = mt->cmdline;
                if (cmd) {
                    const char *name = cmd;
                    const char *p = cmd;
                    while (*p) { if (*p == '/') name = p + 1; p++; }
                    if (kstrcmp(name, "pinex.initrd") == 0) {
                        g_mb2_initrd = (const void *)PHYS_TO_VIRT((u64)mt->mod_start);
                        g_mb2_initrd_size = (u64)mt->mod_end - (u64)mt->mod_start;
                    }
                }
            }
            break;
        }
        case 8: { /* framebuffer */
            mb2_fb_tag_t *ft = (mb2_fb_tag_t*)tag;
            g_mb2_has_fb = 1;
            g_mb2_fb.address = (u64)PHYS_TO_VIRT(ft->fb_addr);
            g_mb2_fb.pitch = ft->fb_pitch;
            g_mb2_fb.width = ft->fb_width;
            g_mb2_fb.height = ft->fb_height;
            g_mb2_fb.bpp = ft->fb_bpp;
            g_mb2_fb.memory_model = ft->fb_type;
            break;
        }
        /* 14/15: ACPI RSDP — reserved for future SMP support */
        default:
            break;
        }
        u32 sz = (tag->size + 7) & ~7u;
        tag = (mb2_tag_t*)((u8*)tag + sz);
    }

    if (g_mb2_initrd) {
        u64 initrd_phys = (u64)g_mb2_initrd - MB2_PHYSMAP_BASE;
        u64 initrd_end = initrd_phys + g_mb2_initrd_size;
        if (initrd_end > initrd_phys && g_mb2_memmap.entry_count < BOOT_MAX_MEMMAP) {
            boot_memmap_entry_t *d = &g_mb2_memmap.entries[g_mb2_memmap.entry_count++];
            d->base = initrd_phys & ~0xFFFULL;
            d->length = (initrd_end + 0xFFFULL) & ~0xFFFULL;
            d->length -= d->base;
            d->type = BOOT_MEMMAP_KERNEL_AND_MODULES;
        }
    }

    /* kernel image physical region: mark it used like Limine's
       LIMINE_MEMMAP_KERNEL_AND_MODULES */
    u64 kern_phys = MB2_KERN_PHYS;
    u64 kern_end = (u64)__bss_end - MB2_KERN_VMA + MB2_KERN_PHYS;
    kern_end = (kern_end + 0xFFF) & ~0xFFFULL;
    if (kern_end > kern_phys && g_mb2_memmap.entry_count < BOOT_MAX_MEMMAP) {
        boot_memmap_entry_t *d = &g_mb2_memmap.entries[g_mb2_memmap.entry_count++];
        d->base = kern_phys;
        d->length = kern_end - kern_phys;
        d->type = BOOT_MEMMAP_KERNEL_AND_MODULES;
    }

    /* boot32 page tables / stack (CR3): keep the allocator away from them */
    u64 tabs_start = (u64)boot32_data_start;
    u64 tabs_end = (u64)boot32_data_end;
    if (tabs_end > tabs_start && g_mb2_memmap.entry_count < BOOT_MAX_MEMMAP) {
        boot_memmap_entry_t *d = &g_mb2_memmap.entries[g_mb2_memmap.entry_count++];
        d->base = tabs_start;
        d->length = tabs_end - tabs_start;
        d->type = BOOT_MEMMAP_RESERVED;
    }

    /* heap: biggest usable region that still has >= 64 MiB above the boot32
       tables (kernel heap must not overlap the kernel image / stub) */
    u64 best_base = 0, best_len = 0;
    for (int i = 0; i < g_mb2_memmap.entry_count; i++) {
        boot_memmap_entry_t *e = &g_mb2_memmap.entries[i];
        if (e->type != BOOT_MEMMAP_USABLE) continue;
        u64 base = e->base;
        if (base < tabs_end)
            base = tabs_end;
        base = (base + 0xFFF) & ~0xFFFULL;
        u64 len = e->base + e->length - base;
        if (len < 64ULL * 1024 * 1024) continue;
        if (len > best_len) {
            best_len = len;
            best_base = base;
        }
    }
    g_mb2_heap_phys = best_base;
}

static int mb2_has_framebuffer(void) {
    return g_mb2_has_fb;
}

static void mb2_get_framebuffer(boot_framebuffer_t *fb) {
    *fb = g_mb2_fb;
}

static const boot_memmap_t *mb2_get_memmap(void) {
    return &g_mb2_memmap;
}

static u64 mb2_hhdm_offset(void) {
    return MB2_PHYSMAP_BASE;
}

static u64 mb2_heap_phys(void) {
    return g_mb2_heap_phys;
}

static int mb2_get_initrd(const void **address_out, u64 *size_out) {
    if (!address_out || !size_out || !g_mb2_initrd || !g_mb2_initrd_size) return -1;
    *address_out = g_mb2_initrd;
    *size_out = g_mb2_initrd_size;
    return 0;
}

/* ---- SMP (multiboot2 backend): single CPU for now, ACPI-based AP startup
   is a follow-up (RSDP from mbi tags 14/15 -> MADT -> INIT-SIPI) ---- */

static void mb2_smp_init(void) {
}

static int mb2_smp_count(void) {
    return 1;
}

static u32 mb2_smp_lapic_id(int idx __attribute__((unused))) {
    return 0;
}

static int mb2_smp_is_bsp(int idx __attribute__((unused))) {
    return idx == 0;
}

static int mb2_start_ap(int idx __attribute__((unused)), void *arg __attribute__((unused))) {
    return -1;
}

const boot_backend_t boot_mb2_backend = {
    .init = mb2_init,
    .has_framebuffer = mb2_has_framebuffer,
    .get_framebuffer = mb2_get_framebuffer,
    .get_memmap = mb2_get_memmap,
    .hhdm_offset = mb2_hhdm_offset,
    .heap_phys = mb2_heap_phys,
    .smp_init = mb2_smp_init,
    .smp_count = mb2_smp_count,
    .smp_lapic_id = mb2_smp_lapic_id,
    .smp_is_bsp = mb2_smp_is_bsp,
    .start_ap = mb2_start_ap,
    .get_initrd = mb2_get_initrd,
};

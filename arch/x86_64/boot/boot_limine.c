#include "boot.h"
#include <limine.h>
#include <string.h>

/* ---- Limine boot requests ---- */

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_requests")))
volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_smp_request smp_request = {
    .id = LIMINE_SMP_REQUEST,
    .revision = 0,
    .response = NULL,
    .flags = LIMINE_SMP_X2APIC
};


__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST,
    .revision = 0,
    .response = NULL,
    .internal_module_count = 0,
    .internal_modules = NULL
};

/* ---- converted boot info ---- */

static boot_memmap_t g_limine_memmap;
static boot_framebuffer_t g_limine_fb;
static int g_limine_has_fb = 0;

static void limine_init(void) {
    struct limine_memmap_response *resp = (struct limine_memmap_response *)memmap_request.response;
    if (resp && resp->entries && resp->entry_count) {
        g_limine_memmap.entry_count = 0;
        for (u64 i = 0;
             i < resp->entry_count && g_limine_memmap.entry_count < BOOT_MAX_MEMMAP;
             i++) {
            struct limine_memmap_entry *e = resp->entries[i];
            boot_memmap_entry_t *d = &g_limine_memmap.entries[g_limine_memmap.entry_count++];
            d->base = e->base;
            d->length = e->length;
            d->type = e->type;
        }
    }

    struct limine_framebuffer_response *fbr = (struct limine_framebuffer_response *)framebuffer_request.response;
    if (fbr && fbr->framebuffer_count && fbr->framebuffers) {
        struct limine_framebuffer *fb = fbr->framebuffers[0];
        g_limine_has_fb = 1;
        g_limine_fb.address   = (u64)fb->address;
        g_limine_fb.pitch     = (u32)fb->pitch;
        g_limine_fb.width     = (u32)fb->width;
        g_limine_fb.height    = (u32)fb->height;
        g_limine_fb.bpp       = (u8)fb->bpp;
        g_limine_fb.memory_model = (u8)fb->memory_model;
    }
}

static int limine_has_framebuffer(void) {
    return g_limine_has_fb;
}

static void limine_get_framebuffer(boot_framebuffer_t *fb) {
    *fb = g_limine_fb;
}

static const boot_memmap_t *limine_get_memmap(void) {
    return &g_limine_memmap;
}

static u64 limine_hhdm_offset(void) {
    if (hhdm_request.response)
        return hhdm_request.response->offset;
    return 0xFFFFFFFF80000000ULL;
}

static u64 limine_heap_phys(void) {
    return 0x100000;
}

static int limine_get_initrd(const void **address_out, u64 *size_out) {
    if (!address_out || !size_out) return -1;
    struct limine_module_response *resp =
        (struct limine_module_response *)module_request.response;
    if (!resp || !resp->modules) return -1;
    for (u64 i = 0; i < resp->module_count; i++) {
        struct limine_file *f = resp->modules[i];
        if (!f || !f->address || !f->size || !f->path) continue;
        const char *path = (const char *)f->path;
        const char *name = path;
        const char *slash = path;
        while (*slash) {
            if (*slash == '/') name = slash + 1;
            slash++;
        }
        if (kstrcmp(name, "pinex.initrd") == 0) {
            *address_out = (const void *)f->address;
            *size_out = f->size;
            return 0;
        }
    }
    return -1;
}

/* ---- SMP ---- */

static struct limine_smp_info *limine_cpus[BOOT_MAX_CPUS];
static boot_cpu_t boot_cpus[BOOT_MAX_CPUS];
static int boot_smp_total = 0;

extern void ap_entry(void *arg);

static void limine_ap_entry(struct limine_smp_info *info) {
    ap_entry((void *)info->extra_argument);
}

static void limine_smp_init(void) {
    struct limine_smp_response *resp = (struct limine_smp_response *)smp_request.response;
    if (resp == NULL || resp->cpu_count < 1) {
        boot_smp_total = 0;
        return;
    }

    boot_smp_total = 0;
    for (u64 i = 0; i < resp->cpu_count; i++) {
        if (boot_smp_total >= BOOT_MAX_CPUS) break;
        struct limine_smp_info *cpu = resp->cpus[i];
        limine_cpus[boot_smp_total] = cpu;
        boot_cpus[boot_smp_total].lapic_id = cpu->lapic_id;
        boot_cpus[boot_smp_total].is_bsp =
            (cpu->lapic_id == resp->bsp_lapic_id) ? 1 : 0;
        boot_smp_total++;
    }
}

static int limine_smp_count(void) {
    return boot_smp_total;
}

static u32 limine_smp_lapic_id(int idx) {
    if (idx < 0 || idx >= boot_smp_total) return 0;
    return boot_cpus[idx].lapic_id;
}

static int limine_smp_is_bsp(int idx) {
    if (idx < 0 || idx >= boot_smp_total) return 0;
    return boot_cpus[idx].is_bsp;
}

static int limine_start_ap(int idx, void *arg) {
    if (idx < 0 || idx >= boot_smp_total) return -1;
    struct limine_smp_info *info = limine_cpus[idx];
    info->extra_argument = (u64)arg;
    info->goto_address = (limine_goto_address)limine_ap_entry;
    return 0;
}

const boot_backend_t boot_limine_backend = {
    .init = limine_init,
    .has_framebuffer = limine_has_framebuffer,
    .get_framebuffer = limine_get_framebuffer,
    .get_memmap = limine_get_memmap,
    .hhdm_offset = limine_hhdm_offset,
    .heap_phys = limine_heap_phys,
    .smp_init = limine_smp_init,
    .smp_count = limine_smp_count,
    .smp_lapic_id = limine_smp_lapic_id,
    .smp_is_bsp = limine_smp_is_bsp,
    .start_ap = limine_start_ap,
    .get_initrd = limine_get_initrd,
};

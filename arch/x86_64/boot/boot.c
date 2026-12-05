#include "boot.h"

/* Set by kernel_entry.asm: 0 = Limine, 1 = multiboot2 (GRUB). */
int g_boot_proto = 0;
u64 g_mb2_mbi = 0;

/* The multiboot2 backend is only linked into the GRUB (multiboot2) build; it
   is weak here so the Limine build does not pull in boot_multiboot2.o. */
extern const boot_backend_t boot_mb2_backend __attribute__((weak));

static const boot_backend_t *g_backend = NULL;

static const boot_backend_t *boot_backend(void) {
    if (g_backend == NULL)
        g_backend = (g_boot_proto == 1 && &boot_mb2_backend)
                        ? &boot_mb2_backend
                        : &boot_limine_backend;
    return g_backend;
}

void boot_init(void) {
    boot_backend()->init();
}

int boot_has_framebuffer(void) {
    return boot_backend()->has_framebuffer();
}

void boot_get_framebuffer(boot_framebuffer_t *fb) {
    boot_backend()->get_framebuffer(fb);
}

const boot_memmap_t *boot_get_memmap(void) {
    return boot_backend()->get_memmap();
}

u64 boot_hhdm_offset(void) {
    return boot_backend()->hhdm_offset();
}

u64 boot_heap_phys(void) {
    return boot_backend()->heap_phys();
}

void boot_smp_init(void) {
    boot_backend()->smp_init();
}

int boot_smp_count(void) {
    return boot_backend()->smp_count();
}

u32 boot_smp_lapic_id(int idx) {
    return boot_backend()->smp_lapic_id(idx);
}

int boot_smp_is_bsp(int idx) {
    return boot_backend()->smp_is_bsp(idx);
}

int boot_start_ap(int idx, void *arg) {
    return boot_backend()->start_ap(idx, arg);
}

int boot_get_initrd(const void **address_out, u64 *size_out) {
    if (!address_out || !size_out) return -1;
    return boot_backend()->get_initrd(address_out, size_out);
}

#ifndef BOOT_H
#define BOOT_H

#include <types.h>

#define BOOT_MAX_CPUS 16
#define BOOT_MAX_MEMMAP 256

#define BOOT_MEMMAP_USABLE                0
#define BOOT_MEMMAP_RESERVED              1
#define BOOT_MEMMAP_ACPI_RECLAIMABLE      2
#define BOOT_MEMMAP_ACPI_NVS              3
#define BOOT_MEMMAP_BAD                   4
#define BOOT_MEMMAP_BOOTLOADER_RECLAIMABLE 5
#define BOOT_MEMMAP_KERNEL_AND_MODULES    6

/* multiboot2 physical layout (must match linker script + boot32.asm) */
#define MB2_STUB_PHYS  0x100000ULL
#define MB2_KERN_PHYS  0x200000ULL
#define MB2_KERN_VMA   0xffffffff80000000ULL
#define MB2_PHYSMAP_BASE 0xffff888000000000ULL

typedef struct {
    u64 address;   /* virtual address of the framebuffer */
    u32 pitch;
    u32 width;
    u32 height;
    u8  bpp;
    u8  memory_model;
} boot_framebuffer_t;

typedef struct {
    u64 base;
    u64 length;
    u64 type;
} boot_memmap_entry_t;

typedef struct {
    int entry_count;
    boot_memmap_entry_t entries[BOOT_MAX_MEMMAP];
} boot_memmap_t;

typedef struct {
    u32 lapic_id;
    int is_bsp;
} boot_cpu_t;

typedef struct {
    int cpu_count;
    boot_cpu_t cpus[BOOT_MAX_CPUS];
} boot_smp_t;

/* Current boot protocol: 0 = Limine, 1 = multiboot2 (GRUB). */
extern int g_boot_proto;
extern u64 g_mb2_mbi;

/* Per-protocol backend. One file per backend defines its own implementation
   and exports a const boot_backend_t. A small dispatcher (boot.c) forwards
   the boot API to the backend selected by g_boot_proto. */
typedef struct {
    void (*init)(void);
    int (*has_framebuffer)(void);
    void (*get_framebuffer)(boot_framebuffer_t *fb);
    const boot_memmap_t *(*get_memmap)(void);
    u64 (*hhdm_offset)(void);
    u64 (*heap_phys)(void);
    void (*smp_init)(void);
    int (*smp_count)(void);
    u32 (*smp_lapic_id)(int idx);
    int (*smp_is_bsp)(int idx);
    int (*start_ap)(int idx, void *arg);
    int (*get_initrd)(const void **address_out, u64 *size_out);
} boot_backend_t;

extern const boot_backend_t boot_limine_backend;
extern const boot_backend_t boot_mb2_backend;

/* boot protocol init: must be called early in kernel_main before mm_init. */
void boot_init(void);
int boot_get_initrd(const void **address_out, u64 *size_out);

int  boot_has_framebuffer(void);
void boot_get_framebuffer(boot_framebuffer_t *fb);
const boot_memmap_t *boot_get_memmap(void);
u64  boot_hhdm_offset(void);
u64  boot_heap_phys(void);

/* SMP */
void boot_smp_init(void);
int  boot_smp_count(void);
u32  boot_smp_lapic_id(int idx);
int  boot_smp_is_bsp(int idx);
int  boot_start_ap(int idx, void *arg);

#endif

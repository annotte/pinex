#include "gdt.h"
#include <mm.h>
#include <string.h>
#include <vga.h>

typedef struct {
    u16 limit_low;
    u16 base_low;
    u8  base_mid;
    u8  access;
    u8  granularity;
    u8  base_high;
} __attribute__((packed)) gdt_entry_t;

typedef struct {
    u16 limit;
    u16 base_low;
    u8  base_mid;
    u8  flags;
    u8  granularity;
    u8  base_high;
    u32 base_upper;
    u32 reserved;
} __attribute__((packed)) tss_entry_t;

typedef struct {
    u16 limit;
    u64 base;
} __attribute__((packed)) gdtr_t;

typedef struct {
    u32 reserved0;
    u64 rsp[3];
    u64 reserved1;
    u64 ist[7];
    u32 reserved2;
    u32 reserved3;
    u16 reserved4;
    u16 iopb_offset;
} __attribute__((packed)) tss_t;

static tss_t tss __attribute__((aligned(16)));

static gdt_entry_t gdt[] __attribute__((aligned(16))) = {
    [0] = {0},                                                      
    [1] = { .limit_low = 0, .base_low = 0, .base_mid = 0,         
            .access = 0x9A, .granularity = 0x20, .base_high = 0 },
    [2] = { .limit_low = 0, .base_low = 0, .base_mid = 0,         
            .access = 0x92, .granularity = 0, .base_high = 0 },
    [3] = { .limit_low = 0, .base_low = 0, .base_mid = 0,         
            .access = 0xFA, .granularity = 0x20, .base_high = 0 },
    [4] = { .limit_low = 0, .base_low = 0, .base_mid = 0,         
            .access = 0xF2, .granularity = 0, .base_high = 0 },
    [5] = {0}, [6] = {0},                                          
};

static gdtr_t gdtr = {
    .limit = sizeof(gdt) - 1,
    .base = (u64)gdt,
};

static void tss_setup(void) {
    u64 tss_addr = (u64)&tss;
    kmemset(&tss, 0, sizeof(tss));
    tss.iopb_offset = sizeof(tss);

    tss.rsp[0] = 0;

    u32 base = (u32)(tss_addr & 0xFFFFFFFF);
    u32 base_hi = (u32)(tss_addr >> 32);

    gdt_entry_t *tss_entry = &gdt[5];
    tss_entry->limit_low = sizeof(tss) - 1;
    tss_entry->base_low  = base & 0xFFFF;
    tss_entry->base_mid  = (base >> 16) & 0xFF;
    tss_entry->access    = 0x89;
    tss_entry->granularity = 0;
    tss_entry->base_high = (base >> 24) & 0xFF;

    
    u32 *tss_high = (u32*)&gdt[6];
    tss_high[0] = base_hi;
    tss_high[1] = 0;
}

void gdt_init(void) {
    tss_setup();

    
    u64 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1 << 9) | (1 << 10);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");

    __asm__ volatile("lgdt %0" : : "m"(gdtr) : "memory");
    __asm__ volatile("mov %0, %%ss" : : "r"((u16)GDT_KERNEL_DATA) : "memory");
    __asm__ volatile("pushq %0; leaq 1f(%%rip), %%rax; pushq %%rax; retfq; 1:" : : "i"(GDT_KERNEL_CODE) : "rax", "memory");

    
    __asm__ volatile("ltr %0" : : "r"((u16)GDT_TSS) : "memory");

    
    __asm__ volatile("mov %0, %%ds" : : "r"((u16)GDT_KERNEL_DATA) : "memory");
    __asm__ volatile("mov %0, %%es" : : "r"((u16)GDT_KERNEL_DATA) : "memory");
    __asm__ volatile("mov %0, %%fs" : : "r"((u16)GDT_KERNEL_DATA) : "memory");
    __asm__ volatile("mov %0, %%gs" : : "r"((u16)GDT_KERNEL_DATA) : "memory");

    vga_putln("[GDT] Loaded with user segments", ATTR_DEFAULT);
}

void gdt_set_tss_rsp0(u64 rsp0) {
    tss.rsp[0] = rsp0;
}

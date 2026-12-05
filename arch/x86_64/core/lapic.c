#include <vga.h>
#include <types.h>
#include "paging.h"

#define LAPIC_VADDR 0xFFFFFFFFE0004000ULL

int lapic_ok = 0;
static int lapic_is_x2apic = 0;

static u64 rdmsr(u32 msr) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}

static void wrmsr(u32 msr, u64 val) {
    __asm__ volatile("wrmsr" : : "a"((u32)val), "d"((u32)(val >> 32)), "c"(msr));
}

u32 lapic_get_id(void) {
    u64 base = rdmsr(0x1B);
    if (base & (1ULL << 10)) {
        return (u32)rdmsr(0x802);
    } else {
        volatile u32 *l = (volatile u32 *)LAPIC_VADDR;
        return l[0x20 / 4] >> 24;
    }
}

int lapic_init(u64 pml4_phys) {
    u64 base = rdmsr(0x1B);

    if (base & (1ULL << 10)) {
        wrmsr(0x80F, 0x1FF);
        wrmsr(0x808, 0);
        wrmsr(0x832, 0x10000);
        wrmsr(0x835, 0x700);
        wrmsr(0x836, 0x10000);
        lapic_is_x2apic = 1;
        lapic_ok = 1;
        vga_putln("[LAPIC] x2APIC mode OK", ATTR_DEFAULT);
        return 1;
    }

    u64 flags = PAGE_PRESENT | PAGE_WRITE | (1ULL << 4);
    paging_map_page(pml4_phys, LAPIC_VADDR, base & 0xFFFFF000, flags);

    volatile u32 *l = (volatile u32 *)LAPIC_VADDR;
    l[0x320 / 4] = 0x10000;
    l[0xF0 / 4] = 0x1FF;
    l[0x80 / 4] = 0;
    l[0x350 / 4] = 0x700;
    l[0x360 / 4] = 0x10000;
    l[0x370 / 4] = 0x10000;
    lapic_ok = 1;
    vga_putln("[LAPIC] xAPIC mode OK", ATTR_DEFAULT);
    return 1;
}

void lapic_disable(void) {
    u64 base = rdmsr(0x1B);
    if (!(base & (1ULL << 11)))
        return;
    wrmsr(0x1B, base & ~((1ULL << 11) | (1ULL << 10)));
    lapic_ok = 0;
    vga_putln("[LAPIC] disabled, PIC fallback", ATTR_DEFAULT);
}

void lapic_eoi(void) {
    if (!lapic_ok)
        return;
    if (lapic_is_x2apic)
        wrmsr(0x80B, 0);
    else
        *(volatile u32 *)(LAPIC_VADDR + 0xB0) = 0;
}

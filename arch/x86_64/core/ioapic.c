#include <vga.h>
#include <types.h>
#include <io.h>
#include "paging.h"

#define IOAPIC_PHYS  0xFEC00000ULL
#define IOAPIC_VADDR 0xFFFFFFFFE0000000ULL

#define IOREGSEL 0x00
#define IOREGWIN 0x10

#define IOAPIC_VER   0x01
#define IOAPIC_REDTBL 0x10

#define MASKED (1ULL << 16)

int ioapic_init(u64 pml4_phys) {
    u64 flags = PAGE_PRESENT | PAGE_WRITE | (1ULL << 4);

    paging_map_page(pml4_phys, IOAPIC_VADDR, IOAPIC_PHYS, flags);

    volatile u32 *io = (volatile u32*)IOAPIC_VADDR;

    io[IOREGSEL / 4] = IOAPIC_VER;
    u32 ver = io[IOREGWIN / 4];
    if (ver == 0xFFFFFFFF || ver == 0) {
        vga_putln("[IOAPIC] not present, using PIC", ATTR_WARN);
        return 0;
    }
    u8 max_redir = (u8)((ver >> 16) & 0xFF);

    u32 b, d;
    __asm__ volatile("cpuid" : "=b"(b), "=d"(d) : "a"(1), "c"(0));
    u32 lapic_id = (u32)(b >> 24);

    u32 dest = lapic_id & 0xFF;

    /* Mask every entry first */
    for (int i = 0; i <= max_redir; i++) {
        u64 e = MASKED;
        io[IOREGSEL / 4] = IOAPIC_REDTBL + i * 2;
        io[IOREGWIN / 4] = (u32)e;
        io[IOREGSEL / 4] = IOAPIC_REDTBL + i * 2 + 1;
        io[IOREGWIN / 4] = (u32)(e >> 32);
    }

    /* PIT comes through the 8259 PIC on this board (old version worked via
       PIC). The 8259 output feeds the I/O APIC cascade (INTIN2). Route it to
       vector 0x20, unmasked (edge, active-high). */
    u64 entry_pit = 0x20 | ((u64)dest << 56);
    io[IOREGSEL / 4] = IOAPIC_REDTBL + 2;
    io[IOREGWIN / 4] = (u32)entry_pit;
    io[IOREGSEL / 4] = IOAPIC_REDTBL + 3;
    io[IOREGWIN / 4] = (u32)(entry_pit >> 32);

    u64 entry_mouse = 0x2C | ((u64)dest << 56);
    io[IOREGSEL / 4] = IOAPIC_REDTBL + 12 * 2;
    io[IOREGWIN / 4] = (u32)entry_mouse;
    io[IOREGSEL / 4] = IOAPIC_REDTBL + 12 * 2 + 1;
    io[IOREGWIN / 4] = (u32)(entry_mouse >> 32);

    /* INTIN0 (direct PIT line) and INTIN1 (KBD) stay masked: keyboard is
       polled, and routing both INTIN0 and the 8259 cascade would double-tick */

    vga_putln("[IOAPIC] PIT via 8259 cascade(INTIN2)=0x20, mouse INTIN12=0x2C, INTIN0/INTIN1 masked", ATTR_DEFAULT);
    return 1;
}


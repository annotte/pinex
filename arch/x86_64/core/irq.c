// arch/x86_64/core/irq.c
// Generic IRQ dispatch + I/O APIC routing helpers.
// Device drivers register a handler via irq_register(); the shared asm stub
// (generic_irqN_handler) pushes the IRQ number and calls irq_dispatch().
#include <irq.h>
#include <io.h>
#include <vga.h>
#include <types.h>
#include "paging.h"
#include "interrupts.h"

extern int lapic_ok;

#define IOAPIC_PHYS   0xFEC00000ULL
#define IOAPIC_VADDR  0xFFFFFFFFE0000000ULL
#define IOREGSEL      0x00
#define IOREGWIN      0x10
#define IOAPIC_REDTBL 0x10
#define MASKED        (1ULL << 16)

static irq_handler_t g_handlers[IRQ_MAX];

void irq_register(int irq, irq_handler_t handler) {
    if (irq < 0 || irq >= IRQ_MAX) return;
    g_handlers[irq] = handler;
}

void irq_dispatch(int irq) {
    if (irq >= 0 && irq < IRQ_MAX && g_handlers[irq])
        g_handlers[irq]();
}

int irq_route_ioapic(int irq) {
    volatile u32 *io = (volatile u32*)IOAPIC_VADDR;

    /* Sanity check the IOAPIC is mapped/working. */
    io[IOREGSEL / 4] = IOAPIC_REDTBL + irq * 2;
    u32 lo = io[IOREGWIN / 4];
    io[IOREGSEL / 4] = IOAPIC_REDTBL + irq * 2;
    io[IOREGWIN / 4] = lo;
    if (lo == 0xFFFFFFFF) return -1;

    u32 b, d;
    __asm__ volatile("cpuid" : "=b"(b), "=d"(d) : "a"(1), "c"(0));
    u32 lapic_id = (u32)(b >> 24);
    u32 dest = lapic_id & 0xFF;

    u64 vec = (IRQ_BASE + irq) | ((u64)dest << 56);
    io[IOREGSEL / 4] = IOAPIC_REDTBL + irq * 2;
    io[IOREGWIN / 4] = (u32)vec;
    io[IOREGSEL / 4] = IOAPIC_REDTBL + irq * 2 + 1;
    io[IOREGWIN / 4] = (u32)(vec >> 32);

    return 0;
}

/* Unmask the legacy PIC line so the PIC-fallback path also works. */
void irq_unmask_pic(int irq) {
    PIC_unmask_irq((u8)irq);
}

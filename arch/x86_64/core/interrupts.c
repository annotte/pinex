#include "interrupts.h"
#include <vga.h>
#include "../../include/io.h"
#include "timer.h"

static idt_entry_t idt[256];
static idtr_t idtr;

extern void irq0_handler(void);
extern void irq1_handler(void);
extern void irq12_handler(void);
extern void generic_irq2_handler(void);
extern void generic_irq3_handler(void);
extern void generic_irq4_handler(void);
extern void generic_irq5_handler(void);
extern void generic_irq6_handler(void);
extern void generic_irq7_handler(void);
extern void generic_irq8_handler(void);
extern void generic_irq9_handler(void);
extern void generic_irq10_handler(void);
extern void generic_irq11_handler(void);
extern void generic_irq13_handler(void);
extern void generic_irq14_handler(void);
extern void generic_irq15_handler(void);
extern void isr0(void);
extern void isr6(void);
extern void isr8(void);
extern void isr13(void);
extern void isr14(void);
extern void syscall_entry(void);
extern void spurious_handler(void);

#define PIC1        0x20
#define PIC2        0xA0
#define PIC1_DATA   (PIC1 + 1)
#define PIC2_DATA   (PIC2 + 1)
#define KERNEL_CS   0x08

void idt_set_entry(u8 vector, u64 handler, u8 flags) {
    idt[vector].offset_low  = (u16)(handler & 0xFFFF);
    idt[vector].selector    = KERNEL_CS;
    idt[vector].ist         = 0;
    idt[vector].type_attr   = flags;
    idt[vector].offset_mid  = (u16)((handler >> 16) & 0xFFFF);
    idt[vector].offset_high = (u32)(handler >> 32);
    idt[vector].zero        = 0;
}

void idt_init(void) {
    for (int i = 0; i < 256; i++)
        idt_set_entry((u8)i, (u64)spurious_handler, 0x8E);

    idt_set_entry(0,  (u64)isr0,  0x8E);
    idt_set_entry(6,  (u64)isr6,  0x8E);
    idt_set_entry(8,  (u64)isr8,  0x8E);
    idt_set_entry(13, (u64)isr13, 0x8E);
    idt_set_entry(14, (u64)isr14, 0x8E);
    idt_set_entry(32, (u64)irq0_handler, 0x8E);
    idt_set_entry(33, (u64)irq1_handler, 0x8E);

    /* Generic device-IRQ stubs: IRQ2-15 routed to irq_dispatch().
       IRQ12 (mouse) keeps its dedicated handler below. */
    idt_set_entry(34, (u64)generic_irq2_handler,   0x8E);
    idt_set_entry(35, (u64)generic_irq3_handler,   0x8E);
    idt_set_entry(36, (u64)generic_irq4_handler,   0x8E);
    idt_set_entry(37, (u64)generic_irq5_handler,   0x8E);
    idt_set_entry(38, (u64)generic_irq6_handler,   0x8E);
    idt_set_entry(39, (u64)generic_irq7_handler,   0x8E);
    idt_set_entry(40, (u64)generic_irq8_handler,   0x8E);
    idt_set_entry(41, (u64)generic_irq9_handler,   0x8E);
    idt_set_entry(42, (u64)generic_irq10_handler,  0x8E);
    idt_set_entry(43, (u64)generic_irq11_handler,  0x8E);
    idt_set_entry(45, (u64)generic_irq13_handler,  0x8E);
    idt_set_entry(46, (u64)generic_irq14_handler,  0x8E);
    idt_set_entry(47, (u64)generic_irq15_handler,  0x8E);

    idt_set_entry(44, (u64)irq12_handler, 0x8E);
    idt_set_entry(0x80, (u64)syscall_entry, 0xEF);

    idtr.limit = sizeof(idt) - 1;
    idtr.base  = (u64)&idt[0];
    __asm__ volatile("lidt %0" : : "m"(idtr));

    vga_putln("IDT loaded (syscall @ 0x80, DPL=3)", ATTR_DEFAULT);
}

void PIC_remap(int offset1, int offset2) {
    u8 mask1 = inb(PIC1_DATA);
    u8 mask2 = inb(PIC2_DATA);
    outb(PIC1, 0x11); io_wait();
    outb(PIC2, 0x11); io_wait();
    outb(PIC1_DATA, (u8)offset1); io_wait();
    outb(PIC2_DATA, (u8)offset2); io_wait();
    outb(PIC1_DATA, 4); io_wait();
    outb(PIC2_DATA, 2); io_wait();
    outb(PIC1_DATA, 0x01); io_wait();
    outb(PIC2_DATA, 0x01); io_wait();
    outb(PIC1_DATA, mask1); io_wait();
    outb(PIC2_DATA, mask2); io_wait();
    vga_putln("PIC remapped", ATTR_DEFAULT);
}

void PIC_mask_all(void) { outb(PIC1_DATA, 0xFF); io_wait(); outb(PIC2_DATA, 0xFF); io_wait(); }

void PIC_unmask_irq(u8 irq) {
    u16 port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    u8  line = (irq < 8) ? irq : irq - 8;
    outb(port, inb(port) & ~(1u << line));
    io_wait();
}

void PIC_sendEOI(u8 irq) {
    if (irq >= 8) outb(PIC2, 0x20);
    outb(PIC1, 0x20);
}

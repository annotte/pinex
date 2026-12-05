
#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include "types.h"

void arch_init_interrupts(void);
void arch_enable_irq(int irq);
void arch_disable_irq(int irq);
void arch_register_isr(int irq, void (*handler)(void));

#ifndef __x86_64__

void idt_init(void);
void idt_set_entry(u8 vector, u64 handler, u8 flags);
void PIC_remap(int offset1, int offset2);
void PIC_mask_all(void);
void PIC_unmask_irq(u8 irq);
void PIC_sendEOI(u8 irq);

typedef struct {
    u16 limit;
    u64 base;
} __attribute__((packed)) idtr_t;

typedef struct {
    u16 offset_low;
    u16 selector;
    u8  ist;
    u8  type_attr;
    u16 offset_mid;
    u32 offset_high;
    u32 zero;
} __attribute__((packed)) idt_entry_t;

#endif

#endif

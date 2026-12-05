
#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include "types.h"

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

void idt_init(void);
void idt_set_entry(u8 vector, u64 handler, u8 flags);
void PIC_remap(int offset1, int offset2);
void PIC_mask_all(void);
void PIC_unmask_irq(u8 irq);
void PIC_sendEOI(u8 irq);

int  lapic_init(u64 pml4_phys);
void lapic_disable(void);
void lapic_eoi(void);
u32  lapic_get_id(void);

#endif

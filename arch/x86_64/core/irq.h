#ifndef IRQ_H
#define IRQ_H

#include <types.h>

#define IRQ_BASE 0x20

/* Max number of routable IRQ lines we keep a table slot for (0-15 = PIC lines). */
#define IRQ_MAX    16

typedef void (*irq_handler_t)(void);

/* Register a handler for a device IRQ line (0-15). irq number is the
   legacy PIC line (e.g. AC97 uses IRQ5, mouse IRQ12). */
void irq_register(int irq, irq_handler_t handler);

/* Dispatch entry called from the generic asm stub. */
void irq_dispatch(int irq);

/* Program the I/O APIC redirection table entry for `irq` to deliver at
   vector = IRQ_BASE + irq, edge-triggered, unmasked, to the BSP. */
int irq_route_ioapic(int irq);

/* Unmask a legacy 8259 PIC line (used in the non-APIC fallback path). */
void irq_unmask_pic(int irq);

/* Generic asm stub addresses for device IRQs (2-15). */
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

#endif


#include "interrupts.h"

void arch_init_interrupts(void) {
}

void arch_enable_irq(int irq) {
    (void)irq;
}

void arch_disable_irq(int irq) {
    (void)irq;
}

void arch_register_isr(int irq, void (*handler)(void)) {
    (void)irq;
    (void)handler;
}
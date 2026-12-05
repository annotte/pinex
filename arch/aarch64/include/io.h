
#ifndef IO_H
#define IO_H
#include "types.h"

static inline void outb(u16 port, u8 val) {
    (void)port; (void)val;
}
static inline u8 inb(u16 port) {
    (void)port;
    return 0;
}
static inline void outw(u16 port, u16 val) {
    (void)port; (void)val;
}
static inline u16 inw(u16 port) {
    (void)port;
    return 0;
}
static inline void io_wait(void) {
    for (volatile int i = 1000; i > 0; i--);
}
static inline void cli(void) {
    __asm__ volatile("msr daifset, #3" : : : "memory");
}
static inline void sti(void) {
    __asm__ volatile("msr daifclr, #3" : : : "memory");
}
static inline void wfi(void) {
    __asm__ volatile("wfi");
}
static inline void halt_forever(void) {
    for (;;) wfi();
}
static inline u64 read_tcr(void) {
    u64 val;
    __asm__ volatile("mrs %0, tcr_el1" : "=r"(val));
    return val;
}
static inline u64 read_mair(void) {
    u64 val;
    __asm__ volatile("mrs %0, mair_el1" : "=r"(val));
    return val;
}

#endif
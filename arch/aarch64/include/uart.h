
#ifndef UART_H
#define UART_H

#include "include/types.h"

#define UART0_BASE 0x09000000

static inline void uart_putc(char c) {
    volatile u32* uart = (volatile u32*)UART0_BASE;
    while (uart[5] & 0x20);
    uart[0] = (u8)c;
}

static inline void uart_puts(const char* s) {
    while (*s) {
        uart_putc(*s++);
    }
}

static inline void uart_init(void) {
    volatile u32* uart = (volatile u32*)UART0_BASE;
    uart[1] = 0;
    uart[2] = 0;
    uart[3] = 0x80;
    uart[1] = 3;
    uart[3] = 0;
}

#endif
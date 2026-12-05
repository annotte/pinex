#include "syscall.h"

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    write(1, s, n);
}

static unsigned long parse_ms(const char *s) {
    unsigned long v = 0;
    if (!s || !*s) return 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        v = v * 10 + (unsigned long)(*s - '0');
        if (v > 3600000UL) return 0;
        s++;
    }
    return v;
}

static long hold_main(long argc, char **argv) {
    unsigned long ms = argc > 1 ? parse_ms(argv[1]) : 5000;
    if (!ms) {
        write_s("usage: hold <milliseconds>\n");
        return 1;
    }
    sleep((unsigned)ms);
    write_s("hold: done\n");
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call hold_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

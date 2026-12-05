#include "syscall.h"

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static long parse_octal(const char *s) {
    long v = 0;
    while (*s >= '0' && *s <= '7') { v = v * 8 + (*s - '0'); s++; }
    return v;
}

static long chmod_main(long argc, char **argv) {
    if (argc < 3) {
        write_s("usage: chmod <mode> <file>\n");
        return 1;
    }
    long oct = parse_octal(argv[1]);
    if (oct < 0) {
        write_s("chmod: invalid mode\n");
        return 1;
    }
    

    long r = syscall(SYS_CHMOD, (long)argv[2], oct, 0);
    if (r < 0) {
        write_s("chmod: failed (permission denied or not found)\n");
        return 1;
    }
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call chmod_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
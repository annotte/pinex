#include "syscall.h"

static void write_s(const char *s) {
    unsigned long n = 0; while (s[n]) n++;
    syscall(SYS_WRITE, 1, (long)s, n);
}

static long cp_main(long argc, char **argv) {
    if (argc < 3) {
        write_s("usage: cp <src> <dst>\n");
        return 1;
    }
    int in = syscall(SYS_OPEN, (long)argv[1], O_RDONLY, 0);
    if (in < 0) { write_s("cp: cannot open src\n"); return 1; }

    int out = syscall(SYS_OPEN, (long)argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { write_s("cp: cannot create dst\n"); syscall(SYS_CLOSE, in,0,0); return 1; }

    char buf[4096];
    for (;;) {
        long n = syscall(SYS_READ, in, (long)buf, sizeof(buf));
        if (n <= 0) break;
        syscall(SYS_WRITE, out, (long)buf, n);
    }
    syscall(SYS_CLOSE, in,0,0);
    syscall(SYS_CLOSE, out,0,0);
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call cp_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
#include "syscall.h"

static long whoami_main(long argc, char **argv) {
    (void)argc; (void)argv;
    char name[32];
    long r = syscall(SYS_USERNAME, (long)name, sizeof(name), 0);
    if (r < 0) {
        syscall(SYS_WRITE, 1, (long)"unknown\n", 8);
        return 0;
    }
    unsigned long len = 0;
    while (name[len]) len++;
    syscall(SYS_WRITE, 1, (long)name, len);
    syscall(SYS_WRITE, 1, (long)"\n", 1);
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call whoami_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
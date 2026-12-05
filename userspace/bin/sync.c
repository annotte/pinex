#include "syscall.h"

static long run(long argc, char **argv) {
    (void)argc;
    (void)argv;
    long rc = syscall(SYS_STORAGE_SYNC, 0, 0, 0);
    if (rc < 0) {
        const char *msg = "sync: one or more block devices failed to flush\n";
        write(2, msg, strlen(msg));
        return 1;
    }
    const char *msg = "sync: block device caches flushed\n";
    write(1, msg, strlen(msg));
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call run\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

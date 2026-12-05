#include "syscall.h"

static long run(long argc, char **argv) {
    if (argc != 2) {
        write(1, "usage: umount <directory>\n", strlen("usage: umount <directory>\n"));
        return 1;
    }

    long r = syscall(SYS_UMOUNT, (long)argv[1], 0, 0);
    if (r < 0) {
        write(1, "umount: failed (mount not found or flush failed)\n", strlen("umount: failed (mount not found or flush failed)\n"));
        return 1;
    }
    write(1, "umount: unmounted\n", strlen("umount: unmounted\n"));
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

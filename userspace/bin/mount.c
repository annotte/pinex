#include "syscall.h"

static void write_s(const char *s) {
    write(1, s, strlen(s));
}

static void usage(void) {
    write_s("usage: mount <device> <directory> [fstype]\n");
}

static long run(long argc, char **argv) {
    if (argc < 3 || argc > 4) {
        usage();
        return 1;
    }

    /* Partition discovery is explicitly deferred to userspace-triggered I/O. */
    if (syscall(SYS_STORAGE_SCAN, 0, 0, 0) < 0) {
        write_s("mount: storage scan failed\n");
        return 1;
    }

    long r = syscall(
        SYS_MOUNT,
        (long)argv[1],
        (long)argv[2],
        argc >= 4 ? (long)argv[3] : 0
    );

    if (r < 0) {
        write_s("mount: failed (check device, filesystem and mount point)\n");
        return 1;
    }

    write_s("mount: mounted ");
    write_s(argv[1]);
    write_s(" on ");
    write_s(argv[2]);
    write_s("\n");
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

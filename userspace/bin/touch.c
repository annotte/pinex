#include "syscall.h"

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    write(1, s, n);
}

static long run(long argc, char **argv) {
    if (argc < 2) {
        write_s("usage: touch <file>...\n");
        return 1;
    }
    int fail = 0;
    for (long i = 1; i < argc; i++) {
        const char *path = argv[i];
        int fd = open(path, O_WRONLY | O_CREAT);
        if (fd < 0) {
            write_s("touch: cannot create '");
            write_s(path);
            write_s("'\n");
            fail = 1;
            continue;
        }
        close(fd);
    }
    return fail;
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

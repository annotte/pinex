#include "syscall.h"

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static void cat_fd(int fd) {
    char buf[512];
    for (;;) {
        long n = syscall(SYS_READ, fd, (long)buf, sizeof(buf));
        if (n <= 0) break;
        if (syscall(SYS_WRITE, 1, (long)buf, n) < 0) break;
    }
}

static long cat_main(long argc, char **argv) {
    /* POSIX-like cat behavior: no operands means copy stdin to stdout.
       This is also what makes shell pipelines such as `echo hi | cat` useful. */
    if (argc <= 1) {
        cat_fd(0);
        return 0;
    }

    for (long i = 1; i < argc; i++) {
        const char *path = argv[i];
        int fd = syscall(SYS_OPEN, (long)path, O_RDONLY, 0);
        if (fd < 0) {
            write_s("cat: ");
            write_s(path);
            write_s(": No such file or directory\n");
            continue;
        }
        cat_fd(fd);
        syscall(SYS_CLOSE, fd, 0, 0);
    }
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call cat_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

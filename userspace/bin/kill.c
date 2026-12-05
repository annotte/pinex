#include "syscall.h"

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    write(1, s, n);
}

static void write_err(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    write(2, s, n);
}

long atol(const char *s);

static long run(long argc, char **argv) {
    if (argc < 2) {
        write_s("usage: kill [-signal] <pid>\n");
        return 1;
    }
    int sig = 9;
    int fail = 0;
    for (long i = 1; i < argc; i++) {
        const char *s = argv[i];
        if (s[0] == '-') {
            sig = (int)atol(s + 1);
            if (sig <= 0) sig = 9;
            continue;
        }
        long pid = atol(s);
        if (pid <= 0) {
            write_err("kill: invalid pid '");
            write_err(s);
            write_err("'\n");
            fail = 1;
            continue;
        }
        long r = syscall(SYS_KILL, pid, sig, 0);
        if (r < 0) {
            write_err("kill: no such process: ");
            write_err(s);
            write_err("\n");
            fail = 1;
        }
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
#include "syscall.h"

#define SUDO_ARGS_MAX 16

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static void write_s2(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 2, (long)s, len);
}

static int read_c(int fd) {
    char c;
    int n = syscall(SYS_READ, fd, (long)&c, 1);
    if (n <= 0) return -1;
    return (unsigned char)c;
}

static void read_pass(int fd, char *out, int max) {
    int i = 0;
    for (;;) {
        int c = read_c(fd);
        if (c < 0) break;
        if (c == '\n' || c == '\r') break;
        if (i < max - 1) out[i++] = (char)c;
    }
    out[i] = 0;
}

static long sudo_main(long argc, char **argv) {
    if (argc < 2) {
        write_s2("usage: sudo <command> [args...]\n");
        return 1;
    }

    int fd = syscall(SYS_OPEN, (long)"/dev/tty0", 0, 0);
    if (fd < 0) fd = syscall(SYS_OPEN, (long)"/dev/com1", 0, 0);
    if (fd < 0) fd = 0;

    write_s("[sudo] password for root: ");
    char pass[64];
    read_pass(fd, pass, sizeof(pass));
    write_s("\n");

    long r = syscall(SYS_SUDO, (long)pass, 0, 0);
    if (r < 0) {
        write_s2("sudo: incorrect password\n");
        syscall(SYS_EXIT, 1, 0, 0);
        return 1;
    }

    char *cmd_argv[SUDO_ARGS_MAX];
    int i;
    for (i = 0; i + 1 < argc && i + 1 < SUDO_ARGS_MAX; i++)
        cmd_argv[i] = argv[i + 1];
    cmd_argv[i] = 0;

    char exe[128];
    const char *cmd0 = cmd_argv[0];
    if (cmd0 && cmd0[0] == '/') {
        unsigned long n = 0;
        while (cmd0[n] && n < sizeof(exe) - 1) { exe[n] = cmd0[n]; n++; }
        exe[n] = 0;
    } else {
        unsigned long n = 0;
        const char *p = "/bin/";
        while (*p) exe[n++] = *p++;
        if (cmd0) {
            while (*cmd0 && n < sizeof(exe) - 1) exe[n++] = *cmd0++;
        }
        exe[n] = 0;
    }

    syscall(SYS_EXEC, (long)exe, (long)cmd_argv, 0);
    write_s2("sudo: cannot execute ");
    write_s2(exe);
    write_s2("\n");
    syscall(SYS_EXIT, 127, 0, 0);
    return 127;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call sudo_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

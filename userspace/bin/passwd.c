#include "syscall.h"

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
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

static long passwd_main(long argc, char **argv) {
    (void)argc; (void)argv;

    long euid = syscall(SYS_GETEUID, 0, 0, 0);

    int fd = syscall(SYS_OPEN, (long)"/dev/tty0", 0, 0);
    if (fd < 0) fd = syscall(SYS_OPEN, (long)"/dev/com1", 0, 0);
    if (fd < 0) fd = 0;

    char oldpass[64], newpass[64], confirm[64];

    if (euid != 0) {
        write_s("Current password: ");
        read_pass(fd, oldpass, sizeof(oldpass));
        write_s("\n");
    } else {
        oldpass[0] = 0;
    }

    write_s("New password: ");
    read_pass(fd, newpass, sizeof(newpass));
    write_s("\n");
    write_s("Retype new password: ");
    read_pass(fd, confirm, sizeof(confirm));
    write_s("\n");

    if (newpass[0] == 0 || strcmp(newpass, confirm) != 0) {
        write_s("passwd: passwords do not match or empty\n");
        return 1;
    }

    long r = syscall(SYS_CHPASS, (long)oldpass, (long)newpass, 0);
    if (r < 0) {
        write_s("passwd: authentication failure\n");
        return 1;
    }
    write_s("passwd: password updated successfully\n");
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call passwd_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
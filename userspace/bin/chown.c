#include "syscall.h"

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static long parse_dec(const char *s) {
    long v = 0;
    if (!s || !*s) return -1;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static long chown_main(long argc, char **argv) {
    if (argc < 3) {
        write_s("usage: chown <uid>:<gid> <file>\n");
        return 1;
    }
    const char *spec = argv[1];
    const char *colon = 0;
    const char *p = spec;
    while (*p) { if (*p == ':') colon = p; p++; }
    if (!colon) {
        write_s("chown: expected uid:gid\n");
        return 1;
    }
    char ubuf[16], gbuf[16];
    long ul = colon - spec;
    if (ul >= 16) ul = 15;
    int i;
    for (i = 0; i < ul; i++) ubuf[i] = spec[i];
    ubuf[i] = 0;
    for (i = 0; colon[1 + i] && i < 15; i++) gbuf[i] = colon[1 + i];
    gbuf[i] = 0;
    long uid = parse_dec(ubuf);
    long gid = parse_dec(gbuf);
    if (uid < 0 || gid < 0) {
        write_s("chown: invalid uid or gid\n");
        return 1;
    }
    long r = syscall(SYS_CHOWN, (long)argv[2], uid, gid);
    if (r < 0) {
        write_s("chown: operation not permitted or not found\n");
        return 1;
    }
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call chown_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
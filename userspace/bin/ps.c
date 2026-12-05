#include "syscall.h"

struct taskinfo {
    unsigned long t_pid;
    unsigned long t_ppid;
    unsigned long t_state;
    char t_name[64];
};

static void write_c(char c) { syscall(SYS_WRITE, 1, (long)&c, 1); }

static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static void write_digit(unsigned long v) {
    char tmp[24];
    int i = 0;
    if (v == 0) { tmp[i++] = '0'; }
    while (v > 0) { tmp[i++] = '0' + (v % 10); v /= 10; }
    while (i > 0) write_c(tmp[--i]);
}

static const char *state_name(unsigned long s) {
    switch (s) {
        case 0: return "created";
        case 1: return "ready";
        case 2: return "running";
        case 3: return "sleeping";
        case 4: return "zombie";
        case 6: return "stopped";
        default: return "unknown";
    }
}

static long ps_main(long argc, char **argv) {
    (void)argc; (void)argv;
    struct taskinfo buf[16];
    long n = syscall(SYS_TASKLIST, (long)buf, 16, 0);
    write_s("  PID  PPID STATE      NAME\n");
    for (long i = 0; i < n; i++) {
        write_s(" ");
        write_digit(buf[i].t_pid);
        write_s("   ");
        write_digit(buf[i].t_ppid);
        write_s("  ");
        write_s(state_name(buf[i].t_state));
        int pad = 11;
        unsigned long sl = 0;
        while (state_name(buf[i].t_state)[sl]) sl++;
        while (pad > sl) { write_c(' '); pad--; }
        write_s(buf[i].t_name);
        write_c('\n');
    }
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call ps_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

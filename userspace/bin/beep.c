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
    long freq = 440;
    long ms = 200;

    if (argc >= 2) freq = atol(argv[1]);
    if (argc >= 3) ms = atol(argv[2]);

    long r = syscall(SYS_AUDIO_TONE, freq, ms, 0);
    if (r < 0) {
        write_err("beep: audio unavailable (no AC97 controller detected)\n");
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
        "call run\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

#include "syscall.h"

static void print_u64(unsigned long v) {
    char b[32];
    int n = 0;
    if (v == 0) { write(1, "0", 1); return; }
    while (v && n < (int)sizeof(b)) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n) write(1, &b[--n], 1);
}

static long run(long argc, char **argv) {
    (void)argc; (void)argv;
    long sr = syscall(SYS_STORAGE_SCAN, 0, 0, 0);
    if (sr < 0) {
        const char *msg = "blkid: storage scan failed\n";
        write(1, msg, strlen(msg));
        return 1;
    }

    const char *header = "NAME                             TYPE       START       SECTORS\n";
    const char *rule = "---------------------------------------------------------------\n";
    write(1, header, strlen(header));
    write(1, rule, strlen(rule));

    int shown = 0;
    for (int i = 0; i < 64; i++) {
        struct pinex_blkinfo info;
        long r = syscall(SYS_BLKID, i, (long)&info, 0);
        if (r == -2) break;
        if (r < 0) continue;

        write(1, info.name, strlen(info.name));
        if (info.kind == PINEX_DEVICE_KIND_PARTITION) {
            write(1, " (part)", 7);
        }
        write(1, "\t", 1);
        write(1, info.fstype[0] ? info.fstype : "disk", info.fstype[0] ? strlen(info.fstype) : 4);
        write(1, "\t", 1);
        print_u64(info.start_lba);
        write(1, "\t", 1);
        print_u64(info.sector_count);
        write(1, "\n", 1);
        shown++;
    }

    if (!shown) {
        const char *msg = "blkid: no block devices found\n";
        write(1, msg, strlen(msg));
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

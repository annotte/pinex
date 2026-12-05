#include "syscall.h"

static void ls_dir(const char *path) {
    int fd = open(path, 0);
    if (fd < 0) {
        write(1, "ls: cannot open '", 17);
        unsigned long n = 0;
        while (path[n]) n++;
        write(1, path, n);
        write(1, "'\n", 2);
        exit(1);
    }

    struct dirent { unsigned long d_ino; char d_name[64]; };
    char buf[4096];
    unsigned pos = 0;
    for (;;) {
        struct dirent d;
        long r = syscall(SYS_GETDENTS, fd, (long)&d, 0);
        if (r <= 0) break;
        unsigned len = 0;
        while (d.d_name[len]) len++;
        if (pos + len + 2 > sizeof(buf)) {
            write(1, buf, pos);
            pos = 0;
        }
        unsigned i;
        for (i = 0; i < len; i++) buf[pos++] = d.d_name[i];
        buf[pos++] = '\n';
    }
    if (pos) write(1, buf, pos);
    close(fd);
}

static long ls_main(long argc, char **argv) {
    char cwd[256];
    const char *path;

    if (argc > 1 && argv[1] && argv[1][0]) {
        path = argv[1];
    } else {
        long r = syscall(SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
        if (r < 0) {
            cwd[0] = '/';
            cwd[1] = 0;
        }
        path = cwd;
    }

    ls_dir(path);
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call ls_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}

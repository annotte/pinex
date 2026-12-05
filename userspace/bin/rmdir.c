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

static void write_err_path(const char *path, const char *msg) {
    write_err("rmdir: failed to remove '");
    write_err(path);
    write_err("': ");
    write_err(msg);
    write_err("\n");
}

static int path_type(const char *path) {
    struct stat st;
    if (stat(path, &st) < 0) return -1;
    return (st.st_mode & 0xF000) == 0x2000 ? 1 : 0;
}

static long run(long argc, char **argv) {
    if (argc < 2) {
        write_s("usage: rmdir <dir>...\n");
        return 1;
    }
    int fail = 0;
    for (long i = 1; i < argc; i++) {
        const char *path = argv[i];
        if (path[0] == '.' && (path[1] == 0 || (path[1] == '.' && path[2] == 0))) {
            write_err_path(path, "invalid argument");
            fail = 1;
            continue;
        }
        int t = path_type(path);
        if (t < 0) {
            write_err_path(path, "No such file or directory");
            fail = 1;
            continue;
        }
        if (t == 0) {
            write_err_path(path, "Not a directory");
            fail = 1;
            continue;
        }
        long r = syscall(SYS_UNLINK, (long)path, 0, 0);
        if (r < 0) {
            write_err_path(path, "Directory not empty or permission denied");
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
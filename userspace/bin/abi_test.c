#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int fail(const char *what) {
    printf("abi_test: FAIL: %s errno=%d\n", what, errno);
    return 1;
}

int main(void) {
    char cwd[128];
    if (getcwd(cwd, sizeof(cwd)) < 0) return fail("getcwd");
    printf("Pinex libc ABI %d.%d\n", PINEX_ABI_VERSION_MAJOR, PINEX_ABI_VERSION_MINOR);
    printf("cwd=%s pid=%d ppid=%d\n", cwd, getpid(), getppid());

    void *heap = malloc(96);
    if (!heap) return fail("malloc/mmap");
    memset(heap, 0x5A, 96);
    free(heap);

    struct stat st;
    if (stat("/usr/bin/ls", &st) < 0) return fail("stat /usr/bin/ls");
    printf("/usr/bin/ls size=%llu regular=%d\n",
           st.st_size, S_ISREG(st.st_mode) ? 1 : 0);

    int fd = open("/usr/bin/ls", O_RDONLY);
    if (fd < 0) return fail("open /usr/bin/ls");
    unsigned char magic[4] = {0};
    long n = read(fd, magic, sizeof(magic));
    if (n != 4) { close(fd); return fail("read ELF header"); }
    close(fd);
    printf("ELF magic=%02x %02x %02x %02x\n",
           magic[0], magic[1], magic[2], magic[3]);

    int p[2];
    if (pipe(p) < 0) return fail("pipe");
    const char *msg = "pipe-ok";
    if (write(p[1], msg, 7) != 7) return fail("pipe write");
    char buf[8] = {0};
    if (read(p[0], buf, 7) != 7) return fail("pipe read");
    close(p[0]); close(p[1]);
    printf("%s\n", strcmp(buf, msg) == 0 ? "pipe=ok" : "pipe=BAD");
    if (strcmp(buf, msg) != 0) return 1;

    printf("abi_test: PASS\n");
    return 0;
}

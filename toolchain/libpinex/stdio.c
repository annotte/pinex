#include "syscall.h"
#include <stddef.h>

typedef struct {
    int fd;
    int eof;
    int error;
    int ungetc_buf;
    int has_ungetc;
} FILE_t;

static FILE_t file_pool[16];

static int file_pool_inited = 0;

static void __stdio_init(void) {
    for (int i = 0; i < 16; i++) file_pool[i].fd = -1;
    file_pool_inited = 1;
}

typedef struct { int fd; int eof; int error; } FILE_stdio;
static FILE_stdio stdin_data = { 0, 0, 0 };
static FILE_stdio stdout_data = { 1, 0, 0 };
static FILE_stdio stderr_data = { 2, 0, 0 };
FILE_stdio *stdin = &stdin_data;
FILE_stdio *stdout = &stdout_data;
FILE_stdio *stderr = &stderr_data;

static FILE_t *alloc_file(void) {
    if (!file_pool_inited) __stdio_init();
    for (int i = 0; i < 16; i++) {
        if (file_pool[i].fd < 0) {
            file_pool[i].eof = 0;
            file_pool[i].error = 0;
            file_pool[i].ungetc_buf = 0;
            file_pool[i].has_ungetc = 0;
            return &file_pool[i];
        }
    }
    return NULL;
}

int fopen_mode(const char *path, const char *mode) {
    int flags = 0;
    if (mode[0] == 'r') {
        if (mode[1] == 'b' || mode[1] == '\0') flags = 0;
        else if (mode[1] == '+' || (mode[1] == 'b' && mode[2] == '+')) flags = 2;
    } else if (mode[0] == 'w') {
        flags = 0x01 | 0x02;
    } else if (mode[0] == 'a') {
        flags = 0x01 | 0x02;
    }
    return open(path, flags);
}

void *fopen(const char *path, const char *mode) {
    int fd = fopen_mode(path, mode);
    if (fd < 0) return NULL;
    FILE_t *f = alloc_file();
    if (!f) { close(fd); return NULL; }
    f->fd = fd;
    return f;
}

int fclose(void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    int ret = close(f->fd);
    f->fd = -1;
    return ret;
}

size_t fread(void *ptr, size_t size, size_t nmemb, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return 0;
    size_t total = size * nmemb;
    ssize_t r = read(f->fd, ptr, total);
    if (r <= 0) { f->eof = 1; return 0; }
    return r / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return 0;
    size_t total = size * nmemb;
    ssize_t r = write(f->fd, ptr, total);
    if (r < 0) { f->error = 1; return 0; }
    return r / size;
}

char *fgets(char *s, int size, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0 || size <= 0) return NULL;

    if (f->has_ungetc) {
        s[0] = (char)f->ungetc_buf;
        f->has_ungetc = 0;
        if (size == 1) { s[1] = 0; return s; }
        int r = read(f->fd, s + 1, size - 2);
        if (r <= 0) { s[1] = 0; return s; }
        for (int i = 1; i <= r; i++) {
            if (s[i] == '\n') { s[i + 1] = 0; return s; }
        }
        s[r + 1] = 0;
        return s;
    }

    int i = 0;
    while (i < size - 1) {
        char c;
        ssize_t r = read(f->fd, &c, 1);
        if (r <= 0) { f->eof = 1; break; }
        s[i++] = c;
        if (c == '\n') break;
    }
    s[i] = 0;
    return (i == 0) ? NULL : s;
}

int fputs(const char *s, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    int len = 0;
    while (s[len]) len++;
    ssize_t r = write(f->fd, s, len);
    return (r < 0) ? -1 : 0;
}

int fputc(int c, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    char ch = (char)c;
    return (write(f->fd, &ch, 1) == 1) ? c : -1;
}

int fgetc(void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    if (f->has_ungetc) {
        f->has_ungetc = 0;
        return f->ungetc_buf;
    }
    char c;
    ssize_t r = read(f->fd, &c, 1);
    if (r <= 0) { f->eof = 1; return -1; }
    return (int)(unsigned char)c;
}

int ungetc(int c, void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    f->ungetc_buf = c;
    f->has_ungetc = 1;
    f->eof = 0;
    return c;
}

int feof(void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f) return 1;
    return f->eof;
}

int ferror(void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f) return 1;
    return f->error;
}

int fseek(void *stream, long offset, int whence) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    f->eof = 0;
    f->has_ungetc = 0;
    return (int)lseek(f->fd, offset, whence);
}

long ftell(void *stream) {
    FILE_t *f = (FILE_t*)stream;
    if (!f || f->fd < 0) return -1;
    return (long)lseek(f->fd, 0, 1);
}

int fflush(void *stream) {
    (void)stream;
    return 0;
}

int remove(const char *path) {
    return unlink(path);
}

int rename(const char *old, const char *new) {
    (void)old; (void)new;
    return -1;
}

void *tmpfile(void) {
    return NULL;
}

const char *tmpnam(char *buf) {
    if (buf) { buf[0] = 0; }
    return buf;
}

void *fdopen(int fd, const char *mode) {
    (void)mode;
    FILE_t *f = alloc_file();
    if (!f) return NULL;
    f->fd = fd;
    return f;
}

int mprotect(void *addr, unsigned long length, int prot) {
    (void)addr; (void)length; (void)prot;
    return 0;
}

static struct tm fake_tm;
struct tm *localtime(const long *timep) {
    (void)timep;
    fake_tm.tm_sec = 0;
    fake_tm.tm_min = 0;
    fake_tm.tm_hour = 12;
    fake_tm.tm_mday = 1;
    fake_tm.tm_mon = 0;
    fake_tm.tm_year = 126;
    fake_tm.tm_wday = 0;
    fake_tm.tm_yday = 0;
    fake_tm.tm_isdst = 0;
    return &fake_tm;
}

long time(long *t) {
    timeval_t tv;
    if (gettimeofday(&tv, NULL) < 0) return -1;
    if (t) *t = tv.tv_sec;
    return tv.tv_sec;
}

int system(const char *cmd) {
    (void)cmd;
    return -1;
}

static char *fake_env[] = { NULL };
char **environ = fake_env;

char *getenv(const char *name) {
    (void)name;
    return NULL;
}

char *realpath(const char *path, char *resolved_path) {
    if (resolved_path) {
        int i = 0;
        while (path[i] && i < 255) { resolved_path[i] = path[i]; i++; }
        resolved_path[i] = 0;
        return resolved_path;
    }
    return (char*)path;
}

int execvp(const char *file, char *const argv[]) {
    if (!file || !*file) return -1;
    if (strchr(file, '/')) return exec(file, argv);
    char path[256];
    int i = 0;
    const char *prefix = "/bin/";
    while (prefix[i] && i < 250) { path[i] = prefix[i]; i++; }
    int j = 0;
    while (file[j] && i < 255) { path[i++] = file[j++]; }
    path[i] = '\0';
    return exec(path, argv);
}

void *freopen(const char *path, const char *mode, void *stream) {
    (void)path; (void)mode;
    return stream;
}

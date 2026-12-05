#include "syscall.h"
#include <stddef.h>
#include <stdarg.h>

#undef errno
int errno;

static int pinex_errno(long raw) {
    if (raw >= 0) return 0;
    switch ((int)raw) {
        case -1:  return EPINEX_IO;
        case -2:  return EPINEX_NOENT;
        case -3:  return EPINEX_EXIST;
        case -4:  return EPINEX_NOSPC;
        case -5:  return EPINEX_NOMEM;
        case -6:  return EPINEX_INVAL;
        case -7:  return EPINEX_NOTDIR;
        case -8:  return EPINEX_ISDIR;
        case -9:  return EPINEX_ACCES;
        case -10: return EPINEX_ROFS;
        case -11: return EPINEX_BUSY;
        case -12: return EPINEX_NOTSUP;
        default:  return EPINEX_IO;
    }
}

static long pinex_result(long raw) {
    if (raw < 0) {
        errno = pinex_errno(raw);
        return -1;
    }
    errno = 0;
    return raw;
}

void _exit(int code) {
    syscall(SYS_EXIT, code, 0, 0);
    for (;;) { }
}

void exit(int code) { _exit(code); }

long write(int fd, const void *buf, unsigned long count) {
    return pinex_result(syscall(SYS_WRITE, fd, (long)buf, (long)count));
}

long read(int fd, void *buf, unsigned long count) {
    return pinex_result(syscall(SYS_READ, fd, (long)buf, (long)count));
}

int open(const char *path, int flags, ...) {
    /* Kernel currently ignores mode, but accepting varargs keeps the ABI
       source-compatible with POSIX callers using O_CREAT. */
    (void)path;
    va_list ap;
    va_start(ap, flags);
    if (flags & O_CREAT) (void)va_arg(ap, int);
    va_end(ap);
    return (int)pinex_result(syscall(SYS_OPEN, (long)path, flags, 0));
}

int close(int fd) {
    return (int)pinex_result(syscall(SYS_CLOSE, fd, 0, 0));
}

long lseek(int fd, long offset, int whence) {
    return pinex_result(syscall(SYS_LSEEK, fd, offset, whence));
}

int getpid(void) { return (int)pinex_result(syscall(SYS_GETPID, 0, 0, 0)); }
int getppid(void) { return (int)pinex_result(syscall(SYS_GETPPID, 0, 0, 0)); }

unsigned sleep(unsigned ms) {
    long r = pinex_result(syscall(SYS_SLEEP, ms, 0, 0));
    return r < 0 ? ms : 0;
}

int usleep(unsigned usec) {
    long sec = usec / 1000000u;
    long nsec = (long)(usec % 1000000u) * 1000L;
    struct { long tv_sec; long tv_nsec; } req = { sec, nsec };
    return (int)pinex_result(syscall(SYS_NANOSLEEP, (long)&req, 0, 0));
}

int fork(void) { return (int)pinex_result(syscall(SYS_FORK, 0, 0, 0)); }

int waitpid(int pid, int *status, int options) {
    return (int)pinex_result(syscall(SYS_WAITPID, pid, (long)status, options));
}

int exec(const char *path, char *const argv[]) {
    return (int)pinex_result(syscall(SYS_EXEC, (long)path, (long)argv, 0));
}

int execve(const char *path, char *const argv[], char *const envp[]) {
    (void)envp;
    return exec(path, argv);
}

int unlink(const char *path) {
    return (int)pinex_result(syscall(SYS_UNLINK, (long)path, 0, 0));
}

int stat(const char *path, stat_t *buf) {
    return (int)pinex_result(syscall(SYS_STAT, (long)path, (long)buf, 0));
}

int fstat(int fd, stat_t *buf) {
    return (int)pinex_result(syscall(SYS_FSTAT, fd, (long)buf, 0));
}

int chdir(const char *path) {
    return (int)pinex_result(syscall(SYS_CHDIR, (long)path, 0, 0));
}

int getcwd(char *buf, unsigned long size) {
    return (int)pinex_result(syscall(SYS_GETCWD, (long)buf, size, 0));
}

int mkdir(const char *path) {
    return (int)pinex_result(syscall(SYS_MKDIR, (long)path, 0, 0));
}

int rmdir(const char *path) {
    return (int)pinex_result(syscall(SYS_UNLINK, (long)path, 0, 0));
}

int uname(char *buf) {
    return (int)pinex_result(syscall(SYS_UNAME, (long)buf, 0, 0));
}

int getuid(void)  { return (int)pinex_result(syscall(SYS_GETUID, 0, 0, 0)); }
int geteuid(void) { return (int)pinex_result(syscall(SYS_GETEUID, 0, 0, 0)); }
int getgid(void)  { return (int)pinex_result(syscall(SYS_GETGID, 0, 0, 0)); }

int chown(const char *path, int uid, int gid) {
    return (int)pinex_result(syscall(SYS_CHOWN, (long)path, uid, gid));
}

int chmod(const char *path, int mode) {
    return (int)pinex_result(syscall(SYS_CHMOD, (long)path, mode, 0));
}

int kill(int pid, int sig) {
    return (int)pinex_result(syscall(SYS_KILL, pid, sig, 0));
}

int socket(int domain, int type, int protocol) {
    return (int)pinex_result(syscall(SYS_SOCKET, domain, type, protocol));
}
int connect(int sock, unsigned int ip, unsigned short port) {
    return (int)pinex_result(syscall(SYS_CONNECT, sock, ip, port));
}
int send(int sock, const void *buf, unsigned long len) {
    return (int)pinex_result(syscall(SYS_SEND, sock, (long)buf, len));
}
long recv(int sock, void *buf, unsigned long len) {
    return pinex_result(syscall(SYS_RECV, sock, (long)buf, len));
}
int socket_close(int sock) {
    return (int)pinex_result(syscall(SYS_SOCKET_CLOSE, sock, 0, 0));
}
int listen(int sock, unsigned short port) {
    return (int)pinex_result(syscall(SYS_LISTEN, sock, port, 0));
}
int accept(int sock) {
    return (int)pinex_result(syscall(SYS_ACCEPT, sock, 0, 0));
}
int set_foreground_pids(const int *pids, int count) {
    return (int)pinex_result(syscall(SYS_SETFGPIDS, (long)pids, count, 0));
}

long getdents(int fd, dirent_t *out) {
    return pinex_result(syscall(SYS_GETDENTS, fd, (long)out, 0));
}

int dup(int fd) {
    return (int)pinex_result(syscall(SYS_DUP, fd, 0, 0));
}

int dup2(int oldfd, int newfd) {
    return (int)pinex_result(syscall(SYS_DUP2, oldfd, newfd, 0));
}

int pipe(int fds[2]) {
    return (int)pinex_result(syscall(SYS_PIPE, (long)fds, 0, 0));
}

int fcntl(int fd, int cmd, long arg) {
    return (int)pinex_result(syscall(SYS_FCNTL, fd, cmd, arg));
}

int ioctl(int fd, unsigned long request, void *arg) {
    return (int)pinex_result(syscall(SYS_IOCTL, fd, (long)request, (long)arg));
}

int access(const char *path, int mode) {
    return (int)pinex_result(syscall(SYS_ACCESS, (long)path, mode, 0));
}

void *mmap(void *addr, unsigned long length, int prot, int flags, int fd, unsigned long offset) {
    long r = syscall6(SYS_MMAP, (long)addr, (long)length, prot, flags, fd, (long)offset);
    if (r < 0) {
        errno = pinex_errno(r);
        return (void*)-1;
    }
    errno = 0;
    return (void*)r;
}

int munmap(void *addr, unsigned long length) {
    return (int)pinex_result(syscall(SYS_MUNMAP, (long)addr, (long)length, 0));
}

int brk(void *addr) {
    return (int)pinex_result(syscall(SYS_BRK, (long)addr, 0, 0));
}

unsigned getpagesize(void) {
    return (unsigned)pinex_result(syscall(SYS_GETPAGESIZE, 0, 0, 0));
}

int gettimeofday(timeval_t *tv, timezone_t *tz) {
    (void)tz;
    if (!tv) { errno = EPINEX_INVAL; return -1; }
    return (int)pinex_result(syscall(SYS_GETTIMEOFDAY, (long)tv, 0, 0));
}

int clock_gettime(int clock_id, pinex_timespec_t *ts) {
    if (!ts) { errno = EPINEX_INVAL; return -1; }
    return (int)pinex_result(syscall(SYS_CLOCK_GETTIME, clock_id, (long)ts, 0));
}

long nanosleep(long sec, long nsec) {
    struct { long tv_sec; long tv_nsec; } req = { sec, nsec };
    return pinex_result(syscall(SYS_NANOSLEEP, (long)&req, 0, 0));
}

int atoi(const char *s) { return (int)atol(s); }

long atol(const char *s) {
    long r = 0; int sgn = 1;
    while (*s == ' ') s++;
    if (*s == '-') { sgn = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') r = r * 10 + (*s++ - '0');
    return r * sgn;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
}

char *strncpy(char *d, const char *s, unsigned long n) {
    unsigned long i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = '\0';
    return d;
}

size_t strlen(const char *s) {
    size_t n = 0; while (*s++) n++; return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dp = d; const unsigned char *sp = s;
    while (n--) *dp++ = *sp++;
    return d;
}

int abs(int x) { return x < 0 ? -x : x; }

void gui_start(void) {
    (void)pinex_result(syscall(SYS_GUI, 0, 0, 0));
}

int net_getinfo(net_info_t *info) {
    return (int)pinex_result(syscall(SYS_NET_INFO, (long)info, 0, 0));
}

int net_ping(unsigned long ip, unsigned short id, unsigned short seq) {
    return (int)pinex_result(syscall(SYS_NET_PING, (long)ip, id, seq));
}

int net_icmp_reply(net_icmp_reply_t *out) {
    return (int)pinex_result(syscall(SYS_NET_ICMP_REPLY, (long)out, 0, 0));
}

int net_udp_send(unsigned long dst_ip, unsigned short src_port,
                 unsigned short dst_port, const void *payload, unsigned long len) {
    return (int)pinex_result(syscall6(SYS_NET_UDP_SEND, (long)dst_ip,
                                      src_port, dst_port,
                                      (long)payload, (long)len, 0));
}

unsigned long net_dns_resolve(const char *name) {
    return (unsigned long)pinex_result(syscall(SYS_NET_DNS_RESOLVE, (long)name, 0, 0));
}

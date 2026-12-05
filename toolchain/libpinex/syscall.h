#ifndef _PINEX_LIBC_H
#define _PINEX_LIBC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdarg.h>
#include <pinex/syscall.h>

/* Backward-compatible source names used by the existing Pinex programs. */
#define SEEK_SET        PINEX_SEEK_SET
#define SEEK_CUR        PINEX_SEEK_CUR
#define SEEK_END        PINEX_SEEK_END
#define PROT_READ       PINEX_PROT_READ
#define PROT_WRITE      PINEX_PROT_WRITE
#define PROT_EXEC       PINEX_PROT_EXEC
#define MAP_SHARED      PINEX_MAP_SHARED
#define MAP_PRIVATE     PINEX_MAP_PRIVATE
#define MAP_ANONYMOUS   PINEX_MAP_ANONYMOUS
#define O_RDONLY        PINEX_O_RDONLY
#define O_WRONLY        PINEX_O_WRONLY
#define O_RDWR          PINEX_O_RDWR
#define O_CREAT         PINEX_O_CREAT
#define O_TRUNC         PINEX_O_TRUNC
#define O_APPEND        PINEX_O_APPEND

#ifndef _PINEX_STRUCT_STAT_DEFINED
#define _PINEX_STRUCT_STAT_DEFINED 1
struct stat {
    unsigned long long st_ino;
    unsigned long long st_size;
    unsigned int st_mode;
};
#endif
typedef long ssize_t;
typedef long ptrdiff_t;
typedef struct stat stat_t;
typedef pinex_dirent_t dirent_t;
typedef pinex_timeval_t timeval_t;

typedef struct {
    long tz_minuteswest;
    long tz_dsttime;
} timezone_t;

struct tm {
    int tm_sec, tm_min, tm_hour;
    int tm_mday, tm_mon, tm_year;
    int tm_wday, tm_yday, tm_isdst;
};

typedef struct {
    int link_up;
    unsigned char mac[6];
    unsigned int ip, netmask, gateway, dns;
    unsigned long rx_packets, tx_packets, rx_bytes, tx_bytes;
} net_info_t;

typedef struct {
    unsigned int src_ip;
    unsigned short id;
    unsigned short seq;
} net_icmp_reply_t;

/* Kernel/user low-level entry points. */
long syscall(long num, ...);
long syscall6(long num, long a1, long a2, long a3, long a4, long a5, long a6);
extern int errno;

/* Stable libc/POSIX-like API. */
void _exit(int code);
void exit(int code);
long write(int fd, const void *buf, unsigned long count);
long read(int fd, void *buf, unsigned long count);
int open(const char *path, int flags, ...);
int close(int fd);
long lseek(int fd, long offset, int whence);
int getpid(void);
int getppid(void);
unsigned sleep(unsigned ms);
int usleep(unsigned usec);
int fork(void);
int waitpid(int pid, int *status, int options);
int exec(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int unlink(const char *path);
int remove(const char *path);
int stat(const char *path, stat_t *buf);
int fstat(int fd, stat_t *buf);
int chdir(const char *path);
int getcwd(char *buf, unsigned long size);
int mkdir(const char *path);
int rmdir(const char *path);
int uname(char *buf);
int getuid(void);
int geteuid(void);
int getgid(void);
int chown(const char *path, int uid, int gid);
int chmod(const char *path, int mode);
int kill(int pid, int sig);
int socket(int domain, int type, int protocol);
int connect(int sock, unsigned int ip, unsigned short port);
int send(int sock, const void *buf, unsigned long len);
long recv(int sock, void *buf, unsigned long len);
int socket_close(int sock);
int listen(int sock, unsigned short port);
int accept(int sock);
int set_foreground_pids(const int *pids, int count);

long getdents(int fd, dirent_t *out);
int dup(int fd);
int dup2(int oldfd, int newfd);
int pipe(int fds[2]);
int fcntl(int fd, int cmd, long arg);
int ioctl(int fd, unsigned long request, void *arg);
int access(const char *path, int mode);

void *mmap(void *addr, unsigned long length, int prot, int flags, int fd, unsigned long offset);
int munmap(void *addr, unsigned long length);
int brk(void *addr);
unsigned getpagesize(void);
int gettimeofday(timeval_t *tv, timezone_t *tz);
int clock_gettime(int clock_id, pinex_timespec_t *ts);
long nanosleep(long sec, long nsec);

void *malloc(unsigned long size);
void free(void *ptr);
void *realloc(void *ptr, unsigned long new_size);
void *calloc(unsigned long nmemb, unsigned long size);

int atoi(const char *s);
long atol(const char *s);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, unsigned long n);
unsigned long strlen(const char *s);
int strcmp(const char *a, const char *b);
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, unsigned long n);
char *strcat(char *d, const char *s);
char *strncat(char *d, const char *s, unsigned long n);
int strncmp(const char *a, const char *b, unsigned long n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
char *strndup(const char *s, unsigned long n);
char *strtok(char *str, const char *delim);
int memcmp(const void *a, const void *b, unsigned long n);
void *memmove(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
void *memcpy(void *d, const void *s, unsigned long n);
long strtol(const char *nptr, char **endptr, int base);
unsigned long strtoul(const char *nptr, char **endptr, int base);
long long strtoll(const char *nptr, char **endptr, int base);
unsigned long long strtoull(const char *nptr, char **endptr, int base);
double strtod(const char *nptr, char **endptr);
float strtof(const char *nptr, char **endptr);
long double strtold(const char *nptr, char **endptr);
void qsort(void *base, unsigned long nmemb, unsigned long size,
           int (*compar)(const void *, const void *));
int abs(int x);
char *strerror(int errnum);

int printf(const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);
int snprintf(char *buf, unsigned long max, const char *fmt, ...);
int fprintf(void *stream, const char *fmt, ...);
int puts(const char *s);
int putchar(int c);
int vprintf(const char *fmt, va_list ap);
int vsnprintf(char *buf, unsigned long max, const char *fmt, va_list ap);
int vfprintf(void *stream, const char *fmt, va_list ap);
int sscanf(const char *str, const char *fmt, ...);
struct tm *localtime(const long *timep);
struct tm *gmtime(const long *timep);
long time(long *t);
long clock(void);

void *fopen(const char *path, const char *mode);
int fclose(void *stream);
unsigned long fread(void *ptr, unsigned long size, unsigned long nmemb, void *stream);
unsigned long fwrite(const void *ptr, unsigned long size, unsigned long nmemb, void *stream);
char *fgets(char *s, int size, void *stream);
int fputs(const char *s, void *stream);
int fputc(int c, void *stream);
int fgetc(void *stream);
int ungetc(int c, void *stream);
int feof(void *stream);
int ferror(void *stream);
int fseek(void *stream, long offset, int whence);
long ftell(void *stream);
int fflush(void *stream);
int rename(const char *old, const char *new_name);
int system(const char *cmd);

void gui_start(void);
int net_getinfo(net_info_t *info);
int net_ping(unsigned long ip, unsigned short id, unsigned short seq);
int net_icmp_reply(net_icmp_reply_t *out);
int net_udp_send(unsigned long dst_ip, unsigned short src_port,
                 unsigned short dst_port, const void *payload, unsigned long len);
unsigned long net_dns_resolve(const char *name);

#ifdef __cplusplus
}
#endif

#endif

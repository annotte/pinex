#ifndef _PINEX_SYS_STAT_H
#define _PINEX_SYS_STAT_H
#include <pinex/syscall.h>
#ifndef _PINEX_STRUCT_STAT_DEFINED
#define _PINEX_STRUCT_STAT_DEFINED 1
struct stat {
    unsigned long long st_ino;
    unsigned long long st_size;
    unsigned int st_mode;
};
#endif
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
#define S_IFREG 0x1000u
#define S_IFDIR 0x2000u
#define S_ISREG(m) (((m) & 0xF000u) == S_IFREG)
#define S_ISDIR(m) (((m) & 0xF000u) == S_IFDIR)
#endif

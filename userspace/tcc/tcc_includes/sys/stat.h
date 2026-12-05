#ifndef _SYS_STAT_H
#define _SYS_STAT_H
#include <stddef.h>
struct stat {
    unsigned long st_ino;
    unsigned long st_size;
    unsigned int  st_mode;
};
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
#define S_ISDIR(m) 0
#define S_ISREG(m) 0
#endif

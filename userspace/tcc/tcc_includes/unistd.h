#ifndef _UNISTD_H
#define _UNISTD_H
#include <stddef.h>
long read(int fd, void *buf, size_t count);
long write(int fd, const void *buf, size_t count);
int open(const char *path, int flags, ...);
int close(int fd);
long lseek(int fd, long offset, int whence);
int unlink(const char *path);
int chdir(const char *path);
int mkdir(const char *path);
int getpid(void);
int fork(void);
int exec(const char *path, char *const argv[]);
int waitpid(int pid, int *status, int options);
int kill(int pid);
unsigned sleep(unsigned ms);
int rmdir(const char *path);
int getcwd(char *buf, size_t size);
#endif

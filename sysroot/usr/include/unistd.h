#ifndef _PINEX_UNISTD_H
#define _PINEX_UNISTD_H
#include <pinex/syscall.h>
#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
long read(int fd, void *buf, unsigned long count);
long write(int fd, const void *buf, unsigned long count);
int close(int fd);
int open(const char *path, int flags, ...);
long lseek(int fd, long off, int whence);
int unlink(const char *path);
int chdir(const char *path);
int getcwd(char *buf, unsigned long size);
int mkdir(const char *path);
int rmdir(const char *path);
int getpid(void);
int getppid(void);
int fork(void);
int exec(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int execvp(const char *file, char *const argv[]);
int waitpid(int pid, int *status, int options);
int dup(int fd);
int dup2(int oldfd, int newfd);
int pipe(int fds[2]);
int fcntl(int fd, int cmd, long arg);
int ioctl(int fd, unsigned long request, void *arg);
int access(const char *path, int mode);
int getuid(void);
int geteuid(void);
int getgid(void);
int kill(int pid, int sig);
int socket(int domain, int type, int protocol);
int connect(int sock, unsigned int ip, unsigned short port);
int send(int sock, const void *buf, unsigned long len);
long recv(int sock, void *buf, unsigned long len);
int socket_close(int sock);
int listen(int sock, unsigned short port);
int accept(int sock);
int set_foreground_pids(const int *pids, int count);
unsigned sleep(unsigned ms);
int usleep(unsigned usec);
int getpagesize(void);
#endif

#ifndef _SIGNAL_H
#define _SIGNAL_H
typedef int sigset_t;
struct sigaction {
    void (*sa_handler)(int);
    sigset_t sa_mask;
    int sa_flags;
};
#define SIG_DFL ((void(*)(int))0)
#define SIG_IGN ((void(*)(int))1)
#define SIGINT 2
#define SIGTERM 15
static inline int signal(int signum, void (*handler)(int)) { (void)signum; (void)handler; return 0; }
static inline int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact) {
    (void)signum; (void)act; (void)oldact; return 0;
}
#endif

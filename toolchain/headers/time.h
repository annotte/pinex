#ifndef _PINEX_TIME_H
#define _PINEX_TIME_H
#include <pinex/syscall.h>
typedef long time_t;
typedef struct pinex_timespec timespec;
int gettimeofday(pinex_timeval_t *tv, void *tz);
int clock_gettime(int clock_id, pinex_timespec_t *ts);
long nanosleep(long sec, long nsec);
time_t time(time_t *t);
#endif

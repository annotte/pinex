#ifndef _SYS_TIME_H
#define _SYS_TIME_H
struct timeval {
    long tv_sec;
    long tv_usec;
};
typedef struct timeval timeval_t;
typedef struct {
    long tz_minuteswest;
    long tz_dsttime;
} timezone_t;
int gettimeofday(struct timeval *tv, timezone_t *tz);
#endif

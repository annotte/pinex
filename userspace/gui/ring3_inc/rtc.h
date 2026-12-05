#ifndef RING3_RTC_H
#define RING3_RTC_H
#include "../../include/types.h"
#include <syscall.h>

typedef struct {
    u8 second;
    u8 minute;
    u8 hour;
    u8 day;
    u8 month;
    u16 year;
} rtc_time_t;

/* минимальная конвертация epoch -> YMDHMS (UTC) для строки в верхней панели */
static inline int rtc_read(rtc_time_t *t) {
    if (!t) return -1;
    timeval_t tv;
    gettimeofday(&tv, 0);
    long sec = tv.tv_sec;
    long days = sec / 86400;
    long rem  = sec % 86400;
    int h = (int)(rem / 3600);
    int m = (int)((rem % 3600) / 60);
    int s = (int)(rem % 60);

    int y = 1970;
    while (days >= 365) {
        int leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
        int yd = leap ? 366 : 365;
        if (days >= yd) { days -= yd; y++; } else break;
    }
    int md[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0)) md[1] = 29;
    int mo = 0;
    while (days >= md[mo]) { days -= md[mo]; mo++; }

    t->year   = (u16)y;
    t->month  = (u8)(mo + 1);
    t->day    = (u8)(days + 1);
    t->hour   = (u8)h;
    t->minute = (u8)m;
    t->second = (u8)s;
    return 0;
}

#endif

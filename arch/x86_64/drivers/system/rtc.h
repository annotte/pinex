
#ifndef RTC_H
#define RTC_H

#include "types.h"

typedef struct {
    u8 second;
    u8 minute;
    u8 hour;
    u8 day;
    u8 month;
    u16 year;
} rtc_time_t;

void rtc_init(void);
void rtc_read(rtc_time_t* time);
u8 rtc_read_register(u8 reg);
u8 rtc_bcd_to_bin(u8 bcd);

/* Секунды с 1970-01-01 00:00:00 UTC на момент загрузки (из CMOS RTC).
   SYS_GETTIMEOFDAY прибавляет к нему uptime, давая "идущие" часы. */
extern u64 g_boot_epoch;
u64 rtc_time_to_epoch(const rtc_time_t* t);

#endif

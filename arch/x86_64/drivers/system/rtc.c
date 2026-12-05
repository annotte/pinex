
#include "rtc.h"
#include "../../include/io.h"
#include "../../include/string.h"

#define RTC_INDEX   0x70
#define RTC_DATA    0x71

#define RTC_REG_SECOND      0x00
#define RTC_REG_MINUTE      0x02
#define RTC_REG_HOUR        0x04
#define RTC_REG_DAY         0x07
#define RTC_REG_MONTH       0x08
#define RTC_REG_YEAR        0x09
#define RTC_REG_CENTURY    0x32
#define RTC_REG_STATUS_A   0x0A
#define RTC_REG_STATUS_B   0x0B

#define RTC_UIP_TIMEOUT 100000

u64 g_boot_epoch = 0;

static u8 rtc_read_raw(u8 reg) {
    outb(RTC_INDEX, reg);
    io_wait();
    return inb(RTC_DATA);
}

u8 rtc_read_register(u8 reg) {
    return rtc_read_raw(reg);
}

u8 rtc_bcd_to_bin(u8 bcd) {
    return (bcd >> 4) * 10 + (bcd & 0x0F);
}

static int rtc_wait_update_complete(void) {
    int timeout = RTC_UIP_TIMEOUT;
    while (timeout--) {
        outb(RTC_INDEX, RTC_REG_STATUS_A);
        io_wait();
        if (!(inb(RTC_DATA) & 0x80)) return 0;
    }
    return -1;
}

void rtc_read(rtc_time_t* time) {
    if (!time) return;
    
    if (rtc_wait_update_complete() < 0) {
        time->year = 2024; time->month = 1; time->day = 1;
        time->hour = 0; time->minute = 0; time->second = 0;
        return;
    }
    
    u8 status_b = rtc_read_raw(RTC_REG_STATUS_B);
    bool is_bcd = !(status_b & 0x04);
    bool is_24h = status_b & 0x02;
    
    u8 second, minute, hour, day, month, year, century;
    int sanity = 10;
    
    do {
        second = rtc_read_raw(RTC_REG_SECOND);
        minute = rtc_read_raw(RTC_REG_MINUTE);
        hour = rtc_read_raw(RTC_REG_HOUR);
        day = rtc_read_raw(RTC_REG_DAY);
        month = rtc_read_raw(RTC_REG_MONTH);
        year = rtc_read_raw(RTC_REG_YEAR);
        century = rtc_read_raw(RTC_REG_CENTURY);
        if (!sanity--) {
            time->year = 2024; time->month = 1; time->day = 1;
            time->hour = 0; time->minute = 0; time->second = 0;
            return;
        }
    } while (second != rtc_read_raw(RTC_REG_SECOND));
    
    if (is_bcd) {
        second = rtc_bcd_to_bin(second);
        minute = rtc_bcd_to_bin(minute);
        hour = rtc_bcd_to_bin(hour & 0x7F);
        day = rtc_bcd_to_bin(day);
        month = rtc_bcd_to_bin(month);
        year = rtc_bcd_to_bin(year);
        century = rtc_bcd_to_bin(century);
    }
    
    if (!is_24h && (hour & 0x80)) {
        hour = (hour & 0x7F) + 12;
    }
    
    time->second = second;
    time->minute = minute;
    time->hour = hour;
    time->day = day;
    time->month = month;
    time->year = century * 100 + year;
}

void rtc_init(void) {
    rtc_time_t t;
    rtc_read(&t);
    g_boot_epoch = rtc_time_to_epoch(&t);
}

u64 rtc_time_to_epoch(const rtc_time_t* t) {
    static const int days_in_month[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int y = t->year;
    int m = t->month;
    int d = t->day;
    u64 days = 0;
    for (int yy = 1970; yy < y; yy++) {
        int leap = ((yy % 4 == 0) && (yy % 100 != 0)) || (yy % 400 == 0);
        days += leap ? 366 : 365;
    }
    int leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
    for (int mm = 1; mm < m; mm++) {
        days += days_in_month[mm - 1];
        if (mm == 2 && leap) days += 1;
    }
    days += (u64)(d - 1);
    return days * 86400ULL
         + (u64)t->hour   * 3600ULL
         + (u64)t->minute * 60ULL
         + (u64)t->second;
}

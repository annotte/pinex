
#ifndef TIMER_H
#define TIMER_H

#include "types.h"

#define PIT_CHANNEL0   0x40
#define PIT_COMMAND    0x43
#define PIT_BASE_FREQ  1193182UL

extern volatile u64 tick_count;
extern volatile u32 timer_fired;

void timer_init(u32 frequency);
void timer_tick(void);
u64 timer_ticks(void);
u32 timer_freq(void);
u32 timer_is_working(void);
u64 timer_uptime_sec(void);
u64 timer_uptime_ms(void);
void timer_uptime(u64* hours, u64* minutes, u64* seconds, u64* ms);
void timer_sleep_ms(u32 ms);

#endif

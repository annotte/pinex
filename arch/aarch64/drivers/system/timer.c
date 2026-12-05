
#include "timer.h"
#include "../video/vga.h"
#include "../../include/io.h"

#define PIT_CHANNEL_0 0x40
#define PIT_COMMAND 0x43

volatile u64 tick_count = 0;
volatile u32 timer_fired = 0;
static u32 pit_divisor = 11931;
static u32 pit_ticks_per_uptime = 0;

void isr_exception_handler(u64 vector, u64 error_code, void* frame);

static u16 pit_read_counter(void) {
    outb(PIT_COMMAND, 0x00);
    u8 low = inb(PIT_CHANNEL_0);
    u8 high = inb(PIT_CHANNEL_0);
    return (u16)((high << 8) | low);
}

void timer_init(u32 frequency) {
    if (frequency == 0) frequency = 100;
    
    pit_divisor = 1193182UL / frequency;
    pit_ticks_per_uptime = 1193182UL / frequency;

    outb(PIT_COMMAND, 0x36);
    io_wait();
    outb(PIT_CHANNEL_0, (u8)(pit_divisor & 0xFF));
    io_wait();
    outb(PIT_CHANNEL_0, (u8)((pit_divisor >> 8) & 0xFF));
}

void timer_tick(void) {
    tick_count++;
    timer_fired = 1;
}

u64 timer_ticks(void) {
    return tick_count;
}

void isr_exception_handler(u64 vector, u64 error_code, void* frame) {
    vga_putln("", ATTR_DEFAULT);
    vga_puts("[EXCEPTION] ", ATTR_ERROR);
    vga_put_u64(vector, ATTR_ERROR);
    vga_putln("", ATTR_DEFAULT);
    
    for(;;) {
        __asm__ volatile("wfi");
    }
}

u32 timer_is_working(void) {
    return timer_fired;
}

u64 timer_uptime_sec(void) {

    return tick_count / 100;
}

u64 timer_uptime_ms(void) {

    return (tick_count * 1000) / 100;
}

void timer_uptime(u64* hours, u64* minutes, u64* seconds, u64* ms) {
    u64 total_ms = timer_uptime_ms();

    *ms = total_ms % 1000;
    total_ms /= 1000;

    *seconds = total_ms % 60;
    total_ms /= 60;

    *minutes = total_ms % 60;
    total_ms /= 60;

    *hours = total_ms;
}

void timer_sleep_ms(u32 ms) {
    if (ms == 0) return;
    u64 start = tick_count;
    u64 target = (u64)ms / 10;
    while (tick_count < start + target) {
        __asm__ volatile("wfi");
    }
}

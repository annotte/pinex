#include <types.h>
#define main process_test_unused_main
#include "../kernel/core/process.c"
#undef main

extern int puts(const char *);

static u64 g_ticks = 50;
static u64 g_hz = 100;

u64 timer_ticks(void) { return g_ticks; }
u32 timer_freq(void) { return (u32)g_hz; }

int main(void) {
    if (process_sleep_ticks(1000) != 100) { puts("FAIL 1000ms @ 100Hz"); return 1; }
    if (process_sleep_ticks(1) != 1) { puts("FAIL 1ms minimum tick"); return 2; }
    if (process_sleep_ticks(0) != 0) { puts("FAIL 0ms"); return 3; }

    g_hz = 250;
    if (process_sleep_ticks(1000) != 250) { puts("FAIL 1000ms @ 250Hz"); return 4; }

    kmemset(processes, 0, sizeof(processes));
    processes[1].pid = 101;
    processes[1].in_use = true;
    processes[1].state = PROC_SLEEPING;
    processes[1].sleep_until = 150;

    current_pid = 1;
    g_ticks = 149;
    process_tick();
    if (processes[1].state != PROC_SLEEPING) { puts("FAIL early wake"); return 5; }

    g_ticks = 150;
    process_tick();
    if (processes[1].state != PROC_READY) { puts("FAIL deadline wake"); return 6; }

    puts("sleep timing regression: PASS (tick conversion + wake deadline)");
    return 0;
}

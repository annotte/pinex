extern int puts(const char *);
#define main pinex_unused_main
#include "../kernel/core/process.c"
#undef main

int main(void) {
    kmemset(processes, 0, sizeof(processes));
    processes[1].pid = 101; processes[1].in_use = true; processes[1].state = PROC_READY;
    processes[2].pid = 102; processes[2].in_use = true; processes[2].state = PROC_READY;
    int pids[2] = {101, 102};

    process_set_foreground_group(pids, 2);
    if (process_get_foreground() != 101 || !process_is_foreground(101) || !process_is_foreground(102)) {
        puts("FAIL foreground group"); return 1;
    }
    process_signal_foreground(SIGTSTP);
    if (processes[1].state != PROC_STOPPED || processes[2].state != PROC_STOPPED) {
        puts("FAIL Ctrl-Z group stop"); return 2;
    }
    if (process_kill(101, SIGCONT) != 0 || processes[1].state != PROC_READY) {
        puts("FAIL SIGCONT"); return 3;
    }
    processes[2].state = PROC_READY;
    process_set_foreground_group(pids, 2);
    process_signal_foreground(SIGINT);
    if (processes[1].state != PROC_ZOMBIE || processes[2].state != PROC_ZOMBIE ||
        processes[1].exit_code != -128 || processes[2].exit_code != -128) {
        puts("FAIL Ctrl-C group signal"); return 4;
    }
    process_clear_foreground_pid(101);
    if (process_get_foreground() != 102 || process_is_foreground(101)) {
        puts("FAIL foreground cleanup"); return 5;
    }
    process_set_foreground_group(0, 0);
    if (process_get_foreground() != 0 || process_is_foreground(102)) {
        puts("FAIL foreground clear"); return 6;
    }
    puts("process-group regression: PASS (foreground, Ctrl-Z, SIGCONT, Ctrl-C)");
    return 0;
}

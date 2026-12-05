#include "syscall.h"

static void write_all(const char *s) {
    unsigned long n = 0;
    while (s[n]) n++;
    if (n)
        write(1, s, n);
}

void _start(void) {
    /*
     * ANSI:
     *   ESC[2J = очистить экран
     *   ESC[H  = курсор в левый верхний угол
     */
    write_all("\033[2J\033[H");
    exit(0);
}
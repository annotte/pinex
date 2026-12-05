#include "syscall.h"
void _start(void) {
    syscall(SYS_SHUTDOWN, 0, 0, 0);
    for (;;);
}

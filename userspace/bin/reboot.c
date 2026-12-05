#include "syscall.h"
void _start(void) {
    syscall(SYS_REBOOT, 0, 0, 0);
    exit(0);
}

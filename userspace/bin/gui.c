#include "syscall.h"

void _start(void) {
    syscall(SYS_GUI, 0, 0, 0);
    syscall(SYS_EXIT, 0, 0, 0);
}

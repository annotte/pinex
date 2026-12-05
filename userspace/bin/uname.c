#include "syscall.h"
void _start(void) {
    write(1, "Pinex 2.4.1 (Matsu) x86_64\n", 31);
    exit(0);
}

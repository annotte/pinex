#ifndef SYSCALL_H
#define SYSCALL_H

#include <types.h>

#define SYSCALL_VECTOR  0x80

u64 syscall_dispatch(u64 num, u64 arg1, u64 arg2, u64 arg3);
void syscall_init(void);

#endif

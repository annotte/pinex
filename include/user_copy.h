#ifndef USER_COPY_H
#define USER_COPY_H

#include <types.h>

#define USER_TASK_SIZE   0x800000000000ULL

int copy_from_user(void *dst, u64 src, u64 n);
int copy_to_user(u64 dst, const void *src, u64 n);
int strncpy_from_user(char *dst, u64 src, u64 max_len);
int user_range_mapped(u64 addr, u64 n);

#endif

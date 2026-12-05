#ifndef RING3_STRING_H
#define RING3_STRING_H
#include "../../include/types.h"
#include <syscall.h>

static inline void *kstrncpy(char *d, const char *s, u32 n) {
    if (!d || !s || !n) return d;
    u32 i = 0;
    while (i < n - 1 && s[i]) { d[i] = s[i]; i++; }
    while (i < n) { d[i] = 0; i++; }
    return d;
}

#define kmalloc(sz) malloc((unsigned long)(sz))
#define kfree(p)    free((p))

#endif

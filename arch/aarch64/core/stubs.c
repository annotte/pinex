
#include "include/types.h"
#include "include/mm.h"

void* kmalloc(usize size) {
    (void)size;
    return NULL;
}

void* kcalloc(usize count, usize size) {
    (void)count; (void)size;
    return NULL;
}

void* krealloc(void* ptr, usize new_size) {
    (void)ptr; (void)new_size;
    return NULL;
}

void kfree(void* ptr) {
    (void)ptr;
}

void* memcpy(void* dest, const void* src, usize n) {
    u8* d = (u8*)dest;
    const u8* s = (const u8*)src;
    for (usize i = 0; i < n; i++) {
        d[i] = s[i];
    }
    return dest;
}

void* memset(void* s, int c, usize n) {
    u8* p = (u8*)s;
    for (usize i = 0; i < n; i++) {
        p[i] = (u8)c;
    }
    return s;
}

int memcmp(const void* s1, const void* s2, usize n) {
    const u8* a = (const u8*)s1;
    const u8* b = (const u8*)s2;
    for (usize i = 0; i < n; i++) {
        if (a[i] != b[i]) return a[i] - b[i];
    }
    return 0;
}

#include "include/mm.h"

mem_info_t* mm_get_info(void) {
    static mem_info_t info = {0};
    return &info;
}
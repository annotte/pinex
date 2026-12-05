
#ifndef STRING_H
#define STRING_H
#include "types.h"

static inline void* kmemset(void* dest, u8 c, usize n) {
    u8* d = (u8*)dest;
    while (n--) *d++ = c;
    return dest;
}

static inline void* kmemcpy(void* dest, const void* src, usize n) {
    u8* d = (u8*)dest;
    const u8* s = (const u8*)src;
    while (n--) *d++ = *s++;
    return dest;
}

static inline i32 kmemcmp(const void* a, const void* b, usize n) {
    const u8* pa = (const u8*)a;
    const u8* pb = (const u8*)b;
    while (n--) {
        if (*pa != *pb) return (i32)*pa - (i32)*pb;
        pa++; pb++;
    }
    return 0;
}

static inline usize kstrlen(const char* s) {
    usize n = 0;
    while (*s++) n++;
    return n;
}

static inline i32 kstrcmp(const char* a, const char* b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline i32 kstrncmp(const char* a, const char* b, usize n) {
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    return n ? ((unsigned char)*a - (unsigned char)*b) : 0;
}

static inline char* kstrcpy(char* dest, const char* src) {
    char* d = dest;
    while ((*d++ = *src++));
    return dest;
}

static inline char* kstrncpy(char* dest, const char* src, usize n) {
    char* d = dest;
    while (n && (*d++ = *src++)) n--;
    while (n--) *d++ = 0;
    return dest;
}

static inline char* kstrcat(char* dest, const char* src) {
    char* d = dest;
    while (*d) d++;
    while ((*d++ = *src++));
    return dest;
}

static inline const char* kstrchr(const char* s, char c) {
    while (*s) {
        if (*s == c) return s;
        s++;
    }
    return NULL;
}

static inline const char* kskip_spaces(const char* s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static inline void ku64_to_dec(u64 n, char* buf) {
    if (n == 0) { buf[0] = '0'; buf[1] = 0; return; }
    char tmp[21];
    i32 i = 0;
    while (n) { tmp[i++] = '0' + (char)(n % 10); n /= 10; }
    i32 j = 0;
    while (i--) buf[j++] = tmp[i];
    buf[j] = 0;
}

static inline void ku64_to_hex(u64 n, char* buf) {
    static const char hex[] = "0123456789ABCDEF";
    if (n == 0) { buf[0] = '0'; buf[1] = 0; return; }
    char tmp[17];
    i32 i = 0;
    while (n) { tmp[i++] = hex[n & 0xF]; n >>= 4; }
    i32 j = 0;
    while (i--) buf[j++] = tmp[i];
    buf[j] = 0;
}

static inline u64 kstr_to_u64(const char* s) {
    u64 result = 0;
    while (*s >= '0' && *s <= '9') {
        result = result * 10 + (u64)(*s - '0');
        s++;
    }
    return result;
}

#endif
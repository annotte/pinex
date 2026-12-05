
#ifndef TYPES_H
#define TYPES_H

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned int        u32;
typedef unsigned long long  u64;

typedef signed char         i8;
typedef signed short        i16;
typedef signed int          i32;
typedef signed long long    i64;

typedef u64 uptr;
typedef i64 iptr;
typedef u64 usize;
#ifndef _PINEX_SIZE_T
#define _PINEX_SIZE_T
typedef usize size_t;
#endif

#ifndef NULL
#define NULL ((void*)0)
#endif

typedef u8 bool;
#define true  1
#define false 0

#define ARRAY_LEN(arr)   (sizeof(arr) / sizeof((arr)[0]))
#define UNUSED(x)        ((void)(x))
#define ALIGN_UP(x, a)   (((x) + (a) - 1) & ~((a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))

#endif
#ifndef _STDDEF_H
#define _STDDEF_H
#ifndef NULL
#define NULL ((void*)0)
#endif
typedef unsigned long size_t;
typedef long ssize_t;
typedef long ptrdiff_t;
#define offsetof(type, field) __builtin_offsetof(type, field)
#endif

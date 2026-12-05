#ifndef PINEX_INITRD_H
#define PINEX_INITRD_H

#include <types.h>

int initrd_mount(const void *image, u64 size);

#endif

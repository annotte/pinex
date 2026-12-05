#ifndef _PINEX_SYS_MMAN_H
#define _PINEX_SYS_MMAN_H

#define PROT_READ      0x01
#define PROT_WRITE     0x02
#define PROT_EXEC      0x04
#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20
#define MAP_FAILED     ((void*)-1)

void *mmap(void *addr, unsigned long length, int prot, int flags,
           int fd, unsigned long offset);
int munmap(void *addr, unsigned long length);

#endif

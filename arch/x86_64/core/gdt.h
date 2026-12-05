#ifndef GDT_H
#define GDT_H

#include <types.h>

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_CODE   0x18
#define GDT_USER_DATA   0x20
#define GDT_TSS         0x28

#define USER_CS (GDT_USER_CODE | 3)
#define USER_SS (GDT_USER_DATA  | 3)

void gdt_init(void);
void gdt_set_tss_rsp0(u64 rsp0);

#endif

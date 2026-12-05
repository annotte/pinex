#ifndef ELF_H
#define ELF_H

#include <types.h>

typedef struct {
    u32 magic;
    u8  cls;
    u8  data;
    u8  version;
    u8  osabi;
    u8  abiversion;
    u8  pad[7];
    u16 type;
    u16 machine;
    u32 version2;
    u64 entry;
    u64 phoff;
    u64 shoff;
    u32 flags;
    u16 ehsize;
    u16 phentsize;
    u16 phnum;
    u16 shentsize;
    u16 shnum;
    u16 shstrndx;
} __attribute__((packed)) elf64_hdr_t;

typedef struct {
    u32 type;
    u32 flags;
    u64 offset;
    u64 vaddr;
    u64 paddr;
    u64 filesz;
    u64 memsz;
    u64 align;
} __attribute__((packed)) elf64_phdr_t;

#define ELF_MAGIC     0x464C457F
#define ELF_64BIT     2
#define ELF_LSB       1
#define ELF_EXEC      2
#define ET_DYN        3
#define ELF_X86_64    0x3E
#define PT_LOAD       1
#define PT_INTERP     3
#define PT_DYNAMIC    2
#define AT_NULL       0
#define AT_ENTRY      9
#define AT_PHDR       3
#define AT_PHENT      4
#define AT_PHNUM      5
#define AT_BASE       7
#define AT_EXEC_FILENAME 15

#define USER_INTERP_BASE 0x60000000ULL

int elf_load_path(const char *path, u64 pml4, u64 *entry_out, u64 *stack_top_out);
int elf_load_mem(const void *data, u64 pml4, u64 *entry_out, u64 *stack_top_out);
int elf_alloc_user_stack(u64 pml4, u64 *rsp_out);
int elf_load_interp(const char *path, u64 pml4,
                    u64 *exec_entry_out, u64 *exec_phdr_out,
                    u16 *exec_phnum_out, u16 *exec_phentsize_out,
                    u64 *interp_entry_out, u64 *rsp_in_out);

#endif

#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_BASE   7
#define AT_ENTRY  9
#define AT_EXEC_FILENAME 15

#define PT_LOAD    1
#define PT_DYNAMIC 2
#define PT_INTERP  3

#define DT_NULL    0
#define DT_NEEDED  1
#define DT_STRTAB  5
#define DT_SYMTAB  6
#define DT_STRSZ   10
#define DT_SYMENT  11
#define DT_PLTGOT  3
#define DT_PLTRELSZ 2
#define DT_PLTREL  20
#define DT_JMPREL  23
#define DT_RELA    7
#define DT_RELASZ  8
#define DT_RELAENT 9

#define R_X86_64_NONE      0
#define R_X86_64_RELATIVE  8
#define R_X86_64_GLOB_DAT  6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_64        1

#define SYS_WRITE   3
#define SYS_EXIT    0
#define SYS_MMAP    10
#define SYS_MUNMAP  11
#define SYS_OPEN    4
#define SYS_READ    2
#define SYS_CLOSE   5
#define SYS_LSEEK   6
#define SYS_FSTAT   30

#define PROT_READ     0x01
#define PROT_WRITE    0x02
#define PROT_EXEC     0x04
#define MAP_PRIVATE   0x02
#define MAP_ANONYMOUS 0x20

#define PAGE_SIZE 4096

typedef struct {
    unsigned long d_tag;
    unsigned long d_val;
} dyn_t;

typedef struct {
    unsigned long r_offset;
    unsigned long r_info;
    long          r_addend;
} rela_t;

#define ELF64_R_SYM(i) ((i) >> 32)
#define ELF64_R_TYPE(i) ((i) & 0xFFFFFFFF)

typedef struct {
    unsigned int st_name;
    unsigned char st_info;
    unsigned char st_other;
    unsigned short st_shndx;
    unsigned long st_value;
    unsigned long st_size;
} __attribute__((packed)) sym_t;

typedef struct {
    unsigned int type;
    unsigned int flags;
    unsigned long offset;
    unsigned long vaddr;
    unsigned long paddr;
    unsigned long filesz;
    unsigned long memsz;
    unsigned long align;
} phdr_t;

#define ELF64_ST_TYPE(i) ((i) & 0xF)

static long syscall(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "memory", "rcx", "r11");
    return ret;
}

static void putc(char c) { syscall(SYS_WRITE, 1, (long)&c, 1); }
static void puts(const char *s) { while (*s) putc(*s++); }

static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void *mmap_at(unsigned long addr, unsigned long size, int prot) {
    unsigned long ret;
    register long r10 asm("r10") = MAP_PRIVATE | MAP_ANONYMOUS;
    register long r8 asm("r8") = -1;
    register long r9 asm("r9") = 0;
    __asm__ volatile("int $0x80"
        : "=a"(ret)
        : "a"(SYS_MMAP), "D"(addr), "S"(size), "d"((long)prot), "r"(r10), "r"(r8), "r"(r9)
        : "memory", "rcx", "r11");
    return (void*)ret;
}
static void *mmap_anon(unsigned long size, int prot) {
    return mmap_at(0, size, prot);
}

static int open(const char *path) { return (int)syscall(SYS_OPEN, (long)path, 0, 0); }
static int close(int fd) { return (int)syscall(SYS_CLOSE, fd, 0, 0); }
static int read(int fd, void *buf, unsigned long count) { return (int)syscall(SYS_READ, fd, (long)buf, count); }

static unsigned long lseek(int fd, unsigned long off, int whence) {
    return syscall(SYS_LSEEK, fd, off, whence);
}

static int open_shared(const char *soname, char *resolved, unsigned long cap) {
    const char *prefixes[] = { "/lib/", "/usr/lib/" };
    for (unsigned long p = 0; p < 2; p++) {
        unsigned long n = 0;
        const char *pre = prefixes[p];
        while (*pre && n + 1 < cap) resolved[n++] = *pre++;
        const char *s = soname;
        while (*s && n + 1 < cap) resolved[n++] = *s++;
        resolved[n] = 0;
        int fd = open(resolved);
        if (fd >= 0) return fd;
    }
    if (cap) resolved[0] = 0;
    return -1;
}

struct loaded_so {
    unsigned long base;
    unsigned long symtab;
    unsigned long strtab;
    unsigned long strsz;
    unsigned long syment;
};

static unsigned long lookup_symbol(const char *name, struct loaded_so *libs, int nlibs) {
    for (int l = 0; l < nlibs; l++) {
        sym_t *symtab = (sym_t*)libs[l].symtab;
        char *strtab = (char*)libs[l].strtab;
        unsigned long nsym = 0;
        if (libs[l].syment > 0 && libs[l].strtab > libs[l].symtab)
            nsym = (libs[l].strtab - libs[l].symtab) / libs[l].syment;
        if (nsym > 2000) nsym = 2000;
        for (unsigned long i = 1; i < nsym; i++) {
            if (symtab[i].st_value == 0) continue;
            if (str_eq(name, strtab + symtab[i].st_name)) {
                return libs[l].base + symtab[i].st_value;
            }
        }
    }
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "mov %%rsp, %%rdi\n\t"
        "jmp ldso_main\n\t"
        :
        :
        : "rdi"
    );
}

/* Transfer control to the real program without pushing a return address.
 * The program's _start expects the original initial userspace stack at RSP,
 * with argc at [RSP].  A normal C call would put a return address there and
 * corrupt the process entry ABI. */
__attribute__((naked, noreturn)) static void jump_to_program(unsigned long stack, unsigned long entry) {
    __asm__ volatile(
        "mov %rdi, %rsp\n\t"
        "jmp *%rsi\n\t"
    );
    __builtin_unreachable();
}

static void ldso_main(unsigned long *stack) {
    unsigned long initial_stack = (unsigned long)stack;
    unsigned long argc = stack[0];
    char **argv = (char**)(stack + 1);
    char **envp = argv + argc + 1;
    unsigned long *auxv = (unsigned long*)envp;
    while (*auxv) auxv++;
    auxv++;

    unsigned long exec_entry = 0, exec_phdr = 0;
    unsigned long exec_phent = 0, exec_phnum = 0;
    unsigned long exec_base = 0;

    for (int i = 0; ; i += 2) {
        unsigned long type = auxv[i];
        unsigned long val = auxv[i + 1];
        if (type == AT_NULL) break;
        if (type == AT_ENTRY) exec_entry = val;
        if (type == AT_PHDR) exec_phdr = val;
        if (type == AT_PHENT) exec_phent = val;
        if (type == AT_PHNUM) exec_phnum = val;
        if (type == AT_BASE) exec_base = val;
    }

    puts("ld.so: started\n");
    {
        char hex[20];
        for (int i = 0; i < 16; i++) hex[i] = '0';
        hex[16] = '\n'; hex[17] = 0;
        unsigned long v = exec_entry;
        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
        puts("ld.so: entry="); puts(hex);
        v = exec_phdr;
        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
        puts("ld.so: phdr="); puts(hex);
        v = exec_phnum;
        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
        puts("ld.so: phnum="); puts(hex);
        v = exec_phent;
        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
        puts("ld.so: phent="); puts(hex);
    }

    if (!exec_entry) {
        puts("ld.so: no AT_ENTRY\n");
        syscall(SYS_EXIT, 1, 0, 0);
    }

    unsigned long exec_dynamic = 0;
    {
        for (unsigned long i = 0; i < exec_phnum; i++) {
            phdr_t *p = (phdr_t*)(exec_phdr + i * exec_phent);
            if (p->type == PT_DYNAMIC) {
                exec_dynamic = p->vaddr;
                break;
            }
        }
    }

    {
        char hex[20];
        for (int i = 0; i < 16; i++) hex[i] = '0';
        hex[16] = '\n'; hex[17] = 0;
        unsigned long v = exec_dynamic;
        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
        puts("ld.so: dynamic="); puts(hex);
    }

    
    unsigned long exec_strtab = 0, exec_symtab = 0;
    unsigned long exec_rela = 0, exec_relasz = 0, exec_relaent = 24;
    unsigned long exec_jmprel = 0, exec_pltrelsz = 0, exec_pltrel = 0;
    int ndt_needed = 0;

    puts("ld.so: parsing dynamic\n");
    if (exec_dynamic) {
        {
            char hex[20];
            for (int i = 0; i < 16; i++) hex[i] = '0';
            hex[16] = '\n'; hex[17] = 0;
            dyn_t *d = (dyn_t*)exec_dynamic;
            unsigned long v = d[0].d_tag;
            for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
            puts("ld.so: dyn[0].tag="); puts(hex);
            v = d[0].d_val;
            for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
            puts("ld.so: dyn[0].val="); puts(hex);
        }
        puts("ld.so: dynamic loop start\n");
        for (dyn_t *d = (dyn_t*)exec_dynamic; d->d_tag != DT_NULL; d++) {
            if (d->d_tag == DT_STRTAB) exec_strtab = d->d_val;
            if (d->d_tag == DT_SYMTAB) exec_symtab = d->d_val;
            if (d->d_tag == DT_NEEDED) ndt_needed++;
            if (d->d_tag == DT_RELA) exec_rela = d->d_val;
            if (d->d_tag == DT_RELASZ) exec_relasz = d->d_val;
            if (d->d_tag == DT_RELAENT) exec_relaent = d->d_val;
            if (d->d_tag == DT_JMPREL) exec_jmprel = d->d_val;
            if (d->d_tag == DT_PLTRELSZ) exec_pltrelsz = d->d_val;
            if (d->d_tag == DT_PLTREL) exec_pltrel = d->d_val;
            if (d->d_tag == DT_STRSZ) { }
            if (d->d_tag == DT_SYMENT) { }
        }
    }

    
    struct loaded_so libs[8];
    int nlibs = 0;
    unsigned long next_lib_base = 0x70000000UL;

    puts("ld.so: loading shared libs\n");
    if (exec_dynamic && ndt_needed > 0) {
        for (dyn_t *d = (dyn_t*)exec_dynamic; d->d_tag != DT_NULL && nlibs < 8; d++) {
            if (d->d_tag != DT_NEEDED) continue;
            char *soname = (char*)exec_strtab + d->d_val;

            char path[256];
            unsigned long pi = 0;
            const char *prefix = "/lib/";
            while (*prefix) path[pi++] = *prefix++;
            const char *sn = soname;
            while (*sn && pi < 250) path[pi++] = *sn++;
            path[pi] = 0;

            int fd = open_shared(soname, path, sizeof(path));
            if (fd < 0) {
                puts("ld.so: can't open ");
                puts(soname);
                puts("\n");
                syscall(SYS_EXIT, 1, 0, 0);
            }
            puts("ld.so: using ");
            puts(path);
            puts("\n");

            
            unsigned char ehdr[64];
            read(fd, ehdr, 64);
            unsigned long phoff = *(unsigned long*)(ehdr + 32);
            unsigned long phent = *(unsigned short*)(ehdr + 54);
            unsigned long phnum = *(unsigned short*)(ehdr + 56);

            
            unsigned long phdr_size = phent * phnum;
            lseek(fd, phoff, 0);
            unsigned char *phdr_buf = mmap_anon(phdr_size, PROT_READ | PROT_WRITE);
            read(fd, phdr_buf, phdr_size);

            
            unsigned long min_vaddr = 0xFFFFFFFFFFFFFFFF;
            unsigned long max_vaddr = 0;
            for (unsigned long i = 0; i < phnum; i++) {
                phdr_t *ph = (phdr_t*)(phdr_buf + i * phent);
                if (ph->type != PT_LOAD) continue;
                if (ph->vaddr < min_vaddr) min_vaddr = ph->vaddr;
                unsigned long end = ph->vaddr + ph->memsz;
                if (end > max_vaddr) max_vaddr = end;
            }

            min_vaddr &= ~(PAGE_SIZE - 1);
            max_vaddr = (max_vaddr + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            unsigned long span = max_vaddr - min_vaddr;
            if (!span) {
                close(fd);
                puts("ld.so: invalid shared object span\n");
                syscall(SYS_EXIT, 1, 0, 0);
            }

            unsigned long so_base = next_lib_base - min_vaddr;
            libs[nlibs].base = so_base;

            
            for (unsigned long i = 0; i < phnum; i++) {
                phdr_t *ph = (phdr_t*)(phdr_buf + i * phent);
                if (ph->type != PT_LOAD) continue;

                unsigned long seg_vaddr = so_base + ph->vaddr;
                unsigned long seg_end = (seg_vaddr + ph->memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
                unsigned long seg_start = seg_vaddr & ~(PAGE_SIZE - 1);
                unsigned long seg_size = seg_end - seg_start;

                int prot = PROT_READ | PROT_WRITE;
                if (ph->flags & 1) prot |= PROT_EXEC;

                if (mmap_at(seg_start, seg_size, prot) != (void*)seg_start) {
                    puts("ld.so: mmap addr fail\n");
                    syscall(SYS_EXIT, 1, 0, 0);
                }

                
                lseek(fd, ph->offset, 0);
                read(fd, (void*)seg_vaddr, ph->filesz);

                
                for (unsigned long z = seg_vaddr + ph->filesz; z < seg_vaddr + ph->memsz; z++)
                    *(char*)z = 0;
            }

            
            unsigned long so_dynamic = 0;
            for (unsigned long i = 0; i < phnum; i++) {
                phdr_t *ph = (phdr_t*)(phdr_buf + i * phent);
                if (ph->type == PT_DYNAMIC) { so_dynamic = so_base + ph->vaddr; break; }
            }

            if (so_dynamic) {
                for (dyn_t *d = (dyn_t*)so_dynamic; d->d_tag != DT_NULL; d++) {
                    if (d->d_tag == DT_SYMTAB) libs[nlibs].symtab = so_base + d->d_val;
                    if (d->d_tag == DT_STRTAB) libs[nlibs].strtab = so_base + d->d_val;
                    if (d->d_tag == DT_STRSZ) libs[nlibs].strsz = d->d_val;
                    if (d->d_tag == DT_SYMENT) libs[nlibs].syment = d->d_val;
                }
            }

            
            unsigned long so_rela = 0, so_relasz = 0, so_relaent = 24;
            unsigned long so_jmprel = 0, so_pltrelsz = 0, so_pltrel = 0;
            if (so_dynamic) {
                for (dyn_t *d = (dyn_t*)so_dynamic; d->d_tag != DT_NULL; d++) {
                    if (d->d_tag == DT_RELA) so_rela = so_base + d->d_val;
                    if (d->d_tag == DT_RELASZ) so_relasz = d->d_val;
                    if (d->d_tag == DT_RELAENT) so_relaent = d->d_val;
                    if (d->d_tag == DT_JMPREL) so_jmprel = so_base + d->d_val;
                    if (d->d_tag == DT_PLTRELSZ) so_pltrelsz = d->d_val;
                    if (d->d_tag == DT_PLTREL) so_pltrel = d->d_val;
                }
            }

            
            if (so_rela) {
                for (unsigned long j = 0; j + so_relaent <= so_relasz; j += so_relaent) {
                    rela_t *r = (rela_t*)(so_rela + j);
                    unsigned long t = ELF64_R_TYPE(r->r_info);
                    if (t == R_X86_64_RELATIVE) {
                        *(unsigned long*)(so_base + r->r_offset) = so_base + r->r_addend;
                    } else if (t == R_X86_64_GLOB_DAT || t == R_X86_64_JUMP_SLOT || t == R_X86_64_64) {
                        unsigned long si = ELF64_R_SYM(r->r_info);
                        sym_t *stab = (sym_t*)libs[nlibs].symtab;
                        char *stabstr = (char*)libs[nlibs].strtab;
                        const char *name = stabstr + stab[si].st_name;
                        unsigned long addr = lookup_symbol(name, libs, nlibs + 1);
                        if (!addr && stab[si].st_value)
                            addr = so_base + stab[si].st_value;
                        if (!addr) {
                            puts("ld.so: unresolved shared relocation: ");
                            puts(name);
                            puts("\n");
                            syscall(SYS_EXIT, 1, 0, 0);
                        }
                        *(unsigned long*)(so_base + r->r_offset) = addr + (unsigned long)r->r_addend;
                    }
                }
            }

            
            if (so_jmprel && so_pltrel) {
                unsigned long es = (so_pltrel == 7) ? so_relaent : 8;
                for (unsigned long j = 0; j + es <= so_pltrelsz; j += es) {
                    if (so_pltrel != 7) break;
                    rela_t *r = (rela_t*)(so_jmprel + j);
                    unsigned long t = ELF64_R_TYPE(r->r_info);
                    if (t == R_X86_64_GLOB_DAT || t == R_X86_64_JUMP_SLOT || t == R_X86_64_64) {
                        unsigned long si = ELF64_R_SYM(r->r_info);
                        char *nm = (char*)libs[nlibs].strtab + ((sym_t*)libs[nlibs].symtab)[si].st_name;
                        unsigned long addr = lookup_symbol(nm, libs, nlibs + 1);
                        if (!addr) addr = so_base + ((sym_t*)libs[nlibs].symtab)[si].st_value;
                        *(unsigned long*)(so_base + r->r_offset) = addr;
                    }
                }
            }

            {
                char hex[20];
                for (int i = 0; i < 16; i++) hex[i] = '0';
                hex[16] = '\n'; hex[17] = 0;
                unsigned long v;
                v = libs[nlibs].base; for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                puts("ld.so: so loaded base="); puts(hex);
                v = libs[nlibs].symtab; for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                puts("ld.so: so symtab="); puts(hex);
                v = libs[nlibs].strtab; for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                puts("ld.so: so strtab="); puts(hex);
                v = libs[nlibs].strsz; for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                puts("ld.so: so strsz="); puts(hex);
            }
            close(fd);
            next_lib_base += span + 0x10000UL;
            nlibs++;
        }
    }

    puts("ld.so: process relocations\n");
    
    if (exec_dynamic) {
        
        if (exec_rela) {
            for (unsigned long j = 0; j + exec_relaent <= exec_relasz; j += exec_relaent) {
                rela_t *r = (rela_t*)(exec_rela + j);
                if (ELF64_R_TYPE(r->r_info) == R_X86_64_RELATIVE)
                    *(unsigned long*)(r->r_offset) = r->r_addend;
            }
        }

        
        unsigned long es = (exec_pltrel == 7) ? exec_relaent : 8;
        if (exec_jmprel) {
            for (unsigned long j = 0; j + es <= exec_pltrelsz; j += es) {
                if (exec_pltrel != 7) break;
                rela_t *r = (rela_t*)(exec_jmprel + j);
                unsigned long t = ELF64_R_TYPE(r->r_info);
                if (t == R_X86_64_GLOB_DAT || t == R_X86_64_JUMP_SLOT || t == R_X86_64_64) {
                    unsigned long si = ELF64_R_SYM(r->r_info);
                    char *name = (char*)exec_strtab + ((sym_t*)exec_symtab)[si].st_name;
                    {
                        char hex[20];
                        for (int i = 0; i < 16; i++) hex[i] = '0';
                        hex[16] = '\n'; hex[17] = 0;
                        puts("ld.so: resolve "); puts(name); puts(" at "); 
                        unsigned long v = r->r_offset;
                        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                        puts(hex);
                    }
                    unsigned long addr = lookup_symbol(name, libs, nlibs);
                    if (addr) {
                        *(unsigned long*)(r->r_offset) = addr;
                    } else {
                        puts("ld.so: unresolved PLT: "); puts(name); puts("\n");
                        syscall(SYS_EXIT, 1, 0, 0);
                    }
                }
            }
        }
        
        if (exec_rela) {
            for (unsigned long j = 0; j + exec_relaent <= exec_relasz; j += exec_relaent) {
                rela_t *r = (rela_t*)(exec_rela + j);
                unsigned long t = ELF64_R_TYPE(r->r_info);
                if (t == R_X86_64_GLOB_DAT || t == R_X86_64_64) {
                    unsigned long si = ELF64_R_SYM(r->r_info);
                    char *name = (char*)exec_strtab + ((sym_t*)exec_symtab)[si].st_name;
                    {
                        char hex[20];
                        for (int i = 0; i < 16; i++) hex[i] = '0';
                        hex[16] = '\n'; hex[17] = 0;
                        puts("ld.so: resolve "); puts(name); puts(" at ");
                        unsigned long v = r->r_offset;
                        for (int i = 15; i >= 0; i--) { hex[i] = "0123456789ABCDEF"[v & 0xF]; v >>= 4; }
                        puts(hex);
                    }
                    unsigned long addr = lookup_symbol(name, libs, nlibs);
                    if (addr) {
                        *(unsigned long*)(r->r_offset) = addr;
                    } else {
                        puts("ld.so: unresolved GLOB: "); puts(name); puts("\n");
                        syscall(SYS_EXIT, 1, 0, 0);
                    }
                }
            }
        }
    }

    puts("ld.so: jumping to entry\n");
    jump_to_program(initial_stack, exec_entry);
    __builtin_unreachable();
}

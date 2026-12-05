#include "syscall.h"
#include "process.h"
#include "elf.h"
#include "paging.h"
#include <vga.h>
#include <vfs.h>
#include <ext2.h>
#include <fat32.h>
#include <iso9660.h>
#include <string.h>
#include <mm.h>
#include <io.h>
#include <user_copy.h>
#include <net.h>
#include <tcp.h>
#include "users.h"
#include "../dev/device_manager.h"
#include <keyboard.h>  // Добавляем для kbd_has_key и kbd_read_nonblock
#include <mouse.h>    // для mouse_state_t / mouse

void* memcpy(void* dest, const void* src, usize n) { return kmemcpy(dest, src, n); }

static void serial_putc(char c) {
    int t = 100000;
    while (!(inb(0x3F8 + 5) & 0x20) && --t);
    if (t > 0) outb(0x3F8, c);
}

struct sys_dirent {
    u64 d_ino;
    char d_name[64];
};

struct sys_stat {
    u64 st_ino;
    u64 st_size;
    u32 st_mode;
};

struct sys_utsname {
    char sysname[64];
    char nodename[64];
    char release[64];
    char version[64];
    char machine[64];
};

struct sys_taskinfo {
    u64 t_pid;
    u64 t_ppid;
    u64 t_state;
    char t_name[64];
};

// Структура termios для IOCTL
struct termios {
    unsigned int c_iflag;
    unsigned int c_oflag;
    unsigned int c_cflag;
    unsigned int c_lflag;
    unsigned char c_cc[32];
};

// Структура rusage для GETRUSAGE
struct rusage {
    struct { long tv_sec; long tv_usec; } ru_utime;
    struct { long tv_sec; long tv_usec; } ru_stime;
    long ru_maxrss;
    long ru_ixrss;
    long ru_idrss;
    long ru_isrss;
    long ru_minflt;
    long ru_majflt;
    long ru_nswap;
    long ru_inblock;
    long ru_oublock;
    long ru_msgsnd;
    long ru_msgrcv;
    long ru_nsignals;
    long ru_nvcsw;
    long ru_nivcsw;
};

static int user_path_to_buf(const char *path, char *out, u64 size) {
    if (!path || size == 0) return -1;
    return strncpy_from_user(out, (u64)path, size - 1);
}

static void resolve_cwd_path(const char *path, char *out, u64 out_size) {
    if (!path || !*path) { out[0] = '\0'; return; }
    if (path[0] == '/') {
        kstrncpy(out, path, out_size);
        return;
    }
    process_t *p = process_get_current();
    if (p && p->cwd[0]) {
        kstrncpy(out, p->cwd, out_size);
        u64 len = kstrlen(out);
        if (len > 0 && len + 1 < out_size && out[len - 1] != '/') {
            out[len++] = '/';
            out[len] = '\0';
        }
        const char *s = path;
        while (len + 1 < out_size && *s) {
            out[len++] = *s++;
        }
        out[len] = '\0';
    } else {
        kstrncpy(out, path, out_size);
    }
}

static u64 syscall_write(u64 fd, u64 buf, u64 count) {
    if ((fd == 1 || fd == 2) && !vfs_get_file((int)fd)) {
        /* Console fallback (text mode): fd 1/2 not redirected to a pty/pipe. */
        if (count == 0) return 0;

        if (!user_range_mapped(buf, count)) return -1;

        for (u64 i = 0; i < count; i++) {
            vga_putc(((const char*)buf)[i], ATTR_DEFAULT);
            serial_putc(((const char*)buf)[i]);
        }
        return count;
    }
    if (!user_range_mapped(buf, count)) return -1;
    return vfs_write((int)fd, (const char*)buf, (size_t)count);
}

static u64 syscall_read(u64 fd, u64 buf, u64 count) {
    if (count == 0) return 0;
    if (!user_range_mapped(buf, count)) return -1;
    char *kbuf = kmalloc(count);
    if (!kbuf) return -1;
    u64 r = vfs_read((int)fd, kbuf, (size_t)count);
    if ((int)r > 0) {
        if (copy_to_user(buf, kbuf, (u64)r) < 0) { kfree(kbuf); return -1; }
    }
    kfree(kbuf);
    return r;
}

static u64 syscall_open(u64 path, u64 flags, u64 unused) {
    (void)unused;
    char pbuf[VFS_MAX_PATH];
    if (user_path_to_buf((const char*)path, pbuf, sizeof(pbuf)) < 0) return -1;
    return vfs_open(pbuf, (u32)flags);
}

static u64 syscall_close(u64 fd, u64 unused1, u64 unused2) {
    (void)unused1; (void)unused2;
    return vfs_close((int)fd);
}

static u64 syscall_lseek(u64 fd, u64 offset, u64 whence) {
    return vfs_seek((int)fd, (i64)offset, (int)whence);
}

static int fork_share_page(u64 src_pml4, u64 dst_pml4, u64 vaddr) {
    u64 *src_pte = paging_get_pte(src_pml4, vaddr);
    if (!src_pte) return -1;

    u64 entry = *src_pte;
    u64 original_entry = entry;
    u64 phys = entry & PAGE_ADDR_MASK;
    u64 flags = entry & ~PAGE_ADDR_MASK;
    mem_info_t *minfo = mm_get_info();
    u64 max_phys = minfo->phys.base_addr +
                   (minfo->phys.total_pages * PAGE_SIZE);

    /* RAM-backed mappings participate in reference counting.  MMIO/device
       mappings are intentionally shared unchanged and never freed as RAM. */
    if (phys >= minfo->phys.base_addr && phys < max_phys) {
        if (phys_ref_page(phys) < 0) return -1;
        if (entry & PAGE_WRITE) {
            entry = (entry & ~PAGE_WRITE) | PAGE_COW;
            *src_pte = entry;
            flags = entry & ~PAGE_ADDR_MASK;
            /* The parent is currently running this address space. */
            paging_invlpg(vaddr);
        }
    }

    paging_map_page(dst_pml4, vaddr, phys, flags);
    u64 *dst_pte = paging_get_pte(dst_pml4, vaddr);
    if (!dst_pte || ((*dst_pte & PAGE_ADDR_MASK) != phys)) {
        /* Undo the reference acquired above when page-table allocation fails. */
        if (phys >= minfo->phys.base_addr && phys < max_phys)
            phys_free_page(phys);
        if (*src_pte != original_entry) {
            *src_pte = original_entry;
            paging_invlpg(vaddr);
        }
        return -1;
    }
    return 0;
}

static int fork_deep_copy_user(u64 src_pml4, u64 dst_pml4) {
    u64 *src_v = (u64*)PHYS_TO_VIRT(src_pml4);

    for (int pml4i = 0; pml4i < 256; pml4i++) {
        if (!(src_v[pml4i] & PAGE_PRESENT)) continue;
        u64 pdp_phys = src_v[pml4i] & PAGE_ADDR_MASK;
        u64 *pdp_v = (u64*)PHYS_TO_VIRT(pdp_phys);

        for (int pdpi = 0; pdpi < 512; pdpi++) {
            if (!(pdp_v[pdpi] & PAGE_PRESENT)) continue;
            /* User address spaces currently use 4 KiB leaves.  Failing the
               fork is safer than silently truncating a large-page mapping. */
            if (pdp_v[pdpi] & PAGE_PS) return -1;

            u64 pd_phys = pdp_v[pdpi] & PAGE_ADDR_MASK;
            u64 *pd_v = (u64*)PHYS_TO_VIRT(pd_phys);
            for (int pdi = 0; pdi < 512; pdi++) {
                if (!(pd_v[pdi] & PAGE_PRESENT)) continue;
                if (pd_v[pdi] & PAGE_PS) return -1;

                u64 pt_phys = pd_v[pdi] & PAGE_ADDR_MASK;
                u64 *pt_v = (u64*)PHYS_TO_VIRT(pt_phys);
                for (int pti = 0; pti < 512; pti++) {
                    if (!(pt_v[pti] & PAGE_PRESENT)) continue;
                    u64 vaddr = ((u64)pml4i << 39) |
                                ((u64)pdpi << 30) |
                                ((u64)pdi << 21) |
                                ((u64)pti << 12);
                    if (fork_share_page(src_pml4, dst_pml4, vaddr) < 0)
                        return -1;
                }
            }
        }
    }
    return 0;
}

static int syscall_fork(u64 *frame) {
    process_t *parent = process_get_current();
    if (!parent || !parent->is_user) return -1;

    process_t *child = process_find_slot();
    if (!child) return -1;

    child->pid = process_alloc_pid();
    child->ppid = parent->pid;
    kstrncpy(child->name, parent->name, 63);
    child->state = PROC_READY;
    child->in_use = true;
    child->is_user = true;
    child->is_foreground = false;

    child->kernel_rsp = process_alloc_kernel_stack();
    if (!child->kernel_rsp) { child->in_use = false; return -1; }

    child->pml4 = paging_create_pml4();
    if (!child->pml4) {
        phys_free_pages(VIRT_TO_PHYS(child->kernel_rsp - PROCESS_STACK),
                        process_kernel_stack_pages());
        child->in_use = false;
        return -1;
    }

    u64 *src_pml4 = (u64*)PHYS_TO_VIRT(parent->pml4);
    u64 *dst_pml4 = (u64*)PHYS_TO_VIRT(child->pml4);
    for (int i = 256; i < 512; i++)
        dst_pml4[i] = src_pml4[i];

    if (fork_deep_copy_user(parent->pml4, child->pml4) < 0) {
        reap_walk_pml4(child->pml4);
        phys_free_pages(VIRT_TO_PHYS(child->kernel_rsp - PROCESS_STACK),
                        process_kernel_stack_pages());
        child->in_use = false;
        return -1;
    }

    child->brk = parent->brk;
    child->mmap_next = parent->mmap_next;
    kmemcpy(child->vm_regions, parent->vm_regions, sizeof(child->vm_regions));
    child->uid = parent->uid;
    child->gid = parent->gid;
    child->euid = parent->euid;
    child->egid = parent->egid;
    kstrcpy(child->cwd, parent->cwd);
    if (vfs_proc_files_clone(child) < 0) {
        reap_walk_pml4(child->pml4);
        phys_free_pages(VIRT_TO_PHYS(child->kernel_rsp - PROCESS_STACK),
                        process_kernel_stack_pages());
        child->in_use = false;
        return -1;
    }

    parent->context.rax    = frame[0];
    parent->context.rbx    = frame[1];
    parent->context.rcx    = frame[2];
    parent->context.rdx    = frame[3];
    parent->context.rsi    = frame[4];
    parent->context.rdi    = frame[5];
    parent->context.rbp    = frame[6];
    parent->context.r8     = frame[7];
    parent->context.r9     = frame[8];
    parent->context.r10    = frame[9];
    parent->context.r11    = frame[10];
    parent->context.r12    = frame[11];
    parent->context.r13    = frame[12];
    parent->context.r14    = frame[13];
    parent->context.r15    = frame[14];
    parent->context.rip    = frame[15];
    parent->context.cs     = frame[16];
    parent->context.rflags = frame[17];
    parent->context.rsp    = frame[18];
    parent->context.ss     = frame[19];

    kmemcpy(&child->context, &parent->context, sizeof(process_context_t));
    child->context.rax = 0;
    child->user_entry = parent->user_entry;
    child->user_rsp = parent->user_rsp;

    return child->pid;
}

#define ARGV_MAX 64
#define ARGV_DATA_MAX 4096

static int syscall_exec(const char *path, u64 argv_u, u64 *frame) {
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user) return -1;

    char argv_data[ARGV_DATA_MAX];
    u64 argv_off[ARGV_MAX];
    int argc = 0;
    u64 data_used = 0;

    if (argv_u) {
        u64 ptr_buf[ARGV_MAX];
        if (copy_from_user(ptr_buf, argv_u, ARGV_MAX * sizeof(u64)) < 0)
            argv_u = 0;
        if (argv_u) {
            while (argc < ARGV_MAX) {
                u64 u_str = ptr_buf[argc];
                if (!u_str || u_str >= USER_TASK_SIZE) break;
                argv_off[argc] = data_used;
                int r = strncpy_from_user(&argv_data[data_used], u_str,
                                          ARGV_DATA_MAX - data_used);
                if (r <= 0) break;
                data_used += (u64)(r - 1) + 1;
                argc++;
            }
        }
    }

    char path_buf[256];
    int path_r = strncpy_from_user(path_buf, (u64)path, sizeof(path_buf));
    if (path_r < 0) return -1;
    u64 path_len = (u64)path_r;

    u64 old_pml4 = cur->pml4;
    u64 new_pml4 = paging_create_pml4();
    if (!new_pml4) return -1;

    u64 exec_entry, exec_phdr;
    u16 exec_phnum, exec_phentsize;
    u64 entry, rsp;
    int interp_ret = elf_load_interp(path_buf, new_pml4,
                                      &exec_entry, &exec_phdr,
                                      &exec_phnum, &exec_phentsize,
                                      &entry, &rsp);
    if (interp_ret < 0) {
        reap_walk_pml4(new_pml4);
        return -1;
    }

    reap_walk_pml4(old_pml4);

    cur->pml4 = new_pml4;
    paging_set_cr3(new_pml4);

    u64 stack_top = rsp;

    u64 str_vaddr[ARGV_MAX];
    u64 str_pos = stack_top;
    for (int i = argc - 1; i >= 0; i--) {
        char *s = &argv_data[argv_off[i]];
        u64 len = 0;
        while (s[len]) len++;
        len++;
        str_pos -= len;
        str_vaddr[i] = str_pos;
    }

    str_pos -= path_len;
    u64 exec_path_vaddr = str_pos;
    str_pos &= ~15ULL;

    u64 auxv[14];
    int auxc = 0;
    if (interp_ret == 1) {
        auxv[auxc++] = AT_EXEC_FILENAME; auxv[auxc++] = exec_path_vaddr;
        auxv[auxc++] = AT_BASE;          auxv[auxc++] = USER_INTERP_BASE;
        auxv[auxc++] = AT_ENTRY;         auxv[auxc++] = exec_entry;
        auxv[auxc++] = AT_PHDR;          auxv[auxc++] = exec_phdr;
        auxv[auxc++] = AT_PHENT;         auxv[auxc++] = (u64)exec_phentsize;
        auxv[auxc++] = AT_PHNUM;         auxv[auxc++] = (u64)exec_phnum;
    }
    auxv[auxc++] = AT_NULL; auxv[auxc++] = 0;

    u64 auxv_bytes = (u64)auxc * 8;
    u64 envp_bytes = 8;
    u64 argv_bytes = (u64)(argc + 1) * 8;
    u64 ptr_total = auxv_bytes + envp_bytes + argv_bytes + 8;
    rsp = str_pos - ptr_total;
    rsp &= ~15ULL;

    for (int i = 0; i < argc; i++) {
        char *s = &argv_data[argv_off[i]];
        u64 addr = str_vaddr[i];
        while (*s) {
            u64 phys = paging_virt_to_phys(new_pml4, addr);
            *(char*)PHYS_TO_VIRT(phys) = *s;
            s++; addr++;
        }
        u64 phys = paging_virt_to_phys(new_pml4, addr);
        *(char*)PHYS_TO_VIRT(phys) = 0;
    }

    {
        u64 addr = exec_path_vaddr;
        for (u64 i = 0; i < path_len; i++) {
            u64 phys = paging_virt_to_phys(new_pml4, addr);
            *(char*)PHYS_TO_VIRT(phys) = path_buf[i];
            addr++;
        }
    }

    u64 argi_off = rsp + 8;
    for (int i = 0; i < argc; i++) {
        u64 slot = argi_off + (u64)i * 8;
        u64 phys = paging_virt_to_phys(new_pml4, slot);
        *(u64*)PHYS_TO_VIRT(phys) = str_vaddr[i];
    }

    {
        u64 slot = argi_off + (u64)argc * 8;
        u64 phys = paging_virt_to_phys(new_pml4, slot);
        *(u64*)PHYS_TO_VIRT(phys) = 0;
    }

    {
        u64 slot = argi_off + (u64)(argc + 1) * 8;
        u64 phys = paging_virt_to_phys(new_pml4, slot);
        *(u64*)PHYS_TO_VIRT(phys) = 0;
    }

    u64 auxv_off = argi_off + (u64)(argc + 1) * 8 + 8;
    for (int i = 0; i < auxc; i++) {
        u64 slot = auxv_off + (u64)i * 8;
        u64 phys = paging_virt_to_phys(new_pml4, slot);
        *(u64*)PHYS_TO_VIRT(phys) = auxv[i];
    }

    {
        u64 phys = paging_virt_to_phys(new_pml4, rsp);
        if (phys) {
            *(u64*)PHYS_TO_VIRT(phys) = (u64)argc;
        }
    }

    cur->context.rip = entry;
    cur->context.rsp = rsp;
    cur->mmap_next = 0x7E000000;
    kmemset(cur->vm_regions, 0, sizeof(cur->vm_regions));
    cur->context.cs = 0x1B;
    cur->context.ss = 0x23;
    cur->context.rflags = 0x202;
    cur->context.rax = 0;
    cur->context.rbx = 0;
    cur->context.rcx = 0;
    cur->context.rdx = 0;
    cur->context.rsi = 0;
    cur->context.rdi = 0;
    cur->context.rbp = 0;
    cur->context.r8 = 0;
    cur->context.r9 = 0;
    cur->context.r10 = 0;
    cur->context.r11 = 0;
    cur->context.r12 = 0;
    cur->context.r13 = 0;
    cur->context.r14 = 0;
    cur->context.r15 = 0;

    cur->user_entry = entry;
    cur->user_rsp = rsp;

    frame[15] = entry;
    frame[18] = rsp;
    frame[17] = 0x202;
    frame[16] = 0x1B;
    frame[19] = 0x23;

    return 0;
}

#define MAP_SHARED     0x01
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20
#define PROT_READ      0x01
#define PROT_WRITE     0x02
#define PROT_EXEC      0x04

static process_vm_region_t *vm_region_alloc(process_t *p) {
    for (int i = 0; i < PROCESS_MAX_VM_REGIONS; i++)
        if (!p->vm_regions[i].active) return &p->vm_regions[i];
    return NULL;
}

/* Do not let mmap replace an ELF, stack, brk, eager mmap, or lazy mmap page. */
static int vm_range_available(process_t *p, u64 base, u64 length) {
    if (!p || !p->pml4 || length == 0 || base > USER_TASK_SIZE - length)
        return 0;
    u64 end = base + length;
    for (int i = 0; i < PROCESS_MAX_VM_REGIONS; i++) {
        process_vm_region_t *r = &p->vm_regions[i];
        if (!r->active) continue;
        u64 region_end = r->base + r->length;
        if (base < region_end && end > r->base) return 0;
    }
    for (u64 page = base; page < end; page += PAGE_SIZE) {
        if (paging_virt_to_phys(p->pml4, page)) return 0;
    }
    return 1;
}

static u64 sys_mmap(u64 addr, u64 length, u64 prot, u64 flags, int fd, u64 offset) {
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user || length == 0) return (u64)-1;
    if (length > (u64)-1 - 0xFFFULL) return (u64)-1;
    length = (length + 0xFFFULL) & ~0xFFFULL;
    u64 pages = length / PAGE_SIZE;

    if (addr == 0) {
        addr = cur->mmap_next;
        if (addr == 0) addr = 0x60000000;
    }
    addr &= ~0xFFFULL;
    if (addr >= USER_TASK_SIZE || length > USER_TASK_SIZE - addr)
        return (u64)-1;
    if (!vm_range_available(cur, addr, length)) return (u64)-1;

    /* Private anonymous memory is demand-paged.  File-backed and shared
       mappings retain the existing eager path until their backing semantics
       are implemented fully. */
    int lazy_anon = ((flags & MAP_ANONYMOUS) && (flags & MAP_PRIVATE) && fd < 0);
    if (lazy_anon) {
        process_vm_region_t *r = vm_region_alloc(cur);
        if (!r) return (u64)-1;
        r->base = addr;
        r->length = length;
        r->prot = (u32)prot;
        r->flags = (u32)flags;
        r->active = 1;
        r->lazy = 1;
        cur->mmap_next = addr + length;
        return addr;
    }

    for (u64 i = 0; i < pages; i++) {
        u64 phys = phys_alloc_page();
        if (!phys) {
            for (u64 j = 0; j < i; j++)
                phys_free_page(paging_unmap_page(cur->pml4, addr + j * PAGE_SIZE));
            return (u64)-1;
        }
        kmemset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
        u64 page_flags = PAGE_PRESENT | PAGE_USER;
        if (prot & PROT_WRITE) page_flags |= PAGE_WRITE;
        u64 page_addr = addr + i * PAGE_SIZE;
        paging_map_page(cur->pml4, page_addr, phys, page_flags);
        u64 mapped = paging_virt_to_phys(cur->pml4, page_addr);
        if (!mapped || (mapped & PAGE_ADDR_MASK) != phys) {
            phys_free_page(phys);
            for (u64 j = 0; j < i; j++) {
                u64 old_phys = paging_unmap_page(cur->pml4, addr + j * PAGE_SIZE);
                if (old_phys) phys_free_page(old_phys);
            }
            return (u64)-1;
        }
    }

    if (fd >= 0 && !(flags & MAP_ANONYMOUS)) {
        for (u64 i = 0; i < pages; i++) {
            u64 page_virt = addr + i * PAGE_SIZE;
            u64 page_phys = paging_virt_to_phys(cur->pml4, page_virt);
            if (!page_phys) continue;
            vfs_seek(fd, offset + i * PAGE_SIZE, VFS_SEEK_SET);
            vfs_read(fd, (void*)PHYS_TO_VIRT(page_phys), PAGE_SIZE);
        }
    }

    cur->mmap_next = addr + length;
    return addr;
}

static int vm_unmap_regions(process_t *cur, u64 addr, u64 end) {
    int splits_needed = 0, free_slots = 0;
    for (int i = 0; i < PROCESS_MAX_VM_REGIONS; i++) {
        process_vm_region_t *r = &cur->vm_regions[i];
        if (!r->active) free_slots++;
        if (!r->active || !r->lazy) continue;
        u64 rb = r->base, re = rb + r->length;
        if (addr >= re || end <= rb) continue;
        if (addr > rb && end < re) splits_needed++;
    }
    if (splits_needed > free_slots) return -1;

    for (int i = 0; i < PROCESS_MAX_VM_REGIONS; i++) {
        process_vm_region_t *r = &cur->vm_regions[i];
        if (!r->active || !r->lazy) continue;
        u64 rb = r->base, re = rb + r->length;
        if (addr >= re || end <= rb) continue;
        u64 ub = addr > rb ? addr : rb;
        u64 ue = end < re ? end : re;
        if (ub <= rb && ue >= re) {
            r->active = 0;
        } else if (ub <= rb) {
            r->base = ue;
            r->length = re - ue;
        } else if (ue >= re) {
            r->length = ub - rb;
        } else {
            process_vm_region_t *tail = vm_region_alloc(cur);
            if (!tail) return -1; /* preflight above should make this impossible */
            *tail = *r;
            tail->base = ue;
            tail->length = re - ue;
            r->length = ub - rb;
        }
    }
    return 0;
}

static u64 sys_munmap(u64 addr, u64 length) {
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user || length == 0) return (u64)-1;
    if (length > (u64)-1 - 0xFFFULL) return (u64)-1;
    length = (length + 0xFFFULL) & ~0xFFFULL;
    addr &= ~0xFFFULL;
    if (addr >= USER_TASK_SIZE || length > USER_TASK_SIZE - addr) return (u64)-1;
    if (vm_unmap_regions(cur, addr, addr + length) < 0) return (u64)-1;

    for (u64 i = 0; i < length / PAGE_SIZE; i++) {
        u64 phys = paging_unmap_page(cur->pml4, addr + i * PAGE_SIZE);
        if (phys) phys_free_page(phys);
    }
    return 0;
}

static u64 sys_brk(u64 new_brk) {
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user) return -1;

    if (new_brk == 0)
        return cur->brk;

    u64 old_brk = cur->brk;
    u64 old_page = old_brk & ~0xFFFULL;
    u64 new_page = new_brk & ~0xFFFULL;

    if (new_brk > old_brk) {
        for (u64 p = old_page + ((old_brk & 0xFFF) ? 0x1000 : 0); p <= new_page; p += 0x1000) {
            u64 phys = phys_alloc_page();
            if (!phys) return -1;
            paging_map_page(cur->pml4, p, phys, PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
        }
    } else {
        for (u64 p = new_page + 0x1000; p <= old_page; p += 0x1000) {
            u64 phys = paging_unmap_page(cur->pml4, p);
            if (phys) phys_free_page(phys);
        }
    }

    cur->brk = new_brk;
    return new_brk;
}

// Внешние функции из keyboard.c
extern bool kbd_has_key(void);
extern char kbd_read_nonblock(void);

u64 syscall_dispatch(u64 num, u64 arg1, u64 arg2, u64 arg3) {
    switch (num) {
        case SYS_EXIT: {
            process_t *cur = process_get_current();
            if (cur) {
                cur->state = PROC_ZOMBIE;
                cur->exit_code = (int)arg1;
                process_clear_foreground_pid(cur->pid);
            }
            return 0;
        }
        case SYS_GETPID: return process_get_current() ? process_get_current()->pid : 0;
        case SYS_GETPPID: return process_get_current() ? process_get_current()->ppid : -1;
        case SYS_SLEEP:  process_sleep(arg1); return 0;
        case SYS_WRITE:  return syscall_write(arg1, arg2, arg3);
        case SYS_READ:   return syscall_read(arg1, arg2, arg3);
        case SYS_OPEN:   return syscall_open(arg1, arg2, arg3);
        case SYS_CLOSE:  return syscall_close(arg1, arg2, arg3);
        case SYS_LSEEK:  return syscall_lseek(arg1, arg2, arg3);
        case SYS_FORK:   return -1;
        case SYS_EXEC:   return -1;
        case SYS_MMAP:   return -1;
        case SYS_MUNMAP: return sys_munmap(arg1, arg2);
        case SYS_BRK:    return sys_brk(arg1);
        case SYS_GETUID: {
            process_t *p = process_get_current();
            return p ? p->uid : 0;
        }
        case SYS_GETEUID: {
            process_t *p = process_get_current();
            return p ? p->euid : 0;
        }
        case SYS_GETGID: {
            process_t *p = process_get_current();
            return p ? p->gid : 0;
        }
        case SYS_CHOWN: {
            process_t *p = process_get_current();
            if (!p || p->euid != 0) return -1;
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            return vfs_chown(pbuf, (u32)arg2, (u32)arg3);
        }
        case SYS_CHMOD: {
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            return vfs_chmod(pbuf, (u32)arg2);
        }
        case SYS_SETUID: {
            return -1;
        }
        case SYS_SETGID: {
            process_t *p = process_get_current();
            if (!p || p->euid != 0) return -1;
            p->gid = (u32)arg1;
            p->egid = (u32)arg1;
            return 0;
        }
        case SYS_GETDENTS: {
            struct sys_dirent kde;
            char name[64]; size_t ino;
            int r = vfs_readdir((int)arg1, name, &ino);
            if (r != VFS_OK) return r;
            kde.d_ino = ino;
            kstrncpy(kde.d_name, name, sizeof(kde.d_name) - 1);
            kde.d_name[sizeof(kde.d_name) - 1] = '\0';
            return (copy_to_user(arg2, &kde, sizeof(kde)) < 0) ? -1 : 1;
        }
        case SYS_STAT: {
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            struct vfs_inode st;
            int r = vfs_stat(pbuf, &st);
            if (r != VFS_OK) return r;
            struct sys_stat kst;
            kst.st_ino = st.ino;
            kst.st_size = st.size;
            kst.st_mode = st.mode;
            return (copy_to_user(arg2, &kst, sizeof(kst)) < 0) ? -1 : 0;
        }
        case SYS_CHDIR: {
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            char full[VFS_MAX_PATH];
            resolve_cwd_path(pbuf, full, sizeof(full));
            struct vfs_inode st;
            int r = vfs_stat(full, &st);
            if (r != VFS_OK) return r;
            if (!(st.mode & VFS_TYPE_DIR)) return -1;
            process_t *pch = process_get_current();
            if (pch) kstrcpy(pch->cwd, full);
            return 0;
        }
        case SYS_MKDIR: {
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            return vfs_mkdir(pbuf);
        }
        case SYS_UNAME: {
            struct sys_utsname k_uname;
            kstrcpy(k_uname.sysname, "Pinex");
            kstrcpy(k_uname.nodename, "pinex");
            kstrcpy(k_uname.release, "2.4.1");
            kstrcpy(k_uname.version, "Matsu");
            kstrcpy(k_uname.machine, "x86_64");
            return (copy_to_user(arg1, &k_uname, sizeof(k_uname)) < 0) ? -1 : 0;
        }
        case SYS_REBOOT: {
            while ((inb(0x64) & 0x02));
            outb(0x64, 0xFE);
            return 0;
        }
        case SYS_SHUTDOWN: {
            outw(0x604, 0x2000);
            return 0;
        }
        case SYS_CLEAR:
            vga_clear();
            return 0;
        case SYS_WAITPID: {
            process_t *cur = process_get_current();
            if (!cur) return -1;
            int target_pid = (int)arg1;
            int options = (int)arg2; (void)options;
            for (int i = 1; i < MAX_PROCESSES; i++) {
                process_t *p = process_get_by_index(i);
                if (p && p->in_use && p->ppid == cur->pid) {
                    if (target_pid > 0 && p->pid != target_pid) continue;
                    if (p->state == PROC_ZOMBIE) {
                        int pid = p->pid;
                        process_reap(pid);
                        return (u64)pid;
                    }
                }
            }
            return 0;
        }
        case SYS_UNLINK: {
            char full[VFS_MAX_PATH];
            resolve_cwd_path((const char*)arg1, full, sizeof(full));
            return vfs_unlink(full);
        }
        case SYS_FSTAT: {
            char pbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pbuf, sizeof(pbuf)) < 0) return -1;
            struct vfs_inode st;
            int r = vfs_stat(pbuf, &st);
            if (r != VFS_OK) return r;

            /*
             * SYS_FSTAT exposes the userspace struct stat ABI, not the
             * internal kernel vfs_inode.  Copying the latter leaked kernel
             * pointers (and, before the inode fix, copied a 512 KiB object)
             * into a user buffer.
             */
            struct sys_stat kst;
            kst.st_ino = st.ino;
            kst.st_size = st.size;
            kst.st_mode = st.mode;
            return (copy_to_user(arg2, &kst, sizeof(kst)) < 0) ? -1 : 0;
        }
        case SYS_GETCWD: {
            char *ubuf = (char*)arg1;
            unsigned long len = (unsigned long)arg2;
            process_t *p = process_get_current();
            if (!p || !ubuf || len == 0) return -1;
            unsigned long i = 0;
            while (i < len - 1 && i < 255 && p->cwd[i]) {
                ubuf[i] = p->cwd[i];
                i++;
            }
            ubuf[i] = '\0';
            return (long)i;
        }
        case SYS_GUI:
            /* GUI теперь ring-3 процесс /bin/gui (запускается шеллом через exec) */
            return 0;
        case SYS_MOUSE: {
            /* отдаём userspace снимок состояния мыши (абс. позиция + кнопки) */
            struct gui_mouse_snap {
                int  x, y;
                int  left, right, middle;
            } m;
            m.x = mouse.x; m.y = mouse.y;
            m.left = mouse.left ? 1 : 0;
            m.right = mouse.right ? 1 : 0;
            m.middle = mouse.middle ? 1 : 0;
            return (copy_to_user(arg1, &m, sizeof(m)) < 0) ? -1 : 0;
        }
         case SYS_FB_MAP: {
            process_t *cur = process_get_current();
            if (!cur || !cur->is_user) return -1;
            if (!using_framebuffer) return -1;
            u64 fb_phys = VIRT_TO_PHYS(fb.address);   /* fb.address -- HHDM-виртуальный */
            u64 size = (u64)fb.pitch * fb.height;
            u64 pages = (size + 0xFFF) / 0x1000;
            u64 vaddr = cur->mmap_next;
            if (vaddr == 0) vaddr = 0x60000000;
            vaddr &= ~0xFFFULL;
            u64 flags = PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
            for (u64 i = 0; i < pages; i++)
                paging_map_page(cur->pml4, vaddr + i * 0x1000, fb_phys + i * 0x1000, flags);
            cur->mmap_next = vaddr + pages * 0x1000;
            return (long)vaddr;
        }
        case SYS_FB_INFO: {
            struct gui_fb_info {
                u32 width, height, pitch, bpp;
            } info;
            info.width = fb.width; info.height = fb.height;
            info.pitch = fb.pitch; info.bpp = fb.bpp;
            return (copy_to_user(arg1, &info, sizeof(info)) < 0) ? -1 : 0;
        }
        case SYS_TASKLIST: {
            struct sys_taskinfo *ubuf = (struct sys_taskinfo*)arg1;
            long max = (long)arg2;
            if (!ubuf || max <= 0) return 0;
            long n = 0;
            for (int i = 0; i < MAX_PROCESSES && n < max; i++) {
                process_t *p = process_get_by_index(i);
                if (!p || !p->in_use) continue;
                struct sys_taskinfo kinfo;
                kinfo.t_pid = p->pid;
                kinfo.t_ppid = p->ppid;
                kinfo.t_state = p->state;
                kstrncpy(kinfo.t_name, p->name, sizeof(kinfo.t_name) - 1);
                kinfo.t_name[sizeof(kinfo.t_name) - 1] = '\0';
                if (copy_to_user((u64)&ubuf[n], &kinfo, sizeof(kinfo)) < 0) break;
                n++;
            }
            return n;
        }
        case SYS_SUDO: {
            char pbuf[64];
            if (strncpy_from_user(pbuf, arg1, sizeof(pbuf)) < 0) return -1;
            return users_su_to_root(pbuf);
        }
        case SYS_CHPASS: {
            process_t *p = process_get_current();
            if (!p) return -1;
            char oldp[64], newp[64];
            if (strncpy_from_user(newp, arg2, sizeof(newp)) < 0) return -1;
            u32 target = p->euid == 0 && arg3 ? (u32)arg3 : p->uid;
            if (p->euid != 0) {
                if (strncpy_from_user(oldp, arg1, sizeof(oldp)) < 0) return -1;
                const user_t *u = user_by_uid(p->uid);
                if (!u || !user_check_pass(u, oldp)) return -1;
            }
            return user_set_pass(target, newp);
        }
        case SYS_USERNAME: {
            process_t *p = process_get_current();
            if (!p) return -1;
            const char *name = user_name_for_uid(p->euid);
            if (!name) name = "unknown";
            return (copy_to_user(arg1, name, 32) < 0) ? -1 : 0;
        }
        case SYS_KILL: {
            return process_kill((int)arg1, (int)arg2);
        }
        case SYS_UPTIME: {
            extern volatile u64 tick_count;
            extern u64 timer_freq(void);
            u64 uptime_ms = (tick_count * 1000) / timer_freq();
            if (copy_to_user(arg1, &uptime_ms, sizeof(u64)) < 0) return -1;
            return 0;
        }
        case SYS_MEMINFO: {
            struct {
                u64 total;
                u64 free;
                u64 used;
                u64 kernel;
            } info;
            
            mem_info_t *mm = mm_get_info();
            if (!mm) return -1;
            
            info.total = mm->map.total_usable;
            info.free = mm->phys.free_pages * PAGE_SIZE;
            info.used = mm->phys.used_pages * PAGE_SIZE + mm->kernel.allocated_bytes;
            info.kernel = mm->kernel.kernel_total;
            
            if (copy_to_user(arg1, &info, sizeof(info)) < 0) return -1;
            return 0;
        }
         case SYS_GETTIMEOFDAY: {
            extern volatile u64 tick_count;
            extern u64 timer_freq(void);
            extern u64 g_boot_epoch;
            
            u64 ms = (tick_count * 1000) / timer_freq();
            struct {
                long tv_sec;
                long tv_usec;
            } tv;
            
            tv.tv_sec  = (long)(g_boot_epoch + ms / 1000);
            tv.tv_usec = (long)((ms % 1000) * 1000);
            
            if (copy_to_user(arg1, &tv, sizeof(tv)) < 0) return -1;
            return 0;
        }
        case SYS_NANOSLEEP: {
            struct {
                long tv_sec;
                long tv_nsec;
            } req;
            
            if (copy_from_user(&req, arg1, sizeof(req)) < 0) return -1;
            
            u64 ms = req.tv_sec * 1000 + req.tv_nsec / 1000000;
            process_sleep(ms);
            return 0;
        }
        case SYS_CLOCK_GETTIME: {
            extern volatile u64 tick_count;
            extern u64 timer_freq(void);
            
            u64 ms = (tick_count * 1000) / timer_freq();
            struct {
                long tv_sec;
                long tv_nsec;
            } ts;
            
            ts.tv_sec = ms / 1000;
            ts.tv_nsec = (ms % 1000) * 1000000;
            
            if (copy_to_user(arg2, &ts, sizeof(ts)) < 0) return -1;
            return 0;
        }
        case SYS_IOCTL: {
            unsigned long request = arg2;
            unsigned long arg = arg3;
            
            // TCGETS - запрос терминальных настроек (0x5401)
            if (request == 0x5401) {
                struct termios term;
                
                term.c_iflag = 0;
                term.c_oflag = 0;
                term.c_cflag = 0x00000302;
                term.c_lflag = 0;
                kmemset(term.c_cc, 0, sizeof(term.c_cc));
                term.c_cc[4] = 1;
                term.c_cc[5] = 0;
                
                if (copy_to_user(arg, &term, sizeof(term)) < 0) return -1;
                return 0;
            }
            
            // FIONREAD - проверить сколько данных доступно для чтения (0x541B)
            if (request == 0x541B) {
                int bytes_available = 0;
                char c = kbd_read_nonblock();
                if (c != 0) {
                    bytes_available = 1;
                }
                if (copy_to_user(arg, &bytes_available, sizeof(int)) < 0) return -1;
                return 0;
            }
            
            return -1;
        }
        case SYS_POLL: {
            struct {
                int fd;
                short events;
                short revents;
            } fds;
            
            if (copy_from_user(&fds, arg1, sizeof(fds)) < 0) return -1;
            
            fds.revents = 0;
            if (fds.events & 0x0001) {
                if (kbd_has_key()) {
                    fds.revents |= 0x0001;
                }
            }
            
            if (copy_to_user(arg1, &fds, sizeof(fds)) < 0) return -1;
            return fds.revents ? 1 : 0;
        }
        case SYS_DUP: {
            int newfd = -1;
            for (int i = 0; i < VFS_MAX_OPEN; i++) {
                if (!vfs_get_file(i)) { newfd = i; break; }
            }
            if (newfd < 0) return -1;
            return (u64)vfs_dup2((int)arg1, newfd);
        }
        case SYS_DUP2: {
            return (u64)vfs_dup2((int)arg1, (int)arg2);
        }
        case SYS_PIPE: {
            int fds[2];
            if (vfs_pipe(fds) < 0) return -1;
            if (copy_to_user(arg1, fds, sizeof(fds)) < 0) return -1;
            return 0;
        }
        case SYS_ACCESS: {
            char path[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, path, sizeof(path)) < 0) return -1;
            
            int mode = (int)arg2;
            struct vfs_inode st;
            int r = vfs_stat(path, &st);
            if (r != VFS_OK) return -1;
            
            if (mode == 0) {
                return 0;
            }
            return -1;
        }
        case SYS_FCNTL: {
            int cmd = (int)arg2;
            struct vfs_file *f = vfs_get_file((int)arg1);
            if (!f) return -1;
            if (cmd == 3) return (long)f->flags;   /* F_GETFL */
            if (cmd == 4) {                        /* F_SETFL */
                f->flags = (u32)arg3;
                return 0;
            }
            return 0;
        }
        case SYS_SHM_MAP: {
            #define TERM_SHM_PAGES 8
            static u64 g_shm_phys[TERM_SHM_PAGES];
            static int g_shm_ready = 0;

            process_t *cur = process_get_current();
            if (!cur || !cur->is_user) return -1;

            if (!g_shm_ready) {
                for (int i = 0; i < TERM_SHM_PAGES; i++) {
                    g_shm_phys[i] = (u64)phys_alloc_page();
                    if (!g_shm_phys[i]) return -1;
                    kmemset((void*)PHYS_TO_VIRT(g_shm_phys[i]), 0, 0x1000);
                }
                g_shm_ready = 1;
            }

            u64 va = 0x70000000ULL;
            for (int i = 0; i < TERM_SHM_PAGES; i++) {
                paging_map_page(cur->pml4, va + (u64)i * 0x1000,
                                g_shm_phys[i],
                                PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
            
            }
            return (long)va;
        }
        case SYS_GETRUSAGE: {
            struct rusage ru;
            kmemset(&ru, 0, sizeof(ru));
            if (copy_to_user(arg1, &ru, sizeof(ru)) < 0) return -1;
            return 0;
        }
        case SYS_GETPAGESIZE: {
            return PAGE_SIZE;
        }
        case SYS_SETFGPID: {
            process_set_foreground((int)arg1);
            return 0;
        }
        case SYS_SETFGPIDS: {
            int count = (int)arg2;
            if (count <= 0) {
                process_set_foreground_group(NULL, 0);
                return 0;
            }
            if (count > MAX_PROCESSES) count = MAX_PROCESSES;
            int pids[MAX_PROCESSES];
            if (copy_from_user(pids, arg1, (u64)count * sizeof(int)) < 0) return -1;
            process_set_foreground_group(pids, count);
            return 0;
        }
        case SYS_STORAGE_SCAN: {
            int r = device_manager_rescan();
            return (u64)r;
        }
        case SYS_STORAGE_SYNC: {
            return (u64)device_manager_sync();
        }
        case SYS_BLKID: {
            int ordinal = (int)arg1;
            struct block_device *dev = device_manager_get_ordinal(ordinal);
            if (!dev) return (u64)-2;
            struct pinex_blkinfo info;
            if (device_manager_fill_info(dev, &info) < 0) return (u64)-1;
            return (copy_to_user(arg2, &info, sizeof(info)) < 0) ? (u64)-1 : 0;
        }
        case SYS_MOUNT: {
            char devbuf[64];
            char pathbuf[VFS_MAX_PATH];
            char fsbuf[32];
            if (user_path_to_buf((const char*)arg1, devbuf, sizeof(devbuf)) < 0) return (u64)-1;
            if (user_path_to_buf((const char*)arg2, pathbuf, sizeof(pathbuf)) < 0) return (u64)-1;
            fsbuf[0] = 0;
            if (arg3 && user_path_to_buf((const char*)arg3, fsbuf, sizeof(fsbuf)) < 0) return (u64)-1;

            char devname[64];
            if (kstrncmp(devbuf, "/dev/", 5) == 0) kstrncpy(devname, devbuf + 5, sizeof(devname));
            else kstrncpy(devname, devbuf, sizeof(devname));
            devname[sizeof(devname) - 1] = 0;

            if (!block_get(devname)) {
                int sr = device_manager_rescan();
                (void)sr;
            }
            struct block_device *dev = block_get(devname);
            if (!dev) return (u64)VFS_ERR_NOTFOUND;

            struct vfs_inode st;
            if (vfs_stat(pathbuf, &st) != VFS_OK || !(st.mode & VFS_TYPE_DIR))
                return (u64)VFS_ERR_NOTFOUND;

            struct vfs_fs_ops *ops = NULL;
            if (fsbuf[0]) {
                if (kstrcmp(fsbuf, "ext2") == 0) ops = &ext2_fs_ops;
                else if (kstrcmp(fsbuf, "fat32") == 0) ops = &fat32_fs_ops;
                else if (kstrcmp(fsbuf, "vfat") == 0) ops = &fat32_fs_ops;
                else if (kstrcmp(fsbuf, "iso9660") == 0) ops = &iso9660_fs_ops;
                else return (u64)VFS_ERR_NOTSUP;
            } else {
                char detected[16];
                int type = device_manager_detect_fs(dev, detected, sizeof(detected));
                if (type == PINEX_DEVICE_FS_EXT2) ops = &ext2_fs_ops;
                else if (type == PINEX_DEVICE_FS_FAT32) ops = &fat32_fs_ops;
                else if (type == PINEX_DEVICE_FS_ISO9660) ops = &iso9660_fs_ops;
                else return (u64)VFS_ERR_NOTSUP;
            }
            return (u64)vfs_mount_fs(devname, pathbuf, ops);
        }
        case SYS_UMOUNT: {
            char pathbuf[VFS_MAX_PATH];
            if (user_path_to_buf((const char*)arg1, pathbuf, sizeof(pathbuf)) < 0) return (u64)-1;
            if (kstrcmp(pathbuf, "/") == 0) return (u64)VFS_ERR_BUSY;
            return (u64)vfs_unmount(pathbuf);
        }
        case SYS_AUDIO_INIT: {
            /* Driver is initialized once in kernel_main with kernel cr3.
               Never re-init from a user process (wrong address space). */
            extern int ac97_available(void);
            return (u64)(ac97_available() ? 0 : -1);
        }
        case SYS_AUDIO_TONE: {
            extern int ac97_play_tone(int freq, int ms);
            return (u64)ac97_play_tone((int)arg1, (int)arg2);
        }
        case SYS_AUDIO_PLAY: {
            extern int ac97_play_pcm(const void *data, u32 bytes, int rate);
            if (arg2 == 0 || arg2 > 8192) return (u64)-1;
            u8 kbuf[8192];
            if (copy_from_user(kbuf, arg1, arg2) < 0) return (u64)-1;
            return (u64)ac97_play_pcm(kbuf, (u32)arg2, (int)arg3);
        }
        default: return -1;
    }
}

u64 syscall_dispatch_frame(u64 *frame) {
    u64 num = frame[0];
    u64 arg1 = frame[5];
    u64 arg2 = frame[4];
    u64 arg3 = frame[3];
    /* syscall6 passes argument 4 in r10.  The saved-frame layout is
       rax, rbx, rcx, rdx, rsi, rdi, rbp, r8, r9, r10, ... . */
    u64 arg4 = frame[9];
    u64 arg5 = frame[7];
    u64 arg6 = frame[8];

    u64 ret = 0;

    switch (num) {
        case SYS_FORK:    ret = (u64)syscall_fork(frame); break;
        case SYS_EXEC:    ret = (u64)syscall_exec((const char*)arg1, arg2, frame); break;
        case SYS_KEYBOARD: ret = (u64)(u8)kbd_read_ex(false, arg1 == 0); break;
        case SYS_MMAP:    ret = sys_mmap(arg1, arg2, arg3, arg4, (int)arg5, arg6); break;
        case SYS_SETUID: {
            process_t *p = process_get_current();
            if (!p) { ret = (u64)-1; break; }
            u32 new_uid = (u32)arg1;
            if (p->euid != 0 && new_uid != p->uid) { ret = (u64)-1; break; }
            p->euid = new_uid;
            ret = 0; break;
        }
        case SYS_NET_INFO: {
            net_info_t info;
            net_get_info(&info);
            ret = (copy_to_user(arg1, &info, sizeof(info)) < 0) ? (u64)-1 : 0;
            break;
        }
        case SYS_NET_PING:
            ret = (u64)net_icmp_echo((u32)arg1, (u16)arg2, (u16)arg3); break;
        case SYS_NET_ICMP_REPLY: {
            net_icmp_reply_t r;
            if (net_icmp_pop_reply(&r) == 0) ret = 0;
            else ret = (copy_to_user(arg1, &r, sizeof(r)) < 0) ? (u64)-1 : 1;
            break;
        }
        case SYS_NET_UDP_SEND: {
            if (arg5 == 0 || arg5 > 1400) { ret = (u64)-1; break; }
            u8 kbuf[1400];
            if (copy_from_user(kbuf, arg4, arg5) < 0) { ret = (u64)-1; break; }
            ret = (u64)net_udp_send((u32)arg1, (u16)arg2, (u16)arg3,
                                     kbuf, (u16)arg5);
            break;
        }
        case SYS_NET_DNS_RESOLVE: {
            char name[256];
            if (strncpy_from_user(name, arg1, sizeof(name)) < 0) { ret = 0; break; }
            ret = (u64)net_dns_resolve(name); break;
        }
        case SYS_SOCKET:
            ret = (u64)tcp_socket((int)arg1, (int)arg2, (int)arg3);
            break;
        case SYS_CONNECT:
            ret = (u64)tcp_connect((int)arg1, (u32)arg2, (u16)arg3);
            break;
        case SYS_SEND: {
            if (arg3 == 0 || arg3 > 1024) { ret = (u64)-1; break; }
            u8 kbuf[1024];
            if (copy_from_user(kbuf, arg2, arg3) < 0) { ret = (u64)-1; break; }
            ret = (u64)tcp_send((int)arg1, kbuf, (u32)arg3);
            break;
        }
        case SYS_RECV: {
            if (arg3 == 0 || arg3 > 8192) { ret = 0; break; }
            u8 kbuf[8192];
            int r = tcp_recv((int)arg1, kbuf, (u32)arg3);
            if (r > 0 && copy_to_user(arg2, kbuf, (u64)r) < 0) r = -1;
            ret = (u64)r;
            break;
        }
        case SYS_SOCKET_CLOSE:
            ret = (u64)tcp_close((int)arg1);
            break;
        case SYS_LISTEN:
            ret = (u64)tcp_listen((int)arg1, (u16)arg2);
            break;
        case SYS_ACCEPT:
            ret = (u64)tcp_accept((int)arg1);
            break;
        default:
            ret = syscall_dispatch(num, arg1, arg2, arg3); break;
    }

    process_t *cur = process_get_current();
    if (cur && cur->pending_signal == SIGINT) {
        cur->pending_signal = 0;
        cur->state = PROC_ZOMBIE;
        cur->exit_code = -128;
        if (process_is_foreground(cur->pid))
            process_clear_foreground_pid(cur->pid);
    }

    return ret;
}

void syscall_init(void) {
    vga_putln("[SYS] System calls initialized", ATTR_DEFAULT);
}
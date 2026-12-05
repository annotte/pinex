#include "elf.h"
#include "paging.h"
#include <mm.h>
#include <string.h>
#include <io.h>
#include <vfs.h>
#include <vga.h>

static void elf_dbg(const char *s) {
    (void)s;
}
static void elf_dbg_hex(u64 v) {
    (void)v;
}

/* ИСПРАВЛЕНИЕ: Большой стек для userspace (1 МБ вместо 64 КiБ)
 * 
 * Проблема: Стек из 16 страниц (64 КiБ) недостаточен для буферов и локальных переменных
 * 
 * Решение: Увеличить до 256 страниц (1 МБ)
 * Диапазон: 0x7FFFF0000 до 0x7FFFFFFF0000 (1 МБ)
 */
#define USER_STACK_VADDR  0x7FFFF0000ULL     /* Начало стека (0x7FFF... - правильный диапазон) */
#define USER_STACK_PAGES  256                 /* 256 * 4096 = 1 МБ */
#define USER_STACK_END    (USER_STACK_VADDR + USER_STACK_PAGES * PAGE_SIZE)

static u64 pt_entry_phys(u64 e) { return e & PAGE_ADDR_MASK; }

static u64 elf_virt_to_phys(u64 pml4, u64 addr) {
    u64 *p4 = (u64*)PHYS_TO_VIRT(pml4);
    u64 e4 = p4[PML4_INDEX(addr)];
    if (!(e4 & PAGE_PRESENT)) return 0;
    u64 *p3 = (u64*)PHYS_TO_VIRT(pt_entry_phys(e4));
    u64 e3 = p3[PDP_INDEX(addr)];
    if (!(e3 & PAGE_PRESENT)) return 0;
    u64 *p2 = (u64*)PHYS_TO_VIRT(pt_entry_phys(e3));
    u64 e2 = p2[PD_INDEX(addr)];
    if (!(e2 & PAGE_PRESENT)) return 0;
    u64 *p1 = (u64*)PHYS_TO_VIRT(pt_entry_phys(e2));
    u64 e1 = p1[PT_INDEX(addr)];
    if (!(e1 & PAGE_PRESENT)) return 0;
    return pt_entry_phys(e1) | (addr & 0xFFF);
}

static int load_segment_mem(const u8 *data, u64 pml4, u64 vaddr, u64 filesz, u64 memsz, u64 offset) {
    u64 page_start = vaddr & ~0xFFF;
    u64 page_end   = ((vaddr + memsz + 0xFFF) & ~0xFFF);

    for (u64 page = page_start; page < page_end; page += PAGE_SIZE) {
        u64 phys = phys_alloc_page();
        if (phys == 0) return -1;
        kmemset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
        paging_map_page(pml4, page, phys, PAGE_USER | PAGE_WRITE);
    }

    for (u64 j = 0; j < filesz; j++) {
        u64 addr = vaddr + j;
        u64 phys = elf_virt_to_phys(pml4, addr);
        if (phys) *(u8*)PHYS_TO_VIRT(phys) = data[offset + j];
    }
    return 0;
}

int elf_load_mem(const void *data, u64 pml4, u64 *entry_out, u64 *stack_top_out) {
    const u8 *buf = (const u8*)data;
    const elf64_hdr_t *hdr = (const elf64_hdr_t*)buf;

    if (hdr->magic != ELF_MAGIC || hdr->cls != ELF_64BIT || hdr->data != ELF_LSB ||
        hdr->type != ELF_EXEC || hdr->machine != ELF_X86_64) {
        return -1;
    }

    for (u16 i = 0; i < hdr->phnum; i++) {
        const elf64_phdr_t *phdr = (const elf64_phdr_t*)(buf + hdr->phoff + (u64)i * hdr->phentsize);
        if (phdr->type == PT_LOAD) {
            if (load_segment_mem(buf, pml4, phdr->vaddr, phdr->filesz, phdr->memsz, phdr->offset) < 0)
                return -1;
        }
    }

    /* Отобразить большой стек */
    u64 stack_base = phys_alloc_pages(USER_STACK_PAGES);
    if (!stack_base) return -1;
    
    for (u64 i = 0; i < USER_STACK_PAGES; i++) {
        paging_map_page(pml4, 
                       USER_STACK_VADDR + i * PAGE_SIZE,  /* виртуальный адрес */
                       stack_base + i * PAGE_SIZE,         /* физический адрес */
                       PAGE_USER | PAGE_WRITE);
    }

    /* RSP должен быть в КОНЦЕ стека (он растёт ВНИЗ) */
    u64 rsp = USER_STACK_END;
    
    /* Выравнивание стека (16-byte alignment для x86-64 ABI) */
    rsp = (rsp - 1) & ~15ULL;
    
    /* Инициализировать начальные значения на стеке */
    rsp -= 8;
    u64 phys_rsp = elf_virt_to_phys(pml4, rsp);
    if (phys_rsp) *(u64*)PHYS_TO_VIRT(phys_rsp) = 0;  /* argc = 0 */
    
    rsp -= 8;
    phys_rsp = elf_virt_to_phys(pml4, rsp);
    if (phys_rsp) *(u64*)PHYS_TO_VIRT(phys_rsp) = 0;  /* argv = 0 */

    *entry_out = hdr->entry;
    *stack_top_out = rsp;
    return 0;
}

static int load_segment(int fd, u64 pml4, u64 vaddr, u64 filesz, u64 memsz, u64 offset) {
    u64 page_start = vaddr & ~0xFFF;
    u64 page_end   = ((vaddr + memsz + 0xFFF) & ~0xFFF);

    elf_dbg("  load_seg v="); elf_dbg_hex(vaddr); elf_dbg(" fsz="); elf_dbg_hex(filesz);
    elf_dbg(" msz="); elf_dbg_hex(memsz); elf_dbg(" off="); elf_dbg_hex(offset);
    elf_dbg(" pages="); elf_dbg_hex(page_start); elf_dbg("-"); elf_dbg_hex(page_end); elf_dbg("\n");

    for (u64 page = page_start; page < page_end; page += PAGE_SIZE) {
        u64 phys = phys_alloc_page();
        if (phys == 0) return -1;
        kmemset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
        paging_map_page(pml4, page, phys, PAGE_USER | PAGE_WRITE);
    }

    u64 remain = filesz;
    u64 pos = 0;
    u8 buf[256];

    while (remain > 0) {
        u64 chunk = (remain > sizeof(buf)) ? sizeof(buf) : remain;
        vfs_seek(fd, offset + pos, VFS_SEEK_SET);
        int got = vfs_read(fd, buf, chunk);
        elf_dbg("  read got="); elf_dbg_hex((u64)got); elf_dbg(" pos="); elf_dbg_hex(pos); elf_dbg("\n");
        if (got <= 0) break;
        for (u64 j = 0; j < (u64)got; j++) {
            u64 addr = vaddr + pos + j;
            u64 phys = elf_virt_to_phys(pml4, addr);
            if (phys) *(u8*)PHYS_TO_VIRT(phys) = buf[j];
        }
        pos += (u64)got;
        remain -= (u64)got;
    }
    return 0;
}

/* Выделить большой стек для userspace процесса */
int elf_alloc_user_stack(u64 pml4, u64 *rsp_out) {
    u64 stack_base = phys_alloc_pages(USER_STACK_PAGES);
    if (!stack_base) return -1;
    
    /* Отобразить все страницы большого стека */
    for (u64 i = 0; i < USER_STACK_PAGES; i++) {
        paging_map_page(pml4,
                       USER_STACK_VADDR + i * PAGE_SIZE,
                       stack_base + i * PAGE_SIZE,
                       PAGE_USER | PAGE_WRITE);
    }
    
    /* RSP в конце стека (стек растёт вниз вдоль USER_STACK_VADDR) */
    *rsp_out = USER_STACK_END;
    
    /* Выравнивание по 16 байтам для x86-64 ABI */
    *rsp_out = (*rsp_out - 1) & ~15ULL;
    
    return 0;
}

static int load_elf_segments(const char *path, u64 pml4, u64 *entry_out,
                              u64 *phdr_vaddr_out, u16 *phnum_out, u16 *phentsize_out,
                              char *interp_out) {
    int fd = vfs_open(path, 0);
    if (fd < 0) return -1;

    elf64_hdr_t hdr;
    if (vfs_read(fd, &hdr, sizeof(hdr)) != sizeof(hdr)) { vfs_close(fd); return -1; }

    if (hdr.magic != ELF_MAGIC || hdr.cls != ELF_64BIT || hdr.data != ELF_LSB ||
        (hdr.type != ELF_EXEC && hdr.type != ET_DYN) || hdr.machine != ELF_X86_64) {
        vga_putln("[ELF] Invalid ELF header", ATTR_DEFAULT);
        vfs_close(fd);
        return -1;
    }

    u64 base = 0;
    u64 first_real_vaddr = 0, first_real_offset = 0;
    int has_real_load = 0;
    for (u16 i = 0; i < hdr.phnum; i++) {
        u64 phoff = hdr.phoff + (u64)i * hdr.phentsize;
        vfs_seek(fd, phoff, VFS_SEEK_SET);
        elf64_phdr_t phdr;
        if (vfs_read(fd, &phdr, sizeof(phdr)) != sizeof(phdr)) break;
        {
            elf_dbg("phdr["); { char h2[4]; u16 nn = i; char *pp = h2+2; *pp-- = 0; *pp-- = '0'+nn%10; elf_dbg(pp+1); }
            elf_dbg("] type="); elf_dbg_hex(phdr.type);
            elf_dbg(" vaddr="); elf_dbg_hex(phdr.vaddr);
            elf_dbg(" filesz="); elf_dbg_hex(phdr.filesz);
            elf_dbg(" offset="); elf_dbg_hex(phdr.offset);
            elf_dbg("\n");
        }
        if (phdr.type == PT_LOAD) {
            if (base == 0 || phdr.vaddr < base) base = phdr.vaddr;
            if (phdr.filesz > 0 || phdr.memsz > 0) {
                if (!has_real_load) {
                    first_real_vaddr = phdr.vaddr;
                    first_real_offset = phdr.offset;
                    has_real_load = 1;
                }
                if (load_segment(fd, pml4, phdr.vaddr, phdr.filesz, phdr.memsz, phdr.offset) < 0) {
                    vfs_close(fd);
                    return -1;
                }
            }
        }
        if (phdr.type == PT_INTERP && interp_out) {
            vfs_seek(fd, phdr.offset, VFS_SEEK_SET);
            u64 n = phdr.filesz;
            if (n > 255) n = 255;
            vfs_read(fd, interp_out, n);
            interp_out[n] = '\0';
        }
    }
    {
        u64 p0 = elf_virt_to_phys(pml4, 0x402000);
        elf_dbg("after load: dyn_phys="); elf_dbg_hex(p0); elf_dbg(" dyn[0]=");
        if (p0) elf_dbg_hex(*(u64*)PHYS_TO_VIRT(p0));
        else elf_dbg("NOTMAPPED");
        elf_dbg("\n");
    }

    u64 phdr_vaddr = (has_real_load ? (first_real_vaddr - first_real_offset) : base) + hdr.phoff;

    u64 phdr_size = (u64)hdr.phnum * hdr.phentsize;
    u64 phdr_page_start = phdr_vaddr & ~0xFFFULL;
    u64 phdr_page_end = (phdr_vaddr + phdr_size + 0xFFFULL) & ~0xFFFULL;
    for (u64 page = phdr_page_start; page < phdr_page_end; page += PAGE_SIZE) {
        if (!elf_virt_to_phys(pml4, page)) {
            u64 phys = phys_alloc_page();
            if (!phys) { vfs_close(fd); return -1; }
            kmemset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
            paging_map_page(pml4, page, phys, PAGE_USER | PAGE_WRITE);
        }
    }

    u8 phdr_buf[256];
    if (phdr_size > sizeof(phdr_buf)) { vfs_close(fd); return -1; }
    vfs_seek(fd, hdr.phoff, VFS_SEEK_SET);
    vfs_read(fd, phdr_buf, phdr_size);
    for (u64 j = 0; j < phdr_size; j++) {
        u64 addr = phdr_vaddr + j;
        u64 phys = elf_virt_to_phys(pml4, addr);
        if (phys) *(u8*)PHYS_TO_VIRT(phys) = phdr_buf[j];
    }

    vfs_close(fd);

    *entry_out = hdr.entry;
    if (phdr_vaddr_out)
        *phdr_vaddr_out = phdr_vaddr;
    if (phnum_out) *phnum_out = hdr.phnum;
    if (phentsize_out) *phentsize_out = hdr.phentsize;
    return 0;
}

int elf_load_path(const char *path, u64 pml4, u64 *entry_out, u64 *stack_top_out) {
    u64 entry;
    if (load_elf_segments(path, pml4, &entry, NULL, NULL, NULL, NULL) < 0)
        return -1;
    if (elf_alloc_user_stack(pml4, stack_top_out) < 0)
        return -1;
    *entry_out = entry;
    return 0;
}

int elf_load_interp(const char *path, u64 pml4,
                    u64 *exec_entry_out, u64 *exec_phdr_out,
                    u16 *exec_phnum_out, u16 *exec_phentsize_out,
                    u64 *interp_entry_out, u64 *rsp_in_out) {
    char interp[256];
    interp[0] = '\0';

    if (load_elf_segments(path, pml4, exec_entry_out,
                          exec_phdr_out, exec_phnum_out, exec_phentsize_out,
                          interp) < 0) {
        return -1;
    }

    if (!interp[0]) {
        if (elf_alloc_user_stack(pml4, rsp_in_out) < 0)
            return -1;
        *interp_entry_out = *exec_entry_out;
        return 0;
    }

    if (elf_alloc_user_stack(pml4, rsp_in_out) < 0)
        return -1;

    if (load_elf_segments(interp, pml4, interp_entry_out, NULL, NULL, NULL, NULL) < 0)
        return -1;

    return 1;
}
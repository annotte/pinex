#include <user_copy.h>
#include "paging.h"
#include <mm.h>
#include "process.h"

int user_range_mapped(u64 addr, u64 n) {
    if (n == 0) return 1;
    if (addr >= USER_TASK_SIZE || n > USER_TASK_SIZE - addr) return 0;
    u64 end = addr + n;
    u64 page = addr & ~((u64)PAGE_SIZE - 1);
    u64 cr3 = paging_get_cr3();
    while (page < end) {
        if (!paging_virt_to_phys(cr3, page)) {
            /* If this address belongs to a lazy anonymous mapping, populate
               it for a read-style access. copy_to_user checks write/COW below. */
            if (!process_resolve_user_page_fault(page, 0x4)) return 0;
        }
        u64 *pte = paging_get_pte(cr3, page);
        if (!pte || !(*pte & PAGE_USER)) return 0;
        page += PAGE_SIZE;
    }
    return 1;
}

int copy_from_user(void *dst, u64 src, u64 n) {
    if (src >= USER_TASK_SIZE || n > USER_TASK_SIZE - src) return -1;
    if (!dst || n == 0) return -1;
    u8 *d = (u8*)dst;
    u64 remaining = n;
    while (remaining > 0) {
        u64 cr3 = paging_get_cr3();
        u64 phys = paging_virt_to_phys(cr3, src);
        if (!phys) {
            if (!process_resolve_user_page_fault(src, 0x4)) return -1;
            phys = paging_virt_to_phys(cr3, src);
            if (!phys) return -1;
        }
        u64 *pte = paging_get_pte(cr3, src);
        if (!pte || !(*pte & PAGE_USER)) return -1;
        u64 page_offset = src & 0xFFF;
        u64 chunk = PAGE_SIZE - page_offset;
        if (chunk > remaining) chunk = remaining;
        u8 *src_virt = (u8*)PHYS_TO_VIRT(phys);
        for (u64 i = 0; i < chunk; i++)
            d[i] = src_virt[i];
        d += chunk;
        src += chunk;
        remaining -= chunk;
    }
    return (int)n;
}

int copy_to_user(u64 dst, const void *src, u64 n) {
    if (dst >= USER_TASK_SIZE || n > USER_TASK_SIZE - dst) return -1;
    if (!src || n == 0) return -1;
    const u8 *s = (const u8*)src;
    u64 remaining = n;
    while (remaining > 0) {
        u64 cr3 = paging_get_cr3();
        u64 phys = paging_virt_to_phys(cr3, dst);
        if (!phys) {
            if (!process_resolve_user_page_fault(dst, 0x6)) return -1;
            phys = paging_virt_to_phys(cr3, dst);
            if (!phys) return -1;
        }
        u64 *pte = paging_get_pte(cr3, dst);
        if (!pte || !(*pte & PAGE_USER)) return -1;
        if (*pte & PAGE_COW) {
            if (!paging_handle_cow_fault(cr3, dst)) return -1;
            pte = paging_get_pte(cr3, dst);
            if (!pte) return -1;
        }
        if (!(*pte & PAGE_WRITE)) return -1;
        phys = paging_virt_to_phys(cr3, dst);
        if (!phys) return -1;
        u64 page_offset = dst & 0xFFF;
        u64 chunk = PAGE_SIZE - page_offset;
        if (chunk > remaining) chunk = remaining;
        u8 *dst_virt = (u8*)PHYS_TO_VIRT(phys);
        for (u64 i = 0; i < chunk; i++)
            dst_virt[i] = s[i];
        dst += chunk;
        s += chunk;
        remaining -= chunk;
    }
    return (int)n;
}

int strncpy_from_user(char *dst, u64 src, u64 max_len) {
    if (!dst || max_len == 0 || src >= USER_TASK_SIZE) return -1;
    u64 remaining = max_len;
    u64 s = src;
    char *d = dst;
    while (remaining > 0) {
        u64 cr3 = paging_get_cr3();
        u64 phys = paging_virt_to_phys(cr3, s);
        if (!phys) {
            if (!process_resolve_user_page_fault(s, 0x4)) return -1;
            phys = paging_virt_to_phys(cr3, s);
            if (!phys) return -1;
        }
        u64 *pte = paging_get_pte(cr3, s);
        if (!pte || !(*pte & PAGE_USER)) return -1;
        u64 page_offset = s & 0xFFF;
        u64 chunk = PAGE_SIZE - page_offset;
        if (chunk > remaining) chunk = remaining;
        u8 *src_virt = (u8*)PHYS_TO_VIRT(phys);
        for (u64 i = 0; i < chunk; i++) {
            char c = (char)src_virt[i];
            d[i] = c;
            if (c == '\0') return (int)(d - dst) + (int)i + 1;
        }
        d += chunk;
        s += chunk;
        remaining -= chunk;
    }
    return (int)max_len;
}

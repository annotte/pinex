#ifndef PAGING_H
#define PAGING_H

#include <types.h>

#define PAGE_PRESENT  (1ULL << 0)
#define PAGE_WRITE    (1ULL << 1)
#define PAGE_USER     (1ULL << 2)
#define PAGE_PS       (1ULL << 7)
#define PAGE_NX       (1ULL << 63)
#define PAGE_COW      (1ULL << 9)  /* software: copy-on-write mapping */
#define PAGE_ADDR_MASK 0x0000FFFFFFFFF000ULL

#define PML4_INDEX(vaddr) (((vaddr) >> 39) & 0x1FF)
#define PDP_INDEX(vaddr)  (((vaddr) >> 30) & 0x1FF)
#define PD_INDEX(vaddr)   (((vaddr) >> 21) & 0x1FF)
#define PT_INDEX(vaddr)   (((vaddr) >> 12) & 0x1FF)

extern u64 g_hhdm_offset;
#define PHYS_TO_VIRT(phys) ((void*)((u64)(phys) + g_hhdm_offset))
#define VIRT_TO_PHYS(virt) ((u64)(virt) - g_hhdm_offset)

u64 paging_get_cr3(void);
void paging_set_cr3(u64 cr3);
void paging_invlpg(u64 addr);
u64 paging_create_pml4(void);
void paging_map_page(u64 pml4, u64 virt, u64 phys, u64 flags);
u64 paging_unmap_page(u64 pml4, u64 virt);
u64 paging_virt_to_phys(u64 pml4, u64 virt);
u64 *paging_get_pte(u64 pml4, u64 virt);
int paging_handle_cow_fault(u64 pml4, u64 virt);

#endif

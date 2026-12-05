#include "paging.h"
#include <mm.h>
#include <io.h>
#include <string.h>

u64 g_hhdm_offset = 0xFFFFFFFF80000000ULL;

static void p_dbg(char c) {
    int t = 100000;
    while (!(inb(0x3F8 + 5) & 0x20) && --t);
    if (t > 0) outb(0x3F8, c);
}
static void p_dbg_s(const char *s) {
    while (*s) p_dbg(*s++);
}
static void p_dbg_hex(u64 v) {
    char buf[19] = "0x0000000000000000";
    for (int i = 17; i >= 2; i--) {
        buf[i] = "0123456789ABCDEF"[v & 0xF];
        v >>= 4;
    }
    for (int i = 0; buf[i]; i++) p_dbg(buf[i]);
}

u64 paging_get_cr3(void) {
    u64 cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

void paging_set_cr3(u64 cr3) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(cr3) : "memory");
}

void paging_invlpg(u64 addr) {
    __asm__ volatile("invlpg (%0)" : : "r"(addr) : "memory");
}

static u64 *virt_table(u64 entry) {
    return (u64*)PHYS_TO_VIRT(entry & PAGE_ADDR_MASK);
}

static int entry_present(u64 e) { return e & PAGE_PRESENT; }
static u64 make_entry(u64 phys, u64 flags) { return (phys & ~0xFFF) | flags | PAGE_PRESENT; }

static u64 *ensure_table(u64 *table, u64 index, u64 flags) {
    if (!table) return NULL;
    if (!entry_present(table[index])) {
        u64 page = phys_alloc_page();
        if (!page) return NULL;
        u64 *new_table = virt_table(page);
        for (int i = 0; i < 512; i++) new_table[i] = 0;
        table[index] = make_entry(page, flags);
    } else {
        /* This helper allocates only 4 KiB page-table levels. */
        if (table[index] & PAGE_PS) return NULL;
        /* x86 requires USER/WRITE permissions to be enabled at every level;
           the leaf entry still controls the final page permissions. */
        table[index] |= flags & (PAGE_USER | PAGE_WRITE);
    }
    return virt_table(table[index]);
}

void paging_map_page(u64 pml4_phys, u64 virt, u64 phys, u64 flags) {
    if (!pml4_phys || !phys) return;
    u64 *pml4 = virt_table(pml4_phys);
    u64 table_flags = flags | PAGE_WRITE;
    u64 *pdpt = ensure_table(pml4, PML4_INDEX(virt), table_flags);
    if (!pdpt) return;
    u64 *pd = ensure_table(pdpt, PDP_INDEX(virt), table_flags);
    if (!pd) return;
    u64 *pt = ensure_table(pd, PD_INDEX(virt), table_flags);
    if (!pt) return;

    pt[PT_INDEX(virt)] = make_entry(phys, flags);
    paging_invlpg(virt);
}

u64 paging_create_pml4(void) {
    u64 old_cr3 = paging_get_cr3();
    u64 *old_pml4 = virt_table(old_cr3);

    u64 new_page = phys_alloc_page();
    if (!new_page) return 0;
    u64 *new_pml4 = virt_table(new_page);

    for (int i = 0; i < 512; i++) new_pml4[i] = 0;
    for (int i = 256; i < 512; i++) new_pml4[i] = old_pml4[i];

    return new_page;
}

#define PAGE_FRAME(entry) ((entry) & 0x0000FFFFFFFFF000ULL)
#define HUGEPAGE_2M_FRAME(entry) ((entry) & 0x0000FFFFFFE00000ULL)
#define HUGEPAGE_1G_FRAME(entry) ((entry) & 0x0000FFFFC0000000ULL)

u64 paging_virt_to_phys(u64 pml4_phys, u64 virt) {
    u64 *pml4 = virt_table(pml4_phys);
    if (!entry_present(pml4[PML4_INDEX(virt)])) return 0;
    u64 *pdpt = virt_table(pml4[PML4_INDEX(virt)]);
    if (!entry_present(pdpt[PDP_INDEX(virt)])) return 0;
    if (pdpt[PDP_INDEX(virt)] & PAGE_PS)
        return HUGEPAGE_1G_FRAME(pdpt[PDP_INDEX(virt)]) | (virt & 0x3FFFFFFFULL);
    u64 *pd = virt_table(pdpt[PDP_INDEX(virt)]);
    if (!entry_present(pd[PD_INDEX(virt)])) return 0;
    if (pd[PD_INDEX(virt)] & PAGE_PS)
        return HUGEPAGE_2M_FRAME(pd[PD_INDEX(virt)]) | (virt & 0x1FFFFFULL);
    u64 *pt = virt_table(pd[PD_INDEX(virt)]);
    if (!entry_present(pt[PT_INDEX(virt)])) return 0;
    return PAGE_FRAME(pt[PT_INDEX(virt)]) | (virt & 0xFFF);
}

u64 paging_unmap_page(u64 pml4_phys, u64 virt) {
    u64 *pml4 = virt_table(pml4_phys);
    if (!entry_present(pml4[PML4_INDEX(virt)])) return 0;
    u64 *pdpt = virt_table(pml4[PML4_INDEX(virt)]);
    if (!entry_present(pdpt[PDP_INDEX(virt)]) ||
        (pdpt[PDP_INDEX(virt)] & PAGE_PS)) return 0;
    u64 *pd = virt_table(pdpt[PDP_INDEX(virt)]);
    if (!entry_present(pd[PD_INDEX(virt)]) ||
        (pd[PD_INDEX(virt)] & PAGE_PS)) return 0;
    u64 *pt = virt_table(pd[PD_INDEX(virt)]);
    if (!entry_present(pt[PT_INDEX(virt)])) return 0;
    u64 phys = pt[PT_INDEX(virt)] & PAGE_ADDR_MASK;
    pt[PT_INDEX(virt)] = 0;
    paging_invlpg(virt);
    return phys;
}


u64 *paging_get_pte(u64 pml4_phys, u64 virt) {
    if (!pml4_phys) return NULL;
    u64 *pml4 = virt_table(pml4_phys);
    u64 e4 = pml4[PML4_INDEX(virt)];
    if (!entry_present(e4)) return NULL;
    u64 *pdpt = virt_table(e4);
    u64 e3 = pdpt[PDP_INDEX(virt)];
    if (!entry_present(e3) || (e3 & PAGE_PS)) return NULL;
    u64 *pd = virt_table(e3);
    u64 e2 = pd[PD_INDEX(virt)];
    if (!entry_present(e2) || (e2 & PAGE_PS)) return NULL;
    u64 *pt = virt_table(e2);
    u64 *pte = &pt[PT_INDEX(virt)];
    if (!entry_present(*pte)) return NULL;
    return pte;
}

/* Resolve a write-protection page fault on a COW mapping.  Returns 1 when
   handled, 0 when the fault is unrelated or cannot safely be resolved. */
int paging_handle_cow_fault(u64 pml4_phys, u64 virt) {
    u64 *pte = paging_get_pte(pml4_phys, virt);
    if (!pte || !(*pte & PAGE_COW) || (*pte & PAGE_WRITE)) return 0;

    u64 old_entry = *pte;
    u64 old_phys = old_entry & PAGE_ADDR_MASK;
    u32 refs = phys_page_refcount(old_phys);
    if (refs == 0) return 0;

    if (refs == 1) {
        *pte = (old_entry | PAGE_WRITE) & ~PAGE_COW;
        paging_invlpg(virt & ~0xFFFULL);
        return 1;
    }

    u64 new_phys = phys_alloc_page();
    if (!new_phys) return 0;
    kmemcpy(PHYS_TO_VIRT(new_phys), PHYS_TO_VIRT(old_phys), PAGE_SIZE);

    u64 flags = old_entry & ~PAGE_ADDR_MASK;
    flags |= PAGE_WRITE;
    flags &= ~PAGE_COW;
    *pte = (new_phys & PAGE_ADDR_MASK) | flags;

    /* Drop this mapping's reference after switching the PTE. */
    phys_free_page(old_phys);
    paging_invlpg(virt & ~0xFFFULL);
    return 1;
}

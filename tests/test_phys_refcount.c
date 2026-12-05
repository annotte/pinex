/* Host regression for the physical allocator's shared-page accounting. */
extern int puts(const char *);
#include "../kernel/core/mm.c"

int main(void) {
    static u8 bitmap[2];
    static u16 refs[16];
    kmemset(&mem_info, 0, sizeof(mem_info));
    g_total_pages = 16;
    g_bitmap = bitmap;
    g_page_refs = refs;
    /* Reserve pages 0 and 1; free pages start at frame 2. */
    bitmap[0] = 0x03;
    refs[0] = refs[1] = 1;
    mem_info.phys.free_pages = 14;
    mem_info.phys.used_pages = 2;

    u64 page = phys_alloc_page();
    if (page != 2 * PAGE_SIZE || phys_page_refcount(page) != 1) {
        puts("FAIL allocation initializes refcount"); return 1;
    }
    if (phys_ref_page(page) != 0 || phys_page_refcount(page) != 2) {
        puts("FAIL sharing increments refcount"); return 2;
    }
    phys_free_page(page);
    if (phys_page_refcount(page) != 1 || !(g_bitmap[2 / 8] & (1 << (2 % 8))) ||
        mem_info.phys.free_pages != 13) {
        puts("FAIL first unmap must retain shared frame"); return 3;
    }
    phys_free_page(page);
    if (phys_page_refcount(page) != 0 || (g_bitmap[2 / 8] & (1 << (2 % 8))) ||
        mem_info.phys.free_pages != 14) {
        puts("FAIL last unmap must free frame"); return 4;
    }
    /* Pages 2-3 are a short free run, page 4 is reserved, and pages 5-8
       are the first valid four-page run.  The allocator must skip 2-3. */
    kmemset(bitmap, 0, sizeof(bitmap));
    kmemset(refs, 0, sizeof(refs));
    bitmap[0] = 0x13; /* pages 0, 1, and 4 are reserved */
    refs[0] = refs[1] = refs[4] = 1;
    mem_info.phys.free_pages = 13;
    mem_info.phys.used_pages = 3;

    u64 block = phys_alloc_pages(4);
    if (block != 5 * PAGE_SIZE) {
        puts("FAIL contiguous allocation did not skip a short free run");
        return 5;
    }
    if (!(g_bitmap[4 / 8] & (1 << (4 % 8))) || phys_page_refcount(4 * PAGE_SIZE) != 1) {
        puts("FAIL contiguous allocation overwrote a reserved frame");
        return 6;
    }
    for (u64 i = 0; i < 4; i++) {
        if (phys_page_refcount(block + i * PAGE_SIZE) != 1) {
            puts("FAIL contiguous allocation did not mark every page");
            return 7;
        }
    }
    phys_free_pages(block, 4);
    if (mem_info.phys.free_pages != 13) {
        puts("FAIL contiguous free did not restore allocator accounting");
        return 8;
    }

    puts("physical page reference-count + contiguous allocation regression: PASS");
    return 0;
}

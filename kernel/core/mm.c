
#include <mm.h>
#include <paging.h>
#include <vga.h>
#include <string.h>
#include <boot.h>
#include <io.h>

static mem_info_t mem_info;

extern u8 __bss_start[];
extern u8 __bss_end[];

static void dbg_hex(u64 v) {
    char hex[] = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) {
        int t = 100000; while (!(inb(0x3F8 + 5) & 0x20) && t--);
        if (t >= 0) outb(0x3F8, hex[(v >> (i*4)) & 0xF]);
    }
    int t = 100000; while (!(inb(0x3F8 + 5) & 0x20) && t--);
    if (t >= 0) outb(0x3F8, '\n');
}
static void dbg_str(const char *s) {
    while (*s) {
        int t = 100000; while (!(inb(0x3F8 + 5) & 0x20) && t--);
        if (t >= 0) outb(0x3F8, *s++);
        else break;
    }
}

static u8* g_bitmap = NULL;
static u64 g_bitmap_size = 0;
static u64 g_total_pages = 0;
static u64 g_base_addr = 0;
static u16 *g_page_refs = NULL;

static u8* g_heap_start = NULL;
static u64 g_heap_size = 0;
static heap_node_t* g_heap_head = NULL;

static void heap_init(void* start, u64 size);

void mm_init(const boot_memmap_t *map) {
    mem_info.map.region_count = 0;
    mem_info.map.total_usable = 0;
    mem_info.map.total_reserved = 0;
    mem_info.phys.total_pages = 0;
    mem_info.phys.free_pages = 0;
    mem_info.phys.used_pages = 0;
    mem_info.phys.bitmap = NULL;
    mem_info.phys.bitmap_size = 0;
    mem_info.phys.base_addr = 0;
    mem_info.kernel.kernel_total = 0;
    mem_info.kernel.allocated_bytes = 0;
    mem_info.kernel.free_bytes = 0;

    if (map == NULL || map->entry_count == 0) {
        dbg_str("[MM] ERROR: No memory map from bootloader!");
        return;
    }

    u64 count = map->entry_count;
    u64 highest_addr = 0;
    u64 total_usable = 0;

    for (u64 i = 0; i < count; i++) {
        const boot_memmap_entry_t *entry = &map->entries[i];
        if (entry->type == BOOT_MEMMAP_USABLE) {
            total_usable += entry->length;
            u64 end = entry->base + entry->length;
            if (end > highest_addr) {
                highest_addr = end;
            }
        }
    }

    if (total_usable == 0) {
        dbg_str("[MM] ERROR: No usable memory!");
        return;
    }

    mem_info.map.total_usable = total_usable;
    g_total_pages = highest_addr / PAGE_SIZE;
    g_bitmap_size = (g_total_pages + 7) / 8;
    u64 kernel_end = 0;
    for (u64 i = 0; i < count; i++) {
        const boot_memmap_entry_t *entry = &map->entries[i];
        if (entry->type == BOOT_MEMMAP_KERNEL_AND_MODULES) {
            u64 end = entry->base + entry->length;
            if (end > kernel_end) kernel_end = end;
        }
    }
    kernel_end = (kernel_end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    
    u64 cr3 = paging_get_cr3();

    dbg_str("mm: bss_start_v="); dbg_hex((u64)__bss_start);
    dbg_str("mm: bss_end_v="); dbg_hex((u64)__bss_end);
    dbg_str("mm: kernel_end="); dbg_hex(kernel_end);
    dbg_str("mm: bmp_sz="); dbg_hex(g_bitmap_size);

    u64 bitmap_addr = 0;
    for (u64 i = 0; i < count; i++) {
        const boot_memmap_entry_t *entry = &map->entries[i];
        if (entry->type != BOOT_MEMMAP_USABLE) continue;
        if (entry->length < g_bitmap_size) continue;
        u64 r_end   = entry->base + entry->length;
        if (entry->base < 0x100000ULL) continue;
        bitmap_addr = (r_end - g_bitmap_size) & ~(PAGE_SIZE - 1);
        break;
    }

    
    if (bitmap_addr == 0) {
        for (u64 i = 0; i < count; i++) {
            const boot_memmap_entry_t *entry = &map->entries[i];
            if (entry->type != BOOT_MEMMAP_USABLE) continue;
            if (entry->length < g_bitmap_size) continue;
            bitmap_addr = entry->base;
            break;
        }
    }

    if (bitmap_addr == 0) {
        dbg_str("[MM] ERROR: Cannot find space for bitmap!");
        return;
    }

    dbg_str("mm: bitmap_addr="); dbg_hex(bitmap_addr);
    dbg_str("mm: hhdm_off="); dbg_hex(g_hhdm_offset);

    g_bitmap = (u8*)PHYS_TO_VIRT(bitmap_addr);
    g_base_addr = 0;
    dbg_str("mm: before memset\n");
    kmemset(g_bitmap, 0xFF, g_bitmap_size);
    dbg_str("mm: after memset\n");

    dbg_str("mm: usable loop\n");
    for (u64 i = 0; i < count; i++) {
        const boot_memmap_entry_t *entry = &map->entries[i];
        if (entry->type == BOOT_MEMMAP_USABLE) {
            u64 start_page = entry->base / PAGE_SIZE;
            u64 page_count = entry->length / PAGE_SIZE;
            for (u64 p = 0; p < page_count; p++) {
                u64 page = start_page + p;
                if (page < g_total_pages) {
                    g_bitmap[page / 8] &= ~(1 << (page % 8));
                }
            }
        }
    }
    dbg_str("mm: after usable\n");

    dbg_str("mm: kernel loop\n");
    for (u64 i = 0; i < count; i++) {
        const boot_memmap_entry_t *entry = &map->entries[i];
        if (entry->type == BOOT_MEMMAP_KERNEL_AND_MODULES) {
            u64 start_page = entry->base / PAGE_SIZE;
            u64 page_count = (entry->length + PAGE_SIZE - 1) / PAGE_SIZE;
            for (u64 p = 0; p < page_count; p++) {
                u64 page = start_page + p;
                if (page < g_total_pages) {
                    g_bitmap[page / 8] |= (1 << (page % 8));
                }
            }
        }
    }
    dbg_str("mm: after kernel\n");

    
    
    {
        u64 bss_virt_start = (u64)__bss_start;
        u64 bss_virt_end   = (u64)__bss_end;
        u64 bss_va = bss_virt_start;
        u64 bss_page_count = 0;
        while (bss_va < bss_virt_end) {
            u64 phys = paging_virt_to_phys(cr3, bss_va);
            if (phys) {
                u64 page = phys / PAGE_SIZE;
                g_bitmap[page / 8] |= (1 << (page % 8));
                bss_page_count++;
            } else {
                dbg_str("mm: bss unmapped va="); dbg_hex(bss_va);
            }
            bss_va += PAGE_SIZE;
        }
        dbg_str("mm: bss pages marked="); dbg_hex(bss_page_count);
    }

    u64 bmp_start = bitmap_addr / PAGE_SIZE;
    u64 bmp_pages = (g_bitmap_size + PAGE_SIZE - 1) / PAGE_SIZE;
    for (u64 p = 0; p < bmp_pages; p++) {
        u64 page = bmp_start + p;
        g_bitmap[page / 8] |= (1 << (page % 8));
    }

    g_bitmap[0] |= 1;

    u64 free_pages = 0;
    for (u64 p = 0; p < g_total_pages; p++) {
        if (!(g_bitmap[p / 8] & (1 << (p % 8)))) {
            free_pages++;
        }
    }

    mem_info.phys.total_pages = g_total_pages;
    mem_info.phys.free_pages = free_pages;
    mem_info.phys.used_pages = g_total_pages - free_pages;
    mem_info.phys.bitmap = g_bitmap;
    mem_info.phys.bitmap_size = g_bitmap_size;
    mem_info.phys.base_addr = g_base_addr;
    dbg_str("[MM] Bitmap allocator initialized\n");

    char buf[32];
    ku64_to_dec(free_pages * PAGE_SIZE, buf);
    dbg_str("[MM] Free: ");
    dbg_str(buf);
    dbg_str(" bytes (");
    ku64_to_dec(free_pages, buf);
    dbg_str(buf);
    dbg_str(" pages)\n");

    u64 heap_addr = 0;
    u64 heap_sz = 0;
    
    u64 heap_phys = boot_heap_phys();
    if (heap_phys == 0) {
        heap_phys = 0x100000;
        dbg_str("mm: heap fallback to 1MB\n");
    }
    heap_addr = (u64)PHYS_TO_VIRT(heap_phys);
    heap_sz = 64 * 1024 * 1024;
    dbg_str("mm: heap at ");
    dbg_hex(heap_phys);

    if (heap_addr != 0 && heap_sz >= PAGE_SIZE) {
        u64 heap_phys = VIRT_TO_PHYS(heap_addr);
        u64 heap_pages = heap_sz / PAGE_SIZE;
        for (u64 p = 0; p < heap_pages; p++) {
            u64 page = (heap_phys + p * PAGE_SIZE) / PAGE_SIZE;
            g_bitmap[page / 8] |= (1 << (page % 8));
        }
        mem_info.phys.free_pages -= heap_pages;
        mem_info.phys.used_pages += heap_pages;

        heap_init((void*)heap_addr, heap_sz);

        /* One compact reference counter per physical page.  The bitmap is
           already authoritative at this point; pages marked used (kernel,
           heap, boot allocations) start with one reference. */
        if (g_total_pages <= (u64)(~(usize)0) / sizeof(u16)) {
            g_page_refs = (u16*)kmalloc((usize)(g_total_pages * sizeof(u16)));
            if (g_page_refs) {
                kmemset(g_page_refs, 0, (usize)(g_total_pages * sizeof(u16)));
                for (u64 p = 0; p < g_total_pages; p++) {
                    if (g_bitmap[p / 8] & (1 << (p % 8)))
                        g_page_refs[p] = 1;
                }
                dbg_str("\n[MM] Physical page reference counters initialized\n");
            } else {
                dbg_str("\n[MM] WARNING: page reference counters unavailable; COW disabled\n");
            }
        }

        mem_info.kernel.kernel_heap = heap_sz;
        mem_info.kernel.kernel_total = heap_sz;

        ku64_to_dec(heap_sz, buf);
        dbg_str("[MM] Heap initialized at ");
        dbg_str(buf);
        dbg_str(" bytes");

    } else {
        dbg_str("[MM] WARNING: Could not initialize heap!");
    }
}

mem_info_t* mm_get_info(void) {
    return &mem_info;
}

static u64 bitmap_find_free_page(void) {
    for (u64 p = 0; p < g_total_pages; p++) {
        if (!(g_bitmap[p / 8] & (1 << (p % 8)))) {
            return p;
        }
    }
    return (u64)-1;
}

static u64 bitmap_find_free_pages(u32 count) {
    u32 found = 0;
    u64 start = 0;

    for (u64 p = 0; p < g_total_pages; p++) {
        if (!(g_bitmap[p / 8] & (1 << (p % 8)))) {
            if (found == 0) start = p;
            found++;
            if (found == count) return start;
        } else {
            found = 0;
        }
    }
    return (u64)-1;
}

u64 phys_alloc_page(void) {
    u64 page = bitmap_find_free_page();
    if (page == (u64)-1) return 0;

    g_bitmap[page / 8] |= (1 << (page % 8));
    if (g_page_refs) g_page_refs[page] = 1;
    mem_info.phys.free_pages--;
    mem_info.phys.used_pages++;

    return page * PAGE_SIZE;
}

int phys_ref_page(u64 addr) {
    u64 page = addr / PAGE_SIZE;
    if (addr == 0 || page >= g_total_pages || !g_page_refs) return -1;
    if (!(g_bitmap[page / 8] & (1 << (page % 8)))) return -1;
    if (g_page_refs[page] == 0 || g_page_refs[page] == 0xFFFF) return -1;
    g_page_refs[page]++;
    return 0;
}

u32 phys_page_refcount(u64 addr) {
    u64 page = addr / PAGE_SIZE;
    if (addr == 0 || page >= g_total_pages) return 0;
    if (!(g_bitmap[page / 8] & (1 << (page % 8)))) return 0;
    if (!g_page_refs) return 1;
    return g_page_refs[page];
}

void phys_free_page(u64 addr) {
    if (addr == 0) return;
    u64 page = addr / PAGE_SIZE;
    if (page >= g_total_pages) return;
    if (!(g_bitmap[page / 8] & (1 << (page % 8)))) return;

    if (g_page_refs) {
        if (g_page_refs[page] == 0) return;
        if (g_page_refs[page] > 1) {
            g_page_refs[page]--;
            return;
        }
        g_page_refs[page] = 0;
    }

    g_bitmap[page / 8] &= ~(1 << (page % 8));
    mem_info.phys.free_pages++;
    if (mem_info.phys.used_pages) mem_info.phys.used_pages--;
}

u64 phys_alloc_pages(u32 count) {
    if (count == 0) return 0;
    if (count == 1) return phys_alloc_page();

    u64 start = bitmap_find_free_pages(count);
    if (start == (u64)-1) return 0;

    for (u32 i = 0; i < count; i++) {
        g_bitmap[(start + i) / 8] |= (1 << ((start + i) % 8));
        if (g_page_refs) g_page_refs[start + i] = 1;
    }
    mem_info.phys.free_pages -= count;
    mem_info.phys.used_pages += count;

    return start * PAGE_SIZE;
}

void phys_free_pages(u64 addr, u32 count) {
    if (addr == 0 || count == 0) return;
    u64 start = addr / PAGE_SIZE;
    for (u32 i = 0; i < count; i++) {
        u64 page = start + i;
        if (page >= g_total_pages) break;
        phys_free_page(page * PAGE_SIZE);
    }
}

static void heap_init(void* start, u64 size) {
    g_heap_start = (u8*)start;
    g_heap_size = size;

    g_heap_head = (heap_node_t*)start;
    g_heap_head->size = size - sizeof(heap_node_t);
    g_heap_head->is_free = true;
    g_heap_head->next = NULL;
    g_heap_head->prev = NULL;
}

void* kmalloc(usize size) {
    if (size == 0) return NULL;
    size = (size + 15) & ~(usize)15;

    heap_node_t* current = g_heap_head;
    while (current != NULL) {
        if (current->is_free && current->size >= size) {
            usize remaining = current->size - size;
            if (remaining > sizeof(heap_node_t) + 16) {
                heap_node_t* new_node = (heap_node_t*)((u8*)current + sizeof(heap_node_t) + size);
                new_node->size = remaining - sizeof(heap_node_t);
                new_node->is_free = true;
                new_node->next = current->next;
                new_node->prev = current;
                if (current->next) {
                    current->next->prev = new_node;
                }
                current->next = new_node;
                current->size = size;
            }

            current->is_free = false;
            mem_info.kernel.allocated_bytes += current->size;
            return (void*)((u8*)current + sizeof(heap_node_t));
        }
        current = current->next;
    }

    dbg_str("[MM] kmalloc: Out of heap memory!");
    return NULL;
}

void* kcalloc(usize count, usize size) {
    usize total = count * size;
    void* ptr = kmalloc(total);
    if (ptr) {
        kmemset(ptr, 0, total);
    }
    return ptr;
}

void* krealloc(void* ptr, usize new_size) {
    if (ptr == NULL) return kmalloc(new_size);
    if (new_size == 0) {
        kfree(ptr);
        return NULL;
    }

    heap_node_t* node = (heap_node_t*)((u8*)ptr - sizeof(heap_node_t));
    usize old_size = node->size;

    new_size = (new_size + 15) & ~(usize)15;

    if (new_size <= old_size) {
        usize remaining = old_size - new_size;
        if (remaining > sizeof(heap_node_t) + 16) {
            heap_node_t* new_node = (heap_node_t*)((u8*)node + sizeof(heap_node_t) + new_size);
            new_node->size = remaining - sizeof(heap_node_t);
            new_node->is_free = true;
            new_node->next = node->next;
            new_node->prev = node;
            if (node->next) {
                node->next->prev = new_node;
            }
            node->next = new_node;
            node->size = new_size;
        }
        return ptr;
    }

    if (node->next && node->next->is_free) {
        usize expandable = node->size + sizeof(heap_node_t) + node->next->size;
        if (expandable >= new_size) {
            heap_node_t* next = node->next;
            mem_info.kernel.allocated_bytes -= next->size;

            usize remaining = expandable - new_size;
            if (remaining > sizeof(heap_node_t) + 16) {
                heap_node_t* new_next = (heap_node_t*)((u8*)node + sizeof(heap_node_t) + new_size);
                new_next->size = remaining - sizeof(heap_node_t);
                new_next->is_free = true;
                new_next->next = next->next;
                new_next->prev = node;
                if (next->next) {
                    next->next->prev = new_next;
                }
                node->next = new_next;
            } else {
                new_size = expandable;
                node->next = next->next;
                if (next->next) {
                    next->next->prev = node;
                }
            }

            node->size = new_size;
            return ptr;
        }
    }

    void* new_ptr = kmalloc(new_size);
    if (new_ptr) {
        kmemcpy(new_ptr, ptr, old_size);
        kfree(ptr);
    }
    return new_ptr;
}

void kfree(void* ptr) {
    if (ptr == NULL) return;

    heap_node_t* node = (heap_node_t*)((u8*)ptr - sizeof(heap_node_t));
    if ((u8*)ptr < g_heap_start || (u8*)ptr >= g_heap_start + g_heap_size) {
        dbg_str("[MM] kfree: Invalid pointer!");
        return;
    }

    if (node->is_free) return;

    mem_info.kernel.allocated_bytes -= node->size;
    node->is_free = true;
    if (node->next && node->next->is_free) {
        node->size += sizeof(heap_node_t) + node->next->size;
        node->next = node->next->next;
        if (node->next) {
            node->next->prev = node;
        }
    }

    if (node->prev && node->prev->is_free) {
        node->prev->size += sizeof(heap_node_t) + node->size;
        node->prev->next = node->next;
        if (node->next) {
            node->next->prev = node->prev;
        }
    }
}

void kernel_mem_add(u64 bytes) {
    mem_info.kernel.allocated_bytes += bytes;
}

void kernel_mem_free(u64 bytes) {
    mem_info.kernel.free_bytes += bytes;
}

u64 mm_total_memory(void) {
    return mem_info.map.total_usable;
}

u64 mm_used_memory(void) {
    return mem_info.phys.used_pages * PAGE_SIZE + mem_info.kernel.allocated_bytes;
}

u64 mm_free_memory(void) {
    return mem_info.phys.free_pages * PAGE_SIZE;
}

u64 mm_kernel_memory(void) {
    return mem_info.kernel.kernel_total;
}

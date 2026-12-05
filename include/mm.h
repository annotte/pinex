
#ifndef MM_H
#define MM_H

#include "types.h"
#include <boot.h>

#define E820_USABLE     1
#define E820_RESERVED   2
#define E820_ACPI       3
#define E820_NVS        4
#define E820_BAD        5
#define PAGE_SIZE       4096
#define PAGE_SHIFT      12
#define MAX_MEM_REGIONS 32

typedef struct {
    u64 base;
    u64 length;
    u32 type;
} mem_region_t;

typedef struct {
    mem_region_t regions[MAX_MEM_REGIONS];
    int region_count;
    u64 total_usable;
    u64 total_reserved;
} mem_map_t;

typedef struct {
    u64 total_pages;
    u64 used_pages;
    u64 free_pages;
    u8* bitmap;
    u64 bitmap_size;
    u64 base_addr;
} phys_mem_t;

typedef struct heap_node {
    usize size;
    bool is_free;
    struct heap_node* next;
    struct heap_node* prev;
} heap_node_t;

typedef struct {
    u64 kernel_code;
    u64 kernel_data;
    u64 kernel_heap;
    u64 kernel_stack;
    u64 kernel_total;
    u64 allocated_bytes;
    u64 free_bytes;
} kernel_mem_t;

typedef struct {
    mem_map_t map;
    phys_mem_t phys;
    kernel_mem_t kernel;
} mem_info_t;

void mm_init(const boot_memmap_t *memmap);

mem_info_t* mm_get_info(void);

u64 phys_alloc_page(void);
void phys_free_page(u64 addr);
u64 phys_alloc_pages(u32 count);
void phys_free_pages(u64 addr, u32 count);
/* Physical-frame references used by copy-on-write mappings. */
int phys_ref_page(u64 addr);
u32 phys_page_refcount(u64 addr);

void* kmalloc(usize size);
void* kcalloc(usize count, usize size);
void* krealloc(void* ptr, usize new_size);
void kfree(void* ptr);

void kernel_mem_add(u64 bytes);
void kernel_mem_free(u64 bytes);

u64 mm_total_memory(void);
u64 mm_used_memory(void);
u64 mm_free_memory(void);
u64 mm_kernel_memory(void);

#endif

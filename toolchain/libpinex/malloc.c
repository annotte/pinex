#include "syscall.h"
#include <stddef.h>

typedef struct block_header {
    size_t size;
    int free;
    struct block_header *next;
    struct block_header *prev;
} block_header_t;

#define BLOCK_HDR_SIZE sizeof(block_header_t)
#define ALIGN16(x) (((x) + 15) & ~15ULL)
#define MIN_BLOCK 64

static block_header_t *heap_head = NULL;
static void *heap_start = NULL;
static size_t heap_size = 0;

#define HEAP_INIT_SIZE (1024 * 1024)

static void grow_heap(size_t need) {
    size_t pages = (need + 0xFFF) & ~0xFFFULL;
    void *p = mmap(NULL, pages, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!p || p == (void*)-1) return;

    block_header_t *b = (block_header_t*)p;
    b->size = pages - BLOCK_HDR_SIZE;
    b->free = 1;
    b->next = NULL;
    b->prev = NULL;

    if (!heap_head) {
        heap_head = b;
        heap_start = p;
        heap_size = pages;
    } else {
        block_header_t *last = heap_head;
        while (last->next) last = last->next;
        last->next = b;
        b->prev = last;
    }
}

static block_header_t *find_free(size_t size) {
    block_header_t *cur = heap_head;
    while (cur) {
        if (cur->free && cur->size >= size) return cur;
        cur = cur->next;
    }
    return NULL;
}

void *malloc(size_t size) {
    if (size == 0) return NULL;
    size = ALIGN16(size);

    block_header_t *blk = find_free(size);
    if (!blk) {
        grow_heap(size + BLOCK_HDR_SIZE + 4096);
        blk = find_free(size);
    }
    if (!blk) return NULL;

    if (blk->size >= size + BLOCK_HDR_SIZE + MIN_BLOCK) {
        block_header_t *split = (block_header_t*)((char*)blk + BLOCK_HDR_SIZE + size);
        split->size = blk->size - size - BLOCK_HDR_SIZE;
        split->free = 1;
        split->next = blk->next;
        split->prev = blk;
        if (blk->next) blk->next->prev = split;
        blk->next = split;
        blk->size = size;
    }

    blk->free = 0;
    return (char*)blk + BLOCK_HDR_SIZE;
}

void free(void *ptr) {
    if (!ptr) return;
    block_header_t *blk = (block_header_t*)((char*)ptr - BLOCK_HDR_SIZE);
    blk->free = 1;

    if (blk->next && blk->next->free) {
        blk->size += BLOCK_HDR_SIZE + blk->next->size;
        blk->next = blk->next->next;
        if (blk->next) blk->next->prev = blk;
    }
    if (blk->prev && blk->prev->free) {
        blk->prev->size += BLOCK_HDR_SIZE + blk->size;
        blk->prev->next = blk->next;
        if (blk->next) blk->next->prev = blk->prev;
    }
}

void *realloc(void *ptr, size_t new_size) {
    if (!ptr) return malloc(new_size);
    if (new_size == 0) { free(ptr); return NULL; }

    block_header_t *blk = (block_header_t*)((char*)ptr - BLOCK_HDR_SIZE);
    if (blk->size >= new_size) return ptr;

    void *new_ptr = malloc(new_size);
    if (new_ptr) {
        size_t old = blk->size;
        if (old > new_size) old = new_size;
        char *s = (char*)ptr;
        char *d = (char*)new_ptr;
        for (size_t i = 0; i < old; i++) d[i] = s[i];
        free(ptr);
    }
    return new_ptr;
}

void *calloc(size_t nmemb, size_t size) {
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p) {
        char *d = (char*)p;
        for (size_t i = 0; i < total; i++) d[i] = 0;
    }
    return p;
}

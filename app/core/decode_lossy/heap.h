/* heap.h - the memory of one Ogg decoder. libogg and libvorbis allocate through
 * this (os_types.h of the copy is changed to call it). libvorbis does not check its
 * allocations, so a failed one jumps back to the caller, which then throws the whole
 * decoder away: every block is on the list and is freed. */
#ifndef DL_HEAP_H
#define DL_HEAP_H

#include <setjmp.h>
#include <stddef.h>

typedef struct dec_block dec_block;
typedef struct dec_heap {
    dec_block *blocks;
    size_t     used, limit;
    unsigned   allocs;   /* number of allocations ever made; the tests watch it */
    jmp_buf    oom;      /* valid while the heap is current */
} dec_heap;

/* Makes h the heap of this thread; NULL to leave. */
void dec_heap_use(dec_heap *h);
void dec_heap_free_all(dec_heap *h);

void *dec_heap_malloc(size_t n);
void *dec_heap_calloc(size_t n, size_t m);
void *dec_heap_realloc(void *p, size_t n);
void  dec_heap_free(void *p);

#endif

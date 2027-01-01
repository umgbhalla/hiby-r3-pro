/* heap.c - see heap.h. */
#include "heap.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct dec_block {
    dec_block *prev, *next;
    size_t     size;
    size_t     pad;
    max_align_t data[];
};

static _Thread_local dec_heap *cur;

void dec_heap_use(dec_heap *h) { cur = h; }

void dec_heap_free_all(dec_heap *h)
{
    for (dec_block *b = h->blocks, *n; b; b = n) {
        n = b->next;
        free(b);
    }
    h->blocks = NULL;
    h->used = 0;
}

static void link_block(dec_heap *h, dec_block *b)
{
    b->prev = NULL;
    b->next = h->blocks;
    if (b->next) b->next->prev = b;
    h->blocks = b;
    h->used += b->size;
}

static void unlink_block(dec_heap *h, dec_block *b)
{
    if (b->prev) b->prev->next = b->next;
    else h->blocks = b->next;
    if (b->next) b->next->prev = b->prev;
    h->used -= b->size;
}

/* Never returns NULL: it jumps instead. */
void *dec_heap_malloc(size_t n)
{
    dec_heap *h = cur;
    if (!h) abort(); /* a library call outside a decoder: a bug in ogg.c */
    if (n > h->limit || h->used > h->limit - n) longjmp(h->oom, 1);
    dec_block *b = malloc(sizeof *b + n);
    if (!b) longjmp(h->oom, 1);
    b->size = n;
    h->allocs++;
    link_block(h, b);
    return b->data;
}

void *dec_heap_calloc(size_t n, size_t m)
{
    if (m && n > SIZE_MAX / m) {
        if (cur) longjmp(cur->oom, 1);
        abort();
    }
    void *p = dec_heap_malloc(n * m);
    memset(p, 0, n * m);
    return p;
}

void dec_heap_free(void *p)
{
    if (!p || !cur) return;
    dec_block *b = (dec_block *)((char *)p - offsetof(dec_block, data));
    unlink_block(cur, b);
    free(b);
}

void *dec_heap_realloc(void *p, size_t n)
{
    if (!p) return dec_heap_malloc(n);
    dec_block *b = (dec_block *)((char *)p - offsetof(dec_block, data));
    if (n <= b->size) return p;
    void *q = dec_heap_malloc(n);
    memcpy(q, p, b->size);
    dec_heap_free(p);
    return q;
}

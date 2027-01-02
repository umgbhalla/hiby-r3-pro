/* fail_alloc.c - memory that runs out on order. The library's sources are compiled for the host tests with malloc,
 * calloc and realloc renamed to these. */
#include <stdatomic.h>
#include <stddef.h>

void *t_malloc(size_t n);
void *t_calloc(size_t a, size_t b);
void *t_realloc(void *p, size_t n);
extern atomic_long fail_alloc_in;
extern void *malloc(size_t), *calloc(size_t, size_t), *realloc(void *, size_t);

atomic_long fail_alloc_in;       /* n > 0: the nth from now fails, and only that one. 0: none */

static int fails(void)
{
    long v = atomic_load(&fail_alloc_in);
    return v > 0 && atomic_fetch_sub(&fail_alloc_in, 1) == 1;
}
void *t_malloc(size_t n) { return fails() ? NULL : malloc(n); }
void *t_calloc(size_t a, size_t b) { return fails() ? NULL : calloc(a, b); }
void *t_realloc(void *p, size_t n) { return fails() ? NULL : realloc(p, n); }

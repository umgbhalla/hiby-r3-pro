/* hooks.h - counts allocations through the ASan runtime. Owner: core-testkit. */
#ifndef TK_HOOKS_H
#define TK_HOOKS_H

#include <stddef.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TK_ASAN 1
#endif
#endif

typedef struct tk_heap { long live_blocks, allocs; long long live, peak; } tk_heap;
static tk_heap tk_mem_stats;
static int tk_mem_armed;

#ifdef TK_ASAN
int __sanitizer_install_malloc_and_free_hooks(void (*m)(const volatile void *, size_t),
                                              void (*f)(const volatile void *));
size_t __sanitizer_get_allocated_size(const volatile void *p);
void __sanitizer_set_death_callback(void (*cb)(void));

static void tk_on_malloc(const volatile void *p, size_t n)
{
    (void)p;
    if (!tk_mem_armed) return;
    tk_mem_stats.allocs++;
    tk_mem_stats.live_blocks++;
    tk_mem_stats.live += (long long)n;
    if (tk_mem_stats.live > tk_mem_stats.peak) tk_mem_stats.peak = tk_mem_stats.live;
}

static void tk_on_free(const volatile void *p)
{
    if (!tk_mem_armed || !p) return;
    tk_mem_stats.live_blocks--;
    tk_mem_stats.live -= (long long)__sanitizer_get_allocated_size(p);
}
#endif

__attribute__((unused)) static void tk_mem_install(void)
{
#ifdef TK_ASAN
    __sanitizer_install_malloc_and_free_hooks(tk_on_malloc, tk_on_free);
#endif
}

#endif

/* hooks.h - counts allocations through the ASan runtime. Owner: core-testkit.
 * peak: bytes asked for at the worst moment.
 * unwritten, with tk_mem_pages set: how many of those lie in pages that nobody had written to when they were freed.
 * Linux backs such pages with its one shared page of zeros, so they cost no RAM. To find out, blocks of 256 KiB and
 * more start read-only, and the first write to a page raises a signal that makes that page writable. */
#ifndef TK_HOOKS_H
#define TK_HOOKS_H

#include <stddef.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TK_ASAN 1
#endif
#endif

typedef struct tk_heap { long live_blocks, allocs, peak_at; long long live, peak, unwritten; } tk_heap;
static tk_heap tk_mem_stats;
static int tk_mem_armed;

#ifdef TK_ASAN
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int __sanitizer_install_malloc_and_free_hooks(void (*m)(const volatile void *, size_t),
                                              void (*f)(const volatile void *));
size_t __sanitizer_get_allocated_size(const volatile void *p);
void __sanitizer_set_death_callback(void (*cb)(void));

#define TK_BIG   (256u * 1024)
#define TK_BLOCKS 32
static struct tk_block { const volatile void *p; uintptr_t from, to; long at, written; } tk_big[TK_BLOCKS];
static uintptr_t tk_page;                /* 0: pages are not looked at */
static struct sigaction tk_old[2];

static void tk_on_fault(int sig, siginfo_t *si, void *ctx)
{
    uintptr_t a = (uintptr_t)si->si_addr;
    (void)ctx;
    for (int i = 0; i < TK_BLOCKS; i++)
        if (tk_big[i].p && a >= tk_big[i].from && a < tk_big[i].to) {
            tk_big[i].written++;
            (void)mprotect((void *)(a / tk_page * tk_page), tk_page, PROT_READ | PROT_WRITE);
            return;
        }
    (void)sigaction(sig, &tk_old[sig == SIGBUS], NULL);   /* a real fault: ASan reports it on the next try */
}

static void tk_on_malloc(const volatile void *p, size_t n)
{
    if (!tk_mem_armed || !p) return;
    tk_mem_stats.allocs++;
    tk_mem_stats.live_blocks++;
    tk_mem_stats.live += (long long)n;
    if (tk_mem_stats.live > tk_mem_stats.peak) {
        tk_mem_stats.peak = tk_mem_stats.live;
        tk_mem_stats.peak_at = tk_mem_stats.allocs;
        tk_mem_stats.unwritten = 0;      /* what was freed before is not part of this peak */
    }
    for (int i = 0; tk_page && n >= TK_BIG && i < TK_BLOCKS; i++) {
        struct tk_block *b = &tk_big[i];
        if (b->p) continue;
        b->from = ((uintptr_t)p + tk_page - 1) / tk_page * tk_page;
        b->to = ((uintptr_t)p + n) / tk_page * tk_page;
        b->at = tk_mem_stats.allocs;
        b->written = 0;
        b->p = p;
        if (mprotect((void *)b->from, b->to - b->from, PROT_READ)) b->p = NULL;
        break;
    }
}

static void tk_on_free(const volatile void *p)
{
    if (!p) return;
    for (int i = 0; i < TK_BLOCKS; i++) {
        struct tk_block *b = &tk_big[i];
        if (b->p != p) continue;
        (void)mprotect((void *)b->from, b->to - b->from, PROT_READ | PROT_WRITE);
        if (b->at <= tk_mem_stats.peak_at)
            tk_mem_stats.unwritten += (long long)(b->to - b->from) - (long long)tk_page * b->written;
        b->p = NULL;
        break;
    }
    if (!tk_mem_armed) return;
    tk_mem_stats.live_blocks--;
    tk_mem_stats.live -= (long long)__sanitizer_get_allocated_size(p);
}
#endif

/* pages: also find out which pages are written */
__attribute__((unused)) static void tk_mem_install(int pages)
{
    (void)pages;
#ifdef TK_ASAN
    if (pages) {
        struct sigaction a;
        memset(&a, 0, sizeof a);
        a.sa_sigaction = tk_on_fault;
        a.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigemptyset(&a.sa_mask);
        if (!sigaction(SIGSEGV, &a, &tk_old[0]) && !sigaction(SIGBUS, &a, &tk_old[1])) tk_page = (uintptr_t)sysconf(_SC_PAGESIZE);
    }
    __sanitizer_install_malloc_and_free_hooks(tk_on_malloc, tk_on_free);
#endif
}

#endif

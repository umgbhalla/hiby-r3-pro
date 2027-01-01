/* eng_os.c - threads, sleeping and time. Linux on the player, macOS for the tests. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include "eng_int.h"

#include <errno.h>
#include <limits.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

uint64_t eng_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

#ifdef __linux__
#include <sys/syscall.h>

/* The kernel's own struct for SYS_futex: two longs. musl's struct timespec has a 64-bit
 * time_t and does not fit on a 32-bit kernel. */
struct eng_ktime { long sec, nsec; };
#define ENG_FUTEX_WAIT 128  /* FUTEX_WAIT | FUTEX_PRIVATE_FLAG */
#define ENG_FUTEX_WAKE 129

#ifndef SYS_futex
#error "this target has no plain futex call"
#endif

void eng_sig_init(eng_sig *s) { atomic_init(&s->v, 0u); }
void eng_sig_free(eng_sig *s) { (void)s; }

void eng_sig_post(eng_sig *s)
{
    if (atomic_exchange(&s->v, 1u) == 0u)
        syscall(SYS_futex, &s->v, ENG_FUTEX_WAKE, 1, NULL, NULL, 0);
}

int eng_sig_wait(eng_sig *s, int ms)
{
    uint64_t end = ms >= 0 ? eng_now_us() + (uint64_t)ms * 1000u : 0;
    for (;;) {
        struct eng_ktime kt, *pt = NULL;
        if (atomic_exchange(&s->v, 0u)) return 1;
        if (ms >= 0) {
            uint64_t now = eng_now_us();
            if (now >= end) return 0;
            kt.sec = (long)((end - now) / 1000000u);
            kt.nsec = (long)((end - now) % 1000000u) * 1000;
            pt = &kt;
        }
        /* relative, on the monotonic clock: setting the clock does not disturb it */
        syscall(SYS_futex, &s->v, ENG_FUTEX_WAIT, 0, pt, NULL, 0);
    }
}

int eng_self_realtime(void)
{
    struct rlimit rl;
    struct sched_param sp = { .sched_priority = 10 };
    long tid = syscall(SYS_gettid);
    /* A spinning real-time thread would freeze the whole player. After 3 s without a sleep
     * the kernel ends the process instead, and the supervisor starts it again. */
    rl.rlim_cur = 3000000;
    rl.rlim_max = 4000000;
#ifdef RLIMIT_RTTIME
    setrlimit(RLIMIT_RTTIME, &rl);
#endif
    /* Not sched_setscheduler(): musl's always fails. 0x40000000 is SCHED_RESET_ON_FORK. */
    if (syscall(SYS_sched_setscheduler, tid, SCHED_FIFO | 0x40000000, &sp) == 0) return 0;
    setpriority(PRIO_PROCESS, (id_t)tid, -15);
    return -1;
}

void eng_self_nice(int n) { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), n); }

#else  /* macOS */

void eng_sig_init(eng_sig *s)
{
    atomic_init(&s->v, 0u);
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, NULL);
}

void eng_sig_free(eng_sig *s)
{
    pthread_mutex_destroy(&s->m);
    pthread_cond_destroy(&s->c);
}

void eng_sig_post(eng_sig *s)
{
    pthread_mutex_lock(&s->m);
    atomic_store(&s->v, 1u);
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
}

int eng_sig_wait(eng_sig *s, int ms)
{
    uint64_t end = ms >= 0 ? eng_now_us() + (uint64_t)ms * 1000u : 0;
    int got = 0;
    pthread_mutex_lock(&s->m);
    while (!(got = (int)atomic_exchange(&s->v, 0u))) {
        if (ms < 0) {
            pthread_cond_wait(&s->c, &s->m);
        } else {
            uint64_t now = eng_now_us();
            struct timespec ts;
            if (now >= end) break;
            ts.tv_sec = (time_t)((end - now) / 1000000u);
            ts.tv_nsec = (long)((end - now) % 1000000u) * 1000;
            pthread_cond_timedwait_relative_np(&s->c, &s->m, &ts);
        }
    }
    pthread_mutex_unlock(&s->m);
    return got;
}

int  eng_self_realtime(void) { return -1; }
void eng_self_nice(int n) { (void)n; }
#endif

int eng_thread(pthread_t *t, size_t stack, void *(*fn)(void *), void *arg)
{
    pthread_attr_t a;
    int r;
#ifndef __mips__
    if (stack < 512 * 1024) stack = 512 * 1024;  /* sanitizers need far more than the player */
#endif
    if (pthread_attr_init(&a)) return CORE_ERR_NOMEM;
    pthread_attr_setstacksize(&a, stack);
    r = pthread_create(t, &a, fn, arg);
    pthread_attr_destroy(&a);
    return r ? CORE_ERR_NOMEM : CORE_OK;
}

/* A filter that rings out reaches denormal numbers. MIPS hands each of them to the kernel
 * as an exception, hundreds of times slower. Bit 24 (FS) makes them zero instead. */
void eng_self_flush_denormals(void)
{
#if defined(__mips__) && defined(__mips_hard_float)
    unsigned v;
    __asm__ __volatile__("cfc1 %0, $31" : "=r"(v));
    v |= 1u << 24;
    __asm__ __volatile__("ctc1 %0, $31" : : "r"(v));
#endif
}

void eng_lock_memory(void *p, size_t n)
{
#ifdef __mips__
    if (mlock(p, n)) { /* refused: the pages are in use anyway */ }
#else
    (void)p; (void)n;
#endif
}

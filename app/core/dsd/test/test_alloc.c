/* test_alloc.c - every allocation in core/dsd fails once: no crash, no leak. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dsd.h"

static int live, count, fail_at;

void *dsd_test_malloc(size_t n)
{
    if (++count == fail_at) return NULL;
    void *p = malloc(n);
    if (p) live++;
    return p;
}
void *dsd_test_calloc(size_t n, size_t size)
{
    void *p = dsd_test_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void dsd_test_free(void *p)
{
    if (p) live--;
    free(p);
}

static uint8_t file[28 + 52 + 12 + 8192];
static size_t at;
static int64_t rd(void *c, void *dst, size_t n)
{
    (void)c;
    if (n > sizeof file - at) n = sizeof file - at;
    memcpy(dst, file + at, n);
    at += n;
    return (int64_t)n;
}
static int sk(void *c, int64_t pos) { (void)c; at = (size_t)pos; return 0; }

static void w32(size_t o, uint32_t v) { for (int i = 0; i < 4; i++) file[o + i] = (uint8_t)(v >> 8 * i); }

int main(void)
{
    int bad = 0, n = 0;
    memcpy(file, "DSD ", 4); w32(4, 28);
    memcpy(file + 28, "fmt ", 4); w32(32, 52);
    w32(40, 1); w32(48, 2); w32(52, 2); w32(56, 2822400); w32(60, 1); w32(64, 32768); w32(72, 4096);
    memcpy(file + 80, "data", 4); w32(84, 12 + 8192);

    for (fail_at = 1;; fail_at++, n++) {
        dec_io io = { NULL, rd, sk, (int64_t)sizeof file };
        void *s = NULL;
        dec_info info;
        count = 0;
        at = 0;
        int e = dec_dsd[0]->open(&io, &s, &info);
        if (e == CORE_OK) dec_dsd[0]->close(s);
        else if (e != CORE_ERR_NOMEM || s) bad++;
        if (live) bad++;
        if (count < fail_at) break;
    }
    for (fail_at = 1;; fail_at++, n++) {
        count = 0;
        dsd2pcm *c = dsd2pcm_new(11289600, 44100);
        int reached = count >= fail_at;
        if (reached != (c == NULL)) bad++;
        dsd2pcm_free(c);
        if (live) bad++;
        if (!reached) break;
    }
    printf("allocation failures injected: %d, problems: %d\n", n, bad);
    return bad != 0;
}

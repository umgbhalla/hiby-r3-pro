/* dectest.c - host and device test tool for core/decode_lossless.
 *   dectest info FILE            what open() reports
 *   dectest dump FILE OUT        interleaved s32 little-endian, prints a summary
 *   dectest seek FILE [N]        N random seeks must match a straight decode
 *   dectest fuzz FILE N SEED     N damaged copies of FILE (and random bytes)
 *   dectest time FILE            decode to nowhere and time it
 *   dectest near A B             two s32 dumps differ by at most 1 in any sample */
#include "../dec_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_HOOKS 1
int __sanitizer_install_malloc_and_free_hooks(void (*m)(const volatile void *, size_t),
                                              void (*f)(const volatile void *));
#endif
#endif
static int counting;
static long allocs_in_read;
static size_t live_peak;
#ifdef HAVE_HOOKS
size_t __sanitizer_get_current_allocated_bytes(void);
static void hook_m(const volatile void *p, size_t n) { (void)p; (void)n; if (counting) allocs_in_read++; }
static void hook_f(const volatile void *p) { (void)p; }
#endif

typedef struct mem { const uint8_t *p; size_t n, at; unsigned short_reads; } mem;
static int64_t mem_read(void *c, void *dst, size_t n)
{
    mem *m = c;
    if (m->at >= m->n) return 0;
    if (n > m->n - m->at) n = m->n - m->at;
    if (m->short_reads && n > 1000) n = 1000;
    memcpy(dst, m->p + m->at, n);
    m->at += n;
    return (int64_t)n;
}
static int mem_seek(void *c, int64_t pos)
{
    mem *m = c;
    if (pos < 0) return -1;
    m->at = (uint64_t)pos > m->n ? m->n : (size_t)pos;
    return 0;
}

static int open_any(decoder *d, const dec_io *io, const char *ext)
{
    uint8_t head[4096];
    int64_t n = dec_read_at(io, dec_skip_id3(io), head, sizeof head);
    int tried[16] = { 0 }, last = CORE_ERR_UNSUPP;
    if (n < 0) return (int)n;
    memset(d, 0, sizeof *d);
    for (;;) {
        int best = -1, score = 0;
        for (int i = 0; dec_lossless[i]; i++) {
            int s = tried[i] ? 0 : dec_lossless[i]->probe(head, (size_t)n, ext);
            if (s > score) { score = s; best = i; }
        }
        if (best < 0) return last;
        tried[best] = 1;
        if (io->seek(io->ctx, 0) < 0) return CORE_ERR_IO;
        int e = dec_lossless[best]->open(io, &d->state, &d->info);
        if (e == CORE_OK) { d->ops = dec_lossless[best]; return CORE_OK; }
        last = e;
    }
}

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    uint8_t *p = malloc(len > 0 ? (size_t)len : 1);
    if (!p || fread(p, 1, (size_t)len, f) != (size_t)len) { perror(path); exit(2); }
    fclose(f);
    *n = (size_t)len;
    return p;
}

static const char *ext_of(const char *path)
{
    const char *d = strrchr(path, '.');
    return d ? d + 1 : "";
}

static int counted_read(decoder *d, int32_t *buf, int n)
{
    counting = 1;
    int r = dec_read(d, buf, n);
    counting = 0;
    return r;
}
static int counted_seek(decoder *d, int64_t at)
{
    counting = 1;
    int r = dec_seek(d, at);
    counting = 0;
    return r;
}

static uint64_t rng_state = 1;
static uint32_t rnd(uint32_t n)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return n ? (uint32_t)(rng_state % n) : 0;
}

static int32_t *decode_all(decoder *d, int64_t *frames, int chunk)
{
    size_t ch = d->info.fmt.channels, cap = 1 << 16, n = 0;
    int32_t *all = malloc(cap * ch * 4), *buf = malloc((size_t)chunk * ch * 4);
    if (!all || !buf) exit(2);
    for (;;) {
        int r = counted_read(d, buf, chunk);
        if (r < 0) { fprintf(stderr, "read: %s\n", core_strerror(r)); exit(1); }
        if (r == 0) break;
        if (r > chunk) { fprintf(stderr, "read returned too much\n"); exit(1); }
        while (n + (size_t)r > cap) {
            cap *= 2;
            all = realloc(all, cap * ch * 4);
            if (!all) exit(2);
        }
        memcpy(all + n * ch, buf, (size_t)r * ch * 4);
        n += (size_t)r;
    }
    free(buf);
    *frames = (int64_t)n;
    return all;
}

static int seek_test(decoder *d, int rounds)
{
    int64_t total;
    int32_t *all = decode_all(d, &total, 1153), *buf;
    size_t ch = d->info.fmt.channels;
    if (d->info.frames >= 0 && d->info.frames != total) {
        fprintf(stderr, "length: info %lld, decoded %lld\n", (long long)d->info.frames, (long long)total);
        return 1;
    }
    buf = malloc(5000 * ch * 4);
    if (!buf) exit(2);
    for (int i = 0; i < rounds; i++) {
        int64_t at = i == 0 ? 0 : i == 1 ? total - 1 : i == 2 ? total : i == 3 ? total + 1000 : (int64_t)rnd((uint32_t)total + 1);
        if (at < 0) at = 0;
        int e = counted_seek(d, at);
        if (e) { fprintf(stderr, "seek %lld: %s\n", (long long)at, core_strerror(e)); return 1; }
        int64_t here = at > total ? total : at;
        for (int k = 0; k < 3; k++) {
            int want = 1 + (int)rnd(5000), r = counted_read(d, buf, want);
            if (r < 0 || (here < total && r == 0) || (here >= total && r != 0) || r > total - here) {
                fprintf(stderr, "seek %lld: read %d at %lld of %lld\n", (long long)at, r, (long long)here, (long long)total);
                return 1;
            }
            if (memcmp(buf, all + (size_t)here * ch, (size_t)r * ch * 4)) {
                fprintf(stderr, "seek %lld: samples differ at %lld\n", (long long)at, (long long)here);
                return 1;
            }
            here += r;
        }
    }
    free(buf);
    free(all);
    return 0;
}

static void damage(uint8_t *p, size_t *n)
{
    size_t len = *n;
    uint32_t kind = rnd(6);
    if (kind == 0) { *n = rnd((uint32_t)len); return; }
    if (kind == 5) { /* random bytes after a short real head */
        for (size_t i = 4 + rnd(60); i < len; i++) p[i] = (uint8_t)rnd(256);
        *n = 1 + rnd((uint32_t)len);
        return;
    }
    uint32_t hits = 1 + rnd(kind == 1 ? 2 : 12);
    for (uint32_t h = 0; h < hits && len > 8; h++) {
        /* headers are at the front or the back: aim there half of the time */
        size_t at = rnd(2) ? rnd((uint32_t)(len < 256 ? len : 256)) : rnd(2) && len > 2048 ? len - 1 - rnd(2048) : rnd((uint32_t)len);
        static const uint32_t nasty[] = { 0, 1, 2, 0x7F, 0xFF, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFF0, 0x01000000, 0x00100000 };
        uint32_t v = nasty[rnd(12)];
        if (kind == 1) p[at] ^= (uint8_t)(1u << rnd(8));
        else if (kind == 2) p[at] = (uint8_t)rnd(256);
        else if (at + 4 <= len) {
            if (kind == 3) v = v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24;
            memcpy(p + at, &v, 4);
        }
    }
}

static int fuzz(const uint8_t *orig, size_t len, const char *ext, int rounds)
{
    uint8_t *copy = malloc(len ? len : 1);
    int32_t *buf = malloc(4096 * 8 * 4);
    long opened = 0, frames = 0;
    if (!copy || !buf) return 2;
    for (int i = 0; i < rounds; i++) {
        uint64_t seed_here = rng_state;
        size_t n = len;
        memcpy(copy, orig, len);
        damage(copy, &n);
        uint8_t *exact = malloc(n ? n : 1); /* so ASan sees a read past the end */
        if (!exact) return 2;
        memcpy(exact, copy, n);
        mem m = { exact, n, 0, rnd(4) == 0 };
        dec_io io = { &m, mem_read, mem_seek, (int64_t)n };
        decoder d;
        if (getenv("FUZZ_TRACE")) fprintf(stderr, "round %d state %llu\n", i, (unsigned long long)seed_here);
        if (open_any(&d, &io, ext) == CORE_OK) {
            opened++;
            if (d.info.fmt.channels < 1 || d.info.fmt.channels > 8) { fprintf(stderr, "bad channels\n"); return 1; }
            long budget = 400000;
            for (int k = 0; k < 400 && budget > 0; k++) {
                int r = counted_read(&d, buf, 4096);
                if (r > 4096) { fprintf(stderr, "read returned too much\n"); return 1; }
                if (r <= 0) break;
                budget -= r;
                frames += r;
            }
            for (int k = 0; k < 4; k++) {
                int64_t top = d.info.frames > 0 && d.info.frames < 1000000 ? d.info.frames + 100 : 200000;
                if (counted_seek(&d, (int64_t)rnd((uint32_t)top)) != CORE_OK) continue;
                if (counted_read(&d, buf, 1 + (int)rnd(4096)) > 4096) return 1;
            }
            dec_close(&d);
        }
        free(exact);
    }
    printf("fuzz: %d rounds, %ld opened, %ld frames read\n", rounds, opened, frames);
    free(copy);
    free(buf);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: dectest info|dump|stream|seek|fuzz|time FILE ...\n"); return 2; }
#ifdef HAVE_HOOKS
    __sanitizer_install_malloc_and_free_hooks(hook_m, hook_f);
#endif
    size_t n;
    uint8_t *data = load(argv[2], &n);
    if (!strcmp(argv[1], "near") && argc > 3) {
        size_t m2;
        uint8_t *b = load(argv[3], &m2);
        int same = m2 == n;
        for (size_t i = 0; same && i + 4 <= n; i += 4) {
            int64_t d = (int64_t)(int32_t)dec_le32(data + i) - (int32_t)dec_le32(b + i);
            same = d >= -1 && d <= 1;
        }
        free(b);
        free(data);
        return same ? 0 : 1;
    }
    if (!strcmp(argv[1], "fuzz")) {
        if (argc > 4) rng_state = strtoull(argv[4], NULL, 10) * 2654435761u + 1;
        int r = fuzz(data, n, ext_of(argv[2]), argc > 3 ? atoi(argv[3]) : 1000);
        free(data);
        return r;
    }
    mem m = { data, n, 0, 0 };
    dec_io io = { &m, mem_read, mem_seek, (int64_t)n };
    decoder d;
#ifdef HAVE_HOOKS
    size_t before = __sanitizer_get_current_allocated_bytes();
#endif
    int e;
    if (!strcmp(argv[1], "stream")) {      /* like a web server that only sends from the start */
        io.seek = NULL;
        m.short_reads = 1;
        e = dec_flac_ops.open(&io, &d.state, &d.info);
        d.ops = &dec_flac_ops;
        argv[1] = "dump";
    } else e = open_any(&d, &io, ext_of(argv[2]));
    if (e) { fprintf(stderr, "open %s: %s\n", argv[2], core_strerror(e)); return 1; }
#ifdef HAVE_HOOKS
    live_peak = __sanitizer_get_current_allocated_bytes() - before;
#endif
    const char *name = d.ops->name;
    int rc = 0;
    if (!strcmp(argv[1], "info")) {
        printf("%s codec=%d rate=%u ch=%u bits=%u frames=%lld bitrate=%u exact=%u open_heap=%zu\n", name,
               d.info.codec, d.info.fmt.rate, d.info.fmt.channels, d.info.fmt.bits,
               (long long)d.info.frames, d.info.bitrate, d.info.exact_seek, live_peak);
    } else if (!strcmp(argv[1], "dump") && argc > 3) {
        int64_t frames;
        int32_t *all = decode_all(&d, &frames, 4096);
        FILE *f = fopen(argv[3], "wb");
        if (!f || fwrite(all, 4u * d.info.fmt.channels, (size_t)frames, f) != (size_t)frames) return 2;
        fclose(f);
        free(all);
        printf("%s rate=%u ch=%u bits=%u frames=%lld allocs_in_read=%ld open_heap=%zu\n", name, d.info.fmt.rate,
               d.info.fmt.channels, d.info.fmt.bits, (long long)frames, allocs_in_read, live_peak);
    } else if (!strcmp(argv[1], "seek")) {
        rc = seek_test(&d, argc > 3 ? atoi(argv[3]) : 200);
        if (!rc) printf("%s seek ok, allocs_in_read_or_seek=%ld\n", name, allocs_in_read);
    } else if (!strcmp(argv[1], "time")) {
        int32_t buf[4096 * 8];
        int64_t frames = 0;
        clock_t t0 = clock();
        for (int r; (r = dec_read(&d, buf, 4096)) > 0;) frames += r;
        double s = (double)(clock() - t0) / CLOCKS_PER_SEC, audio = (double)frames / d.info.fmt.rate;
        printf("%s %.1f s of %u/%u in %.3f s CPU: %.2f%% of real time\n", name, audio, d.info.fmt.bits,
               d.info.fmt.rate, s, 100.0 * s / audio);
    } else {
        rc = 2;
    }
    dec_close(&d);
    free(data);
    return rc;
}

/* test_lossy.c - host tests of core/decode_lossy.
 *   test_lossy AUDIO_DIR            all checks (files from gen_audio.sh)
 *   test_lossy AUDIO_DIR fuzz N     N damaged inputs per file
 *   test_lossy bench FILE...        decode time on this machine
 * Not part of app/core/build.sh (it skips test directories): see test/run.sh. */
#define _DEFAULT_SOURCE 1
#include "dl.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_HOOKS 1
#endif
#endif
#ifdef HAVE_HOOKS
int __sanitizer_install_malloc_and_free_hooks(void (*m)(const volatile void *, size_t),
                                              void (*f)(const volatile void *));
static unsigned long allocs;
static long live; /* blocks not freed */
static void on_malloc(const volatile void *p, size_t n) { (void)n; if (p) allocs++, live++; }
static void on_free(const volatile void *p) { if (p) live--; }
#else
static unsigned long allocs;
static long live;
#endif

/* ---- a file in memory ---- */
typedef struct mem { const uint8_t *p; int64_t n, at; int max_read, fail_after, reads; } mem;

static int64_t bytes_read;      /* in all, by every file */

static int64_t mem_read(void *ctx, void *dst, size_t n)
{
    mem *m = ctx;
    if (m->fail_after && ++m->reads > m->fail_after) return -1;
    int64_t left = m->n - m->at;
    if ((int64_t)n > left) n = left > 0 ? (size_t)left : 0;
    if (m->max_read && n > (size_t)m->max_read) n = (size_t)m->max_read;
    if (n) memcpy(dst, m->p + m->at, n);
    m->at += (int64_t)n;
    bytes_read += (int64_t)n;
    return (int64_t)n;
}

static int mem_seek(void *ctx, int64_t pos)
{
    mem *m = ctx;
    if (pos < 0) return -1;
    m->at = pos;
    return 0;
}

static dec_io mem_io(mem *m, int stream)
{
    dec_io io = { m, mem_read, stream ? NULL : mem_seek, stream ? -1 : m->n };
    return io;
}

static uint8_t *slurp(const char *dir, const char *name, size_t *n)
{
    char path[1024];
    snprintf(path, sizeof path, "%s%s%s", dir, *dir ? "/" : "", name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    uint8_t *p = malloc(len > 0 ? (size_t)len : 1);
    if (p && fread(p, 1, (size_t)len, f) != (size_t)len) {
        free(p);
        p = NULL;
    }
    fclose(f);
    *n = (size_t)len;
    return p;
}

/* What dec_open does: best probe first, the next one on UNSUPP. */
static int open_any(const dec_io *io, const char *ext, const uint8_t *data, size_t n, decoder *d)
{
    size_t skip = 0;
    while (n - skip >= 10 && dec_id3_len(data + skip) && (size_t)dec_id3_len(data + skip) < n - skip)
        skip += (size_t)dec_id3_len(data + skip);
    size_t head = n - skip > 4096 ? 4096 : n - skip;
    unsigned tried = 0;
    memset(d, 0, sizeof *d);
    for (;;) {
        int best = -1, score = 0;
        for (int i = 0; dec_lossy[i]; i++) {
            if (tried & 1u << i) continue;
            int s = dec_lossy[i]->probe(data + skip, head, ext);
            if (s > score) score = s, best = i;
        }
        if (best < 0) return CORE_ERR_UNSUPP;
        tried |= 1u << best;
        mem *m = io->ctx;
        m->at = 0;
        int e = dec_lossy[best]->open(io, &d->state, &d->info);
        if (!e) {
            d->ops = dec_lossy[best];
            return CORE_OK;
        }
        if (e != CORE_ERR_UNSUPP) return e;
    }
}

static const char *ext_of(const char *name)
{
    const char *p = strrchr(name, '.');
    return p ? p + 1 : "";
}

/* Decodes the rest. Returns frames, or < 0. *out grows. */
static int64_t drain(decoder *d, int32_t **out, int chunk, int64_t cap)
{
    int ch = d->info.fmt.channels;
    int64_t have = 0, room = 0;
    int32_t *b = NULL;
    for (;;) {
        if (have + chunk > room) {
            room = room * 2 + chunk + 65536;
            b = realloc(b, (size_t)room * ch * sizeof *b);
            if (!b) exit(2);
        }
        int n = dec_read(d, b + have * ch, chunk);
        if (n < 0) {
            free(b);
            *out = NULL;
            return n;
        }
        if (n == 0) break;
        CHECK(n <= chunk, "read returned %d of %d", n, chunk);
        have += n;
        if (cap && have >= cap) break;
    }
    *out = b;
    return have;
}

static double snr_db(const int32_t *a, const int32_t *b, int64_t frames, int ch)
{
    double s = 0, e = 0;
    for (int64_t i = 0; i < frames * ch; i++) {
        double x = a[i] / 2147483648.0, y = b[i] / 2147483648.0;
        s += x * x;
        e += (x - y) * (x - y);
    }
    return e == 0 ? 200 : 10 * log10(s / e);
}

/* The shift of dec against ref that fits best, in frames. */
static int best_lag(const int32_t *dec, int64_t nd, const int32_t *ref, int64_t nr, int ch, int span)
{
    double best = -1e30;
    int at = 0;
    int64_t from = nr / 3, len = 8192;
    for (int lag = -span; lag <= span; lag++) {
        double c = 0, p = 1e-9;
        for (int64_t i = from; i < from + len && i < nr; i++) {
            int64_t j = i + lag;
            if (j < 0 || j >= nd) continue;
            double x = dec[j * ch] / 2147483648.0;
            c += x * (ref[i * ch] / 2147483648.0);
            p += x * x;
        }
        c /= sqrt(p);
        if (c > best) best = c, at = lag;
    }
    return at;
}

typedef struct spec {
    const char *file, *ref; /* ref: the source PCM, or NULL */
    core_codec  codec;
    int         rate, ch;
    int64_t     frames;     /* expected exactly; -1: do not check */
    double      min_src;    /* SNR against the source */
    double      min_ff;     /* SNR against ffmpeg's decode of the same file; 0: skip */
    double      min_seek;   /* SNR of a seek against the straight decode; 200: identical */
} spec;

static const spec specs[] = {
    { "cbr.mp3", "ref.wav", CODEC_MP3, 44100, 2, 220500, 20, 80, 200 },
    { "vbr.mp3", "ref.wav", CODEC_MP3, 44100, 2, 220500, 15, 80, 200 },
    { "vbr_noinfo.mp3", NULL, CODEC_MP3, 44100, 2, -1, 0, 0, 200 },
    { "cbr_noinfo.mp3", NULL, CODEC_MP3, 44100, 2, -1, 0, 0, 200 },
    { "mono32.mp3", NULL, CODEC_MP3, 44100, 1, -1, 0, 0, 200 }, /* LAME writes no Info frame this small */
    { "mpeg2.mp3", "ref22.wav", CODEC_MP3, 22050, 2, 110250, 15, 80, 200 },
    { "layer2.mp2", NULL, CODEC_MP2, 44100, 2, -1, 0, 60, 100 },
    { "id3.mp3", "ref.wav", CODEC_MP3, 44100, 2, 220500, 20, 80, 200 },
    /* ffmpeg's own Vorbis decoder differs in the right channel of this file (4 dB);
     * Apple's decoder agrees with this one to 138 dB (see decode-lossy.md), so no
     * comparison with ffmpeg here */
    { "v.ogg", "ref.wav", CODEC_VORBIS, 44100, 2, 220500, 10, 0, 200 },
    { "art.ogg", "ref.wav", CODEC_VORBIS, 44100, 2, -1, 10, 0, 200 },
    { "art.opus", "ref48.wav", CODEC_OPUS, 48000, 2, 240000, 12, 0, 25 },
    { "o.opus", "ref48.wav", CODEC_OPUS, 48000, 2, 240000, 12, 40, 25 },
    { "o_voice.opus", NULL, CODEC_OPUS, 48000, 1, 240000, 0, 20, 10 },
    { "ff.m4a", "ref.wav", CODEC_AAC, 44100, 2, 220500, 15, 40, 40 },
    { "ff.aac", NULL, CODEC_AAC, 44100, 2, -1, 0, 40, 40 },
    { "mono.m4a", NULL, CODEC_AAC, 44100, 2, 220500, 0, 0, 40 },
    { "lc.m4a", "ref.wav", CODEC_AAC, 44100, 2, 220500, 15, 40, 40 },
    { "he.m4a", "ref.wav", CODEC_AAC, 44100, 2, 220500, 0, 0, 20 },
    { "hev2.m4a", "ref.wav", CODEC_AAC, 44100, 2, 220500, 0, 0, 10 },
    { "he.aac", NULL, CODEC_AAC, 44100, 2, -1, 0, 0, 20 },
};

static uint32_t rnd_state = 12345;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}

static void test_file(const char *dir, const spec *sp)
{
    size_t n;
    uint8_t *data = slurp(dir, sp->file, &n);
    if (!data) {
        printf("skip %s (not generated)\n", sp->file);
        return;
    }
    mem m = { data, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    int e = open_any(&io, ext_of(sp->file), data, n, &d);
    CHECK(e == CORE_OK, "%s: open %s", sp->file, core_strerror(e));
    if (e) {
        free(data);
        return;
    }
    int ch = d.info.fmt.channels;
    CHECK(d.info.codec == sp->codec, "%s: codec %d", sp->file, d.info.codec);
    CHECK((int)d.info.fmt.rate == sp->rate && ch == sp->ch, "%s: %u Hz %d ch", sp->file, d.info.fmt.rate, ch);

    /* straight decode, then the same again in odd chunks: identical */
    int32_t *a = NULL, *b = NULL;
    int64_t na = drain(&d, &a, 4096, 0);
    CHECK(na > 0, "%s: decoded %lld", sp->file, (long long)na);
    if (na <= 0) goto out;
    if (sp->frames >= 0) {
        CHECK(na == sp->frames, "%s: %lld frames, want %lld", sp->file, (long long)na, (long long)sp->frames);
        CHECK(d.info.frames == sp->frames, "%s: info.frames %lld", sp->file, (long long)d.info.frames);
    }
    CHECK(d.info.frames < 0 || llabs(d.info.frames - na) <= 1152, "%s: info.frames %lld, decoded %lld",
          sp->file, (long long)d.info.frames, (long long)na);
    CHECK(dec_read(&d, a, 16) == 0, "%s: read after the end", sp->file);

    double src = 0, ff = 0;
    int lag = 0;
    char name[256];
    if (sp->ref) {
        size_t rn;
        snprintf(name, sizeof name, "%s.s32", sp->ref);
        int32_t *ref = (int32_t *)slurp(dir, name, &rn);
        if (ref) {
            int64_t nr = (int64_t)(rn / 4) / ch;
            lag = best_lag(a, na, ref, nr, ch, 3000);
            src = snr_db(ref, a, na < nr ? na : nr, ch);
            /* HE versions rebuild the top band, so only the time alignment can be judged */
            CHECK(lag == 0, "%s: shifted by %d frames against the source", sp->file, lag);
            CHECK(src >= sp->min_src, "%s: SNR to source %.1f dB", sp->file, src);
        }
        free(ref);
    }
    if (sp->min_ff > 0) {
        size_t rn;
        snprintf(name, sizeof name, "%s.s32", sp->file);
        int32_t *ref = (int32_t *)slurp(dir, name, &rn);
        if (ref) {
            int64_t nr = (int64_t)(rn / 4) / ch;
            ff = snr_db(ref, a, na < nr ? na : nr, ch);
            CHECK(ff >= sp->min_ff, "%s: SNR to ffmpeg %.1f dB (%lld vs %lld frames, lag %d)", sp->file, ff,
                  (long long)na, (long long)nr, best_lag(a, na, ref, nr, ch, 3000));
        }
        free(ref);
    }

    /* seek */
    double worst = 200;
    int32_t *w = malloc(5000 * (size_t)ch * sizeof *w);
    int64_t at_list[40] = { 0, 1, na - 1, na, na + 100000, na / 2, 1151, 1152, 44100, 0 };
    for (int i = 10; i < 40; i++) at_list[i] = rnd() % na;
    unsigned long before = allocs;
    for (int i = 0; i < 40; i++) {
        int64_t at = at_list[i];
        int se = dec_seek(&d, at);
        CHECK(se == CORE_OK, "%s: seek %lld: %s", sp->file, (long long)at, core_strerror(se));
        int got = 0, r;
        while (got < 5000 && (r = dec_read(&d, w + (size_t)got * ch, 5000 - got)) > 0) got += r;
        int64_t want = at >= na ? 0 : na - at < 5000 ? na - at : 5000;
        CHECK(got == want, "%s: seek %lld gave %d frames, want %lld", sp->file, (long long)at, got, (long long)want);
        if (got > 0 && got == want) {
            double s = snr_db(a + at * ch, w, got, ch);
            if (got >= 1000 && s < worst) worst = s;
        }
    }
    unsigned long during = allocs - before;
    CHECK(worst >= sp->min_seek, "%s: worst seek SNR %.1f dB", sp->file, worst);
    free(w);

    CHECK(dec_seek(&d, 0) == CORE_OK, "%s: seek 0", sp->file);
    int64_t nb = drain(&d, &b, 333, 0);
    CHECK(nb == na, "%s: second pass %lld frames", sp->file, (long long)nb);
    printf("ok? %-15s %6lld frames info %6lld lag %d src %5.1f dB ffmpeg %5.1f dB seek %5.1f dB, allocations in 40 seeks: %lu\n",
           sp->file, (long long)na, (long long)d.info.frames, lag, src, ff, worst, during);
out:
    free(a);
    free(b);
    dec_close(&d);

    /* open, read a little, close: nothing is left behind */
    for (int pass = 0; pass < 2; pass++) {
        mem m0 = { data, (int64_t)n, 0, 0, 0, 0 };
        dec_io io0 = mem_io(&m0, 0);
        long was = live;
        if (!open_any(&io0, ext_of(sp->file), data, n, &d)) {
            int32_t some[2048 * 2];
            (void)dec_read(&d, some, 2048);
            dec_close(&d);
        }
        if (pass) CHECK(live == was, "%s: %ld blocks left after close", sp->file, live - was);
    }

    /* a source that returns little at a time gives the same sound */
    mem m2 = { data, (int64_t)n, 0, 7 + (int)(rnd() % 900), 0, 0 };
    dec_io io2 = mem_io(&m2, 0);
    if (!open_any(&io2, ext_of(sp->file), data, n, &d)) {
        int32_t *c = NULL;
        int64_t nc = drain(&d, &c, 4096, 0);
        CHECK(nc == na, "%s: short reads gave %lld frames", sp->file, (long long)nc);
        free(c);
        dec_close(&d);
    } else {
        CHECK(0, "%s: open with short reads", sp->file);
    }

    /* a stream: no seek, no size */
    mem m3 = { data, (int64_t)n, 0, 1400, 0, 0 };
    dec_io io3 = mem_io(&m3, 1);
    e = open_any(&io3, ext_of(sp->file), data, n, &d);
    if (strstr(sp->file, ".m4a")) {
        CHECK(e != CORE_OK, "%s: MP4 cannot stream", sp->file);
    } else {
        CHECK(e == CORE_OK, "%s: open as a stream: %s", sp->file, core_strerror(e));
    }
    if (!e) {
        int32_t *c = NULL;
        int64_t nc = drain(&d, &c, 4096, 0);
        CHECK(nc > na / 2, "%s: stream gave %lld frames", sp->file, (long long)nc);
        CHECK(dec_seek(&d, 0) == CORE_ERR_UNSUPP, "%s: stream seek", sp->file);
        free(c);
        dec_close(&d);
    }

    /* read errors at every stage must come back as errors or a clean end */
    for (int k = 1; k < 60; k += 3) {
        mem m4 = { data, (int64_t)n, 0, 2000, k, 0 };
        dec_io io4 = mem_io(&m4, 0);
        if (!open_any(&io4, ext_of(sp->file), data, n, &d)) {
            int32_t *c = NULL;
            (void)drain(&d, &c, 4096, 0);
            free(c);
            (void)dec_seek(&d, na / 2);
            dec_close(&d);
        }
    }
    free(data);
}

/* Damaged inputs: truncated, bits flipped, spans overwritten, huge fields. */
static void fuzz_file(const char *dir, const char *name, int rounds)
{
    size_t n;
    uint8_t *data = slurp(dir, name, &n);
    if (!data) return;
    int opened = 0;
    for (int r = 0; r < rounds; r++) {
        size_t len = n;
        int kind = (int)(rnd() % 6);
        if (kind == 0) len = rnd() % (n + 1);
        if (kind == 5) len = 1 + rnd() % 20000;
        uint8_t *x = malloc(len ? len : 1);
        if (!x) exit(2);
        if (kind == 5) { /* the head of the file, then noise */
            for (size_t i = 0; i < len; i++) x[i] = (uint8_t)rnd();
            size_t k = rnd() % 200;
            memcpy(x, data, k < len ? k : len);
        } else {
            memcpy(x, data, len);
        }
        if (kind >= 1 && kind <= 4 && len) {
            int edits = 1 + (int)(rnd() % (kind == 1 ? 3 : 40));
            for (int i = 0; i < edits; i++) {
                /* half of the edits go to the first bytes, where the headers are */
                size_t at = rnd() % (rnd() & 1 ? len : len < 2000 ? len : 2000);
                if (kind <= 2) {
                    x[at] ^= (uint8_t)(1u << (rnd() % 8));
                } else if (kind == 3) {
                    for (size_t j = at; j < len && j < at + 4; j++) x[j] = rnd() & 1 ? 0xff : 0;
                } else {
                    size_t span = rnd() % 600;
                    for (size_t j = at; j < len && j < at + span; j++) x[j] = (uint8_t)rnd();
                }
            }
        }
        mem m = { x, (int64_t)len, 0, 0, 0, 0 };
        dec_io io = mem_io(&m, rnd() % 8 == 0);
        decoder d;
        if (!open_any(&io, ext_of(name), x, len, &d)) {
            opened++;
            int ch = d.info.fmt.channels;
            CHECK(ch >= 1 && ch <= 8 && d.info.fmt.rate > 0, "%s: fuzz format", name);
            int32_t *buf = malloc(4096 * (size_t)ch * sizeof *buf);
            int64_t total = 0;
            for (int i = 0; i < 5000 && total < 2000000; i++) {
                int got = dec_read(&d, buf, 1 + (int)(rnd() % 4096));
                if (got <= 0) break;
                total += got;
                if (rnd() % 64 == 0) (void)dec_seek(&d, rnd() % 400000);
            }
            (void)dec_seek(&d, rnd() % 400000);
            (void)dec_read(&d, buf, 4096);
            free(buf);
            dec_close(&d);
        }
        free(x);
    }
    printf("fuzz %-15s %d inputs, %d opened\n", name, rounds, opened);
    free(data);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void bench_one(const char *path)
{
    size_t n;
    uint8_t *data = slurp("", path, &n);
    if (!data) return;
    mem m = { data, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    double t0 = now();
    if (!open_any(&io, ext_of(path), data, n, &d)) {
        double t1 = now();
        int32_t buf[4096 * 2];
        int64_t total = 0;
        int got;
        while ((got = dec_read(&d, buf, 4096)) > 0) total += got;
        double t2 = now(), sec = (double)total / d.info.fmt.rate;
        const char *base = strrchr(path, '/');
        printf("bench %-14s open %5.1f ms, %.1f s of sound in %.1f ms = %.0f x real time\n",
               base ? base + 1 : path, (t1 - t0) * 1e3, sec, (t2 - t1) * 1e3, sec / (t2 - t1));
        dec_close(&d);
    }
    free(data);
}

/* Writes the decoded samples as raw 32-bit little-endian. */
static int dump(const char *path, const char *to)
{
    size_t n;
    uint8_t *data = slurp("", path, &n);
    if (!data) return 1;
    mem m = { data, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    int e = open_any(&io, ext_of(path), data, n, &d);
    if (e) {
        printf("%s: %s\n", path, core_strerror(e));
        free(data);
        return 1;
    }
    int32_t *out = NULL;
    int64_t got = drain(&d, &out, 4096, 0);
    FILE *f = fopen(to, "wb");
    if (f && got > 0) fwrite(out, sizeof *out, (size_t)got * d.info.fmt.channels, f);
    if (f) fclose(f);
    printf("%s: codec %d, %u Hz, %d ch, %lld frames\n", path, d.info.codec, d.info.fmt.rate,
           d.info.fmt.channels, (long long)got);
    free(out);
    dec_close(&d);
    free(data);
    return 0;
}

/* ---- long files, made here: silent frames with honest headers ---- */
static size_t put_frame(uint8_t *p, int kbps, int pad)   /* MPEG 1 layer III, 44.1 kHz stereo */
{
    static const int rate[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    int i = 1;
    while (i < 15 && rate[i] != kbps) i++;
    size_t n = (size_t)(144000 * kbps / 44100 + pad);
    memset(p, 0, n);
    p[0] = 0xff; p[1] = 0xfb; p[2] = (uint8_t)(i << 4 | pad << 1);
    return n;
}

static int64_t count_rest(decoder *d)
{
    static int32_t b[4096 * 2];
    int64_t all = 0;
    int n;
    while ((n = dec_read(d, b, 4096)) > 0) all += n;
    return n < 0 ? n : all;
}

static void test_long_cbr(void)
{
    const int64_t frames = 100000;                       /* 43 minutes */
    uint8_t *p = malloc((size_t)frames * 418);
    if (!p) { CHECK(0, "no memory"); return; }
    size_t n = 0;
    for (int64_t i = 1; i <= frames; i++) n += put_frame(p + n, 128, (size_t)((double)i * 1152 * 16000 / 44100) - n > 417);
    mem m = { p, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    int64_t from = bytes_read;
    CHECK(open_any(&io, "mp3", p, n, &d) == CORE_OK, "long cbr: open");
    CHECK(bytes_read - from < 1 << 20, "long cbr: open read %lld bytes", (long long)(bytes_read - from));
    CHECK(llabs(d.info.frames - frames * 1152) <= 1152 && d.info.exact_seek, "long cbr: %lld frames", (long long)d.info.frames);
    for (int i = 1; i < 5; i++) {
        int64_t left = 50000 * i + 77 * i;
        from = bytes_read;
        CHECK(dec_seek(&d, d.info.frames - left) == CORE_OK, "long cbr: seek");
        CHECK(bytes_read - from < 1 << 20, "long cbr: a seek read %lld bytes", (long long)(bytes_read - from));
        int64_t got = count_rest(&d);                    /* one frame off at the landing would show here */
        CHECK(got == left, "long cbr: %lld left, want %lld", (long long)got, (long long)left);
        CHECK(dec_seek(&d, 0) == CORE_OK, "long cbr: back");
    }
    dec_close(&d);
    free(p);
}

static void test_long_vbr(void)
{
    const int64_t quiet = 30000, loud = 45000, frames = quiet + loud;
    uint8_t *p = malloc(1044 + (size_t)(quiet * 208 + loud * 1044));
    size_t *at = malloc((size_t)frames * sizeof *at);
    if (!p || !at) { CHECK(0, "no memory"); free(p); free(at); return; }
    size_t n = put_frame(p, 128, 0);
    for (int64_t i = 0; i < frames; i++) { at[i] = n; n += put_frame(p + n, i < quiet ? 64 : 320, 0); }
    uint8_t *x = p + 36;
    memcpy(x, "Xing", 4);
    x[7] = 7;                                            /* frames, bytes, table */
    for (int i = 0; i < 4; i++) { x[8 + i] = (uint8_t)(frames >> (24 - 8 * i)); x[12 + i] = (uint8_t)(n >> (24 - 8 * i)); }
    for (int i = 0; i < 100; i++) x[16 + i] = (uint8_t)((double)at[frames * i / 100] * 256 / (double)n);
    mem m = { p, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    CHECK(open_any(&io, "mp3", p, n, &d) == CORE_OK, "long vbr: open");
    CHECK(llabs(d.info.frames - frames * 1152) <= 1152 && !d.info.exact_seek, "long vbr: %lld frames, exact %d", (long long)d.info.frames, d.info.exact_seek);
    for (int i = 0; i < 3; i++) {
        int64_t left = frames * 1152 / 20 * (i + 1), from = bytes_read;
        CHECK(dec_seek(&d, d.info.frames - left) == CORE_OK, "long vbr: seek");
        CHECK(bytes_read - from < 18 << 20, "long vbr: a seek read %lld bytes", (long long)(bytes_read - from));
        int64_t got = count_rest(&d);                    /* about right, and to the last byte */
        CHECK(llabs(got - left) < frames * 1152 / 100, "long vbr: %lld left, want %lld", (long long)got, (long long)left);
        CHECK(dec_seek(&d, 0) == CORE_OK, "long vbr: back");
    }
    dec_close(&d);
    free(p);
    free(at);
}

/* No Xing header and five seconds of silence in front: that is not a constant bit rate. */
static void test_quiet_start(void)
{
    const int64_t frames = 2000;
    uint8_t *p = malloc((size_t)frames * 627);
    if (!p) { CHECK(0, "no memory"); return; }
    size_t n = 0;
    for (int64_t i = 0; i < frames; i++) n += put_frame(p + n, i < 200 ? 32 : 192, 0);
    mem m = { p, (int64_t)n, 0, 0, 0, 0 };
    dec_io io = mem_io(&m, 0);
    decoder d;
    CHECK(open_any(&io, "mp3", p, n, &d) == CORE_OK, "quiet start: open");
    CHECK(llabs(d.info.frames - frames * 1152) <= 1152, "quiet start: %lld frames, want %lld", (long long)d.info.frames, (long long)(frames * 1152));
    CHECK(dec_seek(&d, 1500 * 1152) == CORE_OK, "quiet start: seek");
    int64_t got = count_rest(&d);
    CHECK(llabs(got - 500 * 1152) <= 1152, "quiet start: %lld left", (long long)got);
    dec_close(&d);
    free(p);
}

/* An Ogg file that turns into 30 MB of something else. A little of it is skipped, all of it is not read. */
static void test_ogg_junk(const char *dir)
{
    size_t n;
    uint8_t *v = slurp(dir, "v.ogg", &n);
    if (!v) { printf("skip ogg junk (no v.ogg)\n"); return; }
    static const size_t junk[2] = { 100000, 30u << 20 };
    size_t cut = n / 2;
    for (int i = 0; i < 2; i++) {
        uint8_t *p = malloc(n + junk[i]);
        if (!p) { CHECK(0, "no memory"); break; }
        memcpy(p, v, cut);
        memset(p + cut, 'O', junk[i]);
        memcpy(p + cut + junk[i], v + cut, n - cut);
        mem m = { p, (int64_t)(n + junk[i]), 0, 0, 0, 0 };
        dec_io io = mem_io(&m, 0);
        decoder d;
        CHECK(open_any(&io, "ogg", p, n + junk[i], &d) == CORE_OK, "ogg junk: open");
        int64_t from = bytes_read, got = count_rest(&d);
        CHECK(bytes_read - from < (int64_t)n + (3 << 20), "ogg junk: read %lld bytes", (long long)(bytes_read - from));
        if (i == 0) CHECK(got > 200000, "ogg junk: %lld frames after a small hole", (long long)got);
        else CHECK(got > 60000, "ogg junk: %lld frames before a big one", (long long)got);
        dec_close(&d);
        free(p);
    }
    free(v);
}

typedef struct job { const char *dir; int fuzz; } job;

static void *run_all(void *arg)
{
    job *j = arg;
    for (size_t i = 0; i < sizeof specs / sizeof *specs; i++) {
        if (j->fuzz) fuzz_file(j->dir, specs[i].file, j->fuzz);
        else test_file(j->dir, &specs[i]);
    }
    if (!j->fuzz) {
        test_long_cbr();
        test_long_vbr();
        test_quiet_start();
        test_ogg_junk(j->dir);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc > 2 && !strcmp(argv[1], "bench")) {
        for (int i = 2; i < argc; i++) bench_one(argv[i]);
        return 0;
    }
    if (argc > 3 && !strcmp(argv[1], "dump")) return dump(argv[2], argv[3]);
    if (argc < 2) return 2;
#ifdef HAVE_HOOKS
    __sanitizer_install_malloc_and_free_hooks(on_malloc, on_free);
#endif
    job j = { argv[1], argc > 3 && !strcmp(argv[2], "fuzz") ? atoi(argv[3]) : 0 };
    if (argc > 4) rnd_state = (uint32_t)atoi(argv[4]) | 1u;
    /* the decode thread has 128 KB of stack (CORE-SPEC 2) */
    size_t stack = 128 * 1024;
#ifdef HAVE_HOOKS
    stack *= 8; /* the sanitizers' frames are far larger */
#endif
    pthread_attr_t at;
    pthread_t th;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, stack);
    if (pthread_create(&th, &at, run_all, &j)) return 2;
    pthread_join(th, NULL);
    printf("%s: %d failure(s)\n", fails ? "FAILED" : "PASSED", fails);
    return fails != 0;
}

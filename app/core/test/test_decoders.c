/* test_decoders.c AUDIO WORK - every decoder against ffmpeg references. Owner: core-testkit. */
#include "tk.h"
#include "hooks.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if HAVE_DEC

#define MAX_FRAMES (1 << 22)
#define MEM_LIMIT  (2 * 1024 * 1024)      /* decoder.h. Counts memory that was written to, see check_mem */

typedef struct pcm { uint8_t *data; long frames; size_t frame_size; } pcm;

static long peak_mem;
static char peak_file[256];

/* Reads to the end with changing request sizes. Returns 0, or the decoder's error. */
static int decode_all(decoder *d, pcm *out, uint32_t seed)
{
    size_t fs = d->info.fmt.channels * (d->info.fmt.sample == SAMPLE_DSD8 ? 1u : 4u);
    long cap = 1 << 16;
    *out = (pcm){ NULL, 0, fs };
    tk_mem_armed = 0;
    out->data = malloc((size_t)cap * fs);
    for (;;) {
        int want = 1 + (int)(tk_rand(&seed) % 5000);
        tk_mem_armed = 0;
        void *chunk = malloc((size_t)want * fs);   /* exact size: ASan sees an overrun */
        tk_mem_armed = 1;
        int n = dec_read(d, chunk, want);
        tk_mem_armed = 0;
        if (n <= 0) { free(chunk); return n; }
        if (n > want) { free(chunk); return -1000; }
        if (out->frames + n > cap) {
            while (out->frames + n > cap) cap *= 2;
            out->data = realloc(out->data, (size_t)cap * fs);
        }
        memcpy(out->data + (size_t)out->frames * fs, chunk, (size_t)n * fs);
        free(chunk);
        out->frames += n;
        if (out->frames > MAX_FRAMES) return -1001;
    }
}

static double sample(const uint8_t *p, size_t i)
{
    int32_t v;
    memcpy(&v, p + 4 * i, 4);
    return v / 2147483648.0;
}

static double rms_diff(const pcm *a, const uint8_t *ref, long ref_frames, int ch, long lag, long from, long n)
{
    double sum = 0;
    long count = 0;
    for (long i = from; i < from + n && i < a->frames; i++) {
        long j = i + lag;
        if (j < 0 || j >= ref_frames) continue;
        for (int c = 0; c < ch; c++) {
            double d = sample(a->data, (size_t)(i * ch + c)) - sample(ref, (size_t)(j * ch + c));
            sum += d * d;
            count++;
        }
    }
    return count ? sqrt(sum / (double)count) : 1e9;
}

static void seek_check(decoder *d, const pcm *all, const char *name, int lossy)
{
    long n = all->frames;
    long at[] = { n / 2, 0, 1, n / 3, 4095, 4096, 4097, n - 100, n - 1, n, n + 1000, 7, 0 };
    int ch = d->info.fmt.channels;
    for (size_t k = 0; k < sizeof at / sizeof at[0]; k++) {
        long p = at[k] < 0 ? 0 : at[k];
        uint8_t *buf = malloc(2000 * all->frame_size);
        tk_mem_armed = 1;
        int r = dec_seek(d, p);
        tk_mem_armed = 0;
        CHECK(r >= 0, "%s: seek %ld: %s", name, p, core_strerror(r));
        long want = p >= n ? 0 : n - p < 2000 ? n - p : 2000, got = 0;
        while (got < 2000) {
            tk_mem_armed = 1;
            int m = dec_read(d, buf + (size_t)got * all->frame_size, (int)(2000 - got));
            tk_mem_armed = 0;
            if (m <= 0) { CHECK(m == 0, "%s: read after seek %ld: %s", name, p, core_strerror(m)); break; }
            got += m;
        }
        if (d->info.exact_seek) {
            CHECK(got == want, "%s: after seek %ld: %ld frames, want %ld", name, p, got, want);
            long cmp = got < want ? got : want;
            if (cmp > 0 && !lossy) {
                CHECK(!memcmp(buf, all->data + (size_t)p * all->frame_size, (size_t)cmp * all->frame_size),
                      "%s: seek %ld is not bit-exact", name, p);
            } else if (cmp > 0 && d->info.fmt.sample == SAMPLE_S32) {
                pcm part = { buf, cmp, all->frame_size };
                double e = rms_diff(&part, all->data + (size_t)p * all->frame_size, cmp, ch, 0, 0, cmp);
                CHECK(e < 0.02, "%s: seek %ld differs from straight decoding, rms %.4f", name, p, e);
            }
        }
        free(buf);
    }
}

static void check_mem(const char *name)
{
    /* A page that nobody writes to costs no RAM (hooks.h). libxaac asks for 9.8 MB and writes to a part of it
     * (docs/design/core/testkit.md). Both numbers are printed, so that this is not hidden. */
    long long used = tk_mem_stats.peak - tk_mem_stats.unwritten;
    if (tk_mem_stats.peak > MEM_LIMIT)
        printf("  %s: %lld bytes asked for, %lld of them written to\n", name, tk_mem_stats.peak, used);
    if (used > peak_mem) {
        peak_mem = (long)used;
        snprintf(peak_file, sizeof peak_file, "%s", name);
    }
    CHECK(used <= MEM_LIMIT, "%s: decoder wrote to %lld bytes, limit %d", name, used, MEM_LIMIT);
    CHECK(tk_mem_stats.live_blocks == 0, "%s: %ld blocks (%lld bytes) left after close", name,
          tk_mem_stats.live_blocks, tk_mem_stats.live);
}

static int open_mem(decoder *d, tk_mem *m, const uint8_t *data, size_t size, const char *ext,
                    uint32_t chunk, int stream)
{
    dec_io io = tk_mem_io(m, data, size);
    m->chunk = chunk;
    if (stream) { io.seek = NULL; io.size = -1; }
    static dec_io keep;   /* the source outlives the decoder */
    keep = io;
    memset(&tk_mem_stats, 0, sizeof tk_mem_stats);
    tk_mem_armed = 1;
    int r = dec_open(d, &keep, ext);
    tk_mem_armed = 0;
    return r;
}

static void one(const char *root, const char *file, const char *cls, const char *refname,
                int *n_ok, int *n_unsupp)
{
    char path[1024], ext[8];
    size_t size, ref_size = 0;
    uint8_t *ref = NULL;
    tk_join(path, sizeof path, root, file);
    uint8_t *data = tk_load(path, &size, 64u << 20);
    CHECK(data != NULL, "%s: cannot load", file);
    if (!data) return;
    if (strcmp(refname, "-")) {
        tk_join(path, sizeof path, root, refname);
        ref = tk_load(path, &ref_size, 64u << 20);
        CHECK(ref != NULL, "%s: no reference", file);
    }
    tk_ext(file, ext);

    decoder d;
    tk_mem m;
    /* one uncounted pass first: a library's one-time setup is not a leak */
    if (open_mem(&d, &m, data, size, ext, 0, 0) >= 0) {
        if (d.info.fmt.channels >= 1 && d.info.fmt.channels <= 8) {
            pcm warm;
            (void)decode_all(&d, &warm, 5);
            (void)dec_seek(&d, 0);
            free(warm.data);
        }
        dec_close(&d);
    }
    int r = open_mem(&d, &m, data, size, ext, 0, 0);
    pcm all = { NULL, 0, 0 };

    if (!strcmp(cls, "bad")) {
        if (r >= 0) {
            CHECK(d.info.fmt.channels >= 1 && d.info.fmt.channels <= 8 && d.info.fmt.rate > 0,
                  "%s: opened with ch=%u rate=%u", file, d.info.fmt.channels, d.info.fmt.rate);
            if (d.info.fmt.channels >= 1 && d.info.fmt.channels <= 8) {
                r = decode_all(&d, &all, 3);
                CHECK(r != -1000, "%s: read returned more than asked", file);
                CHECK(r != -1001, "%s: endless output", file);
                tk_mem_armed = 1;
                (void)dec_seek(&d, all.frames / 2);
                (void)dec_seek(&d, INT64_MAX);
                (void)dec_seek(&d, 0);
                tk_mem_armed = 0;
            }
            tk_mem_armed = 1;
            dec_close(&d);
            tk_mem_armed = 0;
        } else {
            CHECK(d.ops == NULL && d.state == NULL, "%s: decoder not zeroed after a failed open", file);
        }
        check_mem(file);
        (*n_ok)++;
        goto out;
    }

    if (r < 0) {
        if (!strcmp(cls, "opt") && r == CORE_ERR_UNSUPP) { printf("   unsupported (allowed): %s\n", file); (*n_unsupp)++; }
        else CHECK(0, "%s: open: %s", file, core_strerror(r));
        check_mem(file);
        goto out;
    }

    int ch = d.info.fmt.channels;
    int dsd = !strcmp(cls, "dsd");
    CHECK(d.info.fmt.sample == (dsd ? SAMPLE_DSD8 : SAMPLE_S32), "%s: sample type", file);
    r = decode_all(&d, &all, 1);
    CHECK(r == 0, "%s: decode: %s (%d)", file, core_strerror(r), r);
    CHECK(d.info.frames < 0 || d.info.frames == all.frames || !strcmp(cls, "opt"),
          "%s: info says %lld frames, decoded %ld", file, (long long)d.info.frames, all.frames);

    if (!strcmp(cls, "exact") || !strcmp(cls, "float")) {
        long ref_frames = (long)(ref_size / (4u * (unsigned)ch));
        CHECK(all.frames == ref_frames, "%s: %ld frames, ffmpeg has %ld", file, all.frames, ref_frames);
        long n = (all.frames < ref_frames ? all.frames : ref_frames) * ch;
        long long worst = 0, first = -1;
        for (long i = 0; i < n; i++) {
            int32_t a, b;
            memcpy(&a, all.data + 4 * i, 4);
            memcpy(&b, ref + 4 * i, 4);
            long long diff = llabs((long long)a - b);
            if (diff > worst) worst = diff;
            if (diff && first < 0) first = i;
        }
        long long allow = !strcmp(cls, "float") ? 256 : 0;  /* one 24-bit step */
        CHECK(worst <= allow, "%s: differs from ffmpeg by up to %lld, first at sample %lld", file, worst, first);
    } else if (dsd) {
        CHECK(d.info.fmt.rate == 2822400 && ch == 2, "%s: rate %u ch %d", file, d.info.fmt.rate, ch);
        size_t n = (size_t)all.frames * (unsigned)ch;
        CHECK(n == ref_size, "%s: %zu bytes, want %zu", file, n, ref_size);
        CHECK(!memcmp(all.data, ref, n < ref_size ? n : ref_size), "%s: DSD bytes differ", file);
    } else if (ref) {   /* lossy */
        long ref_frames = (long)(ref_size / (4u * (unsigned)ch));
        long best = 0, mid = all.frames / 4, span = 4000;
        double e = rms_diff(&all, ref, ref_frames, ch, 0, mid, span);
        if (e > 0.005)
            for (long lag = -3000; lag <= 3000; lag++) {
                double x = rms_diff(&all, ref, ref_frames, ch, lag, mid, span);
                if (x < e) { e = x; best = lag; }
            }
        double whole = rms_diff(&all, ref, ref_frames, ch, best, 0, all.frames);
        printf("   %-18s %ld frames (ffmpeg %ld), offset %ld, rms difference %.5f, exact_seek %d\n",
               file, all.frames, ref_frames, best, whole, d.info.exact_seek);
        if (strcmp(cls, "opt")) {
            CHECK(whole < 0.02, "%s: sound differs from ffmpeg, rms %.4f", file, whole);
            if (!strstr(file, ".mp2")) {   /* these carry their delay and padding */
                CHECK(best == 0, "%s: starts %ld frames off", file, best);
                CHECK(all.frames == ref_frames, "%s: length %ld, ffmpeg %ld (gapless)", file, all.frames, ref_frames);
            }
        }
    }

    seek_check(&d, &all, file, strcmp(cls, "exact") && strcmp(cls, "float") && !dsd);
    tk_mem_armed = 1;
    dec_close(&d);
    tk_mem_armed = 0;
    check_mem(file);

    /* read() and seek() must not allocate: count again from after open */
    if (open_mem(&d, &m, data, size, ext, 0, 0) >= 0) {
        long before = tk_mem_stats.allocs;
        pcm again;
        r = decode_all(&d, &again, 9);
        CHECK(tk_mem_stats.allocs == before, "%s: read() allocated %ld times", file, tk_mem_stats.allocs - before);
        before = tk_mem_stats.allocs;
        tk_mem_armed = 1;
        (void)dec_seek(&d, again.frames / 2);
        tk_mem_armed = 0;
        CHECK(tk_mem_stats.allocs == before, "%s: seek() allocated", file);
        tk_mem_armed = 1;
        dec_close(&d);
        tk_mem_armed = 0;
        free(again.data);
    }

    /* a source that returns a few bytes at a time gives the same sound */
    if (open_mem(&d, &m, data, size, ext, 13, 0) >= 0) {
        pcm s;
        r = decode_all(&d, &s, 2);
        CHECK(r == 0 && s.frames == all.frames && !memcmp(s.data, all.data, (size_t)s.frames * s.frame_size),
              "%s: short reads change the result (%ld of %ld frames, %s)", file, s.frames, all.frames, core_strerror(r));
        dec_close(&d);
        free(s.data);
    } else {
        CHECK(0, "%s: does not open with short reads", file);
    }

    /* no seeking, size unknown: optional, but it must be safe */
    if (open_mem(&d, &m, data, size, ext, 0, 1) >= 0) {
        pcm s;
        (void)decode_all(&d, &s, 4);
        dec_close(&d);
        free(s.data);
    }
    (*n_ok)++;
out:
    free(all.data);
    free(ref);
    free(data);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s AUDIO WORK\n", argv[0]); return 2; }
    char path[1024], line[1024];
    tk_join(path, sizeof path, argv[1], "manifest.tsv");
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return 2; }
    tk_mem_install(1);
    int n_ok = 0, n_unsupp = 0, rows = 0;
    while (fgets(line, sizeof line, f)) {
        char *file = strtok(line, "\t\n"), *cls = strtok(NULL, "\t\n"), *ref = strtok(NULL, "\t\n");
        if (!file || !cls || !ref) continue;
        rows++;
        int before = tk_fails;
        if (getenv("TK_TRACE")) fprintf(stderr, "file %s\n", file);
        one(argv[1], file, cls, ref, &n_ok, &n_unsupp);
        if (getenv("TK_TRACE") && tk_fails != before) fprintf(stderr, "  ^ failed\n");
    }
    fclose(f);
    printf("test_decoders: %d files, %d handled, %d optional unsupported, %d checks, %d failed\n",
           rows, n_ok, n_unsupp, tk_checks, tk_fails);
    printf("test_decoders: most memory by one decoder %ld bytes (%s), limit %d (host, 64-bit)\n",
           peak_mem, peak_file, MEM_LIMIT);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_decoders: SKIP, dec_open is not there yet\n");
    return 1;
}
#endif

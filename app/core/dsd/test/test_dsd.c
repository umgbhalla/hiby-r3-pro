/* test_dsd.c - host tests for core/dsd. Run test/run.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dsd.h"
#include "dsd_mod.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) exit(2); return p; }
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

/* ---- memory source ---- */
typedef struct mem { const uint8_t *p; size_t n, at; int chop; int fail_after; } mem;

static int64_t mem_read(void *ctx, void *dst, size_t n)
{
    mem *m = ctx;
    if (m->fail_after == 0) return -1;
    if (m->fail_after > 0) m->fail_after--;
    size_t left = m->at < m->n ? m->n - m->at : 0;
    if (n > left) n = left;
    if (m->chop && n) { size_t c = 1 + rnd() % (unsigned)m->chop; if (n > c) n = c; }
    if (n) memcpy(dst, m->p + m->at, n);
    m->at += n;
    return (int64_t)n;
}
static int mem_seek(void *ctx, int64_t pos)
{
    if (pos < 0) return -1;
    ((mem *)ctx)->at = (size_t)pos;
    return 0;
}
static dec_io mem_io(mem *m, const uint8_t *p, size_t n)
{
    *m = (mem){ p, n, 0, 0, -1 };
    return (dec_io){ m, mem_read, mem_seek, (int64_t)n };
}

/* ---- file builders ---- */
typedef struct buf { uint8_t *p; size_t n, cap; } buf;
static void put(buf *b, const void *p, size_t n)
{
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2;
        b->p = realloc(b->p, b->cap);
        if (!b->p) exit(2);
    }
    if (p) memcpy(b->p + b->n, p, n); else memset(b->p + b->n, 0, n);
    b->n += n;
}
static void le(buf *b, uint64_t v, int n) { for (int i = 0; i < n; i++) { uint8_t c = (uint8_t)(v >> 8 * i); put(b, &c, 1); } }
static void be(buf *b, uint64_t v, int n) { for (int i = n - 1; i >= 0; i--) { uint8_t c = (uint8_t)(v >> 8 * i); put(b, &c, 1); } }
static uint8_t rev(uint8_t v) { uint8_t r = 0; for (int i = 0; i < 8; i++) r |= (uint8_t)(((v >> i) & 1) << (7 - i)); return r; }

/* data is interleaved, oldest bit on top; samples counts bits per channel */
static buf make_dsf(const uint8_t *data, int frames, uint64_t samples, uint32_t rate, int bits)
{
    buf b = { 0 };
    int groups = (frames + 4095) / 4096;
    uint64_t dsize = (uint64_t)groups * 8192;
    put(&b, "DSD ", 4); le(&b, 28, 8); le(&b, 28 + 52 + 12 + dsize, 8); le(&b, 0, 8);
    put(&b, "fmt ", 4); le(&b, 52, 8); le(&b, 1, 4); le(&b, 0, 4); le(&b, 2, 4); le(&b, 2, 4);
    le(&b, rate, 4); le(&b, (uint64_t)bits, 4); le(&b, samples, 8); le(&b, 4096, 4); le(&b, 0, 4);
    put(&b, "data", 4); le(&b, 12 + dsize, 8);
    for (int g = 0; g < groups; g++)
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < 4096; i++) {
                int f = g * 4096 + i;
                uint8_t v = f < frames ? data[2 * f + c] : 0;
                if (bits == 1) v = rev(v);
                put(&b, &v, 1);
            }
    return b;
}

static void chunk(buf *b, const char *id, uint64_t size) { put(b, id, 4); be(b, size, 8); }

static buf make_dff(const uint8_t *data, int frames, uint32_t rate, const char *cmpr, int channels)
{
    buf prop = { 0 }, b = { 0 };
    put(&prop, "SND ", 4);
    chunk(&prop, "FS  ", 4); be(&prop, rate, 4);
    chunk(&prop, "CHNL", 2 + 4 * 2); be(&prop, (uint64_t)channels, 2); put(&prop, "SLFTSRGT", 8);
    chunk(&prop, "CMPR", 5); put(&prop, cmpr, 4); put(&prop, "\0\0", 2); /* odd size, then pad */
    chunk(&b, "FRM8", 0); put(&b, "DSD ", 4);
    chunk(&b, "FVER", 4); be(&b, 0x01050000, 4);
    chunk(&b, "PROP", prop.n); put(&b, prop.p, prop.n);
    chunk(&b, "DSD ", (uint64_t)frames * 2); put(&b, data, (size_t)frames * 2);
    chunk(&b, "DIIN", 3); put(&b, "abc\0", 4);
    uint64_t form = b.n - 12;
    for (int i = 0; i < 8; i++) b.p[4 + i] = (uint8_t)(form >> (56 - 8 * i));
    free(prop.p);
    return b;
}

static const dec_ops *find(const uint8_t *p, size_t n, const char *ext)
{
    const dec_ops *best = NULL;
    int score = 0;
    for (int i = 0; dec_dsd[i]; i++) {
        int s = dec_dsd[i]->probe(p, n < 4096 ? n : 4096, ext);
        if (s > score) { score = s; best = dec_dsd[i]; }
    }
    return best;
}

/* Reads to the end in pieces of step frames. */
static int drain(const dec_ops *o, void *s, uint8_t *out, int cap, int step)
{
    int total = 0;
    for (;;) {
        int want = cap - total < step ? cap - total : step;
        int r = o->read(s, out + 2 * (size_t)total, want);
        if (r <= 0) return r < 0 ? r : total;
        CHECK(r <= want);
        total += r;
        if (total == cap) return total;
    }
}

static void test_reader(const char *ext, buf file, const uint8_t *want, int frames)
{
    const dec_ops *o = find(file.p, file.n, "");
    CHECK(o && !strcmp(o->name, ext));
    if (!o) return;
    uint8_t *got = xmalloc((size_t)frames * 2 + 64);
    for (int chop = 0; chop <= 700; chop += 700) {
        mem m;
        dec_io io = mem_io(&m, file.p, file.n);
        m.chop = chop;
        void *s;
        dec_info in;
        CHECK(o->open(&io, &s, &in) == CORE_OK);
        CHECK(in.codec == CODEC_DSD && in.fmt.sample == SAMPLE_DSD8 && in.fmt.channels == 2);
        CHECK(in.frames == frames && in.exact_seek == 1 && in.bitrate == in.fmt.rate * 2);
        CHECK(drain(o, s, got, frames + 32, 999) == frames);
        CHECK(!memcmp(got, want, (size_t)frames * 2));
        for (int i = 0; i < 60; i++) { /* seek lands on the exact frame */
            int at = (int)(rnd() % (unsigned)frames), n = 1 + (int)(rnd() % 9000);
            CHECK(o->seek(s, at) == CORE_OK);
            int r = o->read(s, got, n < frames ? n : frames);
            CHECK(r == (n < frames - at ? n : frames - at) && !memcmp(got, want + 2 * at, (size_t)r * 2));
        }
        CHECK(o->seek(s, frames + 100) == CORE_OK && o->read(s, got, 16) == 0);
        CHECK(o->seek(s, -1) == CORE_ERR_ARG);
        o->close(s);
    }
    /* a stream: no seek, unknown size */
    mem m;
    dec_io io = mem_io(&m, file.p, file.n);
    io.seek = NULL;
    io.size = -1;
    m.chop = 300;
    void *s;
    dec_info in;
    CHECK(o->open(&io, &s, &in) == CORE_OK && in.exact_seek == 0);
    CHECK(drain(o, s, got, frames + 32, 4096) == frames && !memcmp(got, want, (size_t)frames * 2));
    CHECK(o->seek(s, 0) == CORE_ERR_UNSUPP);
    o->close(s);
    /* truncated at every kind of place: an error at open, or a prefix of the data */
    for (int i = 0; i < 400; i++) {
        size_t len = i < 200 ? (size_t)i : rnd() % (unsigned)file.n;
        uint8_t *cut = xmalloc(len); /* exact size, so ASan sees an overrun */
        if (len) memcpy(cut, file.p, len);
        io = mem_io(&m, cut, len);
        if (o->open(&io, &s, &in) == CORE_OK) {
            int r = drain(o, s, got, frames + 32, 5000);
            CHECK(r >= 0 && r <= frames && !memcmp(got, want, (size_t)r * 2));
            o->close(s);
        }
        /* the same cut, when the source does not know its size */
        io = mem_io(&m, cut, len);
        io.size = -1;
        if (o->open(&io, &s, &in) == CORE_OK) {
            int r = drain(o, s, got, frames + 32, 5000);
            CHECK(r >= 0 && r <= frames && !memcmp(got, want, (size_t)r * 2));
            o->close(s);
        }
        free(cut);
    }
    /* read errors at every call */
    for (int i = 0; i < 40; i++) {
        io = mem_io(&m, file.p, file.n);
        m.fail_after = i;
        int e = o->open(&io, &s, &in);
        CHECK(e == CORE_OK || e == CORE_ERR_IO);
        if (e == CORE_OK) {
            int r = drain(o, s, got, frames + 32, 1000);
            CHECK(r == CORE_ERR_IO || (r >= 0 && r <= frames));
            o->close(s);
        }
    }
    free(got);
}

/* mutated headers and random bytes: nothing may crash, hang or read past the end */
static void test_fuzz(buf file, int rounds)
{
    uint8_t *copy = xmalloc(file.n), out[2 * 512];
    size_t header = file.n < 160 ? file.n : 160;
    int opened = 0;
    for (int i = 0; i < rounds; i++) {
        memcpy(copy, file.p, file.n);
        int edits = 1 + (int)(rnd() % 6);
        for (int k = 0; k < edits; k++) {
            size_t at = rnd() % (unsigned)header;
            switch (rnd() % 4) {
            case 0: copy[at] ^= (uint8_t)(1u << (rnd() % 8)); break;
            case 1: copy[at] = (uint8_t)rnd(); break;
            case 2: for (size_t j = at; j < at + 8 && j < header; j++) copy[j] = 0xFF; break;
            default: for (size_t j = at; j < at + 8 && j < header; j++) copy[j] = 0; break;
            }
        }
        if (i % 7 == 0) for (size_t j = 12; j < header; j++) copy[j] = (uint8_t)rnd();
        for (int d = 0; dec_dsd[d]; d++) {
            mem m;
            dec_io io = mem_io(&m, copy, file.n);
            if (rnd() & 1) io.size = -1;
            if (!(rnd() % 5)) io.seek = NULL;
            void *s = (void *)1;
            dec_info in;
            (void)dec_dsd[d]->probe(copy, header, "dsf");
            if (dec_dsd[d]->open(&io, &s, &in) == CORE_OK) {
                opened++;
                CHECK(in.frames > 0);
                for (int k = 0; k < 8; k++) {
                    if (k & 1) (void)dec_dsd[d]->seek(s, (int64_t)(rnd() % 100000));
                    int r = dec_dsd[d]->read(s, out, 512);
                    CHECK(r <= 512);
                }
                dec_dsd[d]->close(s);
            } else {
                CHECK(s == NULL);
            }
        }
    }
    printf("  fuzz: %d rounds, %d opened\n", rounds, opened);
    free(copy);
}

static void test_readers(void)
{
    printf("readers\n");
    static const int sizes[] = { 1, 4095, 4096, 4097, 20000 };
    for (int k = 0; k < 5; k++) {
        int frames = sizes[k];
        uint8_t *d = xmalloc((size_t)frames * 2);
        for (int i = 0; i < frames * 2; i++) d[i] = (uint8_t)rnd();
        for (int bits = 1; bits <= 8; bits += 7) {
            buf f = make_dsf(d, frames, (uint64_t)frames * 8, 2822400u << (k % 3), bits);
            test_reader("dsf", f, d, frames);
            if (k == 4 && bits == 1) test_fuzz(f, 20000);
            free(f.p);
        }
        buf f = make_dff(d, frames, 2822400u << (k % 3), "DSD ", 2);
        test_reader("dff", f, d, frames);
        if (k == 4) test_fuzz(f, 20000);
        free(f.p);
        free(d);
    }
    /* a sample count that ends inside a byte: the rest is DSD silence */
    uint8_t d[200], got[200];
    memset(d, 0xFF, sizeof d);
    for (int bits = 1; bits <= 8; bits += 7) {
        buf f = make_dsf(d, 100, 99 * 8 + 3, 2822400, bits);
        mem m;
        dec_io io = mem_io(&m, f.p, f.n);
        void *s;
        dec_info in;
        CHECK(dec_dsd[0]->open(&io, &s, &in) == CORE_OK && in.frames == 100);
        CHECK(dec_dsd[0]->read(s, got, 100) == 100);
        CHECK(got[196] == 0xFF && got[198] == 0xE9 && got[199] == 0xE9);
        dec_dsd[0]->close(s);
        free(f.p);
    }
    /* refusals */
    struct { buf f; int want; } no[] = {
        { make_dff(d, 100, 2822400, "DST ", 2), CORE_ERR_UNSUPP },
        { make_dff(d, 100, 2822400, "DSD ", 6), CORE_ERR_UNSUPP },
        { make_dff(d, 100, 3072000, "DSD ", 2), CORE_ERR_UNSUPP },
        { make_dff(d, 0, 2822400, "DSD ", 2), CORE_ERR_CORRUPT },
        { make_dsf(d, 100, 800, 22579200, 1), CORE_ERR_UNSUPP },
        { make_dsf(d, 100, 0, 2822400, 1), CORE_ERR_CORRUPT },
    };
    for (int i = 0; i < 6; i++) {
        mem m;
        dec_io io = mem_io(&m, no[i].f.p, no[i].f.n);
        void *s;
        dec_info in;
        const dec_ops *o = find(no[i].f.p, no[i].f.n, "");
        CHECK(o && o->open(&io, &s, &in) == no[i].want);
        free(no[i].f.p);
    }
    CHECK(find((const uint8_t *)"RIFFxxxxWAVE", 12, "wav") == NULL);
    CHECK(dec_dsd[0]->probe((const uint8_t *)"x", 1, "dsf") <= 20);
    dec_dsd[0]->close(NULL);
    char album[CORE_TEXT];
    mem m;
    dec_io io = mem_io(&m, d, sizeof d);
    CHECK(dsd_iso_tracks(&io, NULL, 0, album) == CORE_ERR_UNSUPP && !album[0]);
}

static void test_pack(void)
{
    printf("packing\n");
    const uint8_t in[8] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 };
    int32_t dop[4];
    unsigned ph = 0;
    CHECK(dsd_pack_dop(in, 2, dop, &ph) == 1 && ph == 1);
    CHECK((uint32_t)dop[0] == 0x05113300u && (uint32_t)dop[1] == 0x05224400u);
    CHECK(dsd_pack_dop(in + 4, 2, dop + 2, &ph) == 1 && ph == 0);
    CHECK((uint32_t)dop[2] == 0xFA557700u && (uint32_t)dop[3] == 0xFA668800u);
    CHECK(dsd_pack_dop(in, 3, dop, &ph) == CORE_ERR_ARG);
    CHECK(dsd_pack_dop(in, 0, dop, &ph) == 0);

    uint8_t out[8];
    dsd_native_layout l = { 2, 0, 0 };
    const uint8_t w2[8] = { 0x11, 0x33, 0x22, 0x44, 0x55, 0x77, 0x66, 0x88 };
    CHECK(dsd_pack_native(&l, in, 4, out) == 8 && !memcmp(out, w2, 8));
    l.byte_swap = 1;
    const uint8_t s2[8] = { 0x33, 0x11, 0x44, 0x22, 0x77, 0x55, 0x88, 0x66 };
    CHECK(dsd_pack_native(&l, in, 4, out) == 8 && !memcmp(out, s2, 8));
    l = (dsd_native_layout){ 4, 0, 1 };
    CHECK(dsd_pack_native(&l, in, 4, out) == 8);
    for (int i = 0; i < 4; i++) CHECK(out[i] == rev(in[2 * i]) && out[4 + i] == rev(in[2 * i + 1]));
    CHECK(dsd_pack_native(&l, in, 2, out) == CORE_ERR_ARG);
    l.word_bytes = 3;
    CHECK(dsd_pack_native(&l, in, 4, out) == CORE_ERR_ARG);
}

/* ---- converter ---- */

/* Least squares fit of a sine of known frequency. Returns amplitude of full scale and the
 * phase against sin(2 pi f (n - delay) / fs); leaves the residual in x. */
static void fit(double *x, int first, int n, double f, double fs, int delay, double *amp, double *phase)
{
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, mean = 0;
    for (int i = 0; i < n; i++) mean += x[i];
    mean /= n;
    for (int i = 0; i < n; i++) {
        double w = 2 * DSD_PI * f * (first + i - delay) / fs, s = sin(w), c = cos(w), v = x[i] - mean;
        ss += s * s; cc += c * c; sc += s * c; xs += v * s; xc += v * c;
    }
    double det = ss * cc - sc * sc, a = (xs * cc - xc * sc) / det, b = (xc * ss - xs * sc) / det;
    for (int i = 0; i < n; i++) {
        double w = 2 * DSD_PI * f * (first + i - delay) / fs;
        x[i] -= mean + a * sin(w) + b * cos(w);
    }
    *amp = sqrt(a * a + b * b);
    *phase = atan2(b, a);
}

/* RMS of what is left below 20 kHz, by a Hann-windowed DFT. */
static double inband_rms(const double *x, int n, double fs)
{
    double sum = 0;
    for (int k = 1; k <= (int)(20000.0 * n / fs); k++) {
        double c = cos(2 * DSD_PI * k / n), s = sin(2 * DSD_PI * k / n);
        double pr = 1, pi = 0, re = 0, im = 0;
        for (int i = 0; i < n; i++) {
            double w = 0.5 - 0.5 * cos(2 * DSD_PI * i / n);
            re += w * x[i] * pr;
            im += w * x[i] * pi;
            double t = pr * c - pi * s;
            pi = pr * s + pi * c;
            pr = t;
        }
        sum += 2 * (re * re + im * im);
    }
    return sqrt(sum / (0.375 * n) / n); /* 0.375: power of the Hann window */
}

static int32_t *convert(uint32_t dsd, uint32_t pcm, const uint8_t *in, int frames, int *n, int *delay)
{
    dsd2pcm *c = dsd2pcm_new(dsd, pcm);
    CHECK(c != NULL);
    if (!c) exit(2);
    *n = frames / (int)(dsd / 8 / pcm);
    int32_t *out = xmalloc((size_t)*n * 2 * sizeof *out);
    CHECK(dsd2pcm_run(c, in, frames, out, *n) == *n);
    *delay = dsd2pcm_delay(c);
    dsd2pcm_free(c);
    return out;
}

static void test_quality(void)
{
    static const uint32_t dsd[] = { 2822400, 5644800, 11289600 }, pcm[] = { 44100, 88200, 176400 };
    static const double freq[] = { 1000, 10000, 19000 };
    printf("converter quality: -6 dBFS sine in, 5th order modulator\n");
    printf("  %-9s %-7s %-6s %10s %10s %14s %8s\n", "DSD", "PCM", "Hz", "gain dB", "phase rad", "THD+N 20k dB", "delay");
    for (int r = 0; r < 3; r++) {
        for (int q = 0; q < 3; q++) {
            int frames = (int)(dsd[r] / 8 / 10 * 3) / 16 * 16; /* 0.3 s */
            uint8_t *in = xmalloc((size_t)frames * 2);
            dsd_mod_sine(in, 2, frames, dsd[r], freq[q], 0.5);
            dsd_mod_sine(in + 1, 2, frames, dsd[r], 3000, 0.25); /* the other channel differs */
            for (int p = 0; p < 3; p++) {
                int n, delay;
                int32_t *out = convert(dsd[r], pcm[p], in, frames, &n, &delay);
                for (int ch = 0; ch < 2; ch++) {
                    double f = ch ? 3000 : freq[q], a = ch ? 0.25 : 0.5;
                    int first = n / 6, len = n - first;
                    double *x = xmalloc((size_t)len * sizeof *x), amp, ph;
                    for (int i = 0; i < len; i++) x[i] = out[2 * (first + i) + ch] / 2147483648.0;
                    fit(x, first, len, f, pcm[p], delay, &amp, &ph);
                    double gain = 20 * log10(amp / a), thdn = 20 * log10(inband_rms(x, len, pcm[p]) / (amp / sqrt(2)) + 1e-12);
                    if (!ch) printf("  %-9u %-7u %-6.0f %10.4f %10.5f %14.1f %8d\n", dsd[r], pcm[p], f, gain, ph, thdn, delay);
                    CHECK(fabs(gain) < 0.01);
                    CHECK(fabs(ph) < 0.002);
                    CHECK(thdn < -95);
                    free(x);
                }
                free(out);
            }
            free(in);
        }
    }

    printf("converter alias rejection: a tone above Nyquist at -10 dBFS in\n");
    for (int r = 0; r < 3; r++) {
        int frames = (int)(dsd[r] / 8 / 10) / 16 * 16;
        uint8_t *in = xmalloc((size_t)frames * 2);
        static const struct { uint32_t pcm; double f, alias; } t[] = {
            { 44100, 30000, 14100 }, { 88200, 70000, 18200 }, { 88200, 340000, 12800 }, { 176400, 165000, 11400 },
        };
        for (int k = 0; k < 4; k++) {
            dsd_mod_sine(in, 2, frames, dsd[r], t[k].f, 0.316);
            dsd_mod_sine(in + 1, 2, frames, dsd[r], t[k].f, 0.316);
            int n, delay;
            int32_t *out = convert(dsd[r], t[k].pcm, in, frames, &n, &delay);
            int first = n / 5, len = n - first;
            double *x = xmalloc((size_t)len * sizeof *x), amp, ph;
            for (int i = 0; i < len; i++) x[i] = out[2 * (first + i)] / 2147483648.0;
            fit(x, first, len, t[k].alias, t[k].pcm, delay, &amp, &ph);
            double db = 20 * log10(amp / 0.316 + 1e-12);
            printf("  DSD %-9u to %-7u %6.0f Hz -> %5.0f Hz: %7.1f dB\n", dsd[r], t[k].pcm, t[k].f, t[k].alias, db);
            CHECK(db < -100);
            free(x);
            free(out);
        }
        free(in);
    }
}

static void test_converter_api(void)
{
    printf("converter edges\n");
    CHECK(!dsd2pcm_new(3072000, 88200) && !dsd2pcm_new(2822400, 96000) && !dsd2pcm_new(0, 0));
    dsd2pcm_free(NULL);
    static const uint32_t dsd[] = { 2822400, 5644800, 11289600 }, pcm[] = { 44100, 88200, 176400 };
    for (int r = 0; r < 3; r++) for (int p = 0; p < 3; p++) {
        int step = (int)(dsd[r] / 8 / pcm[p]), n = 3000, frames = n * step;
        uint8_t *in = xmalloc((size_t)frames * 2);
        int32_t *a = xmalloc((size_t)n * 8), *b = xmalloc((size_t)n * 8);
        for (int i = 0; i < frames * 2; i++) in[i] = (uint8_t)rnd();
        dsd2pcm *c = dsd2pcm_new(dsd[r], pcm[p]);
        CHECK(dsd2pcm_run(c, in, frames, a, n) == n);
        dsd2pcm_reset(c); /* then the same in random pieces */
        for (int done = 0; done < n;) {
            int k = (int)(rnd() % 700);
            if (k > n - done) k = n - done;
            CHECK(dsd2pcm_run(c, in + 2 * (size_t)done * step, k * step, b + 2 * done, k) == k);
            done += k;
        }
        CHECK(!memcmp(a, b, (size_t)n * 8));
        if (step > 1) CHECK(dsd2pcm_run(c, in, step + 1, a, n) == CORE_ERR_ARG);
        CHECK(dsd2pcm_run(c, in, 2 * step, a, 1) == CORE_ERR_ARG);
        CHECK(dsd2pcm_run(c, in, -step, a, n) == CORE_ERR_ARG);

        /* DSD silence stays silent from the first sample */
        memset(in, DSD_IDLE, (size_t)frames * 2);
        dsd2pcm_reset(c);
        CHECK(dsd2pcm_run(c, in, frames, a, n) == n);
        int32_t peak = 0;
        for (int i = 0; i < 2 * n; i++) { int32_t v = a[i] < 0 ? -a[i] : a[i]; if (v > peak) peak = v; }
        CHECK(peak < 2147); /* -120 dBFS */

        /* 100 percent modulation saturates and does not wrap */
        for (int sign = 0; sign < 2; sign++) {
            memset(in, sign ? 0x00 : 0xFF, (size_t)frames * 2);
            CHECK(dsd2pcm_run(c, in, frames, a, n) == n);
            for (int i = n; i < 2 * n; i++) CHECK(sign ? a[i] < -2147000000 : a[i] > 2147000000);
        }
        dsd2pcm_free(c);
        free(in); free(a); free(b);
    }
}

int main(void)
{
    test_readers();
    test_pack();
    test_converter_api();
    test_quality();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

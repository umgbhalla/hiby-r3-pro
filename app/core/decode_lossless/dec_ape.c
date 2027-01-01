/* dec_ape.c - Monkey's Audio, file versions 3950 to 3990 (MAC 3.95 and later).
 * The range coder, filters and predictor follow the Monkey's Audio SDK 13.74
 * (3-clause BSD, Copyright 2000-2027 Matthew T. Ashland, third_party/monkeys_audio/),
 * rewritten in C: one thread, no allocation after open, wrapping arithmetic, checked input.
 *
 * A frame is 73728 to 1179648 blocks and has one CRC at its end, so audio leaves before it is
 * checked. A damaged frame ends in silence at the first thing that cannot be right. */
#include "dec_util.h"
#include <stdlib.h>

#define APE_IN 16384
#define APE_WINDOW 512   /* NN filter */
#define APE_PWINDOW 256  /* predictor */
#define APE_BOTTOM (1u << 23)
#define APE_MAX_BPF (73728u * 16)

enum { FLAG_8 = 1, FLAG_PEAK = 4, FLAG_24 = 8, FLAG_SEEKCOUNT = 16, FLAG_WAVHDR = 32,
       FLAG_SIGNED8 = 1 << 11, FLAG_FLOAT = 1 << 12 };

typedef struct nn {
    uint32_t order, shift, at;
    int32_t  avg;
    int16_t *m, *in, *delta; /* in, delta: order + APE_WINDOW */
} nn;

typedef struct pred {
    int32_t  a[8 + APE_PWINDOW], b[8 + APE_PWINDOW], aa[8 + APE_PWINDOW], ab[8 + APE_PWINDOW];
    int32_t  ma[4], mb[5];
    uint32_t at;
    int32_t  fa_last, fb_last, last_a;
    nn       f[3]; /* applied from f[0] on: smallest first */
    int      nf;
} pred;

typedef struct ape {
    dec_io   io;
    uint32_t version, flags, channels, bits, rate, bpf, final, total;
    int64_t  table, junk, frame0, frames, pos;
    /* current frame */
    uint32_t frame, left;    /* frame: the next one to start; left: blocks left in the current one */
    uint32_t stored_crc, crc, special;
    int64_t  byte;           /* read position, from frame0 */
    uint32_t low, range, buffer;
    uint32_t k[2], ksum[2];
    int32_t  last_x;
    uint8_t  err, interim, overflow; /* overflow: a filter sum where the two modes differ */
    int      bad;
    int64_t  in_start;       /* from frame0, a multiple of 4; -1 empty */
    uint32_t in_len;
    uint8_t  in[APE_IN];
    uint32_t crc_tab[256];
    pred     p[2];
    int16_t  nn_mem[];
} ape;

/* The coder reads little-endian 32-bit words, most significant byte first. */
static uint32_t ape_byte(ape *a)
{
    int64_t at = a->byte++ ^ 3;
    if (a->in_start < 0 || at < a->in_start || at >= a->in_start + a->in_len) {
        a->in_start = at & ~(int64_t)3;
        int64_t r = dec_read_at(&a->io, a->frame0 + a->in_start, a->in, APE_IN);
        a->in_len = r > 0 ? (uint32_t)r : 0;
        if (at >= a->in_start + a->in_len) { a->err = 1; return 0; }
    }
    return a->in[at - a->in_start];
}

static uint32_t ape_u32(ape *a)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v = v << 8 | ape_byte(a);
    return v;
}

static int ape_normalize(ape *a)
{
    while (a->range <= APE_BOTTOM) {
        if (a->range == 0 || a->err) { a->err = 1; return 0; }
        a->buffer = a->buffer << 8 | ape_byte(a);
        a->low = a->low << 8 | ((a->buffer >> 1) & 0xFF);
        a->range <<= 8;
    }
    return 1;
}

/* A value below total, which splits the range evenly. */
static uint32_t ape_uniform(ape *a, uint32_t total)
{
    if (!ape_normalize(a)) return 0;
    a->range /= total;
    if (a->range == 0) { a->err = 1; return 0; }
    uint32_t v = a->low / a->range;
    a->low %= a->range;
    return v;
}

static uint32_t ape_bits(ape *a, unsigned shift)
{
    if (!ape_normalize(a)) return 0;
    a->range >>= shift < 32 ? shift : 31;
    if (a->range == 0) { a->err = 1; return 0; }
    uint32_t v = a->low / a->range;
    a->low %= a->range;
    return v;
}

static const uint32_t total_old[22] = { 0, 14824, 28224, 39348, 47855, 53994, 58171, 60926, 62682,
    63786, 64463, 64878, 65126, 65276, 65365, 65419, 65450, 65469, 65480, 65487, 65491, 65493 };
static const uint32_t total_new[22] = { 0, 19578, 36160, 48417, 56323, 60899, 63265, 64435, 64971,
    65232, 65351, 65416, 65447, 65466, 65476, 65482, 65485, 65488, 65490, 65491, 65492, 65493 };

/* The overflow symbol, 0..63. From 21 on every symbol has width 1. */
static uint32_t ape_symbol(ape *a, const uint32_t *tab)
{
    if (!ape_normalize(a)) return 0;
    a->range >>= 16;
    if (a->range == 0) { a->err = 1; return 0; }
    uint32_t t = a->low / a->range, s, width;
    if (t >= 65536) { a->err = 1; return 0; }
    if (t >= 65493) {
        s = 21 + (t - 65493);
        width = 1;
    } else {
        for (s = 0; t >= tab[s + 1]; s++) {}
        width = tab[s + 1] - tab[s];
        t = tab[s];
    }
    a->low -= a->range * t;
    a->range *= width;
    return s;
}

static int64_t ape_value(ape *a, int c)
{
    uint64_t value;
    if (a->version >= 3990) {
        uint32_t pivot = a->ksum[c] / 32, over;
        if (pivot < 1) pivot = 1;
        for (int tries = 0;; tries++) {
            over = ape_symbol(a, total_new);
            if (over != 63) break;
            over = ape_bits(a, 16) << 16;
            over |= ape_bits(a, 16);
            if (over != 1) break;
            pivot = 32768; /* escape: same value again with a fixed pivot */
            if (tries >= 4) { a->err = 1; return 0; }
        }
        uint32_t base;
        if (pivot >= (1u << 16)) {
            unsigned n = 32 - (unsigned)__builtin_clz(pivot);
            uint32_t split = 1u << (n - 16);
            uint32_t hi = ape_uniform(a, pivot / split + 1);
            base = hi * split + ape_uniform(a, split);
        } else {
            base = ape_uniform(a, pivot);
        }
        value = base + (uint64_t)over * pivot;
    } else {
        uint32_t over = ape_symbol(a, total_old), k;
        if (over == 63) {
            k = ape_bits(a, 5);
            over = 0;
        } else {
            k = a->k[c] < 1 ? 0 : a->k[c] - 1;
        }
        if (k <= 16) {
            value = ape_bits(a, k);
        } else {
            uint32_t x1 = ape_bits(a, 16), x2 = ape_bits(a, k - 16);
            value = x1 | (uint64_t)x2 << 16;
        }
        value += (uint64_t)over << (k < 32 ? k : 31);
    }

    uint32_t k = a->k[c];
    a->ksum[c] += (uint32_t)((value + 1) / 2) - ((a->ksum[c] + 16) >> 5);
    uint32_t lo = k ? 1u << (k + 4) : 0;
    if (a->ksum[c] < lo) k--;
    else if (k < 27 && a->ksum[c] >= (1u << (k + 5))) k++;
    a->k[c] = k;
    return (value & 1) ? (int64_t)(value >> 1) + 1 : -(int64_t)(value >> 1);
}

/* ---- filters ------------------------------------------------------------ */

static inline int16_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static inline int32_t wadd(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static inline int32_t wsub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
static inline int32_t wmul(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }

static void nn_reset(nn *f)
{
    memset(f->m, 0, f->order * sizeof *f->m);
    memset(f->in, 0, (f->order + APE_WINDOW) * sizeof *f->in);
    memset(f->delta, 0, (f->order + APE_WINDOW) * sizeof *f->delta);
    f->at = f->order;
    f->avg = 0;
}

static int32_t nn_run(ape *a, nn *f, int32_t input)
{
    uint32_t order = f->order;
    int16_t *m = f->m, *delta = f->delta + f->at;
    const int16_t *in = f->in + f->at - order, *d = delta - order;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < order; i++) sum += (uint32_t)((int32_t)in[i] * m[i]);

    if ((int32_t)sum > INT32_MAX - (1 << (f->shift - 1))) a->overflow = 1;
    int32_t out;
    if (a->interim)
        out = (int32_t)(uint32_t)((uint64_t)((int64_t)input + (((int64_t)(int32_t)sum + (1 << (f->shift - 1))) >> f->shift)));
    else
        out = wadd(input, wadd((int32_t)sum, 1 << (f->shift - 1)) >> f->shift);

    if (input < 0)
        for (uint32_t i = 0; i < order; i++) m[i] = (int16_t)(m[i] + d[i]);
    else if (input > 0)
        for (uint32_t i = 0; i < order; i++) m[i] = (int16_t)(m[i] - d[i]);

    if (a->version >= 3980) {
        int32_t v = out < 0 ? wsub(0, out) : out;
        if (v > wmul(f->avg, 3))           delta[0] = (int16_t)(((out >> 25) & 64) - 32);
        else if (v > wmul(f->avg, 4) / 3)  delta[0] = (int16_t)(((out >> 26) & 32) - 16);
        else if (v > 0)                    delta[0] = (int16_t)(((out >> 27) & 16) - 8);
        else                               delta[0] = 0;
        f->avg = wadd(f->avg, wsub(v, f->avg) / 16);
        delta[-1] >>= 1;
        delta[-2] >>= 1;
        delta[-8] >>= 1;
    } else {
        delta[0] = (int16_t)(out == 0 ? 0 : ((out >> 28) & 8) - 4);
        delta[-4] >>= 1;
        delta[-8] >>= 1;
    }

    f->in[f->at] = sat16(out);
    if (++f->at == order + APE_WINDOW) {
        memmove(f->in, f->in + APE_WINDOW, order * sizeof *f->in);
        memmove(f->delta, f->delta + APE_WINDOW, order * sizeof *f->delta);
        f->at = order;
    }
    return out;
}

static void pred_reset(pred *p)
{
    memset(p->a, 0, sizeof p->a);
    memset(p->b, 0, sizeof p->b);
    memset(p->aa, 0, sizeof p->aa);
    memset(p->ab, 0, sizeof p->ab);
    memset(p->mb, 0, sizeof p->mb);
    p->ma[0] = 360; p->ma[1] = 317; p->ma[2] = -109; p->ma[3] = 98;
    p->at = 8;
    p->fa_last = p->fb_last = p->last_a = 0;
    for (int i = 0; i < p->nf; i++) nn_reset(&p->f[i]);
}

static inline int32_t adapt_of(int32_t v) { return v ? ((v >> 30) & 2) - 1 : 0; }
static inline int32_t scaled(int32_t last) { return wmul(last, 31) >> 5; }

static int32_t pred_run(ape *ap, pred *p, int32_t in_a, int32_t in_b)
{
    if (p->at == 8 + APE_PWINDOW) {
        memmove(p->a, p->a + APE_PWINDOW, 8 * sizeof *p->a);
        memmove(p->b, p->b + APE_PWINDOW, 8 * sizeof *p->b);
        memmove(p->aa, p->aa + APE_PWINDOW, 8 * sizeof *p->aa);
        memmove(p->ab, p->ab + APE_PWINDOW, 8 * sizeof *p->ab);
        p->at = 8;
    }
    for (int i = 0; i < p->nf; i++) in_a = nn_run(ap, &p->f[i], in_a);

    int32_t *a = p->a + p->at, *b = p->b + p->at, *aa = p->aa + p->at, *ab = p->ab + p->at;
    a[0] = p->last_a;
    a[-1] = wsub(a[0], a[-1]);
    b[0] = wsub(in_b, scaled(p->fb_last));
    p->fb_last = in_b;
    b[-1] = wsub(b[0], b[-1]);

    int32_t cur;
    if (ap->bits == 24) { /* the two modes round this sum differently */
        int64_t pa = 0, pb = 0;
        for (int i = 0; i < 4; i++) pa += (int64_t)a[-i] * p->ma[i];
        for (int i = 0; i < 5; i++) pb += (int64_t)b[-i] * p->mb[i];
        int32_t narrow = wadd(in_a, wadd((int32_t)pa, (int32_t)pb >> 1) >> 10);
        int32_t wide = wadd(in_a, (int32_t)(uint32_t)(uint64_t)((pa + (pb >> 1)) >> 10));
        if (narrow != wide) ap->overflow = 1;
        cur = ap->interim ? wide : narrow;
    } else {
        uint32_t pa = 0, pb = 0;
        for (int i = 0; i < 4; i++) pa += (uint32_t)a[-i] * (uint32_t)p->ma[i];
        for (int i = 0; i < 5; i++) pb += (uint32_t)b[-i] * (uint32_t)p->mb[i];
        cur = wadd(in_a, wadd((int32_t)pa, (int32_t)pb >> 1) >> 10);
    }

    aa[0] = adapt_of(a[0]);
    aa[-1] = adapt_of(a[-1]);
    ab[0] = adapt_of(b[0]);
    ab[-1] = adapt_of(b[-1]);

    int dir = (in_a < 0) - (in_a > 0);
    for (int i = 0; i < 4; i++) p->ma[i] = wadd(p->ma[i], wmul(aa[-i], dir));
    for (int i = 0; i < 5; i++) p->mb[i] = wadd(p->mb[i], wmul(ab[-i], dir));

    p->fa_last = wadd(cur, scaled(p->fa_last));
    p->last_a = cur;
    p->at++;
    return p->fa_last;
}

/* ---- frames -------------------------------------------------------------- */

/* File position of frame i, or -1. */
static int64_t ape_seek_entry(ape *a, uint32_t i)
{
    uint8_t h[4];
    if (dec_exact_at(&a->io, a->table + (int64_t)i * 4, h, 4) != CORE_OK) return -1;
    return a->junk + dec_le32(h);
}

static void ape_start(ape *a, uint32_t i)
{
    a->frame = i + 1;
    a->left = i + 1 == a->total ? a->final : a->bpf;
    a->err = 0;
    a->overflow = 0;
    a->special = 0;
    a->crc = 0xFFFFFFFFu;
    int64_t at = ape_seek_entry(a, i);
    if (at < a->frame0 || (a->io.size >= 0 && at >= a->io.size)) {
        a->err = 1;
        return;
    }
    a->byte = at - a->frame0;
    a->in_start = -1;
    a->stored_crc = ape_u32(a);
    if (a->stored_crc & 0x80000000u) a->special = ape_u32(a);
    a->stored_crc &= 0x7FFFFFFFu;
    for (int c = 0; c < 2; c++) {
        pred_reset(&a->p[c]);
        a->k[c] = 10;
        a->ksum[c] = (1u << 10) * 16;
    }
    a->last_x = 0;
    (void)ape_byte(a); /* a dummy byte */
    a->buffer = ape_byte(a);
    a->low = a->buffer >> 1;
    a->range = 1u << 7;
}

/* One block into s[0..channels). */
static void ape_block(ape *a, int32_t *s)
{
    int32_t x = 0, y = 0;
    s[0] = s[1] = 0;
    if (a->channels == 1) {
        if (!(a->special & 1))
            s[0] = pred_run(a, &a->p[0], (int32_t)ape_value(a, 0), 0);
        return;
    }
    if ((a->special & 3) == 3) return;
    if (a->special & 4) { /* both channels equal */
        x = pred_run(a, &a->p[0], (int32_t)ape_value(a, 0), 0);
    } else {
        int32_t ny = (int32_t)ape_value(a, 1);
        int32_t nx = (int32_t)ape_value(a, 0);
        y = pred_run(a, &a->p[1], ny, a->last_x);
        x = pred_run(a, &a->p[0], nx, y);
        a->last_x = x;
    }
    s[0] = wsub(x, y / 2);
    s[1] = wadd(s[0], y);
}

/* Adds the block to the CRC and turns it into left-justified samples. 0: impossible value. */
static int ape_emit(ape *a, const int32_t *s, int32_t *out)
{
    int32_t limit = (int32_t)1 << (a->bits - 1);
    for (uint32_t c = 0; c < a->channels; c++) {
        int32_t v = s[c];
        uint32_t raw;
        if (a->bits == 8) {
            raw = (uint32_t)(v + 128) & 0xFF;
            if (v < -128 || v > 127) return 0;
            out[c] = (int32_t)((a->flags & FLAG_SIGNED8 ? raw : raw ^ 0x80u) << 24);
        } else {
            if (v < -limit || v >= limit) return 0;
            raw = (uint32_t)v;
            out[c] = (int32_t)(raw << (32 - a->bits));
        }
        for (uint32_t i = 0; i < a->bits / 8; i++, raw >>= 8)
            a->crc = a->crc >> 8 ^ a->crc_tab[(a->crc ^ raw) & 0xFF];
    }
    return 1;
}

/* Decodes n blocks of the current frame into out (NULL: drop them). */
static void ape_blocks(ape *a, int32_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        int32_t s[2], tmp[2];
        int32_t *o = out ? out + (size_t)i * a->channels : tmp;
        if (!a->err) {
            ape_block(a, s);
            if (!a->err && ape_emit(a, s, o)) continue;
            a->err = 1;
        }
        memset(o, 0, a->channels * sizeof *o);
    }
    a->left -= n;
    if (a->left == 0) {
        if (!a->err && ((a->crc ^ 0xFFFFFFFFu) >> 1) == a->stored_crc) {
            a->bad = 0;
        } else {
            a->bad++;
            /* Some 24-bit files were written with 64-bit rounding in the filters. Only a
             * frame that overflowed can tell; this one is lost, the next ones are right. */
            if (a->bits == 24 && a->overflow) a->interim ^= 1;
        }
    }
}

static int ape_read(void *state, void *dst, int max_frames)
{
    ape *a = state;
    if (!a || !dst || max_frames <= 0) return CORE_ERR_ARG;
    int done = 0;
    while (done < max_frames && a->pos < a->frames) {
        if (a->left == 0) {
            if (a->bad > 64) return done ? done : CORE_ERR_CORRUPT;
            if (a->frame >= a->total) break;
            ape_start(a, a->frame);
        }
        uint32_t n = a->left;
        if (n > (uint32_t)(max_frames - done)) n = (uint32_t)(max_frames - done);
        ape_blocks(a, (int32_t *)dst + (size_t)done * a->channels, n);
        a->pos += n;
        done += (int)n;
    }
    return done;
}

/* A seek decodes from the start of the frame: up to 0.3 million blocks (1.2 million for
 * "insane" files). */
static int ape_seek(void *state, int64_t frame)
{
    ape *a = state;
    if (!a || frame < 0) return CORE_ERR_ARG;
    a->bad = 0;
    if (frame >= a->frames) {
        a->pos = a->frames;
        a->frame = a->total;
        a->left = 0;
        return CORE_OK;
    }
    uint32_t f = (uint32_t)(frame / a->bpf), skip = (uint32_t)(frame % a->bpf);
    a->pos = frame;
    a->frame = f;
    a->left = 0;
    if (skip) {
        ape_start(a, f);
        ape_blocks(a, NULL, skip);
    }
    return CORE_OK;
}

/* ---- open ---------------------------------------------------------------- */

static void ape_close(void *state) { free(state); }

typedef struct ape_hdr {
    uint32_t version, level, flags, channels, bits, rate, bpf, final, total, seek_count;
    int64_t  junk, table;
} ape_hdr;

static int ape_header(const dec_io *io, ape_hdr *h)
{
    uint8_t b[64];
    h->junk = dec_skip_id3(io);
    if (dec_exact_at(io, h->junk, b, 32) != CORE_OK || memcmp(b, "MAC ", 4)) return CORE_ERR_UNSUPP;
    h->version = dec_le16(b + 4);
    if (h->version < 3950 || h->version > 3990) return CORE_ERR_UNSUPP;
    if (h->version >= 3980) {
        uint32_t desc = dec_le32(b + 8), hdr = dec_le32(b + 12), table = dec_le32(b + 16);
        if (desc < 52 || desc > 65536 || hdr < 24 || hdr > 65536) return CORE_ERR_CORRUPT;
        if (dec_exact_at(io, h->junk + desc, b, 24) != CORE_OK) return CORE_ERR_CORRUPT;
        h->level = dec_le16(b);
        h->flags = dec_le16(b + 2);
        h->bpf = dec_le32(b + 4);
        h->final = dec_le32(b + 8);
        h->total = dec_le32(b + 12);
        h->bits = dec_le16(b + 16);
        h->channels = dec_le16(b + 18);
        h->rate = dec_le32(b + 20);
        h->seek_count = table / 4;
        h->table = h->junk + desc + hdr;
    } else {
        h->level = dec_le16(b + 6);
        h->flags = dec_le16(b + 8);
        h->channels = dec_le16(b + 10);
        h->rate = dec_le32(b + 12);
        uint32_t wav = dec_le32(b + 16);
        h->total = dec_le32(b + 24);
        h->final = dec_le32(b + 28);
        h->bpf = 73728 * 4;
        h->bits = h->flags & FLAG_8 ? 8 : h->flags & FLAG_24 ? 24 : 16;
        int64_t at = h->junk + 32;
        if (h->flags & FLAG_PEAK) at += 4;
        h->seek_count = h->total;
        if (h->flags & FLAG_SEEKCOUNT) {
            uint8_t n[4];
            if (dec_exact_at(io, at, n, 4) != CORE_OK) return CORE_ERR_CORRUPT;
            h->seek_count = dec_le32(n);
            at += 4;
        }
        if (!(h->flags & FLAG_WAVHDR)) {
            if (wav > (8u << 20)) return CORE_ERR_CORRUPT;
            at += wav;
        }
        h->table = at;
    }
    return CORE_OK;
}

static int ape_open(const dec_io *io, void **state, dec_info *info)
{
    static const uint16_t orders[5][3] = { { 0 }, { 16 }, { 64 }, { 32, 256 }, { 16, 256, 1280 } };
    static const uint8_t shifts[5][3] = { { 0 }, { 11 }, { 11 }, { 10, 13 }, { 11, 13, 15 } };
    if (!dec_seekable(io)) return CORE_ERR_UNSUPP;
    if (io->size < 0 || io->size > (int64_t)UINT32_MAX) return CORE_ERR_UNSUPP; /* 32-bit seek table */
    ape_hdr h;
    int e = ape_header(io, &h);
    if (e) return e;
    if (h.channels < 1 || h.channels > 2 || (h.flags & FLAG_FLOAT) ||
        (h.bits != 8 && h.bits != 16 && h.bits != 24)) return CORE_ERR_UNSUPP;
    if (h.level < 1000 || h.level > 5000 || h.level % 1000) return CORE_ERR_UNSUPP;
    if (h.rate < 1 || h.rate > 768000 || h.bpf < 1 || h.bpf > APE_MAX_BPF || h.final < 1 || h.final > h.bpf ||
        h.total < 1 || h.total > h.seek_count || (int64_t)h.total * 4 > io->size - h.table) return CORE_ERR_CORRUPT;

    int lv = (int)(h.level / 1000) - 1, nf = 0;
    size_t words = 0;
    while (nf < 3 && orders[lv][nf]) {
        words += 3u * orders[lv][nf] + 2u * APE_WINDOW; /* m, in, delta */
        nf++;
    }
    ape *a = calloc(1, sizeof *a + words * h.channels * sizeof(int16_t));
    if (!a) return CORE_ERR_NOMEM;
    a->io = *io;
    a->version = h.version;
    a->flags = h.flags;
    a->channels = h.channels;
    a->bits = h.bits;
    a->rate = h.rate;
    a->bpf = h.bpf;
    a->final = h.final;
    a->total = h.total;
    a->table = h.table;
    a->junk = h.junk;
    int16_t *mem = a->nn_mem;
    for (uint32_t c = 0; c < h.channels; c++) {
        a->p[c].nf = nf;
        for (int i = 0; i < nf; i++) {
            nn *f = &a->p[c].f[i];
            f->order = orders[lv][i];
            f->shift = shifts[lv][i];
            f->m = mem; mem += f->order;
            f->in = mem; mem += f->order + APE_WINDOW;
            f->delta = mem; mem += f->order + APE_WINDOW;
        }
    }
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
        a->crc_tab[i] = c;
    }
    a->frame0 = ape_seek_entry(a, 0);
    if (a->frame0 < h.table || a->frame0 >= io->size) { free(a); return CORE_ERR_CORRUPT; }

    /* A cut-off file ends with the last frame that starts inside it. */
    while (a->total > 1) {
        int64_t at = ape_seek_entry(a, a->total - 1);
        if (at >= a->frame0 && at < io->size) break;
        a->total--;
        a->final = a->bpf;
    }
    a->frames = (int64_t)(a->total - 1) * a->bpf + a->final;

    memset(info, 0, sizeof *info);
    info->codec = CODEC_APE;
    info->fmt.rate = h.rate;
    info->fmt.channels = (uint8_t)h.channels;
    info->fmt.bits = (uint8_t)h.bits;
    info->fmt.sample = SAMPLE_S32;
    info->frames = a->frames;
    info->bitrate = dec_bitrate(io->size, a->frames, h.rate);
    info->exact_seek = 1;
    *state = a;
    return CORE_OK;
}

static int ape_probe(const uint8_t *h, size_t n, const char *ext)
{
    if (n >= 6 && !memcmp(h, "MAC ", 4)) return 100;
    return ext && !strcmp(ext, "ape") ? 20 : 0;
}

const dec_ops dec_ape_ops = { "ape", ape_probe, ape_open, ape_read, ape_seek, ape_close };

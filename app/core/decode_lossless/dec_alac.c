/* dec_alac.c - ALAC in M4A.
 * The entropy coder, predictor and stereo unmixing follow Apple's ALAC reference code
 * (Apache License 2.0, third_party/alac/), rewritten here in C with every read checked.
 * Changed from the original: bounds checks, wrapping arithmetic, no separate shift buffer. */
#include "mp4.h"
#include "dec_util.h"
#include <stdlib.h>

#define ALAC_MAX_FRAME 16384u
#define ALAC_PAD 16

typedef struct bits { const uint8_t *p; size_t n, pos; } bits; /* n, pos in bits */

/* The 32 bits at pos. The buffer has ALAC_PAD zero bytes after the packet. */
static inline uint32_t peek32(const bits *b, size_t pos)
{
    if (pos >= b->n) return 0;
    const uint8_t *p = b->p + (pos >> 3);
    uint32_t v = dec_be32(p);
    unsigned s = pos & 7;
    return s ? v << s | (uint32_t)(p[4] >> (8 - s)) : v;
}

static inline uint32_t get(bits *b, unsigned n) /* 0..32 */
{
    uint32_t v = n ? peek32(b, b->pos) >> (32 - n) : 0;
    b->pos += n;
    return v;
}

static inline unsigned clz32(uint32_t v) { return v ? (unsigned)__builtin_clz(v) : 32; }

typedef struct alac {
    mp4_file *mp4;
    mp4_info  mi;
    uint32_t  frame_len, pb, mb, kb, depth, channels;
    uint8_t  *pkt;
    int32_t  *res, *u, *v, *out; /* out: one packet, interleaved, left-justified */
    int64_t   pos, frames;       /* playable */
    uint32_t  next_packet, out_len, out_at, skip;
    int       bad;
} alac;

/* Adaptive Golomb decoding of num residuals. */
static int alac_entropy(const alac *a, bits *b, int32_t *out, uint32_t num, uint32_t maxbits, uint32_t pb)
{
    uint32_t mb = a->mb, kb = a->kb, wb = (1u << kb) - 1, c = 0, zmode = 0;
    while (c < num) {
        if (b->pos >= b->n) return 0;
        uint32_t m = (mb >> 9) + 3, k = 31 - clz32(m), n;
        if (k > kb) k = kb;
        m = (1u << k) - 1;
        uint32_t w = peek32(b, b->pos), pre = clz32(~w);
        if (pre >= 9) {
            b->pos += 9;
            n = get(b, maxbits);
        } else {
            b->pos += pre + 1;
            n = pre;
            if (k != 1) {
                uint32_t v = get(b, k);
                n *= m;
                if (v >= 2) n += v - 1;
                else b->pos--;
            }
        }
        uint32_t d = n + zmode;
        uint32_t mag = (uint32_t)(((uint64_t)d + 1) >> 1);
        out[c++] = (int32_t)((d & 1) ? 0u - mag : mag);
        mb = pb * (n + zmode) + mb - ((pb * mb) >> 9);
        if (n > 0xFFFF) mb = 0xFFFF;
        zmode = 0;
        if ((mb << 2) < 512 && c < num) { /* a run of zeros */
            zmode = 1;
            k = clz32(mb) - 24 + ((mb + 16) >> 6);
            uint32_t mz = ((1u << (k & 31)) - 1) & wb;
            w = peek32(b, b->pos);
            pre = clz32(~w);
            if (pre >= 9) {
                b->pos += 9;
                n = get(b, 16);
            } else {
                b->pos += pre + 1;
                uint32_t v = get(b, k & 31);
                n = pre * mz + v - 1;
                if (v < 2) { n = pre * mz; b->pos--; }
            }
            if (n > num - c) return 0;
            memset(out + c, 0, n * sizeof *out);
            c += n;
            if (n >= 65535) zmode = 0;
            mb = 0;
        }
    }
    return b->pos <= b->n;
}

static inline int32_t sext(uint32_t v, unsigned bits_)
{
    unsigned s = 32 - bits_;
    return (int32_t)(v << s) >> s;
}
static inline int sign32(int32_t v) { return (v > 0) - (v < 0); }

/* The first-order "mode 31" pass. Works in place. */
static void alac_integrate(const int32_t *in, int32_t *out, uint32_t num, unsigned chanbits)
{
    int32_t prev = out[0] = in[0];
    for (uint32_t j = 1; j < num; j++)
        out[j] = prev = sext((uint32_t)in[j] + (uint32_t)prev, chanbits);
}

static void alac_predict(const int32_t *in, int32_t *out, uint32_t num, int16_t *coef, uint32_t na,
                         unsigned chanbits, unsigned shift)
{
    if (num == 0) return;
    out[0] = in[0];
    if (na == 0) {
        if (num > 1) memmove(out + 1, in + 1, (num - 1) * sizeof *out);
        return;
    }
    if (na == 31) { alac_integrate(in, out, num, chanbits); return; }
    for (uint32_t j = 1; j <= na && j < num; j++)
        out[j] = sext((uint32_t)in[j] + (uint32_t)out[j - 1], chanbits);
    uint32_t half = shift ? 1u << (shift - 1) : 0;
    for (uint32_t j = na + 1; j < num; j++) {
        uint32_t top = (uint32_t)out[j - na - 1], sum = half;
        const int32_t *last = out + j - 1;
        for (uint32_t k = 0; k < na; k++)
            sum += (uint32_t)(int32_t)coef[k] * ((uint32_t)last[-(int32_t)k] - top);
        int32_t del = in[j], del0 = del, sg = sign32(del);
        out[j] = sext((uint32_t)del + top + (uint32_t)((int32_t)sum >> shift), chanbits);
        if (!sg) continue;
        for (int32_t k = (int32_t)na - 1; k >= 0; k--) {
            int32_t dd = (int32_t)(top - (uint32_t)last[-k]);
            int sgn = sg * sign32(dd);
            coef[k] = (int16_t)(uint16_t)((uint32_t)coef[k] - (uint32_t)sgn);
            /* sgn * dd is |dd| with the sign of the residual */
            int32_t t = (int32_t)((uint32_t)sgn * (uint32_t)dd);
            del0 = (int32_t)((uint32_t)del0 - (uint32_t)((int32_t)na - k) * (uint32_t)(t >> shift));
            if (sg > 0 ? del0 <= 0 : del0 >= 0) break;
        }
    }
}

typedef struct chan_hdr { uint32_t mode, shift, pbf, num; int16_t coef[32]; } chan_hdr;

static void alac_chan_hdr(bits *b, chan_hdr *h)
{
    uint32_t x = get(b, 8), y = get(b, 8);
    h->mode = x >> 4;
    h->shift = x & 15;
    h->pbf = y >> 5;
    h->num = y & 31;
    for (uint32_t i = 0; i < h->num; i++) h->coef[i] = (int16_t)get(b, 16);
}

static int alac_channel(alac *a, bits *b, chan_hdr *h, int32_t *out, uint32_t num, unsigned chanbits)
{
    if (!alac_entropy(a, b, a->res, num, chanbits, (a->pb * h->pbf) / 4)) return 0;
    if (h->mode != 0) alac_integrate(a->res, a->res, num, chanbits);
    alac_predict(a->res, out, num, h->coef, h->num, chanbits, h->shift);
    return 1;
}

/* One element of nch (1 or 2) channels into a->out at the given slots. */
static int alac_element(alac *a, bits *b, unsigned nch, const uint8_t *slot, uint32_t *samples)
{
    get(b, 4); /* instance tag */
    if (get(b, 12) != 0) return 0;
    uint32_t hdr = get(b, 4), partial = hdr >> 3, shifted = (hdr >> 1) & 3, escape = hdr & 1;
    uint32_t num = a->frame_len;
    if (shifted == 3) return 0;
    if (partial) num = get(b, 32);
    if (num == 0 || num > a->frame_len || (*samples && num != *samples)) return 0;
    *samples = num;

    int32_t *uv[2] = { a->u, a->v };
    uint32_t mixbits = 0;
    int32_t mixres = 0;
    bits extra = *b;
    unsigned shift = 0;

    if (!escape) {
        int chanbits = (int)a->depth - (int)shifted * 8 + (int)nch - 1;
        if (chanbits < 1 || chanbits > 32) return 0;
        mixbits = get(b, 8);
        mixres = (int8_t)get(b, 8);
        chan_hdr h[2];
        for (unsigned c = 0; c < nch; c++) alac_chan_hdr(b, &h[c]);
        if (shifted) {
            shift = shifted * 8;
            extra = *b;
            b->pos += (size_t)shift * nch * num;
        }
        if (b->pos > b->n || mixbits > 31) return 0;
        for (unsigned c = 0; c < nch; c++)
            if (!alac_channel(a, b, &h[c], uv[c], num, (unsigned)chanbits)) return 0;
    } else {
        if ((uint64_t)a->depth * nch * num > b->n - (b->pos < b->n ? b->pos : b->n)) return 0;
        for (uint32_t i = 0; i < num; i++)
            for (unsigned c = 0; c < nch; c++) uv[c][i] = sext(get(b, a->depth), a->depth);
    }

    unsigned up = 32 - a->depth;
    for (uint32_t i = 0; i < num; i++) {
        uint32_t s[2] = { (uint32_t)a->u[i], nch == 2 ? (uint32_t)a->v[i] : 0 };
        if (nch == 2 && mixres != 0) {
            int32_t prod = (int32_t)((uint32_t)mixres * s[1]);
            uint32_t l = s[0] + s[1] - (uint32_t)(prod >> mixbits);
            s[1] = l - s[1];
            s[0] = l;
        }
        for (unsigned c = 0; c < nch; c++) {
            if (shift) s[c] = s[c] << shift | get(&extra, shift);
            a->out[(size_t)i * a->channels + slot[c]] = (int32_t)(s[c] << up);
        }
    }
    return 1;
}

/* Channel c of the packet goes to this place in WAV order. ALAC order puts the centre first. */
static const uint8_t alac_map[8][8] = {
    { 0 }, { 0, 1 }, { 2, 0, 1 }, { 2, 0, 1, 3 }, { 2, 0, 1, 3, 4 }, { 2, 0, 1, 4, 5, 3 },
    { 2, 0, 1, 4, 5, 6, 3 }, { 2, 6, 7, 0, 1, 4, 5, 3 }
};

/* Frames decoded into a->out, or 0 when the packet is damaged. */
static uint32_t alac_packet(alac *a, size_t len)
{
    bits b = { a->pkt, len * 8, 0 };
    uint32_t samples = 0, ch = 0;
    memset(a->pkt + len, 0, ALAC_PAD);
    while (b.pos < b.n) {
        uint32_t tag = get(&b, 3);
        if (tag == 7) break; /* END */
        if (tag == 0 || tag == 3 || tag == 1) {
            unsigned nch = tag == 1 ? 2 : 1;
            if (ch + nch > a->channels) break;
            if (!alac_element(a, &b, nch, &alac_map[a->channels - 1][ch], &samples)) return 0;
            ch += nch;
            if (ch == a->channels) break;
        } else if (tag == 4) { /* data stream element */
            get(&b, 4);
            uint32_t align = get(&b, 1), n = get(&b, 8);
            if (n == 255) n += get(&b, 8);
            if (align) b.pos = (b.pos + 7) & ~(size_t)7;
            b.pos += (size_t)n * 8;
        } else if (tag == 6) { /* fill element */
            uint32_t n = get(&b, 4);
            if (n == 15) n += get(&b, 8) - 1;
            b.pos += (size_t)n * 8;
        } else {
            return 0;
        }
    }
    return ch == a->channels && b.pos <= b.n ? samples : 0;
}

static void alac_close(void *state)
{
    alac *a = state;
    if (!a) return;
    mp4_close(a->mp4);
    free(a->pkt);
    free(a->res);
    free(a->u);
    free(a->v);
    free(a->out);
    free(a);
}

static int alac_open(const dec_io *io, void **state, dec_info *info)
{
    if (!dec_seekable(io)) return CORE_ERR_UNSUPP;
    alac *a = calloc(1, sizeof *a);
    if (!a) return CORE_ERR_NOMEM;
    int e = mp4_open(&a->mp4, io, &a->mi);
    if (e) goto fail;
    e = CORE_ERR_UNSUPP;
    if (a->mi.codec != CODEC_ALAC || a->mi.config_size < 24) goto fail;
    const uint8_t *c = a->mi.config;
    a->frame_len = dec_be32(c);
    a->depth = c[5];
    a->pb = c[6];
    a->mb = c[7];
    a->kb = c[8];
    a->channels = c[9];
    if (c[4] != 0 || (a->depth != 16 && a->depth != 20 && a->depth != 24 && a->depth != 32) ||
        a->channels < 1 || a->channels > 8 || a->kb < 1 || a->kb > 16 ||
        a->frame_len < 1 || a->frame_len > ALAC_MAX_FRAME || a->mi.rate < 1 || a->mi.rate > 768000)
        goto fail;
    e = CORE_ERR_NOMEM;
    a->pkt = malloc((size_t)a->mi.max_packet + ALAC_PAD);
    a->res = malloc(a->frame_len * sizeof *a->res);
    a->u = malloc(a->frame_len * sizeof *a->u);
    a->v = malloc(a->frame_len * sizeof *a->v);
    a->out = malloc((size_t)a->frame_len * a->channels * sizeof *a->out);
    if (!a->pkt || !a->res || !a->u || !a->v || !a->out) goto fail;

    /* The tables cannot promise more than the packets hold. */
    int64_t room = (int64_t)a->mi.packets * a->frame_len - a->mi.skip_start;
    a->frames = a->mi.frames < room ? a->mi.frames : room;
    if (a->frames < 0) a->frames = 0;
    a->skip = a->mi.skip_start % a->frame_len;
    a->next_packet = a->mi.skip_start / a->frame_len;

    memset(info, 0, sizeof *info);
    info->codec = CODEC_ALAC;
    info->fmt.rate = a->mi.rate;
    info->fmt.channels = (uint8_t)a->channels;
    info->fmt.bits = (uint8_t)a->depth;
    info->fmt.sample = SAMPLE_S32;
    info->frames = a->frames;
    info->bitrate = dec_bitrate(io->size, a->frames, a->mi.rate);
    info->exact_seek = 1;
    *state = a;
    return CORE_OK;
fail:
    alac_close(a);
    return e;
}

/* Fills a->out with the next packet. Every packet but the last holds frame_len frames, so a
 * damaged one becomes that much silence and the position stays right. */
static int alac_next(alac *a)
{
    int len = mp4_read(a->mp4, a->next_packet, a->pkt, a->mi.max_packet);
    if (len == CORE_ERR_IO) return len;
    uint32_t n = len > 0 ? alac_packet(a, (size_t)len) : 0;
    int last = a->next_packet + 1 == a->mi.packets;
    a->next_packet++;
    if (n && (n == a->frame_len || last)) {
        a->bad = 0;
    } else {
        if (++a->bad > 64) return CORE_ERR_CORRUPT;
        n = a->frame_len;
        memset(a->out, 0, (size_t)n * a->channels * sizeof *a->out);
    }
    a->out_len = n;
    a->out_at = a->skip < n ? a->skip : n;
    a->skip = 0;
    return CORE_OK;
}

static int alac_read(void *state, void *dst, int max_frames)
{
    alac *a = state;
    if (!a || !dst || max_frames <= 0) return CORE_ERR_ARG;
    int done = 0;
    while (done < max_frames && a->pos < a->frames) {
        if (a->out_at >= a->out_len) {
            if (a->next_packet >= a->mi.packets) break;
            int e = alac_next(a);
            if (e) return done ? done : e;
            continue;
        }
        int64_t n = a->out_len - a->out_at;
        if (n > max_frames - done) n = max_frames - done;
        if (n > a->frames - a->pos) n = a->frames - a->pos;
        memcpy((int32_t *)dst + (size_t)done * a->channels, a->out + (size_t)a->out_at * a->channels,
               (size_t)n * a->channels * sizeof(int32_t));
        a->out_at += (uint32_t)n;
        a->pos += n;
        done += (int)n;
    }
    return done;
}

static int alac_seek(void *state, int64_t frame)
{
    alac *a = state;
    if (!a || frame < 0) return CORE_ERR_ARG;
    if (frame > a->frames) frame = a->frames;
    int64_t at = frame + a->mi.skip_start, p = at / a->frame_len;
    a->pos = frame;
    a->next_packet = p < a->mi.packets ? (uint32_t)p : a->mi.packets;
    a->skip = (uint32_t)(at % a->frame_len);
    a->out_len = a->out_at = 0;
    a->bad = 0;
    return CORE_OK;
}

static int alac_probe(const uint8_t *h, size_t n, const char *ext)
{
    int m4a = ext && (!strcmp(ext, "m4a") || !strcmp(ext, "m4b") || !strcmp(ext, "mp4") || !strcmp(ext, "alac"));
    /* the codec is inside moov, which is often at the end: open() decides */
    if (n >= 8 && !memcmp(h + 4, "ftyp", 4)) return 60;
    return m4a ? 10 : 0;
}

const dec_ops dec_alac_ops = { "alac", alac_probe, alac_open, alac_read, alac_seek, alac_close };

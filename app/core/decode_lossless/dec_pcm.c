/* dec_pcm.c - WAV, RF64, BW64, Sony W64, AIFF and AIFF-C. Integer, float and G.711. */
#include "dec_util.h"
#include <stdlib.h>

#define PCM_BUF 16384
#define PCM_MAX_CHUNKS 1024

enum { K_INT, K_UINT8, K_FLOAT, K_ALAW, K_ULAW };

typedef struct pcm {
    dec_io   io;
    int64_t  data_pos, frames, pos;
    uint32_t channels, bytes, align; /* bytes per sample in the file */
    uint8_t  kind, big;
    uint8_t  buf[PCM_BUF];
} pcm;

typedef struct pcm_fmt {
    uint32_t rate, channels, bits, bytes;
    uint8_t  kind, big;
    int64_t  data_pos, data_size, frames_limit; /* -1: no limit */
} pcm_fmt;

static int pcm_finish(const dec_io *io, const pcm_fmt *f, void **state, dec_info *info)
{
    if (f->data_pos <= 0 || f->rate == 0) return CORE_ERR_CORRUPT;
    if (f->channels < 1 || f->channels > 8 || f->rate > 768000 || f->bytes < 1 || f->bytes > 8) return CORE_ERR_UNSUPP;
    if (f->kind == K_FLOAT ? (f->bytes != 4 && f->bytes != 8) : f->bytes > 4) return CORE_ERR_UNSUPP;
    uint32_t align = f->channels * f->bytes;
    int64_t size = f->data_size;
    if (io->size >= 0) {
        int64_t left = io->size - f->data_pos;
        if (left < 0) left = 0;
        if (size < 0 || size > left) size = left; /* truncated file or open-ended size */
    }
    if (size < 0) return CORE_ERR_CORRUPT;
    pcm *p = malloc(sizeof *p);
    if (!p) return CORE_ERR_NOMEM;
    p->io = *io;
    p->data_pos = f->data_pos;
    p->frames = size / align;
    if (f->frames_limit >= 0 && p->frames > f->frames_limit) p->frames = f->frames_limit;
    p->pos = 0;
    p->channels = f->channels;
    p->bytes = f->bytes;
    p->align = align;
    p->kind = f->kind;
    p->big = f->big;

    memset(info, 0, sizeof *info);
    info->codec = CODEC_PCM;
    info->fmt.rate = f->rate;
    info->fmt.channels = (uint8_t)f->channels;
    info->fmt.bits = (uint8_t)(f->kind == K_FLOAT ? 32 : (f->kind == K_ALAW || f->kind == K_ULAW) ? 16 : f->bits);
    info->fmt.sample = SAMPLE_S32;
    info->frames = p->frames;
    info->bitrate = f->rate * align * 8u;
    info->exact_seek = 1;
    *state = p;
    return CORE_OK;
}

/* ---- WAV family -------------------------------------------------------- */

/* b: the body of a "fmt " chunk, n bytes of it. */
static int wav_fmt(const uint8_t *b, size_t n, pcm_fmt *f)
{
    if (n < 16) return CORE_ERR_CORRUPT;
    uint32_t tag = dec_le16(b), align = dec_le16(b + 12), bits = dec_le16(b + 14);
    f->channels = dec_le16(b + 2);
    f->rate = dec_le32(b + 4);
    f->bits = bits;
    if (tag == 0xFFFE) { /* extensible: the sub format GUID starts with the tag */
        if (n < 40) return CORE_ERR_CORRUPT;
        uint32_t valid = dec_le16(b + 18);
        tag = dec_le16(b + 24);
        if (valid >= 1 && valid <= bits) f->bits = valid;
    }
    if (f->channels < 1 || f->channels > 8) return CORE_ERR_UNSUPP;
    f->bytes = align / f->channels;
    if (align % f->channels || f->bytes < 1 || bits < 1 || bits > f->bytes * 8) return CORE_ERR_UNSUPP;
    switch (tag) {
    case 1: f->kind = f->bytes == 1 ? K_UINT8 : K_INT; break;
    case 3: f->kind = K_FLOAT; break;
    case 6: f->kind = K_ALAW; if (f->bytes != 1) return CORE_ERR_UNSUPP; break;
    case 7: f->kind = K_ULAW; if (f->bytes != 1) return CORE_ERR_UNSUPP; break;
    default: return CORE_ERR_UNSUPP; /* ADPCM, MP3 in WAV, DTS */
    }
    return CORE_OK;
}

static const uint8_t w64_riff[16] = { 'r','i','f','f', 0x2E,0x91,0xCF,0x11,0xA5,0xD6,0x28,0xDB,0x04,0xC1,0x00,0x00 };
static const uint8_t w64_tail[12] = { 0xF3,0xAC,0xD3,0x11,0x8C,0xD1,0x00,0xC0,0x4F,0x8E,0xDB,0x8A };

static int wav_open(const dec_io *io, void **state, dec_info *info)
{
    uint8_t h[40];
    pcm_fmt f = { .data_size = -1, .frames_limit = -1 };
    int have_fmt = 0, w64 = 0, rf64 = 0;
    int64_t ds64_data = -1, pos;

    if (!dec_seekable(io)) return CORE_ERR_UNSUPP;
    if (dec_exact_at(io, 0, h, 40) != CORE_OK) return CORE_ERR_UNSUPP;
    if (!memcmp(h, w64_riff, 16) && !memcmp(h + 24, "wave", 4)) {
        w64 = 1;
        pos = 40;
    } else if ((!memcmp(h, "RIFF", 4) || !memcmp(h, "RF64", 4) || !memcmp(h, "BW64", 4)) && !memcmp(h + 8, "WAVE", 4)) {
        rf64 = memcmp(h, "RIFF", 4) != 0;
        pos = 12;
    } else {
        return CORE_ERR_UNSUPP;
    }

    for (int i = 0; i < PCM_MAX_CHUNKS; i++) {
        size_t hl = w64 ? 24 : 8;
        int64_t size, body;
        char id[4];
        if (dec_exact_at(io, pos, h, hl) != CORE_OK) break;
        memcpy(id, h, 4);
        if (w64) {
            uint64_t s = dec_le64(h + 16);
            if (s < 24 || s > (uint64_t)INT64_MAX / 2) break;
            if (memcmp(h + 4, w64_tail, 12)) memset(id, 0, 4);
            size = (int64_t)s - 24;
        } else {
            size = dec_le32(h + 4);
        }
        body = pos + (int64_t)hl;
        if (!memcmp(id, "fmt ", 4)) {
            uint8_t b[40] = { 0 };
            size_t n = size < 40 ? (size_t)size : 40;
            if (dec_exact_at(io, body, b, n) != CORE_OK) return CORE_ERR_CORRUPT;
            int e = wav_fmt(b, n, &f);
            if (e) return e;
            have_fmt = 1;
        } else if (rf64 && !memcmp(id, "ds64", 4) && size >= 24) {
            uint8_t b[24];
            if (dec_exact_at(io, body, b, 24) != CORE_OK) return CORE_ERR_CORRUPT;
            uint64_t d = dec_le64(b + 8);
            if (d < (uint64_t)INT64_MAX / 2) ds64_data = (int64_t)d;
        } else if (!memcmp(id, "data", 4)) {
            f.data_pos = body;
            f.data_size = size;
            if (!w64 && size == 0xFFFFFFFFll) f.data_size = ds64_data; /* -1: to the end */
            if (!w64 && size == 0) f.data_size = -1;                   /* never finalised */
            if (have_fmt || f.data_size < 0) break;
            size = f.data_size;
        }
        int64_t step = w64 ? (size + 7) / 8 * 8 : size + (size & 1);
        if (step > INT64_MAX - body) break;
        pos = body + step;
        if (io->size >= 0 && pos >= io->size) break;
    }
    if (!have_fmt) return CORE_ERR_CORRUPT;
    return pcm_finish(io, &f, state, info);
}

/* ---- AIFF -------------------------------------------------------------- */

/* 80-bit extended float, as used for the sample rate. 0 when it is not a sane rate. */
static uint32_t aiff_rate(const uint8_t *p)
{
    int exp = (dec_be16(p) & 0x7FFF) - 16383;
    uint64_t m = dec_be64(p + 2);
    if ((p[0] & 0x80) || exp < 0 || exp > 30) return 0;
    uint64_t v = m >> (63 - exp);
    if (exp < 63 && (m >> (62 - exp) & 1)) v++;
    return v > 768000 ? 0 : (uint32_t)v;
}

static int aiff_open(const dec_io *io, void **state, dec_info *info)
{
    uint8_t h[24];
    pcm_fmt f = { .data_size = -1, .frames_limit = -1, .big = 1 };
    int have_comm = 0, aifc;
    int64_t pos = 12;

    if (!dec_seekable(io)) return CORE_ERR_UNSUPP;
    if (dec_exact_at(io, 0, h, 12) != CORE_OK || memcmp(h, "FORM", 4)) return CORE_ERR_UNSUPP;
    aifc = !memcmp(h + 8, "AIFC", 4);
    if (!aifc && memcmp(h + 8, "AIFF", 4)) return CORE_ERR_UNSUPP;

    for (int i = 0; i < PCM_MAX_CHUNKS; i++) {
        if (dec_exact_at(io, pos, h, 8) != CORE_OK) break;
        int64_t size = dec_be32(h + 4), body = pos + 8;
        if (!memcmp(h, "COMM", 4)) {
            uint8_t b[22] = { 0 };
            size_t need = aifc ? 22 : 18;
            if (size < (int64_t)need || dec_exact_at(io, body, b, need) != CORE_OK) return CORE_ERR_CORRUPT;
            f.channels = dec_be16(b);
            f.frames_limit = dec_be32(b + 2);
            f.bits = dec_be16(b + 6);
            f.rate = aiff_rate(b + 8);
            if (f.bits < 1 || f.bits > 64) return CORE_ERR_UNSUPP;
            f.bytes = (f.bits + 7) / 8;
            f.kind = K_INT;
            if (aifc) {
                const uint8_t *c = b + 18;
                if (!memcmp(c, "NONE", 4) || !memcmp(c, "twos", 4) || !memcmp(c, "in24", 4) || !memcmp(c, "in32", 4)) {
                } else if (!memcmp(c, "sowt", 4)) {
                    f.big = 0;
                } else if (!memcmp(c, "raw ", 4) && f.bytes == 1) {
                    f.kind = K_UINT8;
                } else if (!memcmp(c, "fl32", 4) || !memcmp(c, "FL32", 4)) {
                    f.kind = K_FLOAT; f.bytes = 4;
                } else if (!memcmp(c, "fl64", 4) || !memcmp(c, "FL64", 4)) {
                    f.kind = K_FLOAT; f.bytes = 8;
                } else if (!memcmp(c, "alaw", 4) || !memcmp(c, "ALAW", 4)) {
                    f.kind = K_ALAW; f.bytes = 1;
                } else if (!memcmp(c, "ulaw", 4) || !memcmp(c, "ULAW", 4)) {
                    f.kind = K_ULAW; f.bytes = 1;
                } else {
                    return CORE_ERR_UNSUPP;
                }
            }
            have_comm = 1;
        } else if (!memcmp(h, "SSND", 4)) {
            uint8_t b[8];
            if (size < 8 || dec_exact_at(io, body, b, 8) != CORE_OK) return CORE_ERR_CORRUPT;
            int64_t off = dec_be32(b);
            if (off > size - 8) return CORE_ERR_CORRUPT;
            f.data_pos = body + 8 + off;
            f.data_size = size - 8 - off;
        }
        if (have_comm && f.data_pos) break;
        pos = body + size + (size & 1);
        if (io->size >= 0 && pos >= io->size) break;
    }
    if (!have_comm) return CORE_ERR_CORRUPT;
    if (!f.data_pos) {
        if (f.frames_limit != 0) return CORE_ERR_CORRUPT;
        f.data_pos = pos;
        f.data_size = 0;
    }
    return pcm_finish(io, &f, state, info);
}

/* ---- samples ------------------------------------------------------------ */

static int32_t g711_alaw(uint8_t a)
{
    a ^= 0x55;
    int t = (a & 0x0F) << 4, seg = (a & 0x70) >> 4;
    t += seg ? 0x108 : 8;
    if (seg > 1) t <<= seg - 1;
    return (a & 0x80) ? t : -t;
}

static int32_t g711_ulaw(uint8_t u)
{
    u = (uint8_t)~u;
    int t = ((u & 0x0F) << 3) + 0x84;
    t <<= (u & 0x70) >> 4;
    return (u & 0x80) ? 0x84 - t : t - 0x84;
}

static int32_t float_to_s32(double v)
{
    if (!(v == v)) return 0; /* NaN is silence, never full scale */
    v *= 2147483648.0;
    if (v >= 2147483647.0) return INT32_MAX;
    if (v <= -2147483648.0) return INT32_MIN;
    return (int32_t)(v < 0 ? v - 0.5 : v + 0.5); /* to nearest */
}

static void pcm_convert(const pcm *p, const uint8_t *s, int32_t *d, size_t n)
{
    uint32_t w = p->bytes;
    for (size_t i = 0; i < n; i++, s += w) {
        uint32_t u = 0;
        switch (p->kind) {
        case K_UINT8: d[i] = (int32_t)((uint32_t)(s[0] ^ 0x80u) << 24); break;
        case K_ALAW:  d[i] = g711_alaw(s[0]) * 65536; break;
        case K_ULAW:  d[i] = g711_ulaw(s[0]) * 65536; break;
        case K_FLOAT:
            if (w == 4) {
                float v; uint32_t x = p->big ? dec_be32(s) : dec_le32(s);
                memcpy(&v, &x, 4);
                d[i] = float_to_s32((double)v);
            } else {
                double v; uint64_t x = p->big ? dec_be64(s) : dec_le64(s);
                memcpy(&v, &x, 8);
                d[i] = float_to_s32(v);
            }
            break;
        default:
            if (p->big) for (uint32_t k = 0; k < w; k++) u |= (uint32_t)s[k] << (24 - 8 * k);
            else        for (uint32_t k = 0; k < w; k++) u |= (uint32_t)s[k] << (32 - 8 * w + 8 * k);
            d[i] = (int32_t)u;
        }
    }
}

static int pcm_read(void *state, void *dst, int max_frames)
{
    pcm *p = state;
    if (!p || !dst || max_frames <= 0) return CORE_ERR_ARG;
    int64_t left = p->frames - p->pos;
    if (left > max_frames) left = max_frames;
    if (left <= 0) return 0;
    size_t want = (size_t)left, done = 0, per = PCM_BUF / p->align;
    if (p->io.seek(p->io.ctx, p->data_pos + p->pos * p->align) < 0) return CORE_ERR_IO;
    while (done < want) {
        size_t n = want - done < per ? want - done : per;
        int64_t r = dec_io_full(&p->io, p->buf, n * p->align);
        if (r < 0) return done ? (int)done : CORE_ERR_IO;
        size_t got = (size_t)r / p->align;
        pcm_convert(p, p->buf, (int32_t *)dst + done * p->channels, got * p->channels);
        done += got;
        p->pos += (int64_t)got;
        if (got < n) break;
    }
    return (int)done;
}

static int pcm_seek(void *state, int64_t frame)
{
    pcm *p = state;
    if (!p || frame < 0) return CORE_ERR_ARG;
    p->pos = frame < p->frames ? frame : p->frames;
    return CORE_OK;
}

static void pcm_close(void *state) { free(state); }

static int wav_probe(const uint8_t *h, size_t n, const char *ext)
{
    if (n >= 12 && (!memcmp(h, "RIFF", 4) || !memcmp(h, "RF64", 4) || !memcmp(h, "BW64", 4)) && !memcmp(h + 8, "WAVE", 4)) return 90;
    if (n >= 16 && !memcmp(h, w64_riff, 16)) return 100;
    return ext && (!strcmp(ext, "wav") || !strcmp(ext, "wave") || !strcmp(ext, "w64")) ? 10 : 0;
}

static int aiff_probe(const uint8_t *h, size_t n, const char *ext)
{
    if (n >= 12 && !memcmp(h, "FORM", 4) && (!memcmp(h + 8, "AIFF", 4) || !memcmp(h + 8, "AIFC", 4))) return 100;
    return ext && (!strcmp(ext, "aif") || !strcmp(ext, "aiff") || !strcmp(ext, "aifc")) ? 10 : 0;
}

const dec_ops dec_wav_ops = { "wav", wav_probe, wav_open, pcm_read, pcm_seek, pcm_close };
const dec_ops dec_aiff_ops = { "aiff", aiff_probe, aiff_open, pcm_read, pcm_seek, pcm_close };

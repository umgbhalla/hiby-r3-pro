/* dsd_file.c - DSF and DFF (DSDIFF) readers, stereo DSD64/128/256. Owner: core/dsd.
 * Output is SAMPLE_DSD8: one byte per channel per frame, oldest sample in the top bit.
 * read() fills max_frames unless the file ends, so a caller that asks for a multiple of
 * 32 (the largest step dsd2pcm_run needs) gets one until the last block, which it pads
 * with DSD_IDLE. Files are hostile input. */
#include <stdlib.h>
#include <string.h>

#include "dsd.h"

#define BLOCK 4096          /* DSF: bytes of one channel before the other */
#define GROUP (2 * BLOCK)
#define MAX_CHUNKS 256      /* DFF: chunks looked at before the sound data */
#define LIMIT ((uint64_t)1 << 56) /* no real file; keeps all sums inside int64 */

typedef struct dsd_file {
    dec_io   io;
    int64_t  data;    /* file offset of the sound data */
    int64_t  frames;
    int64_t  pos;     /* next frame to return */
    int64_t  at;      /* file offset of io, -1 when unknown */
    int64_t  group;   /* DSF: group in buf, -1 none */
    int      valid;   /* DSF: frames usable in buf */
    int      tail;    /* DSF: used bits of the last byte, 0 when all 8 */
    int      lsb;     /* DSF: oldest sample is in the low bit */
    uint8_t *buf;     /* DSF: one group. DFF: NULL */
} dsd_file;

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }

static int rate_ok(uint32_t r) { return r == 2822400u || r == 5644800u || r == 11289600u; }

static uint8_t reverse8(uint8_t b)
{
    b = (uint8_t)((b & 0xF0) >> 4 | (b & 0x0F) << 4);
    b = (uint8_t)((b & 0xCC) >> 2 | (b & 0x33) << 2);
    return (uint8_t)((b & 0xAA) >> 1 | (b & 0x55) << 1);
}

/* ---- positioning and exact reads ---- */

static int go(dsd_file *f, int64_t to)
{
    if (f->at == to) return CORE_OK;
    if (f->io.seek) {
        if (f->io.seek(f->io.ctx, to) < 0) { f->at = -1; return CORE_ERR_IO; }
        f->at = to;
        return CORE_OK;
    }
    if (f->at < 0 || to < f->at) return CORE_ERR_UNSUPP;
    while (f->at < to) { /* a stream: skip forward by reading */
        uint8_t junk[512];
        size_t n = to - f->at < (int64_t)sizeof junk ? (size_t)(to - f->at) : sizeof junk;
        int64_t r = dec_io_full(&f->io, junk, n);
        if (r < 0) { f->at = -1; return CORE_ERR_IO; }
        f->at += r;
        if ((size_t)r < n) return CORE_ERR_CORRUPT;
    }
    return CORE_OK;
}

static int64_t take(dsd_file *f, void *dst, size_t n)
{
    int64_t r = dec_io_full(&f->io, dst, n);
    if (r < 0) { f->at = -1; return CORE_ERR_IO; }
    f->at += r;
    return r;
}

/* Header bytes: all of them or an error. */
static int need(dsd_file *f, void *dst, size_t n)
{
    int64_t r = take(f, dst, n);
    if (r < 0) return (int)r;
    return (size_t)r == n ? CORE_OK : CORE_ERR_CORRUPT;
}

#define TRY(x) do { int e_ = (x); if (e_ < 0) return e_; } while (0)

/* ---- headers ---- */

static int parse_dsf(dsd_file *f, uint32_t *rate)
{
    uint8_t h[52];
    TRY(need(f, h, 28));
    if (memcmp(h, "DSD ", 4) || le64(h + 4) != 28) return CORE_ERR_UNSUPP;
    TRY(need(f, h, 52));
    uint64_t fmt_size = le64(h + 4);
    if (memcmp(h, "fmt ", 4) || fmt_size < 52 || fmt_size > 4096) return CORE_ERR_CORRUPT;
    uint32_t version = le32(h + 12), id = le32(h + 16), channels = le32(h + 24);
    uint32_t bits = le32(h + 32), block = le32(h + 44);
    uint64_t samples = le64(h + 36);
    *rate = le32(h + 28);
    if (version != 1 || id != 0 || channels != 2 || !rate_ok(*rate)) return CORE_ERR_UNSUPP;
    if ((bits != 1 && bits != 8) || block != BLOCK) return CORE_ERR_UNSUPP;
    TRY(go(f, 28 + (int64_t)fmt_size));
    TRY(need(f, h, 12));
    uint64_t size = le64(h + 4);
    if (memcmp(h, "data", 4) || size < 12 || size > LIMIT) return CORE_ERR_CORRUPT;

    f->data = f->at;
    int64_t avail = (int64_t)size - 12;
    if (f->io.size >= 0 && avail > f->io.size - f->data) avail = f->io.size - f->data;
    if (avail < 0) return CORE_ERR_CORRUPT;
    int64_t rem = avail % GROUP;
    int64_t room = avail / GROUP * BLOCK + (rem > BLOCK ? rem - BLOCK : 0);
    uint64_t want = samples / 8 + (samples % 8 != 0);
    if (want <= (uint64_t)room) {
        f->frames = (int64_t)want;
        f->tail = (int)(samples % 8);
    } else {
        f->frames = room; /* truncated file: play what is there */
    }
    f->lsb = bits == 1;
    return CORE_OK;
}

/* The PROP chunk of a DFF: "SND " and then sub-chunks, all inside size bytes. */
static int parse_prop(dsd_file *f, int64_t end, uint32_t *rate, uint32_t *channels, int *cmpr)
{
    uint8_t h[12];
    if (end - f->at < 4) return CORE_ERR_CORRUPT;
    TRY(need(f, h, 4));
    if (memcmp(h, "SND ", 4)) return CORE_OK; /* some other property set */
    for (int i = 0; i < MAX_CHUNKS && end - f->at >= 12; i++) {
        TRY(need(f, h, 12));
        uint64_t size = be64(h + 4);
        if (size > (uint64_t)(end - f->at)) return CORE_ERR_CORRUPT;
        int64_t next = f->at + (int64_t)size + (int64_t)(size & 1);
        uint8_t v[4];
        if (!memcmp(h, "FS  ", 4)) {
            if (size < 4) return CORE_ERR_CORRUPT;
            TRY(need(f, v, 4));
            *rate = be32(v);
        } else if (!memcmp(h, "CHNL", 4)) {
            if (size < 2) return CORE_ERR_CORRUPT;
            TRY(need(f, v, 2));
            *channels = be16(v);
        } else if (!memcmp(h, "CMPR", 4)) {
            if (size < 4) return CORE_ERR_CORRUPT;
            TRY(need(f, v, 4));
            *cmpr = !memcmp(v, "DSD ", 4) ? 1 : 2; /* 2: DST or unknown */
        }
        if (next >= end) break;
        TRY(go(f, next));
    }
    return CORE_OK;
}

static int parse_dff(dsd_file *f, uint32_t *rate)
{
    uint8_t h[16];
    TRY(need(f, h, 16));
    if (memcmp(h, "FRM8", 4) || memcmp(h + 12, "DSD ", 4)) return CORE_ERR_UNSUPP;
    uint64_t form = be64(h + 4);
    if (form < 4 || form > LIMIT) return CORE_ERR_CORRUPT;
    int64_t end = 12 + (int64_t)form;
    if (f->io.size >= 0 && end > f->io.size) end = f->io.size;

    uint32_t channels = 0;
    int cmpr = 0;
    *rate = 0;
    for (int i = 0; i < MAX_CHUNKS && end - f->at >= 12; i++) {
        TRY(need(f, h, 12));
        uint64_t size = be64(h + 4);
        if (!memcmp(h, "DSD ", 4)) {
            if (!*rate || !channels) return CORE_ERR_CORRUPT;
            if (cmpr == 2 || channels != 2 || !rate_ok(*rate)) return CORE_ERR_UNSUPP;
            f->data = f->at;
            uint64_t room = (uint64_t)(end - f->at);
            f->frames = (int64_t)((size < room ? size : room) / 2);
            return CORE_OK;
        }
        if (!memcmp(h, "DST ", 4)) return CORE_ERR_UNSUPP;
        if (size > (uint64_t)(end - f->at)) return CORE_ERR_CORRUPT;
        int64_t next = f->at + (int64_t)size + (int64_t)(size & 1);
        if (!memcmp(h, "PROP", 4))
            TRY(parse_prop(f, f->at + (int64_t)size, rate, &channels, &cmpr));
        if (next >= end) break;
        TRY(go(f, next));
    }
    return CORE_ERR_CORRUPT; /* no sound data */
}

static void dsd_close(void *state)
{
    dsd_file *f = state;
    if (!f) return;
    free(f->buf);
    free(f);
}

static int open_any(const dec_io *io, void **state, dec_info *info, int dsf)
{
    if (!io || !io->read || !state || !info) return CORE_ERR_ARG;
    *state = NULL;
    dsd_file *f = calloc(1, sizeof *f);
    if (!f) return CORE_ERR_NOMEM;
    f->io = *io;
    f->group = -1;
    uint32_t rate = 0;
    int e = dsf ? parse_dsf(f, &rate) : parse_dff(f, &rate);
    if (e == CORE_OK && f->frames <= 0) e = CORE_ERR_CORRUPT;
    if (e == CORE_OK && dsf && !(f->buf = malloc(GROUP))) e = CORE_ERR_NOMEM;
    if (e < 0) { dsd_close(f); return e; }

    memset(info, 0, sizeof *info);
    info->codec = CODEC_DSD;
    info->fmt.rate = rate;
    info->fmt.channels = 2;
    info->fmt.bits = 1;
    info->fmt.sample = SAMPLE_DSD8;
    info->frames = f->frames;
    info->bitrate = rate * 2u;
    info->exact_seek = io->seek != NULL;
    *state = f;
    return CORE_OK;
}

static int dsf_open(const dec_io *io, void **s, dec_info *i) { return open_any(io, s, i, 1); }
static int dff_open(const dec_io *io, void **s, dec_info *i) { return open_any(io, s, i, 0); }

/* ---- data ---- */

static int dsf_read(void *state, void *dst, int max_frames)
{
    dsd_file *f = state;
    uint8_t *out = dst;
    if (!f || !dst || max_frames < 0) return CORE_ERR_ARG;
    int done = 0;
    while (done < max_frames && f->pos < f->frames) {
        int64_t group = f->pos / BLOCK;
        int off = (int)(f->pos % BLOCK);
        if (group != f->group) {
            f->group = -1;
            int e = go(f, f->data + group * GROUP);
            int64_t got = e < 0 ? e : take(f, f->buf, GROUP);
            if (got < 0) return done ? done : (int)got;
            f->group = group;
            f->valid = got > BLOCK ? (int)(got - BLOCK) : 0;
        }
        if (off >= f->valid) { /* the file is shorter than it said */
            f->frames = f->pos;
            f->tail = 0;
            break;
        }
        int n = f->valid - off;
        if (n > max_frames - done) n = max_frames - done;
        if (n > f->frames - f->pos) n = (int)(f->frames - f->pos);
        const uint8_t *l = f->buf + off, *r = f->buf + BLOCK + off;
        uint8_t *o = out + 2 * (size_t)done;
        for (int i = 0; i < n; i++) {
            o[2 * i]     = f->lsb ? reverse8(l[i]) : l[i];
            o[2 * i + 1] = f->lsb ? reverse8(r[i]) : r[i];
        }
        f->pos += n;
        done += n;
        if (f->tail && f->pos == f->frames) { /* the unused bits become DSD silence */
            uint8_t keep = (uint8_t)(0xFFu << (8 - f->tail));
            for (int c = 0; c < 2; c++)
                o[2 * (n - 1) + c] = (uint8_t)((o[2 * (n - 1) + c] & keep) | (DSD_IDLE & (uint8_t)~keep));
        }
    }
    return done;
}

static int dff_read(void *state, void *dst, int max_frames)
{
    dsd_file *f = state;
    if (!f || !dst || max_frames < 0) return CORE_ERR_ARG;
    if (max_frames > 1 << 24) max_frames = 1 << 24;
    int64_t n = f->frames - f->pos;
    if (n > max_frames) n = max_frames;
    if (n <= 0) return 0;
    TRY(go(f, f->data + f->pos * 2));
    int64_t got = take(f, dst, (size_t)n * 2);
    if (got < 0) return (int)got;
    if (got / 2 < n) f->frames = f->pos + got / 2; /* truncated */
    f->pos += got / 2;
    return (int)(got / 2);
}

static int dsd_seek(void *state, int64_t frame)
{
    dsd_file *f = state;
    if (!f || frame < 0) return CORE_ERR_ARG;
    if (frame > f->frames) frame = f->frames;
    if (!f->io.seek && frame != f->pos) return CORE_ERR_UNSUPP;
    f->pos = frame; /* the file moves at the next read */
    return CORE_OK;
}

/* ---- probe and table ---- */

static int dsf_probe(const uint8_t *head, size_t n, const char *ext)
{
    if (head && n >= 12 && !memcmp(head, "DSD ", 4) && le64(head + 4) == 28) return 100;
    return ext && !strcmp(ext, "dsf") ? 10 : 0;
}

static int dff_probe(const uint8_t *head, size_t n, const char *ext)
{
    if (head && n >= 16 && !memcmp(head, "FRM8", 4) && !memcmp(head + 12, "DSD ", 4)) return 100;
    return ext && !strcmp(ext, "dff") ? 10 : 0;
}

static const dec_ops dsf_ops = { "dsf", dsf_probe, dsf_open, dsf_read, dsd_seek, dsd_close };
static const dec_ops dff_ops = { "dff", dff_probe, dff_open, dff_read, dsd_seek, dsd_close };

const dec_ops *const dec_dsd[] = { &dsf_ops, &dff_ops, NULL };

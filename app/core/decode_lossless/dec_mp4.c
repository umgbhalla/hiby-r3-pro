/* dec_mp4.c - the M4A/MP4 reader of mp4.h. Sample tables are read through small windows. */
#include "mp4.h"
#include "dec_util.h"
#include <stdlib.h>

#define MP4_MAX_BOXES   4096u      /* per level */
#define MP4_MAX_PACKETS (1u << 24)
#define MP4_MAX_PACKET  (1u << 20)
#define MP4_MAX_RUNS    (1u << 20)
#define MP4_CONFIG      64

#define TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

typedef struct box { uint32_t type; int64_t start, body, end; } box;

typedef struct window { int64_t pos; size_t len; uint8_t b[512]; } window;

struct mp4_file {
    dec_io   io;
    uint32_t packets, fixed_size, field_bits; /* stsz / stz2 */
    int64_t  sizes_pos, chunks_pos, stsc_pos;
    uint32_t chunks, runs, chunk_wide;
    /* cursor: the packet after the last one read */
    uint32_t cur_packet, cur_run, cur_run_packet, cur_chunk, cur_in_chunk;
    int64_t  cur_off;
    uint8_t  cur_ok;
    window   wsize, wchunk, wrun;
    uint8_t  config[MP4_CONFIG];
};

/* The box at pos inside [pos, end). */
static int box_at(const dec_io *io, int64_t pos, int64_t end, box *b)
{
    uint8_t h[16];
    if (pos < 0 || end - pos < 8 || dec_exact_at(io, pos, h, 8) != CORE_OK) return 0;
    uint64_t size = dec_be32(h);
    int64_t hl = 8;
    b->type = dec_be32(h + 4);
    if (size == 1) {
        if (end - pos < 16 || dec_exact_at(io, pos + 8, h + 8, 8) != CORE_OK) return 0;
        size = dec_be64(h + 8);
        hl = 16;
    } else if (size == 0) {
        size = (uint64_t)(end - pos);
    }
    if (size < (uint64_t)hl) return 0;
    b->start = pos;
    b->body = pos + hl;
    b->end = size > (uint64_t)(end - pos) ? end : pos + (int64_t)size; /* truncated: cut */
    return 1;
}

static int find_box(const dec_io *io, int64_t pos, int64_t end, uint32_t type, box *out)
{
    for (uint32_t i = 0; i < MP4_MAX_BOXES && box_at(io, pos, end, out); i++) {
        if (out->type == type) return 1;
        pos = out->end;
    }
    return 0;
}

/* n bytes at pos, through window w. NULL when the file does not have them. */
static const uint8_t *win(mp4_file *f, window *w, int64_t pos, size_t n)
{
    if (pos < w->pos || pos + (int64_t)n > w->pos + (int64_t)w->len) {
        int64_t r = dec_read_at(&f->io, pos, w->b, sizeof w->b);
        w->pos = pos;
        w->len = r > 0 ? (size_t)r : 0;
        if (w->len < n) return NULL;
    }
    return w->b + (pos - w->pos);
}

static int64_t packet_size(mp4_file *f, uint32_t i)
{
    if (f->fixed_size) return f->fixed_size;
    const uint8_t *p;
    if (f->field_bits == 32) {
        p = win(f, &f->wsize, f->sizes_pos + (int64_t)i * 4, 4);
        return p ? (int64_t)dec_be32(p) : -1;
    }
    if (f->field_bits == 16) {
        p = win(f, &f->wsize, f->sizes_pos + (int64_t)i * 2, 2);
        return p ? dec_be16(p) : -1;
    }
    if (f->field_bits == 8) {
        p = win(f, &f->wsize, f->sizes_pos + i, 1);
        return p ? p[0] : -1;
    }
    p = win(f, &f->wsize, f->sizes_pos + i / 2, 1);
    return p ? (i & 1 ? p[0] & 15 : p[0] >> 4) : -1;
}

static int64_t chunk_offset(mp4_file *f, uint32_t c)
{
    size_t w = f->chunk_wide ? 8 : 4;
    const uint8_t *p = win(f, &f->wchunk, f->chunks_pos + (int64_t)c * (int64_t)w, w);
    if (!p) return -1;
    uint64_t v = f->chunk_wide ? dec_be64(p) : dec_be32(p);
    return v > (uint64_t)INT64_MAX / 2 ? -1 : (int64_t)v;
}

/* first chunk (0-based), packets per chunk and end chunk of run r */
static int run_at(mp4_file *f, uint32_t r, uint32_t *first, uint32_t *per, uint32_t *end)
{
    size_t n = r + 1 < f->runs ? 24 : 12;
    const uint8_t *p = win(f, &f->wrun, f->stsc_pos + (int64_t)r * 12, n);
    if (!p) return 0;
    uint32_t a = dec_be32(p), b = n == 24 ? dec_be32(p + 12) : f->chunks + 1;
    if (a < 1 || b <= a || a > f->chunks) return 0;
    if (b > f->chunks + 1) b = f->chunks + 1;
    *first = a - 1;
    *end = b - 1;
    *per = dec_be32(p + 4);
    return *per != 0;
}

/* Puts the cursor on packet i. */
static int locate(mp4_file *f, uint32_t i)
{
    if (f->cur_ok && f->cur_packet == i) return CORE_OK;
    uint32_t r = 0, base = 0, first, per, end;
    /* the run of the last packet found is a good place to start: they are in order */
    if (i >= f->cur_run_packet) { r = f->cur_run; base = f->cur_run_packet; }
    f->cur_ok = 0;
    for (; r < f->runs; r++) {
        if (!run_at(f, r, &first, &per, &end)) return CORE_ERR_CORRUPT;
        uint64_t n = (uint64_t)(end - first) * per;
        if (i - base < n) break;
        base += (uint32_t)n; /* n <= i - base, so it fits */
    }
    if (r == f->runs) return CORE_ERR_CORRUPT;
    uint32_t chunk = first + (i - base) / per, k = (i - base) % per;
    int64_t off = chunk_offset(f, chunk);
    if (off < 0) return CORE_ERR_CORRUPT;
    for (uint32_t j = i - k; j < i; j++) {
        int64_t s = packet_size(f, j);
        if (s < 0 || s > MP4_MAX_PACKET) return CORE_ERR_CORRUPT;
        off += s;
    }
    f->cur_packet = i;
    f->cur_run = r;
    f->cur_run_packet = base;
    f->cur_chunk = chunk;
    f->cur_in_chunk = k;
    f->cur_off = off;
    f->cur_ok = 1;
    return CORE_OK;
}

int mp4_read(mp4_file *f, uint32_t i, uint8_t *dst, size_t max)
{
    if (!f || !dst || i >= f->packets) return CORE_ERR_ARG;
    int e = locate(f, i);
    if (e) return e;
    int64_t size = packet_size(f, i);
    if (size < 0 || size > MP4_MAX_PACKET || (size_t)size > max) return CORE_ERR_CORRUPT;
    e = dec_exact_at(&f->io, f->cur_off, dst, (size_t)size);
    if (e) return e;
    uint32_t first, per, end;
    if (!run_at(f, f->cur_run, &first, &per, &end)) { f->cur_ok = 0; return (int)size; }
    if (f->cur_in_chunk + 1 < per && i + 1 < f->packets) {
        f->cur_packet = i + 1;
        f->cur_in_chunk++;
        f->cur_off += size;
    } else {
        f->cur_ok = 0; /* next chunk: locate() reads its offset */
    }
    return (int)size;
}

/* One descriptor of an esds box: tag, then a length of up to 4 bytes. */
static int descr(const uint8_t *b, size_t n, size_t *pos, uint8_t *tag, size_t *len)
{
    size_t p = *pos, l = 0;
    if (p >= n) return 0;
    *tag = b[p++];
    for (int i = 0; i < 4; i++) {
        if (p >= n) return 0;
        uint8_t c = b[p++];
        l = l << 7 | (c & 127);
        if (!(c & 128)) break;
    }
    *pos = p;
    *len = l;
    return 1;
}

static void parse_esds(mp4_file *f, const box *bx, mp4_info *info)
{
    uint8_t b[256], tag;
    size_t n = (size_t)(bx->end - bx->body), pos = 4, len;
    if (n > sizeof b) n = sizeof b;
    if (n < 5 || dec_exact_at(&f->io, bx->body, b, n) != CORE_OK) return;
    if (!descr(b, n, &pos, &tag, &len) || tag != 3 || pos + 3 > n) return;
    uint8_t flags = b[pos + 2];
    pos += 3;
    if (flags & 0x80) pos += 2;
    if (flags & 0x40) { if (pos >= n) return; pos += 1u + b[pos]; }
    if (flags & 0x20) pos += 2;
    if (!descr(b, n, &pos, &tag, &len) || tag != 4 || pos + 13 > n) return;
    uint8_t oti = b[pos];
    if (oti != 0x40 && (oti < 0x66 || oti > 0x68)) return; /* not AAC */
    pos += 13;
    if (!descr(b, n, &pos, &tag, &len) || tag != 5 || len == 0 || len > MP4_CONFIG || len > n - pos) return;
    memcpy(f->config, b + pos, len);
    info->codec = CODEC_AAC;
    info->config = f->config;
    info->config_size = len;
}

static void parse_stsd(mp4_file *f, const box *stsd, mp4_info *info)
{
    box entry, child, sub;
    uint8_t h[28];
    if (!box_at(&f->io, stsd->body + 8, stsd->end, &entry)) return;
    if (entry.end - entry.body < 28 || dec_exact_at(&f->io, entry.body, h, 28) != CORE_OK) return;
    uint32_t version = dec_be16(h + 8);
    uint32_t ch = dec_be16(h + 16), bits = dec_be16(h + 18);
    info->channels = ch <= 8 ? (uint8_t)ch : 0;
    info->bits = bits <= 32 ? (uint8_t)bits : 0;
    info->rate = dec_be16(h + 24);
    int64_t kids = entry.body + 28 + (version == 1 ? 16 : version == 2 ? 36 : 0); /* QuickTime */

    if (entry.type == TAG('a','l','a','c')) {
        if (!find_box(&f->io, kids, entry.end, TAG('a','l','a','c'), &child)) {
            if (!find_box(&f->io, kids, entry.end, TAG('w','a','v','e'), &sub) ||
                !find_box(&f->io, sub.body, sub.end, TAG('a','l','a','c'), &child)) return;
        }
        /* version and flags, then the 24-byte ALACSpecificConfig */
        if (child.end - child.body < 28 || dec_exact_at(&f->io, child.body + 4, f->config, 24) != CORE_OK) return;
        info->codec = CODEC_ALAC;
        info->config = f->config;
        info->config_size = 24;
        info->bits = f->config[5];
        info->channels = f->config[9];
        info->rate = dec_be32(f->config + 20);
    } else if (entry.type == TAG('m','p','4','a')) {
        if (find_box(&f->io, kids, entry.end, TAG('e','s','d','s'), &child) ||
            (find_box(&f->io, kids, entry.end, TAG('w','a','v','e'), &sub) &&
             find_box(&f->io, sub.body, sub.end, TAG('e','s','d','s'), &child)))
            parse_esds(f, &child, info);
    }
}

static uint64_t hex_field(const char **s, const char *end)
{
    uint64_t v = 0;
    while (*s < end && **s == ' ') (*s)++;
    for (int i = 0; i < 16 && *s < end; i++, (*s)++) {
        char c = **s;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
              : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = v << 4 | (uint64_t)d;
    }
    return v;
}

/* iTunSMPB, a "----" item: " 00000000 <delay> <padding> <length> ..." */
static int parse_smpb(mp4_file *f, const box *ilst, uint64_t *delay, uint64_t *length)
{
    box item, name, data;
    int64_t pos = ilst->body;
    for (uint32_t i = 0; i < MP4_MAX_BOXES && box_at(&f->io, pos, ilst->end, &item); i++, pos = item.end) {
        char n[12], text[128];
        if (item.type != TAG('-','-','-','-')) continue;
        if (!find_box(&f->io, item.body, item.end, TAG('n','a','m','e'), &name) || name.end - name.body != 12) continue;
        if (dec_exact_at(&f->io, name.body, n, 12) != CORE_OK || memcmp(n + 4, "iTunSMPB", 8)) continue;
        if (!find_box(&f->io, item.body, item.end, TAG('d','a','t','a'), &data)) return 0;
        int64_t len = data.end - data.body - 8;
        if (len <= 0) return 0;
        if (len > (int64_t)sizeof text) len = sizeof text;
        if (dec_exact_at(&f->io, data.body + 8, text, (size_t)len) != CORE_OK) return 0;
        const char *s = text, *e = text + len;
        (void)hex_field(&s, e);
        *delay = hex_field(&s, e);
        (void)hex_field(&s, e);
        *length = hex_field(&s, e);
        return *length != 0;
    }
    return 0;
}

static uint32_t full_box_u32(const dec_io *io, const box *b, int64_t off)
{
    uint8_t h[4];
    if (b->end - b->body < off + 4 || dec_exact_at(io, b->body + off, h, 4) != CORE_OK) return 0;
    return dec_be32(h);
}

static uint32_t timescale_of(const dec_io *io, const box *b) /* mvhd or mdhd */
{
    uint8_t v;
    if (dec_exact_at(io, b->body, &v, 1) != CORE_OK) return 0;
    return full_box_u32(io, b, v == 1 ? 20 : 12);
}

static int table_fits(const box *b, int64_t head, uint64_t bytes)
{
    int64_t room = b->end - b->body - head;
    return room >= 0 && bytes <= (uint64_t)room;
}

static int parse_tables(mp4_file *f, const box *stbl, mp4_info *info, uint64_t *duration)
{
    const dec_io *io = &f->io;
    box stsd, stts, stsc, stsz, stco;
    if (!find_box(io, stbl->body, stbl->end, TAG('s','t','s','d'), &stsd)) return CORE_ERR_CORRUPT;
    parse_stsd(f, &stsd, info);

    if (!find_box(io, stbl->body, stbl->end, TAG('s','t','s','c'), &stsc)) return CORE_ERR_CORRUPT;
    f->runs = full_box_u32(io, &stsc, 4);
    f->stsc_pos = stsc.body + 8;
    if (f->runs < 1 || f->runs > MP4_MAX_RUNS || !table_fits(&stsc, 8, (uint64_t)f->runs * 12)) return CORE_ERR_CORRUPT;

    if (find_box(io, stbl->body, stbl->end, TAG('s','t','s','z'), &stsz)) {
        f->fixed_size = full_box_u32(io, &stsz, 4);
        f->packets = full_box_u32(io, &stsz, 8);
        f->field_bits = 32;
    } else if (find_box(io, stbl->body, stbl->end, TAG('s','t','z','2'), &stsz)) {
        f->field_bits = full_box_u32(io, &stsz, 4) & 255;
        f->packets = full_box_u32(io, &stsz, 8);
        if (f->field_bits != 4 && f->field_bits != 8 && f->field_bits != 16) return CORE_ERR_CORRUPT;
    } else {
        return CORE_ERR_CORRUPT;
    }
    f->sizes_pos = stsz.body + 12;
    if (f->packets < 1 || f->packets > MP4_MAX_PACKETS || f->fixed_size > MP4_MAX_PACKET) return CORE_ERR_CORRUPT;
    if (!f->fixed_size && !table_fits(&stsz, 12, ((uint64_t)f->packets * f->field_bits + 7) / 8)) return CORE_ERR_CORRUPT;

    if (!find_box(io, stbl->body, stbl->end, TAG('s','t','c','o'), &stco)) {
        if (!find_box(io, stbl->body, stbl->end, TAG('c','o','6','4'), &stco)) return CORE_ERR_CORRUPT;
        f->chunk_wide = 1;
    }
    f->chunks = full_box_u32(io, &stco, 4);
    f->chunks_pos = stco.body + 8;
    if (f->chunks < 1 || f->chunks > MP4_MAX_PACKETS ||
        !table_fits(&stco, 8, (uint64_t)f->chunks * (f->chunk_wide ? 8u : 4u))) return CORE_ERR_CORRUPT;

    if (!find_box(io, stbl->body, stbl->end, TAG('s','t','t','s'), &stts)) return CORE_ERR_CORRUPT;
    uint32_t n = full_box_u32(io, &stts, 4);
    if (n < 1 || n > MP4_MAX_RUNS || !table_fits(&stts, 8, (uint64_t)n * 8)) return CORE_ERR_CORRUPT;
    uint64_t total = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = win(f, &f->wrun, stts.body + 8 + (int64_t)i * 8, 8);
        if (!p) return CORE_ERR_CORRUPT;
        uint32_t count = dec_be32(p), delta = dec_be32(p + 4);
        if (i == 0) info->frames_per_packet = delta;
        total += (uint64_t)count * delta;
        if (total > (uint64_t)1 << 50) return CORE_ERR_CORRUPT;
    }
    f->wrun.len = 0;
    *duration = total;

    uint32_t max = f->fixed_size;
    if (!max) {
        for (uint32_t i = 0; i < f->packets; i++) {
            int64_t s = packet_size(f, i);
            if (s < 0 || s > MP4_MAX_PACKET) return CORE_ERR_CORRUPT;
            if ((uint32_t)s > max) max = (uint32_t)s;
        }
    }
    info->packets = f->packets;
    info->max_packet = max;
    return CORE_OK;
}

int mp4_open(mp4_file **out, const dec_io *io, mp4_info *info)
{
    if (!out || !info || !dec_seekable(io)) return CORE_ERR_ARG;
    *out = NULL;
    memset(info, 0, sizeof *info);

    int64_t end = io->size >= 0 ? io->size : INT64_MAX / 2;
    box b, moov, trak, mdia, hdlr, minf, stbl, x, y;
    if (!box_at(io, 0, end, &b) || (b.type != TAG('f','t','y','p') && b.type != TAG('m','o','o','v')))
        return CORE_ERR_UNSUPP;
    if (!find_box(io, 0, end, TAG('m','o','o','v'), &moov)) return CORE_ERR_CORRUPT;

    uint32_t movie_scale = 0, media_scale = 0;
    if (find_box(io, moov.body, moov.end, TAG('m','v','h','d'), &x)) movie_scale = timescale_of(io, &x);

    int found = 0;
    int64_t pos = moov.body;
    for (uint32_t i = 0; i < 64 && find_box(io, pos, moov.end, TAG('t','r','a','k'), &trak); i++, pos = trak.end) {
        if (!find_box(io, trak.body, trak.end, TAG('m','d','i','a'), &mdia)) continue;
        if (!find_box(io, mdia.body, mdia.end, TAG('h','d','l','r'), &hdlr)) continue;
        if (full_box_u32(io, &hdlr, 8) != TAG('s','o','u','n')) continue;
        if (!find_box(io, mdia.body, mdia.end, TAG('m','i','n','f'), &minf)) continue;
        if (!find_box(io, minf.body, minf.end, TAG('s','t','b','l'), &stbl)) continue;
        if (find_box(io, mdia.body, mdia.end, TAG('m','d','h','d'), &x)) media_scale = timescale_of(io, &x);
        found = 1;
        break;
    }
    if (!found) return CORE_ERR_UNSUPP;

    mp4_file *f = calloc(1, sizeof *f);
    if (!f) return CORE_ERR_NOMEM;
    f->io = *io;
    uint64_t duration = 0;
    int e = parse_tables(f, &stbl, info, &duration);
    if (e) { free(f); return e; }
    if (info->rate == 0) info->rate = media_scale;

    /* Playable range, in media time units (the sample rate, for audio). */
    uint64_t skip = 0, frames = duration, delay, length;
    if (find_box(io, trak.body, trak.end, TAG('e','d','t','s'), &x) &&
        find_box(io, x.body, x.end, TAG('e','l','s','t'), &y)) {
        uint8_t h[28];
        int64_t room = y.end - y.body;
        if (room >= 20 && dec_exact_at(io, y.body, h, room < 28 ? 20 : 28) == CORE_OK && dec_be32(h + 4) >= 1) {
            uint64_t seg;
            int64_t media;
            if (h[0] == 1 && room >= 28) { seg = dec_be64(h + 8); media = (int64_t)dec_be64(h + 16); }
            else { seg = dec_be32(h + 8); media = (int32_t)dec_be32(h + 12); }
            if (media >= 0 && (uint64_t)media <= duration) {
                skip = (uint64_t)media;
                frames = duration - skip;
                if (seg && movie_scale && media_scale) {
                    double s = (double)seg * media_scale / movie_scale + 0.5;
                    if (s < (double)frames) frames = (uint64_t)s;
                }
            }
        }
    }
    if (find_box(io, moov.body, moov.end, TAG('u','d','t','a'), &x) &&
        find_box(io, x.body, x.end, TAG('m','e','t','a'), &y)) {
        box ilst;
        /* "meta" is a full box in MP4 and a plain one in some QuickTime files */
        if (find_box(io, y.body + 4, y.end, TAG('i','l','s','t'), &ilst) ||
            find_box(io, y.body, y.end, TAG('i','l','s','t'), &ilst)) {
            info->meta_pos = ilst.start;
            info->meta_size = ilst.end - ilst.start;
            if (parse_smpb(f, &ilst, &delay, &length) && delay <= duration && length <= duration - delay) {
                skip = delay;
                frames = length;
            }
        }
    }
    info->skip_start = skip > UINT32_MAX ? 0 : (uint32_t)skip;
    info->frames = (int64_t)frames;
    *out = f;
    return CORE_OK;
}

void mp4_close(mp4_file *f) { free(f); }

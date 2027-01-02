/* mp3.c - MP1, MP2 and MP3 on minimp3. This file does the framing itself, so that
 * gapless trimming and seeking are exact; minimp3 only turns one frame into samples.
 *
 * Gapless: the LAME/Lavc fields of the Xing/Info frame, else the iTunSMPB comment of
 * the ID3v2 tag. Seek: an index of frame offsets, filled while walking frame headers. */
#include "dl.h"

#include <stdlib.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_FLOAT_OUTPUT
#include <minimp3.h>

#define IDX_MAX 2048u
#define DECODER_DELAY 529                   /* samples a layer III decoder adds */
#define PREROLL_FRAMES 10u
#define PREROLL_BYTES 2048                  /* covers the 511-byte bit reservoir */
#define RESYNC_LIMIT (1 << 20)              /* junk bytes in one run before we call it the end */
#define ID3_SCAN_LIMIT (16 << 20)
#define WALK_LIMIT (16 << 20)               /* a seek reads at most this much to count frames: about a second from a card */

typedef struct hdr {
    uint32_t rate, bitrate; /* bitrate in bit/s */
    uint16_t len, spf;      /* bytes of the frame, samples per channel */
    uint8_t  ver, layer, ch;
} hdr;

typedef struct mp3 {
    mp3dec_t dec;
    hdr      lock;          /* version, layer and rate every frame must share */
    int64_t  data_start, data_end; /* first audio frame; end of audio or -1 */
    int64_t  off;           /* where frame number frame_no starts (or junk before it) */
    int64_t  frame_no;
    int64_t  skip;          /* decoded samples dropped at the start */
    int64_t  limit;         /* playable frames known from the header, or -1 */
    int64_t  want;          /* next output sample, counted from the first decoded one */
    uint32_t stride, count; /* index[i] is the offset of frame i * stride */
    int      even;          /* every frame has the same bit rate: where frame n is can be worked out */
    int      near;          /* the last seek went by the table of contents: frame_no is about right, not exact */
    uint8_t  toc[100];      /* toc[p]: how far into the file p percent of the time are, in 256ths */
    int      has_toc;
    int64_t  toc_start, toc_len, toc_frames;
    int      bad, pcm_n, pcm_pos;
    uint8_t  out_ch;
    int64_t  pcm_at;        /* decoded-sample number of pcm[0] */
    float    pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int64_t  index[IDX_MAX];
    dl_rd    rd;
} mp3;

/* Parses 4 bytes. Free format is not supported. */
static int parse_hdr(const uint8_t *p, hdr *h)
{
    static const uint16_t kbps[2][3][15] = {
        /* MPEG1: layer I, II, III */
        { { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },
          { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },
          { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } },
        /* MPEG2 and 2.5 */
        { { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },
          { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },
          { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } } };
    static const uint16_t rates[3] = { 44100, 48000, 32000 };
    if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) return 0;
    unsigned v = (p[1] >> 3) & 3, l = (p[1] >> 1) & 3, br = p[2] >> 4, sr = (p[2] >> 2) & 3;
    if (v == 1 || l == 0 || br == 0 || br == 15 || sr == 3) return 0;
    h->ver = (uint8_t)v;
    h->layer = (uint8_t)(4 - l);
    h->rate = rates[sr] >> (v == 3 ? 0 : v == 2 ? 1 : 2);
    h->bitrate = kbps[v != 3][h->layer - 1][br] * 1000u;
    h->ch = (p[3] >> 6) == 3 ? 1 : 2;
    unsigned pad = (p[2] >> 1) & 1;
    if (h->layer == 1) {
        h->spf = 384;
        h->len = (uint16_t)((12 * h->bitrate / h->rate + pad) * 4);
    } else {
        h->spf = (h->layer == 3 && v != 3) ? 576 : 1152;
        h->len = (uint16_t)(h->spf / 8 * h->bitrate / h->rate + pad);
    }
    return h->len > 4;
}

static int same_stream(const hdr *a, const hdr *b)
{
    return a->ver == b->ver && a->layer == b->layer && a->rate == b->rate;
}

/* Finds the frame at or after *off. lock may be NULL (first frame). A frame that is
 * not where expected must be followed by a matching header or by the end. */
static int find_frame(mp3 *s, int64_t *off, const hdr *lock, hdr *h)
{
    int64_t at = *off;
    for (int64_t skipped = 0; skipped <= RESYNC_LIMIT; skipped++, at++) {
        if (s->data_end >= 0 && at + 4 > s->data_end) return 0;
        size_t avail;
        const uint8_t *p = dec_rd_at(&s->rd, at, 4, &avail);
        if (!p || avail < 4) return 0;
        if (!parse_hdr(p, h) || (lock && !same_stream(h, lock))) continue;
        int64_t end = at + h->len;
        if (s->data_end >= 0 && end > s->data_end) continue;
        p = dec_rd_at(&s->rd, at, (size_t)h->len + 4, &avail);
        if (!p || avail < h->len) continue; /* cut short */
        if ((skipped || !lock) && avail >= (size_t)h->len + 4) {
            hdr n;
            const uint8_t *q = p + h->len;
            int tail = !memcmp(q, "TAG", 3) || !memcmp(q, "APET", 4);
            if (!tail && (!parse_hdr(q, &n) || !same_stream(h, &n))) continue;
        }
        *off = at;
        return 1;
    }
    return 0;
}

static void index_add(mp3 *s, int64_t frame, int64_t off)
{
    if (s->near || frame != (int64_t)s->count * s->stride) return;
    if (s->count == IDX_MAX) {
        for (uint32_t i = 0; i < IDX_MAX / 2; i++) s->index[i] = s->index[i * 2];
        s->count = IDX_MAX / 2;
        s->stride *= 2;
    }
    s->index[s->count++] = off;
}

/* Decodes the next frame into pcm. 1, 0 at the end, < 0 on error. */
static int next_frame(mp3 *s)
{
    hdr h;
    if (!find_frame(s, &s->off, &s->lock, &h)) return s->rd.err ? CORE_ERR_IO : 0;
    size_t avail;
    const uint8_t *p = dec_rd_at(&s->rd, s->off, h.len, &avail);
    if (!p || avail < h.len) return s->rd.err ? CORE_ERR_IO : 0;
    index_add(s, s->frame_no, s->off);
    mp3dec_frame_info_t fi;
    memset(&fi, 0, sizeof fi);
    int n = mp3dec_decode_frame(&s->dec, p, h.len, s->pcm, &fi);
    s->pcm_at = s->frame_no * h.spf;
    s->off += h.len;
    s->frame_no++;
    if (n != h.spf) { /* damaged, or the reservoir starts before us: keep the time line */
        memset(s->pcm, 0, sizeof s->pcm);
        if (s->pcm_at >= s->want && ++s->bad > 64) return CORE_ERR_CORRUPT;
    } else {
        s->bad = 0;
        if (fi.channels == 1 && s->out_ch == 2) {
            for (int i = h.spf - 1; i >= 0; i--) s->pcm[2 * i] = s->pcm[2 * i + 1] = s->pcm[i];
        } else if (fi.channels == 2 && s->out_ch == 1) {
            for (int i = 0; i < h.spf; i++) s->pcm[i] = 0.5f * (s->pcm[2 * i] + s->pcm[2 * i + 1]);
        }
    }
    s->pcm_n = h.spf;
    s->pcm_pos = 0;
    return 1;
}

static int mp3_read(void *state, void *dst, int max_frames)
{
    mp3 *s = state;
    int32_t *out = dst;
    int done = 0;
    if (!dst || max_frames <= 0) return CORE_ERR_ARG;
    while (done < max_frames) {
        if (s->limit >= 0 && s->want >= s->skip + s->limit && !s->near) break;     /* near: play to the last byte */
        if (s->pcm_pos >= s->pcm_n) {
            int r = next_frame(s);
            if (r <= 0) {
                if (r < 0 && !done) return r;
                break;
            }
            continue;
        }
        int64_t at = s->pcm_at + s->pcm_pos;
        if (at < s->want) { /* encoder delay, or the preroll of a seek */
            int64_t d = s->want - at;
            s->pcm_pos = d >= s->pcm_n - s->pcm_pos ? s->pcm_n : s->pcm_pos + (int)d;
            continue;
        }
        if (s->limit >= 0 && at >= s->skip + s->limit && !s->near) break; /* the position ran past the end */
        int n = s->pcm_n - s->pcm_pos;
        if (n > max_frames - done) n = max_frames - done;
        if (s->limit >= 0 && !s->near && n > s->skip + s->limit - at) n = (int)(s->skip + s->limit - at);
        const float *in = s->pcm + (size_t)s->pcm_pos * s->out_ch;
        for (int i = 0; i < n * s->out_ch; i++) out[(size_t)done * s->out_ch + i] = dec_f2s(in[i]);
        s->pcm_pos += n;
        s->want += n;
        done += n;
    }
    return done;
}

/* The place of frame no when all have the same bit rate. An encoder pads single frames by a byte so that the sum
 * stays right, so this is off by a byte or two at most, and the frame found there is that very one. */
static int jump_even(mp3 *s, int64_t no, int64_t *off)
{
    hdr h;
    int64_t at = s->data_start + (int64_t)((double)no * s->lock.spf / 8 * s->lock.bitrate / s->lock.rate) - 3;
    if (s->lock.layer == 1 || at <= s->data_start) return 0;       /* layer I pads by four bytes */
    int64_t was = at;
    if (!find_frame(s, &at, &s->lock, &h) || at - was > 6 || h.bitrate != s->lock.bitrate) return 0;
    *off = at;
    return 1;
}

/* Frame no by the table of contents, between two percent marks. May be a second or so away. */
static int jump_toc(mp3 *s, int64_t *no, int64_t *off)
{
    hdr h;
    double p = (double)*no * 100.0 / (double)s->toc_frames;
    int i = (int)p;
    if (i > 99) i = 99;
    double a = s->toc[i], b = i < 99 ? s->toc[i + 1] : 256.0;
    int64_t at = s->toc_start + (int64_t)((a + (b - a) * (p - i)) / 256.0 * (double)s->toc_len);
    if (at < s->data_start) at = s->data_start;
    if (!find_frame(s, &at, &s->lock, &h)) return 0;
    *off = at;
    return 1;
}

static int mp3_seek(void *state, int64_t frame)
{
    mp3 *s = state;
    if (frame < 0) return CORE_ERR_ARG;
    if (!s->rd.io.seek) return CORE_ERR_UNSUPP;
    if (s->limit >= 0 && frame > s->limit) frame = s->limit;
    if (frame > INT64_MAX / 4) frame = INT64_MAX / 4;
    int64_t want = s->skip + frame;
    int64_t target = want / s->lock.spf;
    uint32_t i = s->count ? s->count - 1 : 0;
    if (s->stride && target / s->stride < i) i = (uint32_t)(target / s->stride);
    /* far enough back for the preroll */
    while (i > 0 && (target - (int64_t)i * s->stride < PREROLL_FRAMES ||
                     (int64_t)(target - (int64_t)i * s->stride) * s->lock.len < PREROLL_BYTES))
        i--;
    int64_t no = s->count ? (int64_t)i * s->stride : 0;
    int64_t off = s->count ? s->index[i] : s->data_start;
    int64_t from = target - (PREROLL_BYTES / (s->lock.len ? s->lock.len : 1)) - (int64_t)PREROLL_FRAMES;
    s->near = 0;
    /* Counting frames means reading them all. That is exact, but a whole hour of it takes many seconds. */
    if (from - no > 64) {
        int64_t at, n = from;
        if (s->even && jump_even(s, from, &at)) { off = at; no = from; }
        else if (s->has_toc && (from - no) * s->toc_len / s->toc_frames > WALK_LIMIT && jump_toc(s, &n, &at)) { off = at; no = n; s->near = 1; }
        if (s->rd.err) return CORE_ERR_IO;
    }
    while (no < from) { /* walk headers only */
        hdr h;
        if (!find_frame(s, &off, &s->lock, &h)) break;
        index_add(s, no, off);
        off += h.len;
        no++;
    }
    if (s->rd.err) return CORE_ERR_IO;
    mp3dec_init(&s->dec);
    s->off = off;
    s->frame_no = no;
    s->want = want;
    s->pcm_n = s->pcm_pos = 0;
    s->bad = 0;
    return CORE_OK;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The Xing/Info or VBRI frame. Returns 1 when the first frame is such a header
 * (it holds no audio). */
static int parse_info_frame(const uint8_t *p, size_t len, const hdr *h,
                            int64_t *frames, int *delay, int *padding, const uint8_t **toc, int64_t *bytes)
{
    if (h->layer != 3) return 0;
    size_t side = h->ver == 3 ? (h->ch == 1 ? 17 : 32) : (h->ch == 1 ? 9 : 17);
    size_t at = 4 + ((p[1] & 1) ? 0 : 2) + side;
    if (at + 8 <= len && (!memcmp(p + at, "Xing", 4) || !memcmp(p + at, "Info", 4))) {
        uint32_t flags = be32(p + at + 4);
        size_t q = at + 8;
        if (flags & 1) {
            if (q + 4 > len) return 1;
            uint32_t n = be32(p + q);
            if (n > 0) *frames = n;
            q += 4;
        }
        if (flags & 2) {
            if (q + 4 <= len) *bytes = be32(p + q);
            q += 4;
        }
        if (flags & 4) {
            if (q + 100 <= len) *toc = p + q;
            q += 100;
        }
        if (flags & 8) q += 4;
        if (q + 24 <= len && (!memcmp(p + q, "LAME", 4) || !memcmp(p + q, "Lavc", 4) ||
                              !memcmp(p + q, "Lavf", 4))) {
            *delay = p[q + 21] << 4 | p[q + 22] >> 4;
            *padding = (p[q + 22] & 15) << 8 | p[q + 23];
        }
        return 1;
    }
    if (len >= 36 + 18 && !memcmp(p + 36, "VBRI", 4)) {
        uint32_t n = be32(p + 36 + 14);
        if (n > 0) *frames = n;
        return 1;
    }
    return 0;
}

/* " 00000000 <delay> <padding> <length> ..." in the ID3v2 tag that ends at tag_end. */
static void find_smpb(mp3 *s, int64_t tag_end, uint64_t v[4])
{
    int64_t end = tag_end > ID3_SCAN_LIMIT ? ID3_SCAN_LIMIT : tag_end;
    for (int64_t at = 10; at + 8 <= end;) {
        size_t avail;
        const uint8_t *p = dec_rd_at(&s->rd, at, 512, &avail);
        if (!p || avail < 8) return;
        if ((int64_t)avail > end - at) avail = (size_t)(end - at);
        const uint8_t *i = memchr(p, 'i', avail);
        if (!i) {
            at += (int64_t)avail;
            continue;
        }
        at += i - p;
        p = dec_rd_at(&s->rd, at, 160, &avail);
        if (!p || avail < 8) return;
        if (memcmp(p, "iTunSMPB", 8)) {
            at++;
            continue;
        }
        size_t k = 8;
        while (k < avail && (p[k] == 0 || p[k] == ' ')) k++;
        uint64_t t[4] = { 0, 0, 0, 0 };
        int got = 0;
        for (; got < 4; got++) {
            while (k < avail && p[k] == ' ') k++;
            int digits = 0;
            for (; k < avail && digits < 16; k++, digits++) {
                uint8_t c = p[k];
                int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (d < 0) break;
                t[got] = t[got] << 4 | (uint64_t)d;
            }
            if (!digits) break;
        }
        if (got == 4) memcpy(v, t, sizeof t);
        return;
    }
}

static int mp3_probe(const uint8_t *head, size_t n, const char *ext)
{
    int by_ext = ext && (!strcmp(ext, "mp3") || !strcmp(ext, "mp2") || !strcmp(ext, "mp1"));
    hdr a, b;
    if (n >= 4 && parse_hdr(head, &a)) {
        if ((size_t)a.len + 4 <= n && parse_hdr(head + a.len, &b) && same_stream(&a, &b)) return 80;
        return by_ext ? 45 : 25;
    }
    return by_ext ? 20 : 0;
}

static int mp3_open(const dec_io *io, void **state, dec_info *info)
{
    if (!io || !io->read || !state || !info) return CORE_ERR_ARG;
    mp3 *s = calloc(1, sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    dec_rd_init(&s->rd, io);
    s->data_end = io->size >= 0 ? io->size : -1;
    s->limit = -1;
    s->stride = 16;
    mp3dec_init(&s->dec);
    int err = CORE_ERR_UNSUPP;
    size_t avail;

    if (io->seek && io->size >= 128) { /* an ID3v1 tag is not audio */
        const uint8_t *p = dec_rd_at(&s->rd, io->size - 128, 128, &avail);
        if (p && avail >= 3 && !memcmp(p, "TAG", 3)) s->data_end = io->size - 128;
    }
    int64_t off = 0, tag_end = 0;
    for (int i = 0; i < 4; i++) {
        const uint8_t *p = dec_rd_at(&s->rd, off, 10, &avail);
        if (!p || avail < 10 || !dec_id3_len(p)) break;
        off += dec_id3_len(p);
        if (i == 0) tag_end = off;
    }
    uint64_t smpb[4] = { 0, 0, 0, 0 };
    if (tag_end && io->seek) find_smpb(s, tag_end, smpb);

    hdr h;
    if (!find_frame(s, &off, NULL, &h)) {
        if (s->rd.err) err = CORE_ERR_IO;
        goto fail;
    }
    if (off > 128 * 1024 + tag_end + (tag_end ? 0 : 1 << 20)) goto fail;
    s->lock = h;
    s->out_ch = h.ch;

    int64_t nframes = -1, xbytes = 0;
    int delay = -1, padding = 0;
    const uint8_t *toc = NULL;
    const uint8_t *p = dec_rd_at(&s->rd, off, h.len, &avail);
    if (!p || avail < h.len) goto fail;
    int64_t info_at = off;
    if (parse_info_frame(p, h.len, &h, &nframes, &delay, &padding, &toc, &xbytes)) off += h.len;
    if (toc) memcpy(s->toc, toc, sizeof s->toc);
    s->data_start = s->off = off;

    int64_t total = -1; /* decoded samples in the file */
    if (nframes > 0 && nframes < (int64_t)1 << 32) {
        total = nframes * h.spf;
        /* a header that claims more than the bytes can hold is a lie */
        if (s->data_end >= 0 && nframes > (s->data_end - off) / 8 + 1) total = -1;
    }
    if (total >= 0 && io->seek && s->data_end >= 0) {
        int64_t room = s->data_end - info_at;
        /* so many frames of this size fill the file to the byte: they all have this size */
        hdr f;
        int64_t at = off;
        if (find_frame(s, &at, &s->lock, &f)) {
            double each = (double)f.spf / 8 * f.bitrate / f.rate, d = (double)(s->data_end - off) - each * (double)nframes;
            s->even = f.layer == 3 && d > -2 * each && d < 2 * each;
            if (s->even) s->lock.bitrate = f.bitrate;
        }
        s->toc_start = info_at;
        s->toc_len = xbytes > 0 && xbytes <= room ? xbytes : room;
        s->toc_frames = nframes;
        s->has_toc = toc != NULL && s->toc_len > 0;
        for (int i = 1; i < 100 && s->has_toc; i++) if (s->toc[i] < s->toc[i - 1]) s->has_toc = 0;
    }
    if (total >= 0) {
        if (delay > 0 || padding > 0) {
            if (delay < 0) delay = 0;
            s->skip = (int64_t)delay + DECODER_DELAY;
            s->limit = total - delay - padding;
        } else if (smpb[3]) {
            s->skip = smpb[1] < 16384 ? (int64_t)smpb[1] + DECODER_DELAY : 0;
            s->limit = smpb[3] <= (uint64_t)total ? (int64_t)smpb[3] : total;
        } else {
            s->limit = total;
        }
        if (s->skip > total) s->skip = 0;
        if (s->limit > total - s->skip) s->limit = total - s->skip;
        if (s->limit < 0) s->limit = 0;
    } else if (io->seek && s->data_end >= 0) {
        /* No header. Same bit rate in the first frames: work the length out.
         * Otherwise walk every frame once. */
        int64_t at = off, n = 0;
        int vbr = 0;
        hdr f;
        while (n < 64 && find_frame(s, &at, &s->lock, &f)) {
            if (f.bitrate != h.bitrate) vbr = 1;
            index_add(s, n, at);
            at += f.len;
            n++;
        }
        /* silence at the start has one bit rate in a file with many: look further on too */
        for (int i = 1; i < 9 && n == 64 && !vbr; i++) {
            int64_t far = off + (s->data_end - off) / 9 * i;
            for (int k = 0; k < 4 && !vbr && find_frame(s, &far, &s->lock, &f); k++) {
                vbr = f.bitrate != h.bitrate;
                far += f.len;
            }
        }
        if (vbr) {
            while (find_frame(s, &at, &s->lock, &f)) {
                index_add(s, n, at);
                at += f.len;
                n++;
            }
            total = n * h.spf;
        } else if (n < 64) {
            total = n * h.spf;
        } else {
            double samples = (double)(s->data_end - off) * 8.0 * h.rate / h.bitrate;
            total = (int64_t)(samples / h.spf + 0.5) * h.spf;
            s->even = 1;
        }
        if (smpb[3] && smpb[1] < 16384 && smpb[3] <= (uint64_t)total) {
            s->skip = (int64_t)smpb[1] + DECODER_DELAY;
            s->limit = (int64_t)smpb[3];
        }
    }
    if (s->rd.err) {
        err = CORE_ERR_IO;
        goto fail;
    }
    s->want = s->skip;

    memset(info, 0, sizeof *info);
    info->codec = h.layer == 1 ? CODEC_MP1 : h.layer == 2 ? CODEC_MP2 : CODEC_MP3;
    info->fmt.rate = h.rate;
    info->fmt.channels = s->out_ch;
    info->fmt.bits = 24;
    info->fmt.sample = SAMPLE_S32;
    info->frames = s->limit >= 0 ? s->limit : total;
    info->bitrate = (total > 0 && s->data_end >= 0) ? dec_avg_bitrate(s->data_end - s->data_start, total, h.rate)
                                                    : h.bitrate;
    info->exact_seek = io->seek != NULL && (s->even || !s->has_toc || s->toc_len <= WALK_LIMIT);
    *state = s;
    return CORE_OK;
fail:
    free(s);
    return err;
}

static void mp3_close(void *state) { free(state); }

const dec_ops dec_mp3_ops = { "mp3", mp3_probe, mp3_open, mp3_read, mp3_seek, mp3_close };

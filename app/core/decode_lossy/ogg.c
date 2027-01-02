/* ogg.c - Vorbis (libvorbis) and Opus (libopus) in Ogg. libogg finds the pages;
 * packets are put together here, so that a huge comment header (cover art) is
 * stepped over instead of held in memory. Positions are Ogg granule positions.
 * Only the first Vorbis or Opus stream of a file is played; a chain ends it. */
#include "dl.h"
#include "heap.h"

#include <stdlib.h>

#include <ogg/ogg.h>
#include <opus.h>
#include <vorbis/codec.h>

#define HEAP_LIMIT (1792u * 1024u)
#define PACKET_CAP (192u * 1024u)
#define OPUS_MAX_FRAME 5760           /* 120 ms at 48 kHz */
#define OPUS_PREROLL 3840             /* 80 ms, RFC 7845 */
#define VORBIS_PREROLL 16384
#define HEADER_PAGES 4096             /* pages of headers, comment included */
#define BAD_PAGES 64
#define JUNK_LIMIT (1 << 20)          /* bytes without a page before we call it the end */
#define FOREIGN_LIMIT (8 << 20)       /* bytes of pages that are not ours, as of a film */

typedef struct packet {
    const uint8_t *data;
    size_t  len;
    int     last;    /* it is the last packet that ends on its page */
    int64_t granule; /* of that page */
} packet;

typedef struct ogg {
    dec_heap heap;
    dec_io   io;
    ogg_sync_state sync;
    int64_t  off, iopos;          /* file offset of the next unread page byte; of the source */
    int      io_err;

    /* the current page */
    ogg_page page;
    int      seg, nsegs;
    size_t   body;
    int      eos_seen, done;
    long     serial, seq;

    /* packet being put together */
    uint8_t *pk;
    size_t   pk_len;
    int      pk_drop, pk_open;

    int      opus;
    uint8_t  channels;
    uint32_t rate;
    int64_t  audio_off;           /* first page after the headers */
    int64_t  base;                /* granule of the first decoded sample */
    int64_t  g0;                  /* granule of output frame 0 */
    int64_t  gend;                /* granule after the last frame, -1 unknown */
    int64_t  gpos;                /* granule after the samples decoded so far */
    int64_t  want;                /* granule of the next frame to give out */
    int      n, used;             /* decoded block: frames, frames consumed */
    int64_t  at;                  /* granule of its first frame */
    int      bad;

    vorbis_info      vi;
    vorbis_comment   vc;
    vorbis_dsp_state vd;
    vorbis_block     vb;
    float          **vpcm;
    long             packetno;

    OpusDecoder *od;
    int32_t     *opcm;
} ogg;

/* ---- pages ---- */
static int io_goto(ogg *s, int64_t off)
{
    if (s->iopos != off) {
        if (!s->io.seek || s->io.seek(s->io.ctx, off) < 0) {
            s->io_err = 1;
            return 0;
        }
        s->iopos = off;
    }
    return 1;
}

static void pages_restart(ogg *s, int64_t off)
{
    ogg_sync_reset(&s->sync);
    s->off = off;
    if (!io_goto(s, off)) return;
    s->seg = s->nsegs = 0;
    s->pk_len = 0;
    s->pk_drop = s->pk_open = 0;
    s->seq = -1;
    s->eos_seen = s->done = 0;
}

/* The next page of any stream. *at is its file offset. Gives up after JUNK_LIMIT: a damaged file of 500 MB
 * must not be read to its end while the player waits. */
static int next_page(ogg *s, ogg_page *og, int64_t *at)
{
    for (int64_t from = s->off;;) {
        long r = ogg_sync_pageseek(&s->sync, og);
        if (r < 0) {
            s->off += -r;
            if (s->off - from > JUNK_LIMIT) return 0;
            continue;
        }
        if (r > 0) {
            *at = s->off;
            s->off += r;
            return 1;
        }
        char *buf = ogg_sync_buffer(&s->sync, 4096);
        if (!buf) return 0;
        int64_t got = s->io.read(s->io.ctx, buf, 4096);
        if (got < 0 || got > 4096) {
            s->io_err = 1;
            return 0;
        }
        if (got == 0) return 0;
        s->iopos += got;
        ogg_sync_wrote(&s->sync, (long)got);
    }
}

static void take_page(ogg *s)
{
    const uint8_t *h = s->page.header;
    s->nsegs = h[26];
    s->seg = 0;
    s->body = 0;
    long seq = ogg_page_pageno(&s->page);
    int cont = ogg_page_continued(&s->page);
    if (s->pk_open && (!cont || (s->seq >= 0 && seq != s->seq + 1))) {
        s->pk_len = 0;
        s->pk_open = s->pk_drop = 0;
    }
    if (cont && !s->pk_open) s->pk_drop = 1; /* the start of it was not seen */
    s->seq = seq;
}

/* The next whole packet of our stream. skip: count it but do not keep it. */
static int next_packet(ogg *s, packet *p, int skip)
{
    for (;;) {
        while (s->seg < s->nsegs) {
            const uint8_t *lace = s->page.header + 27;
            unsigned l = lace[s->seg++];
            if (skip) s->pk_drop = 1;
            if (!s->pk_drop) {
                if (s->pk_len + l > PACKET_CAP) s->pk_drop = 1;
                else memcpy(s->pk + s->pk_len, s->page.body + s->body, l);
                if (!s->pk_drop) s->pk_len += l;
            }
            s->body += l;
            if (l == 255) {
                s->pk_open = 1;
                continue;
            }
            int drop = s->pk_drop;
            p->data = s->pk;
            p->len = drop ? 0 : s->pk_len;
            p->granule = ogg_page_granulepos(&s->page);
            p->last = 1;
            for (int i = s->seg; i < s->nsegs; i++)
                if (lace[i] < 255) p->last = 0;
            s->pk_len = 0;
            s->pk_open = s->pk_drop = 0;
            if (drop && !skip) continue;
            return 1;
        }
        if (s->eos_seen) return 0;
        int64_t at, from = s->off;
        do {
            if (s->off - from > FOREIGN_LIMIT || !next_page(s, &s->page, &at)) return 0;
        } while (ogg_page_serialno(&s->page) != s->serial);
        take_page(s);
        if (ogg_page_eos(&s->page)) {
            s->eos_seen = 1;
            int64_t g = ogg_page_granulepos(&s->page);
            if (g >= 0 && (s->gend < 0 || g < s->gend)) s->gend = g;
        }
    }
}

/* ---- codec ---- */
/* Frames a packet gives, or -1. *prev is the block size before it (Vorbis). */
static int packet_frames(ogg *s, const packet *p, long *prev)
{
    if (s->opus) {
        int n = p->len ? opus_packet_get_nb_samples(p->data, (opus_int32)p->len, 48000) : -1;
        return n > 0 && n <= OPUS_MAX_FRAME ? n : -1;
    }
    ogg_packet op;
    memset(&op, 0, sizeof op);
    op.packet = (unsigned char *)p->data;
    op.bytes = (long)p->len;
    long bs = p->len ? vorbis_packet_blocksize(&s->vi, &op) : -1;
    if (bs <= 0) return -1;
    int n = *prev ? (int)((*prev + bs) / 4) : 0;
    *prev = bs;
    return n;
}

static void codec_reset(ogg *s)
{
    if (s->opus) (void)opus_decoder_ctl(s->od, OPUS_RESET_STATE);
    else vorbis_synthesis_restart(&s->vd);
    s->n = s->used = 0;
    s->bad = 0;
}

/* Decodes one packet. Returns the frames it gave, 0 for none or for a bad one. */
static int decode_packet(ogg *s, const packet *p)
{
    int n = 0;
    if (s->opus) {
        n = p->len ? opus_decode24(s->od, p->data, (opus_int32)p->len, s->opcm, OPUS_MAX_FRAME, 0) : -1;
        if (n < 0) {
            s->bad++;
            n = 0;
        } else {
            s->bad = 0;
        }
    } else {
        ogg_packet op;
        memset(&op, 0, sizeof op);
        op.packet = (unsigned char *)p->data;
        op.bytes = (long)p->len;
        op.granulepos = -1;
        op.packetno = s->packetno++;
        if (!p->len || vorbis_synthesis(&s->vb, &op) != 0 || vorbis_synthesis_blockin(&s->vd, &s->vb) != 0) {
            s->bad++;
        } else {
            s->bad = 0;
            n = vorbis_synthesis_pcmout(&s->vd, &s->vpcm);
            if (n < 0) n = 0;
        }
    }
    return n;
}

/* Fills the block from the next packet. 1, 0 at the end, < 0 on error. */
static int decode_next(ogg *s)
{
    packet p;
    if (s->done) return 0;
    if (!next_packet(s, &p, 0)) return s->io_err ? CORE_ERR_IO : 0;
    int n = decode_packet(s, &p);
    if (s->bad > 64) return CORE_ERR_CORRUPT;
    int64_t at = s->gpos;
    /* the page says where its last packet ends; follow it over holes */
    if (p.last && p.granule >= 0 && n > 0 && !s->eos_seen) at = p.granule - n;
    s->at = at;
    s->gpos = at + n;
    s->n = n;
    s->used = 0;
    return 1;
}

static void put(ogg *s, int32_t *out, int from, int n)
{
    static const uint8_t order[9][8] = { /* Vorbis channel order to WAV order */
        { 0 }, { 0 }, { 0, 1 }, { 0, 2, 1 }, { 0, 1, 2, 3 }, { 0, 2, 1, 3, 4 },
        { 0, 2, 1, 5, 3, 4 }, { 0, 2, 1, 6, 5, 3, 4 }, { 0, 2, 1, 7, 5, 6, 3, 4 } };
    int ch = s->channels;
    if (s->opus) {
        for (int i = 0; i < n * ch; i++) {
            int32_t v = s->opcm[(size_t)from * ch + i];
            if (v > 8388607) v = 8388607;
            if (v < -8388608) v = -8388608;
            out[i] = v * 256;
        }
    } else {
        for (int c = 0; c < ch; c++) {
            const float *in = s->vpcm[order[ch][c]] + from;
            for (int i = 0; i < n; i++) out[(size_t)i * ch + c] = dec_f2s(in[i]);
        }
    }
}

static int read_locked(ogg *s, int32_t *out, int max)
{
    int done = 0;
    while (done < max) {
        if (s->used >= s->n) {
            if (!s->opus && s->n) vorbis_synthesis_read(&s->vd, s->n);
            s->n = s->used = 0;
            int r = decode_next(s);
            if (r <= 0) {
                if (r < 0 && !done) return r;
                break;
            }
            continue;
        }
        int64_t at = s->at + s->used;
        if (s->gend >= 0 && at >= s->gend) {
            s->done = 1;
            if (!s->opus) vorbis_synthesis_read(&s->vd, s->n);
            s->n = s->used = 0;
            break;
        }
        if (at < s->want) {
            int64_t d = s->want - at;
            s->used = d >= s->n - s->used ? s->n : s->used + (int)d;
            continue;
        }
        int n = s->n - s->used;
        if (n > max - done) n = max - done;
        if (s->gend >= 0 && n > s->gend - at) n = (int)(s->gend - at);
        put(s, out + (size_t)done * s->channels, s->used, n);
        s->used += n;
        s->want = at + n;
        done += n;
    }
    return done;
}

/* ---- seek ---- */
static void rewind_audio(ogg *s)
{
    pages_restart(s, s->audio_off);
    codec_reset(s);
    s->gpos = s->base;
}

/* First page at or after pos that has a granule position. */
static int page_after(ogg *s, int64_t pos, int64_t *at, int64_t *granule)
{
    ogg_page og;
    pages_restart(s, pos);
    for (int i = 0; i < 1024; i++) {
        if (!next_page(s, &og, at)) return 0;
        if (ogg_page_serialno(&og) != s->serial) continue;
        *granule = ogg_page_granulepos(&og);
        if (*granule >= 0) return 1;
    }
    return 0;
}

/* Does a packet both start and end on this page? */
static int has_own_packet(const ogg_page *og)
{
    int ends = 0;
    for (int i = 0; i < og->header[26]; i++)
        if (og->header[27 + i] < 255) ends++;
    return ends > (ogg_page_continued(og) ? 1 : 0);
}

static int seek_locked(ogg *s, int64_t target)
{
    int64_t t = target - (s->opus ? OPUS_PREROLL : VORBIS_PREROLL);
    int64_t cand = -1;
    if (t > s->base && s->io.size > s->audio_off) {
        int64_t lo = s->audio_off, hi = s->io.size, at, g;
        for (int i = 0; i < 64 && hi - lo > 65536; i++) {
            int64_t mid = lo + (hi - lo) / 2;
            if (!page_after(s, mid, &at, &g) || at >= hi || g > t) hi = mid;
            else lo = at;
        }
        ogg_page og;
        pages_restart(s, lo);
        while (next_page(s, &og, &at)) {
            if (ogg_page_serialno(&og) != s->serial) continue;
            g = ogg_page_granulepos(&og);
            if (g < 0) continue;
            if (g > t) break;
            if (has_own_packet(&og)) cand = at;
            if (ogg_page_eos(&og)) break;
        }
    }
    if (cand < 0) {
        rewind_audio(s);
    } else {
        /* start on the candidate page: its last packet warms the decoder up, and
         * what follows begins at the page's granule position */
        packet p;
        pages_restart(s, cand);
        codec_reset(s);
        do {
            if (!next_packet(s, &p, 0)) return s->io_err ? CORE_ERR_IO : CORE_ERR_CORRUPT;
        } while (!p.last);
        int n = decode_packet(s, &p);
        if (!s->opus && n > 0) vorbis_synthesis_read(&s->vd, n);
        s->gpos = p.granule;
    }
    s->want = target;
    return s->io_err ? CORE_ERR_IO : CORE_OK;
}

/* ---- open ---- */
static int open_locked(ogg *s)
{
    static const uint8_t no_comment[] = { 3, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    ogg_page og;
    int64_t at;
    int found = 0;
    uint8_t head[64];
    size_t head_len = 0;

    ogg_sync_init(&s->sync);
    vorbis_info_init(&s->vi);
    vorbis_comment_init(&s->vc);
    s->pk = dec_heap_malloc(PACKET_CAP);
    s->gend = -1;
    s->seq = -1;

    for (int i = 0; i < 16 && !found; i++) { /* the first pages start the streams */
        if (!next_page(s, &og, &at) || !ogg_page_bos(&og)) break;
        const uint8_t *b = og.body;
        if (og.body_len >= 19 && !memcmp(b, "OpusHead", 8)) found = 1, s->opus = 1;
        else if (og.body_len >= 30 && !memcmp(b, "\001vorbis", 7)) found = 1;
        if (found) {
            s->serial = ogg_page_serialno(&og);
            head_len = (size_t)og.body_len < sizeof head ? (size_t)og.body_len : sizeof head;
            memcpy(head, b, head_len);
        }
    }
    if (!found) return s->io_err ? CORE_ERR_IO : CORE_ERR_UNSUPP;

    s->page = og;
    take_page(s);
    packet p;
    if (!next_packet(s, &p, 0)) return CORE_ERR_CORRUPT;

    if (s->opus) {
        if (head[8] > 15) return CORE_ERR_UNSUPP;
        int ch = head[9], family = head[18];
        if (family != 0) return CORE_ERR_UNSUPP; /* surround needs the multistream decoder */
        if (ch < 1 || ch > 2) return CORE_ERR_CORRUPT;
        s->channels = (uint8_t)ch;
        s->rate = 48000;
        if (!next_packet(s, &p, 1)) return CORE_ERR_CORRUPT; /* OpusTags */
        int size = opus_decoder_get_size(ch);
        if (size <= 0) return CORE_ERR_UNSUPP;
        s->od = dec_heap_malloc((size_t)size);
        s->opcm = dec_heap_malloc(OPUS_MAX_FRAME * (size_t)ch * sizeof *s->opcm);
        if (opus_decoder_init(s->od, 48000, ch) != OPUS_OK) return CORE_ERR_NOMEM;
        int gain = (int16_t)(head[16] | head[17] << 8); /* Q7.8 dB, RFC 7845 */
        (void)opus_decoder_ctl(s->od, OPUS_SET_GAIN(gain));
    } else {
        ogg_packet op;
        memset(&op, 0, sizeof op);
        op.packet = (unsigned char *)p.data;
        op.bytes = (long)p.len;
        op.b_o_s = 1;
        if (vorbis_synthesis_headerin(&s->vi, &s->vc, &op) != 0) return CORE_ERR_CORRUPT;
        if (!next_packet(s, &p, 1)) return CORE_ERR_CORRUPT; /* comments: not ours to read */
        memset(&op, 0, sizeof op);
        op.packet = (unsigned char *)no_comment;
        op.bytes = sizeof no_comment;
        op.packetno = 1;
        if (vorbis_synthesis_headerin(&s->vi, &s->vc, &op) != 0) return CORE_ERR_CORRUPT;
        if (!next_packet(s, &p, 0)) return CORE_ERR_CORRUPT;
        memset(&op, 0, sizeof op);
        op.packet = (unsigned char *)p.data;
        op.bytes = (long)p.len;
        op.packetno = 2;
        if (vorbis_synthesis_headerin(&s->vi, &s->vc, &op) != 0) return CORE_ERR_CORRUPT;
        if (s->vi.channels < 1 || s->vi.channels > 8) return CORE_ERR_UNSUPP;
        if (s->vi.rate < 8000 || s->vi.rate > 384000) return CORE_ERR_UNSUPP;
        s->channels = (uint8_t)s->vi.channels;
        s->rate = (uint32_t)s->vi.rate;
        if (vorbis_synthesis_init(&s->vd, &s->vi) != 0) return CORE_ERR_CORRUPT;
        if (vorbis_block_init(&s->vd, &s->vb) != 0) return CORE_ERR_NOMEM;
        s->packetno = 3;
    }
    s->audio_off = s->off; /* audio starts on a page of its own */

    /* Where does the first page's first sample sit? */
    long prev = 0;
    int64_t sum = 0;
    for (int i = 0; i < 4096; i++) {
        if (!next_packet(s, &p, 0)) break;
        int n = packet_frames(s, &p, &prev);
        if (n > 0) sum += n;
        if (p.last && p.granule >= 0) {
            s->base = s->eos_seen ? 0 : p.granule - sum;
            break;
        }
    }
    if (s->base > (int64_t)1 << 56 || s->base < -((int64_t)1 << 20)) s->base = 0;
    if (s->opus) {
        int pre = head[10] | head[11] << 8;
        if (s->base < 0) s->base = 0;
        s->g0 = s->base + pre;
    } else {
        s->g0 = s->base > 0 ? s->base : 0;
    }

    /* The length: the last granule position near the end. */
    s->gend = -1;
    if (s->io.seek && s->io.size > s->audio_off) {
        int64_t from = s->io.size - 3 * 65536;
        if (from < s->audio_off) from = s->audio_off;
        pages_restart(s, from);
        while (next_page(s, &og, &at)) {
            if (ogg_page_serialno(&og) != s->serial) continue;
            int64_t g = ogg_page_granulepos(&og);
            if (g >= 0 && g < (int64_t)1 << 56) s->gend = g;
        }
        if (s->gend >= 0 && s->gend < s->g0) s->gend = s->g0;
        /* the first audio packets make libvorbis allocate its block store: do it now */
        rewind_audio(s);
        for (int i = 0; i < 64 && decode_next(s) == 1; i++)
            if (!s->opus && s->n) vorbis_synthesis_read(&s->vd, s->n);
        rewind_audio(s);
    } else {
        s->gpos = s->base;
        /* a stream cannot go back: the packets used above are lost (under a second) */
        s->g0 = s->gpos = s->want = 0;
        s->base = 0;
    }
    if (s->io.seek) s->want = s->g0;
    return s->io_err ? CORE_ERR_IO : CORE_OK;
}

static void ogg_close(void *state)
{
    ogg *s = state;
    if (!s) return;
    /* everything the libraries hold is on the list */
    dec_heap_free_all(&s->heap);
    free(s);
}

static int ogg_open(const dec_io *io, void **state, dec_info *info)
{
    if (!io || !io->read || !state || !info) return CORE_ERR_ARG;
    ogg *s = calloc(1, sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    s->io = *io;
    s->heap.limit = HEAP_LIMIT;
    dec_heap_use(&s->heap);
    volatile int err;
    if (setjmp(s->heap.oom)) err = CORE_ERR_NOMEM;
    else err = open_locked(s);
    dec_heap_use(NULL);
    if (err) {
        ogg_close(s);
        return err;
    }
    memset(info, 0, sizeof *info);
    info->codec = s->opus ? CODEC_OPUS : CODEC_VORBIS;
    info->fmt.rate = s->rate;
    info->fmt.channels = s->channels;
    info->fmt.bits = 24;
    info->fmt.sample = SAMPLE_S32;
    info->frames = s->gend >= 0 ? s->gend - s->g0 : -1;
    info->bitrate = dec_avg_bitrate(io->size - s->audio_off, info->frames, s->rate);
    info->exact_seek = io->seek != NULL;
    *state = s;
    return CORE_OK;
}

static int ogg_read(void *state, void *dst, int max_frames)
{
    ogg *s = state;
    if (!dst || max_frames <= 0) return CORE_ERR_ARG;
    if (!s->pk) return CORE_ERR_NOMEM; /* given up after a failed allocation */
    volatile int r;
    dec_heap_use(&s->heap);
    if (setjmp(s->heap.oom)) {
        s->pk = NULL;
        r = CORE_ERR_NOMEM;
    } else {
        r = read_locked(s, dst, max_frames);
    }
    dec_heap_use(NULL);
    return r;
}

static int ogg_seek(void *state, int64_t frame)
{
    ogg *s = state;
    if (frame < 0) return CORE_ERR_ARG;
    if (!s->io.seek) return CORE_ERR_UNSUPP;
    if (!s->pk) return CORE_ERR_NOMEM;
    if (s->gend >= 0 && frame > s->gend - s->g0) frame = s->gend - s->g0;
    if (frame > (int64_t)1 << 56) frame = (int64_t)1 << 56;
    volatile int r;
    dec_heap_use(&s->heap);
    if (setjmp(s->heap.oom)) {
        s->pk = NULL;
        r = CORE_ERR_NOMEM;
    } else {
        s->io_err = 0;
        r = seek_locked(s, s->g0 + frame);
    }
    dec_heap_use(NULL);
    return r;
}

static int ogg_probe(const uint8_t *head, size_t n, const char *ext)
{
    if (n >= 36 && !memcmp(head, "OggS", 4) &&
        (!memcmp(head + 28, "OpusHead", 8) || !memcmp(head + 28, "\001vorbis", 7)))
        return 90;
    if (n >= 4 && !memcmp(head, "OggS", 4)) return 30; /* another stream may come first */
    return ext && (!strcmp(ext, "ogg") || !strcmp(ext, "opus")) ? 20 : 0;
}

const dec_ops dec_ogg_ops = { "ogg", ogg_probe, ogg_open, ogg_read, ogg_seek, ogg_close };

/* aac.c - AAC-LC and HE-AAC (v1, v2) on libxaac (Apache 2.0), from M4A/MP4
 * (through mp4.h) and from ADTS.
 *
 * libxaac asks for about 14 MB, most of it for tools (USAC, MPEG Surround) that
 * AAC files never use. The blocks are mapped, not written, so untouched pages cost
 * nothing. A reset maps fresh zero pages over the same addresses. */
#include "dl.h"
#include "mp4.h"

#include <stdlib.h>
#include <sys/mman.h>

#include <common/ixheaac_type_def.h>
#include <common/ixheaac_error_standards.h>
#include <decoder/ixheaacd_aac_config.h>
#include <decoder/ixheaacd_apicmd_standards.h>

IA_ERRORCODE ixheaacd_dec_api(pVOID obj, WORD32 cmd, WORD32 idx, pVOID value);

#define IDX_MAX 2048u
#define MEM_BLOCKS 6
#define MAX_AU 8191
#define PREROLL_LC 2
#define PREROLL_SBR 40
#define SBR_DELAY 962
#define RESYNC_LIMIT (1 << 20)

#if defined(__SANITIZE_ADDRESS__)
#define DL_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define DL_ASAN 1
#endif
#endif

typedef struct block {
    void *p;
    size_t n;
#ifdef DL_ASAN
    void *raw;
#endif
} block;

typedef struct aac {
    block    mem[MEM_BLOCKS];      /* api, memtabs, then the four of libxaac */
    uint8_t *in, *out;
    size_t   in_cap, out_cap;

    mp4_file *mp4;
    mp4_info  mi;

    int64_t  data_start, data_end; /* ADTS */
    int64_t  off;
    uint32_t stride, count;
    int64_t  index[IDX_MAX];

    uint32_t packet;               /* next packet number */
    uint32_t rate;
    uint8_t  channels;
    int      fpp;                  /* output frames per packet */
    int      sbr, delay;           /* output samples the limiter holds back */
    int      fresh, flushed;
    size_t   last_len;
    int64_t  next_at;              /* output position of the next block */
    int64_t  skip, limit;          /* in output frames; limit -1 unknown */
    int64_t  want, pcm_at;
    int      pcm_n, pcm_pos, bad, ready;
    const uint8_t *pcm;
    dl_rd    rd;
} aac;

/* ---- memory ---- */
/* libxaac clears its blocks when it is set up, which would give every page real
 * memory. Its build turns memset into this one (build.flags): a large clear leaves
 * pages that are already zero alone, so they are never written. */
void *dec_xmemset(void *dst, int c, size_t n);
void *dec_xmemset(void *dst, int c, size_t n)
{
    if (c != 0 || n < 16384) return memset(dst, c, n);
    uint8_t *p = dst, *end = p + n;
    while (p < end) {
        size_t step = 4096u - ((uintptr_t)p & 4095u);
        if (step > (size_t)(end - p)) step = (size_t)(end - p);
        uint64_t any = 0;
        size_t i = 0;
        for (; i + 8 <= step; i += 8) {
            uint64_t v;
            memcpy(&v, p + i, 8);
            any |= v;
        }
        for (; i < step; i++) any |= p[i];
        if (any) memset(p, 0, step);
        p += step;
    }
    return dst;
}

static int block_get(block *b, size_t n)
{
    n = (n + 65535u) & ~(size_t)65535u; /* whole pages on every machine */
#ifdef DL_ASAN
    /* big blocks from calloc are zero without having been written, so the tests can see what is used */
    b->raw = calloc(1, n + 64);
    if (!b->raw) return 0;
    b->p = (void *)(((uintptr_t)b->raw + 63u) & ~(uintptr_t)63u);
#else
    b->p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (b->p == MAP_FAILED) {
        b->p = NULL;
        return 0;
    }
#endif
    b->n = n;
    return 1;
}

static int block_zero(block *b)
{
#ifdef DL_ASAN
    (void)dec_xmemset(b->p, 0, b->n);
    return 1;
#else
    return mmap(b->p, b->n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == b->p;
#endif
}

static void block_put(block *b)
{
    if (!b->p) return;
#ifdef DL_ASAN
    free(b->raw);
#else
    munmap(b->p, b->n);
#endif
    b->p = NULL;
}

/* ---- libxaac ---- */
static int fatal(IA_ERRORCODE e) { return ((uint32_t)e & 0x80000000u) != 0; }

static IA_ERRORCODE api(aac *s, WORD32 cmd, WORD32 idx, void *v)
{
    return ixheaacd_dec_api(s->mem[0].p, cmd, idx, v);
}

static IA_ERRORCODE set_param(aac *s, WORD32 id, UWORD32 v) { return api(s, IA_API_CMD_SET_CONFIG_PARAM, id, &v); }

static WORD32 get_param(aac *s, WORD32 id)
{
    WORD32 v = 0;
    if (fatal(api(s, IA_API_CMD_GET_CONFIG_PARAM, id, &v))) return 0;
    return v;
}

/* Builds the decoder state in the blocks. Allocates them on the first call only. */
static int codec_init(aac *s)
{
    int first = !s->mem[0].p;
    UWORD32 size = 0;
    if (ixheaacd_dec_api(NULL, IA_API_CMD_GET_API_SIZE, 0, &size) || !size || size > 8u << 20) return CORE_ERR_UNSUPP;
    if (first) {
        if (!block_get(&s->mem[0], size)) return CORE_ERR_NOMEM;
    } else {
        for (int i = 0; i < MEM_BLOCKS; i++)
            if (!block_zero(&s->mem[i])) return CORE_ERR_NOMEM;
    }
    if (fatal(api(s, IA_API_CMD_INIT, IA_CMD_TYPE_INIT_API_PRE_CONFIG_PARAMS, NULL))) return CORE_ERR_UNSUPP;
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_MP4FLAG, s->mp4 ? 1 : 0);
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_PCM_WDSZ, 16);
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_MAX_CHANNEL, 2);
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_DOWNMIX_STEREO, 1);
    /* without this a mono file writes one channel while reporting two */
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_TOSTEREO, 1);
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_PEAK_LIMITER, 0); /* 0 is "on": off would lose samples */
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_ESBR, 0);         /* plain SBR, less work */
    (void)set_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_PS_ENABLE, 1);

    size = 0;
    if (fatal(api(s, IA_API_CMD_GET_MEMTABS_SIZE, 0, &size)) || !size || size > 1u << 16) return CORE_ERR_UNSUPP;
    if (first && !block_get(&s->mem[1], size)) return CORE_ERR_NOMEM;
    if (fatal(api(s, IA_API_CMD_SET_MEMTABS_PTR, 0, s->mem[1].p))) return CORE_ERR_UNSUPP;
    if (fatal(api(s, IA_API_CMD_INIT, IA_CMD_TYPE_INIT_API_POST_CONFIG_PARAMS, NULL))) return CORE_ERR_UNSUPP;
    for (int i = 0; i < 4; i++) {
        WORD32 n = 0, type = 0;
        if (fatal(api(s, IA_API_CMD_GET_MEM_INFO_SIZE, i, &n)) || n <= 0 || n > 32 << 20) return CORE_ERR_UNSUPP;
        if (fatal(api(s, IA_API_CMD_GET_MEM_INFO_TYPE, i, &type))) return CORE_ERR_UNSUPP;
        block *b = &s->mem[2 + i];
        if (first && !block_get(b, (size_t)n)) return CORE_ERR_NOMEM;
        if ((size_t)n > b->n) return CORE_ERR_UNSUPP;
        if (fatal(api(s, IA_API_CMD_SET_MEM_PTR, i, b->p))) return CORE_ERR_UNSUPP;
        if (type == 2) s->in = b->p, s->in_cap = (size_t)n;  /* IA_MEMTYPE_INPUT */
        if (type == 3) s->out = b->p, s->out_cap = (size_t)n; /* IA_MEMTYPE_OUTPUT */
    }
    if (!s->in || !s->out) return CORE_ERR_UNSUPP;
    s->ready = 0;
    return CORE_OK;
}

/* One step of the set-up. 1 when it is done. */
static int codec_init_step(aac *s, const uint8_t *data, size_t len)
{
    if (len == 0 || len > s->in_cap) return CORE_ERR_UNSUPP;
    memcpy(s->in, data, len);
    UWORD32 n = (UWORD32)len;
    UWORD32 done = 0;
    WORD32 used = 0;
    if (fatal(api(s, IA_API_CMD_SET_INPUT_BYTES, 0, &n))) return CORE_ERR_CORRUPT;
    if (fatal(api(s, IA_API_CMD_INIT, IA_CMD_TYPE_INIT_PROCESS, NULL))) return CORE_ERR_UNSUPP;
    if (fatal(api(s, IA_API_CMD_INIT, IA_CMD_TYPE_INIT_DONE_QUERY, &done))) return CORE_ERR_UNSUPP;
    (void)api(s, IA_API_CMD_GET_CURIDX_INPUT_BUF, 0, &used);
    s->ready = done != 0;
    return s->ready;
}

/* Gives the decoder the stream description (MP4) and the first access unit, which
 * it only looks at: the same unit is decoded again afterwards. */
static int codec_config(aac *s, const uint8_t *first, size_t len)
{
    if (s->mp4) {
        int r = codec_init_step(s, s->mi.config, s->mi.config_size);
        if (r) return r < 0 ? r : CORE_OK;
    }
    for (int i = 0; i < 4; i++) {
        int r = codec_init_step(s, first, len);
        if (r) return r < 0 ? r : CORE_OK;
    }
    return CORE_ERR_UNSUPP;
}

/* One access unit. Returns the frames it gave (s->pcm), 0 for none, -1 on a fatal error. */
static int codec_decode(aac *s, const uint8_t *data, size_t len)
{
    if (len == 0 || len > s->in_cap) return 0;
    memmove(s->in, data, len); /* the last turn hands s->in itself back */
    UWORD32 n = (UWORD32)len;
    WORD32 bytes = 0, used = 0;
    if (fatal(api(s, IA_API_CMD_SET_INPUT_BYTES, 0, &n))) return -1;
    if (fatal(api(s, IA_API_CMD_EXECUTE, IA_CMD_TYPE_DO_EXECUTE, NULL))) return -1;
    (void)api(s, IA_API_CMD_GET_CURIDX_INPUT_BUF, 0, &used);
    if (fatal(api(s, IA_API_CMD_GET_OUTPUT_BYTES, 0, &bytes))) return -1;
    if (bytes <= 0 || (size_t)bytes > s->out_cap) return 0;
    WORD32 ch = get_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_NUM_CHANNELS);
    if (ch < 1 || ch > 2 || (s->channels && ch != s->channels)) return 0;
    s->pcm = s->out;
    return bytes / (2 * ch);
}

/* ---- ADTS ---- */
typedef struct adts { uint32_t len, blocks; uint8_t sf, chan, id, profile; } adts;

static int parse_adts(const uint8_t *p, adts *h)
{
    if (p[0] != 0xff || (p[1] & 0xf6) != 0xf0) return 0;
    h->id = (p[1] >> 3) & 1;
    h->profile = p[2] >> 6;
    h->sf = (p[2] >> 2) & 15;
    h->chan = (uint8_t)((p[2] & 1) << 2 | p[3] >> 6);
    h->len = (uint32_t)(p[3] & 3) << 11 | (uint32_t)p[4] << 3 | p[5] >> 5;
    h->blocks = (p[6] & 3u) + 1;
    return h->sf < 13 && h->len > ((p[1] & 1) ? 7u : 9u);
}

static void index_add(aac *s, uint32_t packet, int64_t off)
{
    if (packet != (uint64_t)s->count * s->stride) return;
    if (s->count == IDX_MAX) {
        for (uint32_t i = 0; i < IDX_MAX / 2; i++) s->index[i] = s->index[i * 2];
        s->count = IDX_MAX / 2;
        s->stride *= 2;
    }
    s->index[s->count++] = off;
}

/* The frame at or after *off, whole. */
static const uint8_t *adts_frame(aac *s, int64_t *off, adts *h)
{
    int64_t at = *off;
    for (int64_t skipped = 0; skipped <= RESYNC_LIMIT; skipped++, at++) {
        size_t avail;
        const uint8_t *p = dec_rd_at(&s->rd, at, 7, &avail);
        if (!p || avail < 7) return NULL;
        if (!parse_adts(p, h)) continue;
        p = dec_rd_at(&s->rd, at, h->len + 7u, &avail);
        if (!p || avail < h->len) continue;
        if (skipped && avail >= h->len + 7u) {
            adts n;
            if (!parse_adts(p + h->len, &n) || n.sf != h->sf) continue;
        }
        *off = at;
        return p;
    }
    return NULL;
}

/* ---- packets ---- */
/* Copies the next packet to the caller: pointer and length, 0 at the end, < 0 error. */
static int next_au(aac *s, const uint8_t **p)
{
    if (s->mp4) {
        if (s->packet >= s->mi.packets) return 0;
        int n = mp4_read(s->mp4, s->packet, s->rd.buf, DL_RD_CAP); /* rd is free for MP4 */
        s->packet++;
        *p = s->rd.buf;
        return n > 0 ? n : n < 0 && n != CORE_ERR_IO ? 1 : n; /* a damaged packet: a gap */
    }
    adts h;
    *p = adts_frame(s, &s->off, &h);
    if (!*p) return s->rd.err ? CORE_ERR_IO : 0;
    index_add(s, s->packet, s->off);
    s->off += h.len;
    s->packet++;
    return (int)h.len;
}

static int decode_next(aac *s)
{
    const uint8_t *p;
    int len = next_au(s, &p);
    if (len < 0) return len;
    /* the output limiter of libxaac holds back `delay` samples: one more turn of the
     * last unit pushes them out */
    int flush = len == 0;
    if (flush && (s->flushed || !s->delay || !s->last_len)) return 0;
    int n;
    if (flush) {
        s->flushed = 1;
        n = s->ready ? codec_decode(s, s->in, s->last_len) : 0;
    } else {
        s->last_len = (size_t)len;
        n = s->ready ? codec_decode(s, p, (size_t)len) : -1;
    }
    int expect = s->fresh ? s->fpp - s->delay : s->fpp;
    if (n < 0) { /* the decoder is lost: start it again for the packets that follow */
        if (flush) return 0;
        if (++s->bad > 64) return CORE_ERR_CORRUPT;
        int e = codec_init(s);
        if (!e) e = codec_config(s, p, (size_t)len);
        if (e == CORE_ERR_NOMEM) return e;
        s->fresh = 1;
        n = 0;
    } else if (n == 0) {
        if (++s->bad > 64) return CORE_ERR_CORRUPT;
        s->fresh = 0;
    } else {
        s->bad = 0;
        s->fresh = 0;
    }
    if (n != expect) { /* keep the time line: silence for what is missing */
        n = expect;
        s->pcm = NULL;
    }
    s->pcm_at = s->next_at;
    s->next_at += n;
    s->pcm_n = n;
    s->pcm_pos = 0;
    return 1;
}

static int aac_read(void *state, void *dst, int max_frames)
{
    aac *s = state;
    int32_t *out = dst;
    int done = 0;
    if (!dst || max_frames <= 0) return CORE_ERR_ARG;
    while (done < max_frames) {
        if (s->limit >= 0 && s->want >= s->skip + s->limit) break;
        if (s->pcm_pos >= s->pcm_n) {
            int r = decode_next(s);
            if (r <= 0) {
                if (r < 0 && !done) return r;
                break;
            }
            continue;
        }
        int64_t at = s->pcm_at + s->pcm_pos;
        if (at < s->want) {
            int64_t d = s->want - at;
            s->pcm_pos = d >= s->pcm_n - s->pcm_pos ? s->pcm_n : s->pcm_pos + (int)d;
            continue;
        }
        if (s->limit >= 0 && at >= s->skip + s->limit) break; /* the position ran past the end */
        int n = s->pcm_n - s->pcm_pos;
        if (n > max_frames - done) n = max_frames - done;
        if (s->limit >= 0 && n > s->skip + s->limit - at) n = (int)(s->skip + s->limit - at);
        int ch = s->channels;
        int32_t *o = out + (size_t)done * ch;
        if (!s->pcm) {
            memset(o, 0, (size_t)n * ch * sizeof *o);
        } else {
            const uint8_t *in = s->pcm + (size_t)s->pcm_pos * ch * 2;
            for (int i = 0; i < n * ch; i++, in += 2)
                o[i] = (int32_t)((uint32_t)in[0] << 16 | (uint32_t)in[1] << 24);
        }
        s->pcm_pos += n;
        s->want += n;
        done += n;
    }
    return done;
}

/* Restarts the decoder so that the next packet read is number `packet`. */
static int restart(aac *s, uint32_t packet)
{
    int e = codec_init(s);
    if (e) return e;
    s->pcm_n = s->pcm_pos = s->bad = s->flushed = 0;
    s->last_len = 0;
    s->pcm = NULL;
    s->fresh = 1;
    if (s->mp4) {
        s->packet = packet;
    } else {
        uint32_t i = s->count ? s->count - 1 : 0;
        if (packet / s->stride < i) i = packet / s->stride;
        uint32_t no = s->count ? i * s->stride : 0;
        int64_t off = s->count ? s->index[i] : s->data_start;
        adts h;
        while (no < packet && adts_frame(s, &off, &h)) {
            index_add(s, no, off);
            off += h.len;
            no++;
        }
        s->off = off;
        s->packet = no;
    }
    s->next_at = (int64_t)s->packet * s->fpp;
    /* look at the first unit for the set-up, then step back to it */
    uint32_t number = s->packet;
    int64_t off = s->off;
    const uint8_t *p;
    int len = next_au(s, &p);
    s->packet = number;
    s->off = off;
    if (len <= 0) return len; /* the end */
    return codec_config(s, p, (size_t)len);
}

static int aac_seek(void *state, int64_t frame)
{
    aac *s = state;
    if (frame < 0) return CORE_ERR_ARG;
    if (!s->rd.io.seek) return CORE_ERR_UNSUPP;
    if (s->limit >= 0 && frame > s->limit) frame = s->limit;
    if (frame > INT64_MAX / 4) frame = INT64_MAX / 4;
    int64_t want = s->skip + frame;
    int64_t target = want / s->fpp;
    if (s->mp4 && target > s->mi.packets) target = s->mi.packets;
    if (target > (int64_t)1 << 30) target = (int64_t)1 << 30;
    int pre = s->sbr ? PREROLL_SBR : PREROLL_LC;
    s->rd.err = 0;
    s->want = want;
    return restart(s, (uint32_t)(target > pre ? target - pre : 0));
}

static void aac_close(void *state)
{
    aac *s = state;
    if (!s) return;
    for (int i = 0; i < MEM_BLOCKS; i++) block_put(&s->mem[i]);
    if (s->mp4) mp4_close(s->mp4);
    free(s);
}

/* Decodes the first packets to learn rate, channels and frames per packet (HE-AAC
 * is often not announced anywhere else), and what the limiter holds back. */
static int learn_format(aac *s)
{
    int first = 0;
    for (int i = 0; i < 8; i++) {
        const uint8_t *p;
        int len = next_au(s, &p);
        if (len <= 0) break;
        if (i == 0) {
            int e = codec_config(s, p, (size_t)len);
            if (e) return e;
        }
        int n = codec_decode(s, p, (size_t)len);
        if (n < 0) return CORE_ERR_CORRUPT;
        if (n == 0) continue;
        if (!first) {
            first = n;
            if (i + 1 < 8) continue;
        }
        WORD32 rate = get_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_SAMP_FREQ);
        WORD32 ch = get_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_NUM_CHANNELS);
        if (rate < 7350 || rate > 96000 || ch < 1 || ch > 2 || n < 120 || n > 8192 || first > n) return CORE_ERR_UNSUPP;
        s->rate = (uint32_t)rate;
        s->channels = (uint8_t)ch;
        s->fpp = n;
        s->delay = n - first;
        s->sbr = get_param(s, IA_XHEAAC_DEC_CONFIG_PARAM_SBR_MODE) > 0;
        return CORE_OK;
    }
    return s->rd.err ? CORE_ERR_IO : CORE_ERR_UNSUPP;
}

/* AAC-LC, Main, LTP, and HE-AAC v1/v2 on top of them. libxaac could try more; the
 * tools for that are not compiled in. */
static int asc_ok(const uint8_t *p, size_t n)
{
    uint32_t bit = 0;
    uint32_t v;
#define GET(k) do { v = 0; for (unsigned i_ = 0; i_ < (k); i_++, bit++) { \
        if (bit >= n * 8) return 0; \
        v = v << 1 | ((p[bit / 8] >> (7 - bit % 8)) & 1); } } while (0)
    uint32_t aot, rate_index;
    GET(5);
    aot = v;
    GET(4);
    rate_index = v;
    if (rate_index == 15) GET(24);
    GET(4); /* channel configuration */
    if (aot == 5 || aot == 29) { /* SBR or PS announced: the core type follows */
        GET(4);
        if (v == 15) GET(24);
        GET(5);
        aot = v;
    }
#undef GET
    return aot == 1 || aot == 2 || aot == 4;
}

static int aac_probe(const uint8_t *head, size_t n, const char *ext)
{
    int mp4_ext = ext && (!strcmp(ext, "m4a") || !strcmp(ext, "m4b") || !strcmp(ext, "mp4"));
    if (n >= 8 && !memcmp(head + 4, "ftyp", 4)) return mp4_ext ? 60 : 50;
    adts a, b;
    if (n >= 10 && parse_adts(head, &a)) {
        if ((size_t)a.len + 7 <= n && parse_adts(head + a.len, &b) && a.sf == b.sf) return 85;
        return 40;
    }
    return mp4_ext || (ext && !strcmp(ext, "aac")) ? 20 : 0;
}

static int aac_open(const dec_io *io, void **state, dec_info *info)
{
    if (!io || !io->read || !state || !info) return CORE_ERR_ARG;
    aac *s = calloc(1, sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    dec_rd_init(&s->rd, io);
    s->stride = 16;
    s->limit = -1;
    int err = CORE_ERR_UNSUPP;
    size_t avail;
    int64_t bytes = 0;

    const uint8_t *p = dec_rd_at(&s->rd, 0, 12, &avail);
    if (!p || avail < 12) goto fail;
    if (!memcmp(p + 4, "ftyp", 4) || !memcmp(p + 4, "moov", 4)) {
        if (!io->seek || io->seek(io->ctx, 0) < 0) goto fail;
        err = mp4_open(&s->mp4, io, &s->mi);
        if (err) goto fail;
        s->rd.iopos = -1; /* mp4 moved the source */
        s->rd.len = 0;
        err = CORE_ERR_UNSUPP;
        if (s->mi.codec != CODEC_AAC || !s->mi.config || s->mi.max_packet > MAX_AU || !s->mi.packets ||
            !asc_ok(s->mi.config, s->mi.config_size))
            goto fail;
    } else {
        int64_t off = 0;
        for (int i = 0; i < 4; i++) {
            p = dec_rd_at(&s->rd, off, 10, &avail);
            if (!p || avail < 10 || !dec_id3_len(p)) break;
            off += dec_id3_len(p);
        }
        adts h, h2;
        p = adts_frame(s, &off, &h);
        if (!p || off > 1 << 20) goto fail;
        int64_t next = off + h.len;
        p = dec_rd_at(&s->rd, next, 7, &avail);
        if (p && avail >= 7 && (!parse_adts(p, &h2) || h2.sf != h.sf)) goto fail;
        s->data_start = s->off = off;
        s->data_end = io->size;
    }

    err = codec_init(s);
    if (err) goto fail;
    err = learn_format(s);
    if (err) goto fail;

    int64_t total = -1;
    if (s->mp4) {
        /* mp4 counts in its own time unit; scale by what one packet really gives */
        uint32_t unit = s->mi.frames_per_packet ? s->mi.frames_per_packet : 1024;
        double k = (double)s->fpp / unit;
        int64_t all = (int64_t)s->mi.packets * s->fpp;
        s->skip = (int64_t)(s->mi.skip_start * k + 0.5);
        if (s->skip > all) s->skip = 0;
        double n = (double)s->mi.frames * k + 0.5;
        /* the SBR filter bank delays the sound by this much at the output rate, and
         * neither iTunSMPB nor an edit list counts it (measured on Apple's files) */
        if (s->sbr && s->skip + SBR_DELAY <= all) s->skip += SBR_DELAY;
        s->limit = s->mi.frames >= 0 && n < (double)(all - s->skip) ? (int64_t)n : all - s->skip;
        total = s->limit;
        bytes = io->size;
    } else if (io->seek && io->size > 0) {
        /* count the frames: ADTS has no header that says how long it is */
        int64_t off = s->data_start;
        uint32_t n = 0;
        adts h;
        while (n < 1u << 30 && adts_frame(s, &off, &h)) {
            index_add(s, n, off);
            off += h.len;
            n++;
        }
        if (s->rd.err) {
            err = CORE_ERR_IO;
            goto fail;
        }
        total = (int64_t)n * s->fpp;
        s->limit = total;
        bytes = off - s->data_start;
    }

    if (io->seek) {
        err = restart(s, 0);
        if (err) goto fail;
    } else {
        s->fresh = 0; /* a stream cannot go back: the units just looked at are gone */
        s->next_at = (int64_t)s->packet * s->fpp;
        s->skip = s->next_at;
    }
    s->want = s->skip;

    memset(info, 0, sizeof *info);
    info->codec = CODEC_AAC;
    info->fmt.rate = s->rate;
    info->fmt.channels = s->channels;
    info->fmt.bits = 16;
    info->fmt.sample = SAMPLE_S32;
    info->frames = total;
    info->bitrate = dec_avg_bitrate(bytes, total, s->rate);
    info->exact_seek = io->seek != NULL;
    *state = s;
    return CORE_OK;
fail:
    aac_close(s);
    return err;
}

const dec_ops dec_aac_ops = { "aac", aac_probe, aac_open, aac_read, aac_seek, aac_close };

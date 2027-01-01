/* dec_wv.c - WavPack (lossless, and hybrid without its correction file) through libwavpack
 * (third_party/wavpack). libwavpack frees and allocates buffers for every block, so its
 * malloc, calloc, realloc and free are renamed by third_party/wavpack/build.flags to the
 * functions here. They serve it from one arena made in open(): read() and seek() allocate
 * nothing from the system, and a hostile file cannot take more than the arena. */
#include "dec_util.h"
#include "../third_party/wavpack/wavpack.h"
#include <stdio.h> /* SEEK_SET */
#include <stdlib.h>

#define WV_CHUNK 1024
/* With the object itself this stays under the 2 MiB of decoder.h. Pages that are never
 * used are never resident. */
#define WV_ARENA ((size_t)1900 * 1024)

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#define WV_REDZONE 32
#endif
#endif
#ifndef WV_REDZONE
#define WV_REDZONE 0
#define ASAN_POISON_MEMORY_REGION(p, n) ((void)(p), (void)(n))
#define ASAN_UNPOISON_MEMORY_REGION(p, n) ((void)(p), (void)(n))
#endif

/* Blocks lie end to end; each starts with this. size counts the payload. */
typedef struct wv_block { size_t size, used; } __attribute__((aligned(16))) wv_block;

typedef struct wv_arena { uint8_t *base; size_t len; } wv_arena;

/* The arena of the decoder that is inside libwavpack on this thread. Each entry point
 * below sets it before it calls the library. */
static _Thread_local wv_arena *wv_current;

void *dec_wv_malloc(size_t n);
void *dec_wv_calloc(size_t count, size_t n);
void *dec_wv_realloc(void *p, size_t n);
void dec_wv_free(void *p);

void *dec_wv_malloc(size_t n)
{
    wv_arena *a = wv_current;
    if (!a || n > a->len) return NULL;
    size_t need = (n + WV_REDZONE + 15) & ~(size_t)15;
    for (size_t at = 0; at < a->len;) {
        wv_block *b = (wv_block *)(void *)(a->base + at);
        if (!b->used) {
            /* join the free blocks that follow */
            for (size_t next = at + sizeof *b + b->size; next < a->len;) {
                wv_block *c = (wv_block *)(void *)(a->base + next);
                ASAN_UNPOISON_MEMORY_REGION(c, sizeof *c);
                if (c->used) break;
                b->size += sizeof *c + c->size;
                next += sizeof *c + c->size;
            }
            if (b->size >= need) {
                if (b->size - need > sizeof *b) {
                    wv_block *rest = (wv_block *)(void *)(a->base + at + sizeof *b + need);
                    ASAN_UNPOISON_MEMORY_REGION(rest, sizeof *rest);
                    rest->size = b->size - need - sizeof *b;
                    rest->used = 0;
                    b->size = need;
                }
                b->used = 1;
                ASAN_UNPOISON_MEMORY_REGION(b + 1, n);
                ASAN_POISON_MEMORY_REGION((uint8_t *)(b + 1) + n, b->size - n);
                return b + 1;
            }
        }
        at += sizeof *b + b->size;
    }
    return NULL;
}

void dec_wv_free(void *p)
{
    if (!p) return;
    wv_block *b = (wv_block *)p - 1;
    b->used = 0;
    ASAN_POISON_MEMORY_REGION(p, b->size);
}

void *dec_wv_calloc(size_t count, size_t n)
{
    if (n && count > SIZE_MAX / n) return NULL;
    void *p = dec_wv_malloc(count * n);
    if (p) memset(p, 0, count * n);
    return p;
}

void *dec_wv_realloc(void *p, size_t n)
{
    void *q = dec_wv_malloc(n);
    if (!q || !p) return q;
    size_t old = ((wv_block *)p - 1)->size;
    ASAN_UNPOISON_MEMORY_REGION(p, old);
    memcpy(q, p, old < n ? old : n);
    dec_wv_free(p);
    return q;
}

typedef struct wv {
    wv_arena        arena;
    dec_io          io;
    int64_t         at;
    int             pushed;  /* -1: none */
    WavpackContext *wpc;
    WavpackStreamReader64 rd;
    int64_t         pos, frames;
    uint32_t        channels, bits, bytes;
    uint8_t         is_float, dead;
} wv;

static int32_t wv_read_bytes(void *id, void *data, int32_t n)
{
    wv *s = id;
    uint8_t *d = data;
    int32_t got = 0;
    if (n <= 0) return 0;
    if (s->pushed >= 0) { *d++ = (uint8_t)s->pushed; s->pushed = -1; got = 1; }
    int64_t r = dec_io_full(&s->io, d, (size_t)(n - got));
    if (r > 0) { got += (int32_t)r; }
    s->at += r > 0 ? r : 0;
    return got;
}
static int32_t wv_write_bytes(void *id, void *data, int32_t n) { (void)id; (void)data; (void)n; return 0; }
static int64_t wv_get_pos(void *id) { wv *s = id; return s->at - (s->pushed >= 0); }
static int wv_seek_to(wv *s, int64_t to)
{
    if (to < 0 || s->io.seek(s->io.ctx, to) < 0) return -1;
    s->at = to;
    s->pushed = -1;
    return 0;
}
static int wv_set_abs(void *id, int64_t pos) { return wv_seek_to(id, pos); }
static int wv_set_rel(void *id, int64_t delta, int mode)
{
    wv *s = id;
    int64_t base = mode == SEEK_SET ? 0 : mode == SEEK_CUR ? wv_get_pos(s) : s->io.size;
    if (base < 0 || delta > INT64_MAX / 2 || delta < -(INT64_MAX / 2)) return -1;
    return wv_seek_to(s, base + delta);
}
static int wv_push_back(void *id, int c)
{
    wv *s = id;
    if (s->pushed >= 0) return EOF;
    s->pushed = c & 0xFF;
    return c;
}
static int64_t wv_length(void *id) { wv *s = id; return s->io.size > 0 ? s->io.size : 0; }
static int wv_can_seek(void *id) { (void)id; return 1; }

static void wv_close(void *state)
{
    wv *s = state;
    if (!s) return;
    wv_current = &s->arena;
    if (s->wpc) WavpackCloseFile(s->wpc);
    wv_current = NULL;
    if (s->arena.base) ASAN_UNPOISON_MEMORY_REGION(s->arena.base, s->arena.len);
    free(s->arena.base);
    free(s);
}

static int wv_probe(const uint8_t *h, size_t n, const char *ext)
{
    if (n >= 10 && !memcmp(h, "wvpk", 4) && dec_le16(h + 8) >= 0x402 && dec_le16(h + 8) <= 0x410) return 100;
    return ext && !strcmp(ext, "wv") ? 20 : 0;
}

static int wv_open(const dec_io *io, void **state, dec_info *info)
{
    if (!dec_seekable(io)) return CORE_ERR_UNSUPP;
    uint8_t h[10];
    if (dec_exact_at(io, dec_skip_id3(io), h, sizeof h) != CORE_OK || wv_probe(h, sizeof h, "") < 100)
        return CORE_ERR_UNSUPP;
    wv *s = calloc(1, sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    s->arena.len = WV_ARENA;
    s->arena.base = malloc(WV_ARENA);
    if (!s->arena.base) { free(s); return CORE_ERR_NOMEM; }
    wv_block *first = (wv_block *)(void *)s->arena.base;
    first->size = WV_ARENA - sizeof *first;
    first->used = 0;
    ASAN_POISON_MEMORY_REGION(first + 1, first->size);
    s->io = *io;
    s->pushed = -1;
    s->rd = (WavpackStreamReader64){ .read_bytes = wv_read_bytes, .write_bytes = wv_write_bytes,
        .get_pos = wv_get_pos, .set_pos_abs = wv_set_abs, .set_pos_rel = wv_set_rel,
        .push_back_byte = wv_push_back, .get_length = wv_length, .can_seek = wv_can_seek };
    char msg[80];
    if (wv_seek_to(s, 0) < 0) { wv_close(s); return CORE_ERR_IO; }
    wv_current = &s->arena;
    s->wpc = WavpackOpenFileInputEx64(&s->rd, s, NULL, msg, OPEN_NORMALIZE, 0);
    if (!s->wpc) { wv_close(s); return CORE_ERR_CORRUPT; }

    int ch = WavpackGetNumChannels(s->wpc), bits = WavpackGetBitsPerSample(s->wpc);
    int bytes = WavpackGetBytesPerSample(s->wpc);
    uint32_t rate = WavpackGetSampleRate(s->wpc);
    if (ch < 1 || ch > 8 || bytes < 1 || bytes > 4 || bits < 1 || bits > bytes * 8 || rate < 1 || rate > 768000 ||
        (WavpackGetQualifyMode(s->wpc) & QMODE_DSD_AUDIO)) {
        wv_close(s);
        return CORE_ERR_UNSUPP;
    }
    s->channels = (uint32_t)ch;
    s->bits = (uint32_t)bits;
    s->bytes = (uint32_t)bytes;
    s->is_float = (WavpackGetMode(s->wpc) & MODE_FLOAT) != 0;
    int64_t n = WavpackGetNumSamples64(s->wpc);
    s->frames = n >= 0 && n < INT64_MAX / 64 ? n : -1;

    memset(info, 0, sizeof *info);
    info->codec = CODEC_WAVPACK;
    info->fmt.rate = rate;
    info->fmt.channels = (uint8_t)ch;
    info->fmt.bits = (uint8_t)(s->is_float ? 32 : bits);
    info->fmt.sample = SAMPLE_S32;
    info->frames = s->frames;
    info->bitrate = dec_bitrate(io->size, s->frames, rate);
    info->exact_seek = 1;
    *state = s;
    return CORE_OK;
}

static int wv_read(void *state, void *dst, int max_frames)
{
    wv *s = state;
    if (!s || !dst || max_frames <= 0) return CORE_ERR_ARG;
    if (s->dead) return CORE_ERR_CORRUPT;
    wv_current = &s->arena;
    int done = 0;
    while (done < max_frames) {
        int64_t want = max_frames - done;
        if (want > WV_CHUNK) want = WV_CHUNK;
        if (s->frames >= 0 && want > s->frames - s->pos) want = s->frames - s->pos;
        if (want <= 0) break;
        int32_t *d = (int32_t *)dst + (size_t)done * s->channels;
        uint32_t got = WavpackUnpackSamples(s->wpc, d, (uint32_t)want);
        if (got == 0) break;
        size_t n = (size_t)got * s->channels;
        if (s->is_float) {
            for (size_t i = 0; i < n; i++) {
                float f;
                memcpy(&f, &d[i], 4);
                double v = (double)f * 2147483648.0;
                d[i] = !(v == v) ? 0 : v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (int32_t)(v < 0 ? v - 0.5 : v + 0.5);
            }
        } else {
            unsigned up = 32 - s->bytes * 8; /* values are right-justified in bytes */
            for (size_t i = 0; i < n; i++) d[i] = (int32_t)((uint32_t)d[i] << up);
        }
        done += (int)got;
        s->pos += got;
    }
    return done;
}

static int wv_seek(void *state, int64_t frame)
{
    wv *s = state;
    if (!s || frame < 0) return CORE_ERR_ARG;
    if (s->dead) return CORE_ERR_CORRUPT;
    if (s->frames >= 0 && frame >= s->frames) { s->pos = s->frames; return CORE_OK; }
    wv_current = &s->arena;
    /* after a failed seek libwavpack allows nothing but close */
    if (!WavpackSeekSample64(s->wpc, frame)) { s->dead = 1; return CORE_ERR_CORRUPT; }
    s->pos = frame;
    return CORE_OK;
}

const dec_ops dec_wv_ops = { "wavpack", wv_probe, wv_open, wv_read, wv_seek, wv_close };

/* dec_flac.c - FLAC and Ogg FLAC through dr_flac (third_party/dr_flac). */
#include "dec_util.h"
#include <stdlib.h>

#define DR_FLAC_NO_STDIO
#include "../third_party/dr_flac/dr_flac.h"

/* Largest legal block: 65535 frames * 8 channels * 4 bytes, plus the object. */
#define FLAC_MEM_LIMIT ((size_t)2200 * 1024)

typedef struct flac {
    dec_io   io;
    int64_t  at;              /* byte position in the source */
    size_t   mem;             /* bytes dr_flac holds */
    drflac  *f;
    int64_t  pos, frames;     /* frames: -1 unknown */
    uint8_t  broken;
} flac;

typedef union flac_hdr { size_t n; long long align_i; double align_d; } flac_hdr;

static void *flac_malloc(size_t n, void *ud)
{
    flac *s = ud;
    if (n > FLAC_MEM_LIMIT || s->mem > FLAC_MEM_LIMIT - n) return NULL;
    flac_hdr *h = malloc(sizeof *h + n);
    if (!h) return NULL;
    h->n = n;
    s->mem += n;
    return h + 1;
}

static void flac_free(void *p, void *ud)
{
    flac *s = ud;
    if (!p) return;
    flac_hdr *h = (flac_hdr *)p - 1;
    s->mem -= h->n;
    free(h);
}

static void *flac_realloc(void *p, size_t n, void *ud)
{
    void *q = flac_malloc(n, ud);
    if (q && p) {
        size_t old = ((flac_hdr *)p - 1)->n;
        memcpy(q, p, old < n ? old : n);
        flac_free(p, ud);
    }
    return q;
}

static size_t flac_on_read(void *ud, void *dst, size_t n)
{
    flac *s = ud;
    int64_t r = dec_io_full(&s->io, dst, n);
    if (r <= 0) return 0;
    s->at += r;
    return (size_t)r;
}

static drflac_bool32 flac_on_seek(void *ud, int offset, drflac_seek_origin origin)
{
    flac *s = ud;
    int64_t to = offset;
    if (origin == DRFLAC_SEEK_CUR) to += s->at;
    else if (origin == DRFLAC_SEEK_END) {
        if (s->io.size < 0 || !s->io.seek) return DRFLAC_FALSE;
        to += s->io.size;
    }
    if (to < 0 || (s->io.size >= 0 && to > s->io.size)) return DRFLAC_FALSE;
    if (!s->io.seek) {           /* a server that only sends from the start: read on to the place */
        uint8_t skip[1024];
        while (s->at < to) {
            size_t n = to - s->at < (int64_t)sizeof skip ? (size_t)(to - s->at) : sizeof skip;
            if (flac_on_read(s, skip, n) != n) return DRFLAC_FALSE;
        }
        return s->at == to;
    }
    if (s->io.seek(s->io.ctx, to) < 0) return DRFLAC_FALSE;
    s->at = to;
    return DRFLAC_TRUE;
}

static drflac_bool32 flac_on_tell(void *ud, drflac_int64 *cursor)
{
    *cursor = ((flac *)ud)->at;
    return DRFLAC_TRUE;
}

static int flac_start(flac *s)
{
    drflac_allocation_callbacks a = { s, flac_malloc, flac_realloc, flac_free };
    s->f = drflac_open(flac_on_read, flac_on_seek, flac_on_tell, s, &a);
    s->pos = 0;
    return s->f ? CORE_OK : CORE_ERR_CORRUPT;
}

static void flac_close(void *state)
{
    flac *s = state;
    if (!s) return;
    if (s->f) drflac_close(s->f);
    free(s);
}

/* Ogg FLAC written to a pipe has no length in its header. The last page knows it. */
static int64_t flac_ogg_length(const dec_io *io)
{
    uint8_t b[4096 + 14];
    if (!io->seek || io->size < 27) return -1;
    for (int64_t end = io->size; end > 0 && end > io->size - 70000; end -= 4096) {
        int64_t at = end > 4096 ? end - 4096 : 0;
        int64_t n = dec_read_at(io, at, b, sizeof b);
        for (int64_t i = n - 14; i >= 0; i--) {
            if (memcmp(b + i, "OggS\0", 5)) continue;
            uint64_t g = dec_le64(b + i + 6);
            if (g != 0 && g < (uint64_t)INT64_MAX / 64) return (int64_t)g;
        }
    }
    return -1;
}

static int flac_open(const dec_io *io, void **state, dec_info *info)
{
    if (!io || !io->read) return CORE_ERR_ARG;
    /* Only take files that look like FLAC: dr_flac searches, we should not. */
    uint8_t h[33];
    if (io->seek) {
        int64_t at = dec_skip_id3(io);
        if (dec_exact_at(io, at, h, sizeof h) != CORE_OK) return CORE_ERR_UNSUPP;
        if (memcmp(h, "fLaC", 4) && (memcmp(h, "OggS", 4) || memcmp(h + 29, "FLAC", 4))) return CORE_ERR_UNSUPP;
        if (io->seek(io->ctx, 0) < 0) return CORE_ERR_IO;
    }
    flac *s = calloc(1, sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    s->io = *io;
    int e = flac_start(s);
    if (e) { free(s); return e; }
    drflac *f = s->f;
    if (f->channels < 1 || f->channels > 8 || f->sampleRate == 0 || f->sampleRate > 768000 ||
        f->bitsPerSample < 4 || f->bitsPerSample > 32) {
        flac_close(s);
        return CORE_ERR_UNSUPP;
    }
    s->frames = f->totalPCMFrameCount && f->totalPCMFrameCount < (uint64_t)INT64_MAX / 64
              ? (int64_t)f->totalPCMFrameCount : -1;
    memset(info, 0, sizeof *info);
    info->codec = CODEC_FLAC;
    info->fmt.rate = f->sampleRate;
    info->fmt.channels = f->channels;
    info->fmt.bits = f->bitsPerSample;
    info->fmt.sample = SAMPLE_S32;
    info->frames = s->frames;
    if (info->frames < 0 && io->seek && f->container == drflac_container_ogg) {
        /* a display length only: reads still run to the real end */
        int64_t at = s->at;
        info->frames = flac_ogg_length(&s->io);
        if (io->seek(io->ctx, at) < 0) { flac_close(s); return CORE_ERR_IO; }
    }
    info->bitrate = dec_bitrate(io->size, info->frames, f->sampleRate);
    info->exact_seek = io->seek != NULL;
    *state = s;
    return CORE_OK;
}

static int flac_read(void *state, void *dst, int max_frames)
{
    flac *s = state;
    if (!s || !dst || max_frames <= 0) return CORE_ERR_ARG;
    if (s->broken) return CORE_ERR_IO;
    uint64_t want = (uint64_t)max_frames;
    if (s->frames >= 0) {
        if (s->pos >= s->frames) return 0;
        if (want > (uint64_t)(s->frames - s->pos)) want = (uint64_t)(s->frames - s->pos);
    }
    uint64_t got = drflac_read_pcm_frames_s32(s->f, want, (drflac_int32 *)dst);
    s->pos += (int64_t)got;
    return (int)got;
}

/* Decode and drop up to frame. Used when dr_flac's seek gives up. */
static void flac_skip_to(flac *s, int64_t frame)
{
    while (s->pos < frame) {
        uint64_t n = (uint64_t)(frame - s->pos);
        if (n > 4096) n = 4096;
        uint64_t got = drflac_read_pcm_frames_s32(s->f, n, NULL);
        if (got == 0) break;
        s->pos += (int64_t)got;
    }
}

static int flac_seek(void *state, int64_t frame)
{
    flac *s = state;
    if (!s || frame < 0) return CORE_ERR_ARG;
    if (!s->io.seek) return CORE_ERR_UNSUPP;
    if (s->broken) return CORE_ERR_IO;
    if (s->frames >= 0 && frame >= s->frames) { s->pos = s->frames; return CORE_OK; }
    if (drflac_seek_to_pcm_frame(s->f, (drflac_uint64)frame)) {
        s->pos = frame;
        return CORE_OK;
    }
    /* A seek past an unknown end, or a failed seek that left the decoder anywhere: start again.
     * drflac_open allocates; this is the one path where seek() does. */
    drflac_close(s->f);
    s->f = NULL;
    s->at = 0;
    if (s->io.seek(s->io.ctx, 0) < 0 || flac_start(s) != CORE_OK) { s->broken = 1; return CORE_ERR_IO; }
    flac_skip_to(s, frame);
    return CORE_OK;
}

static int flac_probe(const uint8_t *h, size_t n, const char *ext)
{
    if (n >= 4 && !memcmp(h, "fLaC", 4)) return 100;
    if (n >= 33 && !memcmp(h, "OggS", 4) && !memcmp(h + 29, "FLAC", 4)) return 100;
    return ext && (!strcmp(ext, "flac") || !strcmp(ext, "fla")) ? 20 : 0;
}

const dec_ops dec_flac_ops = { "flac", flac_probe, flac_open, flac_read, flac_seek, flac_close };

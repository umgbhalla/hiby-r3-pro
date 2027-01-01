/* decoder.h - one interface for every audio file format.
 *
 * Each decoder is one const dec_ops. A directory exports a NULL-ended table:
 *   core/decode_lossless: dec_lossless   core/decode_lossy: dec_lossy   core/dsd: dec_dsd
 * The engine owns dec_open() (core/engine/dec_open.c), which tries the tables.
 *
 * Rules for a decoder:
 *  - Files are hostile. Check every length against the space left. Never trust a
 *    header count for an allocation. Never loop without consuming input.
 *  - All allocation happens in open(), in total at most 2 MiB. read() and seek() allocate nothing.
 *  - One object is used by one thread. No globals that change.
 *  - A damaged frame in mid-file: skip it and go on. Give up after 64 in a row. */
#ifndef DECODER_H
#define DECODER_H

#include "core_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- byte source ---- supplied by the caller, outlives the decoder */
typedef struct dec_io {
    void   *ctx;
    int64_t (*read)(void *ctx, void *dst, size_t n);  /* bytes read, 0 at the end, < 0 error; may be short */
    int     (*seek)(void *ctx, int64_t pos);          /* from the start; NULL when it cannot seek */
    int64_t size;                                     /* bytes, -1 when unknown (a stream) */
} dec_io;

typedef struct dec_info {
    core_codec  codec;
    core_format fmt;
    int64_t     frames;      /* after encoder delay and padding are removed; -1 unknown */
    uint32_t    bitrate;     /* bits per second, average; 0 unknown */
    uint8_t     exact_seek;  /* 1: seek lands on the exact frame */
} dec_info;

typedef struct dec_ops {
    const char *name;
    /* head holds up to 4096 first bytes. ext is lower case without the dot, or "".
     * Returns 0 (no) to 100 (certain). Content counts for more than ext: a match by
     * ext alone scores at most 20. */
    int  (*probe)(const uint8_t *head, size_t n, const char *ext);
    /* io is at byte 0. CORE_ERR_UNSUPP means "try the next decoder" (an M4A with the
     * other codec, for example). On failure nothing is left allocated. */
    int  (*open)(const dec_io *io, void **state, dec_info *info);
    /* Fills up to max_frames interleaved frames in fmt.sample layout.
     * Returns frames (1..max_frames), 0 at the end, < 0 on error.
     * Encoder delay and padding are already cut, which is what makes gapless work. */
    int  (*read)(void *state, void *dst, int max_frames);
    /* Next read() starts at this frame. Past the end is the end. */
    int  (*seek)(void *state, int64_t frame);
    void (*close)(void *state);  /* NULL is fine */
} dec_ops;

extern const dec_ops *const dec_lossless[];
extern const dec_ops *const dec_lossy[];
extern const dec_ops *const dec_dsd[];

/* ---- opened file ---- */
typedef struct decoder {
    const dec_ops *ops;
    void          *state;
    dec_info       info;
} decoder;

/* Probes all tables, opens the best match, tries the next on CORE_ERR_UNSUPP.
 * Skips a leading ID3v2 tag for the probe. d is zeroed on failure. */
int dec_open(decoder *d, const dec_io *io, const char *ext);

static inline int dec_read(decoder *d, void *dst, int max_frames)
{
    return d->ops ? d->ops->read(d->state, dst, max_frames) : CORE_ERR_STATE;
}
static inline int dec_seek(decoder *d, int64_t frame)
{
    return d->ops ? d->ops->seek(d->state, frame) : CORE_ERR_STATE;
}
static inline void dec_close(decoder *d)
{
    if (d->ops) d->ops->close(d->state);
    d->ops = NULL;
    d->state = NULL;
}

/* Reads exactly n bytes unless the file ends. Returns the count or < 0. */
static inline int64_t dec_io_full(const dec_io *io, void *dst, size_t n)
{
    size_t got = 0;
    while (got < n) {
        int64_t r = io->read(io->ctx, (uint8_t *)dst + got, n - got);
        if (r < 0) return r;
        if (r == 0) break;
        if ((uint64_t)r > n - got) return CORE_ERR_IO;  /* a broken source */
        got += (size_t)r;
    }
    return (int64_t)got;
}

/* CUE sheets and SACD images hold several tracks in one file. A decoder always presents
 * the whole file (an SACD image: its whole stereo area) as one stream. The library gives
 * each track its own id with a frame range, and the engine plays that range. */

#ifdef __cplusplus
}
#endif
#endif

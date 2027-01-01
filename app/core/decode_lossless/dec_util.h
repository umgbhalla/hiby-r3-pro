/* dec_util.h - helpers private to core/decode_lossless. */
#ifndef DEC_UTIL_H
#define DEC_UTIL_H

#include "decoder.h"
#include <string.h>

static inline uint16_t dec_le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t dec_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint64_t dec_le64(const uint8_t *p) { return dec_le32(p) | (uint64_t)dec_le32(p + 4) << 32; }
static inline uint16_t dec_be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t dec_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}
static inline uint64_t dec_be64(const uint8_t *p) { return (uint64_t)dec_be32(p) << 32 | dec_be32(p + 4); }

static inline int dec_seekable(const dec_io *io) { return io && io->read && io->seek; }

/* Up to n bytes at pos. Returns the count (short only at the end) or < 0. */
static inline int64_t dec_read_at(const dec_io *io, int64_t pos, void *dst, size_t n)
{
    if (pos < 0 || io->seek(io->ctx, pos) < 0) return CORE_ERR_IO;
    return dec_io_full(io, dst, n);
}
/* All n bytes or an error. */
static inline int dec_exact_at(const dec_io *io, int64_t pos, void *dst, size_t n)
{
    int64_t r = dec_read_at(io, pos, dst, n);
    if (r < 0) return CORE_ERR_IO;
    return (size_t)r == n ? CORE_OK : CORE_ERR_CORRUPT;
}
static inline uint32_t dec_bitrate(int64_t bytes, int64_t frames, uint32_t rate)
{
    if (bytes <= 0 || frames <= 0 || rate == 0) return 0;
    double b = (double)bytes * 8.0 * rate / (double)frames;
    return b > 4e9 ? 0 : (uint32_t)b;
}
/* Bytes taken by ID3v2 tags at the start of the file. */
static inline int64_t dec_skip_id3(const dec_io *io)
{
    int64_t pos = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t h[10];
        if (dec_exact_at(io, pos, h, sizeof h) != CORE_OK || memcmp(h, "ID3", 3) != 0) break;
        pos += 10 + ((int64_t)(h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127));
        if (h[5] & 16) pos += 10;
    }
    return pos;
}

extern const dec_ops dec_flac_ops, dec_wav_ops, dec_aiff_ops, dec_alac_ops, dec_ape_ops, dec_wv_ops;

#endif

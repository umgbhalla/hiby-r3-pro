/* dl.h - helpers private to core/decode_lossy. */
#ifndef DL_H
#define DL_H

#include "decoder.h"

#include <string.h>

/* ---- windowed reader: works on seekable files and on streams ---- */
#define DL_RD_CAP (32u * 1024u)
typedef struct dl_rd {
    dec_io  io;
    int64_t pos;   /* file offset of buf[0] */
    int64_t iopos; /* where the source stands */
    size_t  len;
    int     err;   /* a read or seek failed */
    uint8_t buf[DL_RD_CAP];
} dl_rd;

void dec_rd_init(dl_rd *r, const dec_io *io);
/* The bytes at file offset off. *avail is at least want (<= DL_RD_CAP) unless the
 * file ends or fails first. NULL when nothing is there. */
const uint8_t *dec_rd_at(dl_rd *r, int64_t off, size_t want, size_t *avail);

/* Bytes of an ID3v2 tag that starts at p (10 bytes needed), or 0. */
static inline int64_t dec_id3_len(const uint8_t *p)
{
    if (p[0] != 'I' || p[1] != 'D' || p[2] != '3' || p[3] == 0xff || p[4] == 0xff) return 0;
    if ((p[6] | p[7] | p[8] | p[9]) & 0x80) return 0;
    int64_t n = 10 + ((int64_t)p[6] << 21 | p[7] << 14 | p[8] << 7 | p[9]);
    return p[5] & 16 ? n + 10 : n;
}

/* Float full scale +-1.0 to left-justified 24 bits, clipped. NaN becomes silence. */
static inline int32_t dec_f2s(float v)
{
    float s = v * 8388608.0f;
    if (s >= 8388607.0f) return 8388607 * 256;
    if (s <= -8388608.0f) return INT32_MIN;
    if (!(s == s)) return 0;
    return (int32_t)(s >= 0 ? s + 0.5f : s - 0.5f) * 256;
}

static inline uint32_t dec_avg_bitrate(int64_t bytes, int64_t frames, uint32_t rate)
{
    if (bytes <= 0 || frames <= 0 || rate == 0) return 0;
    double b = (double)bytes * 8.0 * rate / (double)frames;
    return b > 4e9 ? 0 : (uint32_t)b;
}

extern const dec_ops dec_mp3_ops, dec_aac_ops, dec_ogg_ops;

#endif

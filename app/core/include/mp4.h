/* mp4.h - finds the audio packets in an M4A/MP4 file.
 * Shared by ALAC (core/decode_lossless), AAC (core/decode_lossy) and tags (core/library).
 * Owner of the .c: core/decode_lossless. */
#ifndef CORE_MP4_H
#define CORE_MP4_H

#include "decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mp4_file mp4_file;

typedef struct mp4_info {
    core_codec codec;        /* CODEC_AAC, CODEC_ALAC, or CODEC_NONE for anything else */
    uint32_t   rate;
    uint8_t    channels, bits;
    uint32_t   packets;
    uint32_t   max_packet;   /* bytes of the largest packet */
    uint32_t   frames_per_packet;
    int64_t    frames;       /* playable length after the edit list or iTunSMPB */
    uint32_t   skip_start;   /* frames to drop at the start (encoder delay) */
    const uint8_t *config;   /* AAC AudioSpecificConfig or the ALAC cookie; owned by the file */
    size_t     config_size;
    int64_t    meta_pos, meta_size;  /* the "ilst" box, 0 when there is none */
} mp4_info;

/* Opens the first audio track. Tables are read in windows, not loaded whole, so a long
 * file does not need more memory. Returns CORE_ERR_UNSUPP when this is not MP4. */
int  mp4_open(mp4_file **out, const dec_io *io, mp4_info *info);
/* Bytes of packet i copied to dst, or < 0. i may jump (a seek). */
int  mp4_read(mp4_file *f, uint32_t i, uint8_t *dst, size_t max);
void mp4_close(mp4_file *f);

#ifdef __cplusplus
}
#endif
#endif

/* dsd.h - DSD to PCM, and packing DSD for the outputs that take it directly.
 * The file readers (DSF, DFF, SACD ISO) are ordinary decoders in dec_dsd[].
 * Input is always SAMPLE_DSD8: interleaved bytes, oldest sample in the top bit.
 * Owner of the .c: core/dsd. */
#ifndef DSD_H
#define DSD_H

#include "decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

/* DSD silence is this byte, not 0. Zero bytes are a full-scale DC step: a loud click. */
#define DSD_IDLE 0x69u

/* ---- conversion, CFG_DSD_MODE 0. Two channels ---- */
typedef struct dsd2pcm dsd2pcm;

/* pcm_rate is 44100, 88200 or 176400. Full PCM scale is 100 percent modulation, with no
 * make-up gain: the SACD reference level (50 percent) lands at -6 dBFS and cannot clip. */
dsd2pcm *dsd2pcm_new(uint32_t dsd_rate, uint32_t pcm_rate);
void     dsd2pcm_reset(dsd2pcm *c);  /* after a seek */
void     dsd2pcm_free(dsd2pcm *c);
/* in_frames must be a multiple of dsd_rate / 8 / pcm_rate. Writes int32_t left-justified
 * stereo and returns frames written, or CORE_ERR_ARG when out is too small. */
int      dsd2pcm_run(dsd2pcm *c, const uint8_t *in, int in_frames, int32_t *out, int max_out);
int      dsd2pcm_delay(const dsd2pcm *c);  /* filter delay in output frames */

/* ---- DoP, mode 1. Carries 16 DSD bits under a marker byte in a 24-bit PCM frame ----
 * PCM rate is dsd_rate / 16: 176400 for DSD64, 352800 for DSD128. DSD256 does not fit.
 * in_frames must be even. *phase keeps the 0x05/0xFA marker across calls; start at 0.
 * Returns in_frames / 2. The result must reach the DAC unchanged: no volume, no EQ. */
int dsd_pack_dop(const uint8_t *in, int in_frames, int32_t *out, unsigned *phase);

/* ---- native, mode 2 ---- for card 0 device 1, vendor format 53.
 * NOT VERIFIED: the two analyses of the kernel disagree on word size and byte order
 * (device check D1). The layout is therefore data, set by the output after that check. */
typedef struct dsd_native_layout {
    uint8_t word_bytes;   /* 2 or 4 bytes of one channel before the other */
    uint8_t byte_swap;    /* 1: oldest byte last inside a word */
    uint8_t bit_reverse;  /* 1: oldest sample in the low bit */
} dsd_native_layout;

/* in_frames must be a multiple of word_bytes. Returns bytes written (in_frames * 2). */
int dsd_pack_native(const dsd_native_layout *l, const uint8_t *in, int in_frames, uint8_t *out);

/* ---- SACD image track list, for the library ---- */
typedef struct dsd_iso_track {
    int32_t start75, len75;  /* 1/75 s units, as on the disc. Same unit as eng_source */
    char    title[CORE_TEXT], artist[CORE_TEXT];
} dsd_iso_track;

/* Fills up to max tracks, returns how many there are, or < 0. album may be NULL. */
int dsd_iso_tracks(const dec_io *io, dsd_iso_track *out, int max, char album[CORE_TEXT]);

#ifdef __cplusplus
}
#endif
#endif

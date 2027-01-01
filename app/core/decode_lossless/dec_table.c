/* dec_table.c - the table dec_open() walks. */
#include "dec_util.h"

const dec_ops *const dec_lossless[] = {
    &dec_flac_ops, &dec_wav_ops, &dec_aiff_ops, &dec_alac_ops, &dec_ape_ops, &dec_wv_ops, NULL
};

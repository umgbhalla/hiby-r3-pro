/* table.c - the lossy decoders, for dec_open(). */
#include "dl.h"

const dec_ops *const dec_lossy[] = { &dec_ogg_ops, &dec_aac_ops, &dec_mp3_ops, NULL };

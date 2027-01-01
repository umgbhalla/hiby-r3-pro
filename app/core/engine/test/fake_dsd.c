/* fake_dsd.c - stands in for core/dsd in the engine tests: a plain average over each group of bytes,
 * with a made-up filter delay of 5 frames. */
#include "dsd.h"
#include <stdlib.h>
#include <string.h>

struct dsd2pcm { int step; int32_t z[10]; };
dsd2pcm *dsd2pcm_new(uint32_t d, uint32_t p)
{
    dsd2pcm *c;
    if (d % (p * 8) || (p != 44100 && p != 88200 && p != 176400)) return NULL;
    c = calloc(1, sizeof *c);
    if (c) c->step = (int)(d / 8 / p);
    return c;
}
void dsd2pcm_reset(dsd2pcm *c) { memset(c->z, 0, sizeof c->z); }
void dsd2pcm_free(dsd2pcm *c) { free(c); }
int dsd2pcm_delay(const dsd2pcm *c) { (void)c; return 5; }
int dsd2pcm_run(dsd2pcm *c, const uint8_t *in, int n, int32_t *out, int max)
{
    int i, j, ch, m = n / c->step;
    if (n % c->step || m > max) return CORE_ERR_ARG;
    for (i = 0; i < m; i++)
        for (ch = 0; ch < 2; ch++) {
            int ones = 0;
            for (j = 0; j < c->step; j++) ones += __builtin_popcount(in[2 * (i * c->step + j) + ch]);
            out[2 * i + ch] = c->z[ch];
            memmove(c->z + ch, c->z + ch + 2, (size_t)(8 - 0) * sizeof(int32_t) - (size_t)ch * sizeof(int32_t));
            c->z[8 + ch] = (ones * 2 - c->step * 8) * (1 << 23);
        }
    return m;
}
int dsd_pack_dop(const uint8_t *in, int n, int32_t *out, unsigned *phase)
{
    int i, ch;
    if (n & 1) return CORE_ERR_ARG;
    for (i = 0; i < n / 2; i++, *phase ^= 1u)
        for (ch = 0; ch < 2; ch++)
            out[2 * i + ch] = (int32_t)((*phase & 1 ? 0xFAu : 0x05u) << 24 | (uint32_t)in[4 * i + ch] << 16 | (uint32_t)in[4 * i + 2 + ch] << 8);
    return n / 2;
}
int dsd_pack_native(const dsd_native_layout *l, const uint8_t *in, int n, uint8_t *out)
{
    int i, j, w = l->word_bytes;
    if (n % w) return CORE_ERR_ARG;
    for (i = 0; i < n; i += w)
        for (j = 0; j < w; j++) { out[2 * i + j] = in[2 * (i + j)]; out[2 * i + w + j] = in[2 * (i + j) + 1]; }
    return n * 2;
}

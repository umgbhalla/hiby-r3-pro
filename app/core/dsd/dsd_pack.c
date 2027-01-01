/* dsd_pack.c - DSD bytes as DoP frames or in a native device layout. Owner: core/dsd.
 * Input is SAMPLE_DSD8 stereo: L R L R bytes, oldest sample in the top bit. */
#include "dsd.h"

int dsd_pack_dop(const uint8_t *in, int in_frames, int32_t *out, unsigned *phase)
{
    if (!phase || in_frames < 0 || (in_frames & 1) || (in_frames && (!in || !out)))
        return CORE_ERR_ARG;
    unsigned p = *phase & 1u;
    for (int i = 0; i < in_frames / 2; i++, in += 4, out += 2, p ^= 1u) {
        uint32_t mark = p ? 0xFA000000u : 0x05000000u;
        out[0] = (int32_t)(mark | (uint32_t)in[0] << 16 | (uint32_t)in[2] << 8);
        out[1] = (int32_t)(mark | (uint32_t)in[1] << 16 | (uint32_t)in[3] << 8);
    }
    *phase = p;
    return in_frames / 2;
}

int dsd_pack_native(const dsd_native_layout *l, const uint8_t *in, int in_frames, uint8_t *out)
{
    if (!l || (l->word_bytes != 2 && l->word_bytes != 4) || in_frames < 0 ||
        in_frames > INT32_MAX / 2 || in_frames % l->word_bytes || (in_frames && (!in || !out)))
        return CORE_ERR_ARG;
    const int w = l->word_bytes;
    for (int i = 0; i < in_frames; i += w) {
        for (int ch = 0; ch < 2; ch++) {
            for (int k = 0; k < w; k++) {
                uint8_t v = in[2 * (i + (l->byte_swap ? w - 1 - k : k)) + ch];
                if (l->bit_reverse) {
                    v = (uint8_t)((v & 0xF0) >> 4 | (v & 0x0F) << 4);
                    v = (uint8_t)((v & 0xCC) >> 2 | (v & 0x33) << 2);
                    v = (uint8_t)((v & 0xAA) >> 1 | (v & 0x55) << 1);
                }
                *out++ = v;
            }
        }
    }
    return in_frames * 2;
}

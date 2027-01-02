/* fake_decoder.c - decoders that make their samples up, so that every frame can be checked.
 * A "file" is one line of text: FAKE rate channels bits frames id err_at slow_us kind
 *   kind 0 pattern, 1 sine 1 kHz at -6 dB, 2 unknown length, 3 cannot seek, 4 DSD,
 *        5 opens as damaged, 6 claims an impossible format, 7 silence */
#include "eng_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

_Atomic int fake_open_count;
_Atomic uint32_t fake_read_frames;   /* all frames that were ever decoded */

typedef struct fd { unsigned rate, ch, bits, id, slow, kind; long long frames, err_at, pos; const dec_io *io; } fd;

static int parse(const uint8_t *h, size_t n, fd *f)
{
    char t[200];
    if (n > sizeof t - 1) n = sizeof t - 1;
    memcpy(t, h, n);
    t[n] = 0;
    return sscanf(t, "FAKE %u %u %u %lld %u %lld %u %u", &f->rate, &f->ch, &f->bits, &f->frames, &f->id, &f->err_at, &f->slow, &f->kind) == 8;
}
static int probe_pcm(const uint8_t *h, size_t n, const char *ext) { fd f; (void)ext; return n && parse(h, n, &f) && f.kind != 4 ? 90 : 0; }
static int probe_dsd(const uint8_t *h, size_t n, const char *ext) { fd f; (void)ext; return n && parse(h, n, &f) && f.kind == 4 ? 90 : 0; }
static int probe_decoy(const uint8_t *h, size_t n, const char *ext) { (void)ext; return n >= 4 && !memcmp(h, "FAKE", 4) ? 100 : 0; }
static int open_decoy(const dec_io *io, void **s, dec_info *i) { (void)io; (void)s; (void)i; return CORE_ERR_UNSUPP; }

static int f_open(const dec_io *io, void **state, dec_info *in)
{
    uint8_t h[200];
    int64_t n = dec_io_full(io, h, sizeof h);
    fd *f;
    if (n < 0) return (int)n;
    f = calloc(1, sizeof *f);
    if (!f) return CORE_ERR_NOMEM;
    if (!parse(h, (size_t)n, f) || f->kind == 5) { free(f); return CORE_ERR_CORRUPT; }
    f->io = io;
    in->codec = f->kind == 4 ? CODEC_DSD : CODEC_FLAC;
    in->fmt.rate = f->rate;
    in->fmt.channels = f->kind == 6 ? 200 : (uint8_t)f->ch;
    in->fmt.bits = (uint8_t)f->bits;
    in->fmt.sample = f->kind == 4 ? SAMPLE_DSD8 : SAMPLE_S32;
    in->frames = f->kind == 2 ? -1 : f->frames;
    in->exact_seek = 1;
    *state = f;
    atomic_fetch_add(&fake_open_count, 1);
    return CORE_OK;
}

static int f_read(void *s, void *dst, int max)
{
    fd *f = s;
    int i; unsigned c;
    if (f->slow) usleep(f->slow);
    if (f->err_at >= 0 && f->pos >= f->err_at) {
        uint8_t b[16];   /* as a real decoder would: the file tells */
        if (f->io->seek(f->io->ctx, 0) < 0 || f->io->read(f->io->ctx, b, 16) < 0) return CORE_ERR_IO;
        return f->err_at & 1 ? CORE_ERR_IO : CORE_ERR_CORRUPT;
    }
    if (f->frames - f->pos < max) max = (int)(f->frames - f->pos);
    if (f->err_at >= 0 && f->err_at - f->pos < max) max = (int)(f->err_at - f->pos);
    if (max > 1000) max = 1000;  /* short reads are normal */
    for (i = 0; i < max; i++)
        for (c = 0; c < f->ch; c++) {
            long long p = f->pos + i;
            if (f->kind == 4) ((uint8_t *)dst)[i * (int)f->ch + (int)c] = (uint8_t)(p * 7 + c + f->id);
            else {
                int32_t v = (int32_t)((uint32_t)f->id << 24 ^ (uint32_t)p);
                if (c & 1) v ^= 0x5a5a5a5a;
                if (f->kind == 1) v = (int32_t)(1073741824.0 * sin(2 * 3.14159265358979 * 1000.0 * (double)p / f->rate));
                if (f->kind == 7) v = 0;
                ((int32_t *)dst)[i * (int)f->ch + (int)c] = v;
            }
        }
    f->pos += max;
    atomic_fetch_add(&fake_read_frames, (uint32_t)max);
    return max;
}
static int f_seek(void *s, int64_t fr) { fd *f = s; if (f->kind == 3) return CORE_ERR_UNSUPP; f->pos = fr > f->frames ? f->frames : fr; return CORE_OK; }
static void f_close(void *s) { if (s) { free(s); atomic_fetch_sub(&fake_open_count, 1); } }

static const dec_ops decoy = { "decoy", probe_decoy, open_decoy, f_read, f_seek, f_close };
static const dec_ops pcm = { "fake", probe_pcm, f_open, f_read, f_seek, f_close };
static const dec_ops dsd = { "fakedsd", probe_dsd, f_open, f_read, f_seek, f_close };
const dec_ops *const dec_lossless[] = { &decoy, &pcm, NULL };
const dec_ops *const dec_lossy[] = { NULL };
const dec_ops *const dec_dsd[] = { &dsd, NULL };

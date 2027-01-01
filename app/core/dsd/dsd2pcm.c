/* dsd2pcm.c - DSD64/128/256 stereo to 44.1, 88.2 or 176.4 kHz. Owner: core/dsd.
 *
 * Two linear-phase FIR stages, integer only in run():
 *   1. DSD to 352.8 kHz: a table lookup per input byte (8 taps at once), 10, 20 or 40 bytes.
 *   2. 352.8 kHz to 176.4 or 88.2 kHz: a folded FIR with 64-bit accumulation.
 *   3. For 44.1 kHz only: a half-band FIR from 88.2 kHz (a third of the work of one long FIR).
 * Tap counts are chosen so that the total delay is a whole number of output frames.
 * Samples between the stages have full scale 2^28. Design notes: docs/design/core/dsd.md */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "dsd.h"

#define MID_RATE 352800u
#define P 5        /* stage 1 has 2 * P * M1 - 1 taps, M1 = dsd_rate / MID_RATE */
#define CHUNK 512  /* stage 1 outputs per pass; a multiple of every stage 2 factor */
#define ATT_DB 120.0
#define ONE_MID 268435456.0 /* 2^28 */
#define HB 84      /* half-band: 2 * HB + 1 taps, every second one zero. Even, see dsd2pcm_new */
#define HB_HIST (2 * HB + 1 - 2)
#define Y_LEN (HB_HIST + CHUNK / 4) /* half-band input: history, then one pass of stage 2 */

struct dsd2pcm {
    int m1;     /* input bytes per stage 1 output: 1, 2, 4 */
    int nb;     /* stage 1 window in bytes: 10, 20, 40 */
    int d;      /* stage 2 decimation: 2 or 4 */
    int half;   /* stage 2 has 2 * half + 1 taps */
    int delay;  /* output frames */
    int32_t *t1;    /* nb * 256 */
    int32_t *c2;    /* half + 1, Q31 */
    int32_t *x[2];  /* stage 2 input: history, then CHUNK */
    uint8_t *b[2];  /* stage 1 input: history, then CHUNK * m1 */
    int32_t *y[2];  /* 44.1 kHz only: half-band input, Y_LEN */
    int32_t *c3;    /* 44.1 kHz only: HB + 1, Q31 */
};

static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 64; k++) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

/* Kaiser-windowed sinc, 2 * g + 1 taps, DC gain 1. fc is a fraction of the sample rate. */
static void design(double *h, int g, double fc)
{
    const double beta = 0.1102 * (ATT_DB - 8.7), pi = 3.14159265358979323846;
    double sum = 0.0;
    for (int i = 0; i <= 2 * g; i++) {
        int m = i - g;
        double sinc = m ? sin(2.0 * pi * fc * m) / (pi * m) : 2.0 * fc;
        double r = (double)m / (g + 1);
        h[i] = sinc * bessel_i0(beta * sqrt(1.0 - r * r)) / bessel_i0(beta);
        sum += h[i];
    }
    for (int i = 0; i <= 2 * g; i++) h[i] /= sum;
}

void dsd2pcm_reset(dsd2pcm *c)
{
    if (!c) return;
    for (int ch = 0; ch < 2; ch++) {
        memset(c->b[ch], DSD_IDLE, (size_t)(c->nb - c->m1));
        memset(c->x[ch], 0, (size_t)(2 * c->half + 1 - c->d) * sizeof(int32_t));
        if (c->y[ch]) memset(c->y[ch], 0, HB_HIST * sizeof(int32_t));
    }
}

void dsd2pcm_free(dsd2pcm *c)
{
    if (!c) return;
    for (int ch = 0; ch < 2; ch++) { free(c->b[ch]); free(c->x[ch]); free(c->y[ch]); }
    free(c->c3);
    free(c->t1);
    free(c->c2);
    free(c);
}

dsd2pcm *dsd2pcm_new(uint32_t dsd_rate, uint32_t pcm_rate)
{
    if (dsd_rate != 2822400u && dsd_rate != 5644800u && dsd_rate != 11289600u) return NULL;
    int d, k;
    double fc2; /* stage 2 cutoff, Hz */
    switch (pcm_rate) {
    case 44100u:  d = 4; k = 14; fc2 = 44100.0; break; /* as 88.2, then the half-band */
    case 88200u:  d = 4; k = 14; fc2 = 44100.0; break; /* flat to 30 kHz */
    case 176400u: d = 2; k = 17; fc2 = 60000.0; break; /* flat to 36 kHz */
    default: return NULL;
    }
    dsd2pcm *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    int m1_bits = (int)(dsd_rate / MID_RATE);
    c->m1 = m1_bits / 8;
    c->nb = P * m1_bits / 4;
    c->d = d;
    c->half = k * d - P;
    c->delay = k - 1;
    /* The half-band halves the rate and adds HB samples at 88.2 kHz. Its output n ends at
     * input sample 2n + 1, so the total stays a whole number because HB + k - 2 is even. */
    const int hb = pcm_rate == 44100u;
    if (hb) c->delay = (HB + k - 2) / 2;

    int g1 = P * m1_bits - 1;
    int longest = 2 * (g1 > c->half ? g1 : c->half) + 1;
    if (longest < 2 * HB + 1) longest = 2 * HB + 1;
    int n2 = 2 * c->half + 1;
    double *h = malloc((size_t)longest * sizeof *h);
    c->t1 = malloc((size_t)c->nb * 256 * sizeof *c->t1);
    c->c2 = malloc((size_t)(c->half + 1) * sizeof *c->c2);
    int ok = h && c->t1 && c->c2;
    for (int ch = 0; ch < 2; ch++) {
        c->b[ch] = malloc((size_t)(c->nb - c->m1 + CHUNK * c->m1));
        c->x[ch] = malloc((size_t)(n2 - d + CHUNK) * sizeof(int32_t));
        ok = ok && c->b[ch] && c->x[ch];
        if (hb) ok = ok && (c->y[ch] = malloc(Y_LEN * sizeof(int32_t)));
    }
    if (hb) ok = ok && (c->c3 = malloc((HB + 1) * sizeof *c->c3));
    if (!ok) { free(h); dsd2pcm_free(c); return NULL; }

    /* Stage 1. The window is nb * 8 bits, oldest first; the oldest one has no tap. */
    design(h, g1, (MID_RATE / 2.0) / dsd_rate);
    for (int j = 0; j < c->nb; j++) {
        for (int v = 0; v < 256; v++) {
            double sum = 0.0;
            for (int bit = 0; bit < 8; bit++) {
                int t = j * 8 + bit;
                if (t) sum += (v & (0x80 >> bit)) ? h[t - 1] : -h[t - 1];
            }
            c->t1[j * 256 + v] = (int32_t)lrint(sum * ONE_MID);
        }
    }
    design(h, c->half, fc2 / MID_RATE);
    for (int i = 0; i <= c->half; i++) c->c2[i] = (int32_t)lrint(h[i] * 2147483648.0);
    if (hb) {
        design(h, HB, 0.25); /* flat to 20 kHz, down from 24.1 kHz */
        for (int i = 0; i <= HB; i++) c->c3[i] = (int32_t)lrint(h[i] * 2147483648.0);
    }
    free(h);
    dsd2pcm_reset(c);
    return c;
}

int dsd2pcm_delay(const dsd2pcm *c) { return c ? c->delay : 0; }

static inline __attribute__((always_inline)) void
stage1(const int32_t *t, const uint8_t *b, int32_t *y, int n, int nb, int m1)
{
    for (int i = 0; i < n; i++, b += m1) {
        int32_t a = 0;
#pragma unroll 5 /* nb is 10, 20 or 40; unrolling all 40 spills registers on MIPS */
        for (int j = 0; j < nb; j++) a += t[j * 256 + b[j]];
        y[i] = a;
    }
}

static inline int32_t narrow(int64_t acc) /* Q59 to Q28, clipped to full scale */
{
    int32_t y = (int32_t)(acc >> 31);
    if (y > (1 << 28) - 1) y = (1 << 28) - 1;
    if (y < -(1 << 28)) y = -(1 << 28);
    return y;
}

static void stage2(const dsd2pcm *c, const int32_t *x, int32_t *out, int stride, int n)
{
    const int32_t *h = c->c2;
    const int half = c->half;
    for (int i = 0; i < n; i++, x += c->d, out += stride) {
        const int32_t *lo = x, *hi = x + 2 * half;
        int64_t acc = (int64_t)h[half] * x[half] + (1 << 30);
        /* unrolled to spread the loop overhead; clang still moves HI/LO at each tap */
#pragma unroll 8
        for (int j = 0; j < half; j++) acc += (int64_t)h[j] * (*lo++ + *hi--);
        *out = narrow(acc);
    }
}

static void halfband(const int32_t *h, const int32_t *x, int32_t *out, int n)
{
    for (int i = 0; i < n; i++, x += 2, out += 2) {
        int64_t acc = (int64_t)h[HB] * x[HB] + (1 << 30);
#pragma unroll 7
        for (int j = 1; j < HB; j += 2) acc += (int64_t)h[j] * (x[j] + x[2 * HB - j]);
        *out = narrow(acc);
    }
}

int dsd2pcm_run(dsd2pcm *c, const uint8_t *in, int in_frames, int32_t *out, int max_out)
{
    if (!c || in_frames < 0 || max_out < 0 || (in_frames && (!in || !out))) return CORE_ERR_ARG;
    int step = c->m1 * c->d * (c->c3 ? 2 : 1);
    if (in_frames % step || in_frames / step > max_out) return CORE_ERR_ARG;

    const int bh = c->nb - c->m1, xh = 2 * c->half + 1 - c->d;
    int mids = in_frames / c->m1;
    while (mids > 0) {
        int n = mids < CHUNK ? mids : CHUNK;
        int bytes = n * c->m1;
        for (int ch = 0; ch < 2; ch++) {
            uint8_t *b = c->b[ch];
            int32_t *x = c->x[ch];
            for (int i = 0; i < bytes; i++) b[bh + i] = in[2 * i + ch];
            switch (c->m1) { /* constants, so that the inner loop unrolls */
            case 1:  stage1(c->t1, b, x + xh, n, 10, 1); break;
            case 2:  stage1(c->t1, b, x + xh, n, 20, 2); break;
            default: stage1(c->t1, b, x + xh, n, 40, 4); break;
            }
            int made = n / c->d;
            if (c->y[ch]) {
                int32_t *y = c->y[ch];
                stage2(c, x, y + HB_HIST, 1, made);
                halfband(c->c3, y, out + ch, made / 2);
                memmove(y, y + made, HB_HIST * sizeof *y);
            } else {
                stage2(c, x, out + ch, 2, made);
            }
            memmove(b, b + bytes, (size_t)bh);
            memmove(x, x + n, (size_t)xh * sizeof *x);
        }
        in += 2 * (size_t)bytes;
        for (size_t i = 0; i < 2 * (size_t)(bytes / step); i++) out[i] *= 8; /* Q28 to full scale */
        out += 2 * (size_t)(bytes / step);
        mids -= n;
    }
    return in_frames / step;
}

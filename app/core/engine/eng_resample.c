/* eng_resample.c - changes the sample rate, for rates the DAC clock cannot make.
 * A windowed-sinc filter kept as a table of phases (ratio out:in = L:M after reducing).
 * Up to 256 phases are exact; stranger ratios blend two neighbouring phases. */
#include "eng_int.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RS_PHASES 256
#define RS_TABLE  (96 * 1024)  /* floats in the largest table */

struct eng_rs {
    uint32_t L, M;
    int      phases, taps;     /* taps per phase */
    int      blend;            /* 1: L is too big for a table of its own */
    uint32_t frac;             /* position between input frames, 0..L-1 */
    int      skip;             /* input frames to step over before the next output */
    int      fill;             /* frames in hist */
    float   *coef;             /* (phases + 1) * taps */
    float   *hist;             /* stereo */
};

static uint32_t gcd(uint32_t a, uint32_t b) { while (b) { uint32_t t = a % b; a = b; b = t; } return a; }

static double bessel0(double x)
{
    double s = 1, t = 1;
    int k;
    for (k = 1; k < 40; k++) {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
        if (t < 1e-12 * s) break;
    }
    return s;
}

eng_rs *eng_rs_new(uint32_t in_rate, uint32_t out_rate)
{
    eng_rs *r;
    uint32_t g;
    double cut, beta = 9.0, half;
    int i, j;
    if (!in_rate || !out_rate || in_rate > 1600000 || out_rate > 1600000) return NULL;
    if (in_rate / out_rate >= 16 || out_rate / in_rate >= 128) return NULL;
    r = calloc(1, sizeof *r);
    if (!r) return NULL;
    g = gcd(in_rate, out_rate);
    r->L = out_rate / g;
    r->M = in_rate / g;
    /* Going down the filter gets longer, so that it stays as steep seen from the output. */
    r->taps = 48;
    if (in_rate > out_rate) r->taps = (int)((48u * (uint64_t)in_rate / out_rate + 3u) & ~3u);
    r->phases = (int)r->L;
    if (r->L > RS_PHASES) { r->phases = RS_PHASES; r->blend = 1; }
    if ((r->phases + 1) * r->taps > RS_TABLE) { r->phases = RS_TABLE / r->taps - 1; r->blend = 1; }
    r->coef = malloc((size_t)(r->phases + 1) * (size_t)r->taps * sizeof(float));
    r->hist = malloc((size_t)(r->taps + ENG_RS_IN) * 2 * sizeof(float));
    if (!r->coef || !r->hist) { eng_rs_free(r); return NULL; }
    /* cut-off at 0.46 of the lower rate */
    cut = 0.92 * (in_rate > out_rate ? (double)out_rate / in_rate : 1.0);
    half = r->taps / 2.0;
    for (i = 0; i <= r->phases; i++) {
        float *c = r->coef + (size_t)i * (size_t)r->taps;
        double sum = 0, f = (double)i / r->phases;
        for (j = 0; j < r->taps; j++) {
            double x = j - (half - 1) - f, w = x / half, v = 1.0;
            if (fabs(x) > 1e-9) v = sin(3.14159265358979323846 * cut * x) / (3.14159265358979323846 * cut * x);
            v *= w <= -1 || w >= 1 ? 0.0 : bessel0(beta * sqrt(1 - w * w));
            c[j] = (float)v;
            sum += v;
        }
        for (j = 0; j < r->taps; j++) c[j] = (float)((double)c[j] / sum);
    }
    eng_rs_reset(r);
    return r;
}

void eng_rs_free(eng_rs *r)
{
    if (!r) return;
    free(r->coef);
    free(r->hist);
    free(r);
}

void eng_rs_reset(eng_rs *r)
{
    /* Half a filter of silence first, so output frame 0 is input frame 0. */
    r->fill = r->taps / 2 - 1;
    memset(r->hist, 0, (size_t)(r->taps + ENG_RS_IN) * 2 * sizeof(float));
    r->frac = 0;
    r->skip = 0;
}

int eng_rs_out_max(const eng_rs *r, int n) { return (int)(((int64_t)n * r->L) / r->M) + 2; }
int eng_rs_delay_in(const eng_rs *r) { return r->taps / 2; }
int64_t eng_rs_expected(const eng_rs *r, int64_t in)
{
    /* split, so that hours of music do not overflow */
    return in / r->M * r->L + (in % r->M * r->L + r->M - 1) / r->M;
}

static void fir(const float *h, const float *c, int taps, float *l, float *rr)
{
    float a0 = 0, a1 = 0, b0 = 0, b1 = 0;
    int j;
    for (j = 0; j < taps; j += 2, h += 4, c += 2) {
        a0 += h[0] * c[0]; b0 += h[1] * c[0];
        a1 += h[2] * c[1]; b1 += h[3] * c[1];
    }
    *l = a0 + a1;
    *rr = b0 + b1;
}

static int32_t sat(float v)
{
    if (v >= 2147483520.0f) return INT32_MAX;
    if (v <= -2147483648.0f) return INT32_MIN;
    return (int32_t)v;
}

int eng_rs_run(eng_rs *r, const int32_t *in, int n, int32_t *out, int max)
{
    int i, pos = 0, made = 0;
    float *h;
    if (n < 0 || n > ENG_RS_IN || r->fill + n > r->taps + ENG_RS_IN) return CORE_ERR_ARG;
    h = r->hist + 2 * r->fill;
    if (in) for (i = 0; i < 2 * n; i++) h[i] = (float)in[i];
    else memset(h, 0, (size_t)n * 2 * sizeof *h);
    r->fill += n;
    for (;;) {
        if (r->skip) {
            int s = r->fill - pos < r->skip ? r->fill - pos : r->skip;
            pos += s;
            r->skip -= s;
        }
        if (r->skip || r->fill - pos < r->taps || made >= max) break;
        {
            float l, rr;
            const float *hp = r->hist + 2 * pos;
            if (!r->blend) {
                fir(hp, r->coef + (size_t)r->frac * (size_t)r->taps, r->taps, &l, &rr);
            } else {
                double p = (double)r->frac * r->phases / r->L;
                int k = (int)p;
                float t = (float)(p - k), l2, r2;
                fir(hp, r->coef + (size_t)k * (size_t)r->taps, r->taps, &l, &rr);
                fir(hp, r->coef + (size_t)(k + 1) * (size_t)r->taps, r->taps, &l2, &r2);
                l += (l2 - l) * t;
                rr += (r2 - rr) * t;
            }
            out[2 * made] = sat(l);
            out[2 * made + 1] = sat(rr);
            made++;
        }
        r->frac += r->M;
        r->skip = (int)(r->frac / r->L);
        r->frac %= r->L;
    }
    if (pos) {
        memmove(r->hist, r->hist + 2 * pos, (size_t)(r->fill - pos) * 2 * sizeof(float));
        r->fill -= pos;
    }
    return made;
}

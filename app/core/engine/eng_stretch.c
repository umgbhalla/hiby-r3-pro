/* eng_stretch.c - playback speed without a change of pitch (WSOLA).
 * The output is built from pieces of 12 ms, each faded into the next. Every piece is taken
 * from within 8 ms of its proper place, where it fits the end of the last one best. */
#include "eng_int.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct eng_st {
    int      hop, seek, cap;
    int      percent;
    int      fill;      /* frames in x */
    int      cont;      /* where the piece being played would go on */
    int64_t  want;      /* 100 * the proper place of the next piece */
    int32_t *x;         /* stereo */
    float   *mono;
};

eng_st *eng_st_new(uint32_t rate, int percent)
{
    eng_st *s;
    if (rate < 4000 || rate > 48000 || percent < 50 || percent > 200) return NULL;
    s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->percent = percent;
    s->hop = (int)(rate * 12 / 1000) & ~3;
    s->seek = (int)(rate * 8 / 1000) & ~3;
    s->cap = 4 * s->hop + 4 * s->seek + ENG_ST_IN + 64;
    s->x = calloc((size_t)s->cap, 2 * sizeof *s->x);
    s->mono = calloc((size_t)s->cap, sizeof *s->mono);
    if (!s->x || !s->mono) { eng_st_free(s); return NULL; }
    return s;
}

void eng_st_free(eng_st *s)
{
    if (!s) return;
    free(s->x);
    free(s->mono);
    free(s);
}

void eng_st_reset(eng_st *s) { s->fill = s->cont = 0; s->want = 0; }

int eng_st_out_max(const eng_st *s) { return (ENG_ST_IN * 100 / (s->hop * s->percent) + 2) * s->hop; }

static float fit(const float *a, const float *b, int n)
{
    float ab = 0, bb = 1.0f;
    int i;
    for (i = 0; i < n; i += 4) { ab += a[i] * b[i]; bb += b[i] * b[i]; }
    return ab / sqrtf(bb);
}

int eng_st_run(eng_st *s, const int32_t *in, int n, int32_t *out, int max)
{
    int i, made = 0;
    if (n < 0 || n > ENG_ST_IN || s->fill + n > s->cap) return CORE_ERR_ARG;
    if (in) memcpy(s->x + 2 * s->fill, in, (size_t)n * 2 * sizeof *in);
    else memset(s->x + 2 * s->fill, 0, (size_t)n * 2 * sizeof *s->x);
    for (i = s->fill; i < s->fill + n; i++)
        s->mono[i] = ((float)s->x[2 * i] + (float)s->x[2 * i + 1]) * (1.0f / 4294967296.0f);
    s->fill += n;
    for (;;) {
        int mid = (int)(s->want / 100), lo = mid - s->seek, hi = mid + s->seek, best, drop, k;
        float top = -1e30f, v, w, dw = 1.0f / (float)s->hop;
        const int32_t *a, *b;
        if (hi + 2 * s->hop > s->fill || s->cont + s->hop > s->fill || made + s->hop > max) break;
        if (lo < 0) lo = 0;
        best = mid > lo ? mid : lo;
        for (k = lo; k <= hi; k += 4)
            if ((v = fit(s->mono + s->cont, s->mono + k, s->hop)) > top) { top = v; best = k; }
        for (k = best - 3 > lo ? best - 3 : lo, i = best + 3; k <= i; k++)
            if ((v = fit(s->mono + s->cont, s->mono + k, s->hop)) > top) { top = v; best = k; }
        a = s->x + 2 * s->cont;
        b = s->x + 2 * best;
        for (i = 0, w = 0; i < s->hop; i++, w += dw) {
            out[2 * (made + i)]     = (int32_t)((float)a[2 * i] * (1.0f - w) * 0.99999f + (float)b[2 * i] * w * 0.99999f);
            out[2 * (made + i) + 1] = (int32_t)((float)a[2 * i + 1] * (1.0f - w) * 0.99999f + (float)b[2 * i + 1] * w * 0.99999f);
        }
        made += s->hop;
        s->cont = best + s->hop;
        s->want += (int64_t)s->hop * s->percent;
        drop = (int)(s->want / 100) - s->seek;
        if (drop > s->cont) drop = s->cont;
        if (drop > s->fill) drop = s->fill;
        if (drop > 0) {
            memmove(s->x, s->x + 2 * drop, (size_t)(s->fill - drop) * 2 * sizeof *s->x);
            memmove(s->mono, s->mono + drop, (size_t)(s->fill - drop) * sizeof *s->mono);
            s->fill -= drop;
            s->cont -= drop;
            s->want -= (int64_t)drop * 100;
        }
    }
    return made;
}

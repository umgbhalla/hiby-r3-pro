/* test_dsp.c - the numbers: EQ against theory, noise against double, saturation, ReplayGain,
 * resampler (count, level, aliases), speed (length, pitch), mixing down. No threads. */
#include "eng_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846
static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double db(double x) { return 20 * log10(x > 1e-12 ? x : 1e-12); }

/* amplitude of frequency f in one channel, and the rms of all the rest */
static double tone(const int32_t *x, int n, double f, double rate, double *rest)
{
    double a, b, e = 0, cc = 0, ss = 0, cs = 0, vc = 0, vs = 0, det;
    int i;
    for (i = 0; i < n; i++) {   /* least squares, so the window need not hold whole periods */
        double w = 2 * PI * f * i / rate, v = x[2 * i] / 2147483648.0, c = cos(w), s = sin(w);
        cc += c * c; ss += s * s; cs += c * s; vc += v * c; vs += v * s;
    }
    det = cc * ss - cs * cs;
    a = (vc * ss - vs * cs) / det;
    b = (vs * cc - vc * cs) / det;
    for (i = 0; i < n; i++) { double w = 2 * PI * f * i / rate, v = x[2 * i] / 2147483648.0 - a * cos(w) - b * sin(w); e += v * v; }
    if (rest) *rest = sqrt(e / n);
    return sqrt(a * a + b * b);
}

static void sine(int32_t *x, int n, double f, double rate, double amp)
{
    int i;
    for (i = 0; i < n; i++) x[2 * i] = x[2 * i + 1] = (int32_t)(amp * 2147483647.0 * sin(2 * PI * f * i / rate));
}

/* The cookbook peak filter, written again from the formula: |H| at f. */
static double peak_mag(double f0, double q, double gain_db, double f, double rate)
{
    double A = pow(10, gain_db / 40), w0 = 2 * PI * f0 / rate, al = sin(w0) / (2 * q), w = 2 * PI * f / rate;
    double b[3] = { 1 + al * A, -2 * cos(w0), 1 - al * A }, a[3] = { 1 + al / A, -2 * cos(w0), 1 - al / A };
    double nr = b[0] + b[1] * cos(w) + b[2] * cos(2 * w), ni = -b[1] * sin(w) - b[2] * sin(2 * w);
    double dr = a[0] + a[1] * cos(w) + a[2] * cos(2 * w), di = -a[1] * sin(w) - a[2] * sin(2 * w);
    return sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

static eng_dsp_state st;
static int32_t *in, *out;
#define N 96000

static void run(const eng_dsp_plan *p, uint32_t rate, int n)
{
    int i;
    eng_dsp_reset(&st, p, rate, 1.0f);
    for (i = 0; i < n; i += ENG_DSP_BLOCK) eng_dsp_run(&st, in + 2 * i, out + 2 * i, n - i < ENG_DSP_BLOCK ? n - i : ENG_DSP_BLOCK, 1.0f);
}

static void t_eq(void)
{
    static const double F[10] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 }, probe[9] = { 40, 90, 200, 450, 1000, 3000, 7000, 12000, 16000 };
    static const uint32_t rates[3] = { 44100, 48000, 96000 };
    double worst = 0, loudest = -99;
    int p, r, f, i;
    for (p = 0; p < 11; p++)
        for (r = 0; r < 3; r++) {
            eng_dsp d;
            eng_dsp_plan plan;
            memset(&d, 0, sizeof d);
            d.eq_on = 1; d.width = 100; d.speed = 100;
            for (i = 0; i < 10; i++) d.eq[i] = p == 10 ? (int16_t)(i & 1 ? 120 : -120) : eng_eq_presets[p][i];
            eng_dsp_make_plan(&plan, &d);
            for (f = 0; f < 9; f++) {
                double want = (double)plan.pre, got, e;
                for (i = 0; i < 10; i++) want *= peak_mag(F[i], 1.41, d.eq[i] / 10.0, probe[f], rates[r]);
                sine(in, N, probe[f], rates[r], 0.5);
                run(&plan, rates[r], N);
                got = tone(out + 2 * (N - (int)rates[r] / 2), (int)rates[r] / 2, probe[f], rates[r], NULL) / 0.5;
                e = fabs(db(got) - db(want));
                if (e > worst) worst = e;
                if (db(got) > loudest) loudest = db(got);
            }
        }
    printf("  EQ: 11 curves, 3 rates, 9 tones: at most %.4f dB from theory; highest gain %.2f dB\n", worst, loudest);
    CHECK(worst < 0.02, "%f", worst);
    CHECK(loudest < 0.05, "%f", loudest);
}

static void t_noise(void)
{
    /* All ten bands at +12 and all sliders up at 96 kHz: the worst case for float rounding. */
    eng_dsp d;
    eng_dsp_plan plan;
    double rest, a;
    int i;
    memset(&d, 0, sizeof d);
    d.eq_on = d.tone_on = 1; d.width = 100;
    for (i = 0; i < 10; i++) { d.eq[i] = 120; d.tone[i] = 200; }
    eng_dsp_make_plan(&plan, &d);
    for (i = 0; i < 2; i++) {
        double f = i ? 1000 : 50;
        sine(in, N, f, 96000, 0.9);
        run(&plan, 96000, N);
        a = tone(out + N, N / 2, f, 96000, &rest);
        printf("  all up, %g Hz at 96 kHz: level %.1f dBFS, everything else %.1f dBFS, %.1f dB below the tone\n", f, db(a), db(rest), db(a) - db(rest));
        CHECK(db(rest) < -110, "%f", db(rest));
    }
    d.eq_on = 1; d.tone_on = 0;
    for (i = 0; i < 10; i++) d.eq[i] = 60;
    eng_dsp_make_plan(&plan, &d);
    sine(in, N, 50, 44100, 0.9);
    run(&plan, 44100, N);
    a = tone(out + 2 * (N - 44100), 44100, 50, 44100, &rest);
    printf("  EQ all +6, 50 Hz at 44.1 kHz: level %.1f dBFS, everything else %.1f dBFS\n", db(a), db(rest));
    CHECK(db(rest) < -115, "%f", db(rest));
}

static void t_saturate(void)
{
    eng_dsp d;
    eng_dsp_plan plan;
    int i, wraps = 0, big = 0;
    memset(&d, 0, sizeof d);
    d.eq_on = 1; d.width = 200;
    for (i = 0; i < 10; i++) d.eq[i] = 120;
    eng_dsp_make_plan(&plan, &d);
    plan.pre = 1;   /* without the safety gain, to reach the limits */
    for (i = 0; i < N; i++) { int32_t v = (i / 300) & 1 ? INT32_MAX : INT32_MIN; in[2 * i] = v; in[2 * i + 1] = v; }
    run(&plan, 44100, N);
    for (i = 1; i < N; i++) {
        if (out[2 * i] == INT32_MAX || out[2 * i] == INT32_MIN) big++;
        if (i % 300 == 2 && i > 3000 && (out[2 * i] > 0) != (in[2 * i] > 0)) wraps++;
    }
    CHECK(wraps == 0 && big > 1000, "%d %d", wraps, big);
}

static void t_idle(void)
{
    eng_dsp d;
    eng_dsp_plan plan;
    memset(&d, 0, sizeof d);
    d.width = 100;
    eng_dsp_make_plan(&plan, &d);
    eng_dsp_reset(&st, &plan, 44100, 1.0f);
    CHECK(eng_dsp_idle(&st, 1.0f) && !eng_dsp_idle(&st, 0.5f), "-");
    d.width = 0;
    eng_dsp_make_plan(&plan, &d);
    in[0] = 1 << 30; in[1] = -(1 << 30); in[2] = 1 << 30; in[3] = 0;
    run(&plan, 44100, 2);
    CHECK(out[0] == 0 && out[1] == 0 && out[2] == 1 << 29 && out[3] == 1 << 29, "%d %d", (int)out[2], (int)out[3]);
}

static void t_replaygain(void)
{
    core_replaygain a = { -650, -300, 4096, 4096 }, loud = { 600, CORE_GAIN_NONE, 2048, 0 }, nopeak = { 600, CORE_GAIN_NONE, 0, 0 }, none = { CORE_GAIN_NONE, CORE_GAIN_NONE, 0, 0 };
    core_replaygain silly = { 32767, 32767, 1, 1 };
    CHECK(fabs(db((double)eng_rg_gain(&a, 1)) + 6.5) < 0.001 && fabs(db((double)eng_rg_gain(&a, 2)) + 3) < 0.001 && eng_rg_gain(&a, 0) == 1.0f, "-");
    CHECK(fabs(db((double)eng_rg_gain(&loud, 1)) - 6) < 0.03, "%f", db((double)eng_rg_gain(&loud, 1)));
    CHECK(eng_rg_gain(&nopeak, 1) == 1.0f && eng_rg_gain(&none, 1) == 1.0f && eng_rg_gain(&none, 2) == 1.0f, "-");
    CHECK(db((double)eng_rg_gain(&silly, 1)) < 20.1, "-");
}

static int resample(uint32_t a, uint32_t b, int n, int chunk, int *expected)
{
    eng_rs *r = eng_rs_new(a, b);
    int i, made = 0, tail;
    CHECK(r != NULL, "%u to %u", (unsigned)a, (unsigned)b);
    if (!r) return 0;
    for (i = 0; i < n; i += chunk) made += eng_rs_run(r, in + 2 * i, n - i < chunk ? n - i : chunk, out + 2 * made, 8 * N - made);
    for (tail = eng_rs_delay_in(r); tail > 0; tail -= chunk) made += eng_rs_run(r, NULL, tail < chunk ? tail : chunk, out + 2 * made, 8 * N - made);
    *expected = (int)eng_rs_expected(r, n);
    eng_rs_free(r);
    return made;
}

static void t_resample(void)
{
    static const uint32_t pair[][2] = { { 8000, 48000 }, { 12000, 48000 }, { 16000, 48000 }, { 24000, 48000 }, { 11025, 44100 }, { 22050, 44100 }, { 64000, 96000 },
        { 44100, 48000 }, { 48000, 44100 }, { 96000, 48000 }, { 88200, 44100 }, { 192000, 48000 }, { 176400, 44100 }, { 192000, 44100 }, { 352800, 176400 }, { 384000, 192000 }, { 37800, 48000 }, { 44056, 44100 } };
    size_t k;
    for (k = 0; k < sizeof pair / sizeof pair[0]; k++) {
        uint32_t a = pair[k][0], b = pair[k][1], low = a < b ? a : b;
        double f[3] = { 0.02 * low, 0.25 * low, 0.40 * low }, rest, g[3], worst = -200, alias = -200;
        int i, n = (int)a / 2 < 90000 ? (int)a / 2 : 90000, made, want, from, len;
        for (i = 0; i < 3; i++) {
            sine(in, n, f[i], a, 0.5);
            made = resample(a, b, n, 1 + (int)(k * 97 % 2000), &want);
            CHECK(made >= want && llabs((long long)want - (long long)n * b / a) <= 1, "%d %d", made, want);
            from = want / 4; len = want / 2;
            g[i] = db(tone(out + 2 * from, len, f[i], b, &rest) / 0.5);
            if (db(rest) > worst) worst = db(rest);
        }
        if (0.58 * b < 0.5 * a) {   /* above the new limit: must be gone */
            double e = 0;
            sine(in, n, 0.58 * b, a, 0.5);
            resample(a, b, n, 2048, &want);
            for (i = want / 4; i < want * 3 / 4; i++) e += pow(out[2 * i] / 2147483648.0, 2);
            alias = db(sqrt(e / (want / 2)) / 0.3535);
            CHECK(alias < -80, "%u to %u: alias %f", (unsigned)a, (unsigned)b, alias);
        }
        printf("  %6u to %6u: %+.3f %+.3f %+.3f dB at 0.02 0.25 0.40 of the rate, rest %.1f dBFS", (unsigned)a, (unsigned)b, g[0], g[1], g[2], worst);
        if (0.58 * b < 0.5 * a) printf(", 0.58: %.1f dB", alias);
        printf("\n");
        CHECK(fabs(g[0]) < 0.01 && fabs(g[1]) < 0.01 && fabs(g[2]) < 0.05 && worst < -95, "%u to %u", (unsigned)a, (unsigned)b);
    }
    CHECK(eng_rs_new(0, 44100) == NULL && eng_rs_new(44100, 0) == NULL && eng_rs_new(4000000000u, 1) == NULL, "-");
}

static void t_stretch(void)
{
    static const int sp[5] = { 50, 75, 125, 150, 200 };
    int k, i, n = 88200;
    for (k = 0; k < 5; k++) {
        eng_st *s = eng_st_new(44100, sp[k]);
        double a, rest;
        int made = 0, r;
        CHECK(s != NULL, "-");
        if (!s) return;
        sine(in, n, 440, 44100, 0.5);
        for (i = 0; i < n; i += 1000) {
            r = eng_st_run(s, in + 2 * i, n - i < 1000 ? n - i : 1000, out + 2 * made, eng_st_out_max(s));
            CHECK(r >= 0 && r <= eng_st_out_max(s), "%d", r);
            made += r;
        }
        eng_st_free(s);
        /* short pieces: over a long time the phase drifts a little, which nobody hears */
        for (i = 0, a = rest = 0; i < 20; i++) {
            double e;
            a += tone(out + 2 * (4410 + 1000 * i), 1000, 440, 44100, &e) / 20;
            rest += e / 20;
        }
        printf("  speed %d: %.3f of the length, 440 Hz at %.2f dB, rest %.1f dB\n", sp[k], (double)made / n, db(a / 0.5), db(rest / 0.5));
        CHECK(fabs((double)made / n * sp[k] / 100 - 1) < 0.03, "%d", made);
        CHECK(db(a / 0.5) > -1.0, "%f", db(a / 0.5));
    }
}

static void t_mix(void)
{
    int32_t x[8 * 4], y[8];
    int ch, i;
    for (ch = 1; ch <= 8; ch++) {
        for (i = 0; i < ch * 4; i++) x[i] = i < ch * 2 ? INT32_MAX : INT32_MIN;
        CHECK(eng_to_stereo(x, ch, 4, ch == 1 ? y : y) == 4, "-");
        CHECK(y[0] > 2000000000 && y[3] > 2000000000 && y[4] < -2000000000 && y[7] < -2000000000, "%d channels: %d %d", ch, (int)y[0], (int)y[7]);
    }
    CHECK(eng_to_stereo(x, 9, 1, y) < 0 && eng_to_stereo(x, 0, 1, y) < 0, "-");
}

int main(void)
{
    in = calloc(N + 4096, 8);
    out = calloc(8 * N + 65536, 8);
    if (!in || !out) return 2;
    t_eq(); t_noise(); t_saturate(); t_idle(); t_replaygain(); t_resample(); t_stretch(); t_mix();
    printf("test_dsp: %d checks, %d failed\n", checks, fails);
    free(in); free(out);
    return fails != 0;
}

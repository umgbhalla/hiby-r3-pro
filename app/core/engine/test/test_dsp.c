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

/* ---- headphone EQ ---- */
static const char autoeq[] =
    "Preamp: -6.8 dB\n"
    "Filter 1: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70\n"
    "Filter 2: ON PK Fc 210 Hz Gain -2.9 dB Q 0.53\n"
    "Filter 3: ON PK Fc 62.5 Hz Gain 1.4 dB Q 6.00\n"
    "Filter 4: ON PK Fc 1230 Hz Gain -2.25 dB Q 1.9\n"
    "Filter 5: ON PK Fc 3250 Hz Gain 4.6 dB Q 3.05\n"
    "Filter 6: ON PK Fc 5400 Hz Gain -6.7 dB Q 4.34\n"
    "Filter 7: ON PK Fc 7600 Hz Gain 3.1 dB Q 2.0\n"
    "Filter 8: OFF PK Fc 500 Hz Gain 12 dB Q 1\n"
    "Filter 9: ON HSC Fc 10000 Hz Gain -3.5 dB Q 0.70\n";

/* The cookbook filters, written again from the formulas: |H| at f. type: 0 low shelf, 1 peak, 2 high shelf */
static double peq_mag(const eng_peq *q, double f, double rate)
{
    double h = 1;
    int i;
    for (i = 0; i < q->n; i++) {
        if ((double)q->b[i].f >= rate * 0.46) continue;       /* not there at this rate */
        double f0 = (double)q->b[i].f, A = pow(10, (double)q->b[i].db / 40), w0 = 2 * PI * f0 / rate, c = cos(w0), al = sin(w0) / (2 * (double)q->b[i].q), w = 2 * PI * f / rate;
        double k = 2 * sqrt(A) * al, b[3], a[3], nr, ni, dr, di;
        if (q->b[i].type == 1) { h *= peak_mag(f0, (double)q->b[i].q, (double)q->b[i].db, f, rate); continue; }
        if (q->b[i].type == 0) {
            b[0] = A * (A + 1 - (A - 1) * c + k); b[1] = 2 * A * (A - 1 - (A + 1) * c); b[2] = A * (A + 1 - (A - 1) * c - k);
            a[0] = A + 1 + (A - 1) * c + k; a[1] = -2 * (A - 1 + (A + 1) * c); a[2] = A + 1 + (A - 1) * c - k;
        } else {
            b[0] = A * (A + 1 + (A - 1) * c + k); b[1] = -2 * A * (A - 1 + (A + 1) * c); b[2] = A * (A + 1 + (A - 1) * c - k);
            a[0] = A + 1 - (A - 1) * c + k; a[1] = 2 * (A - 1 - (A + 1) * c); a[2] = A + 1 - (A - 1) * c - k;
        }
        nr = b[0] + b[1] * cos(w) + b[2] * cos(2 * w); ni = b[1] * sin(w) + b[2] * sin(2 * w);
        dr = a[0] + a[1] * cos(w) + a[2] * cos(2 * w); di = a[1] * sin(w) + a[2] * sin(2 * w);
        h *= sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return h;
}

static unsigned rnd = 1;
static unsigned roll(unsigned n) { rnd = rnd * 1103515245u + 12345u; return (rnd >> 8) % n; }

static void t_peq(void)
{
    static const double probe[12] = { 20, 40, 62.5, 105, 210, 700, 1230, 3250, 5400, 7600, 12000, 18000 };
    static const uint32_t rates[5] = { 44100, 48000, 88200, 96000, 32000 };
    eng_dsp d;
    eng_dsp_plan plan;
    double worst = 0, loudest = -99, least = 0;
    int r, f, k, i;
    memset(&d, 0, sizeof d);
    d.width = 100;
    CHECK(eng_peq_parse(autoeq, strlen(autoeq), &d.peq) == CORE_OK && d.peq.n == 8, "%d", d.peq.n);
    eng_dsp_make_plan(&plan, &d);
    CHECK(fabs(db((double)plan.pre) + 6.8) < 0.001, "%f", db((double)plan.pre));   /* the file's own, it is enough */
    for (r = 0; r < 4; r++)
        for (f = 0; f < 12; f++) {
            double want = db(peq_mag(&d.peq, probe[f], rates[r])) - 6.8, got;
            sine(in, N, probe[f], rates[r], 0.5);
            run(&plan, rates[r], N);
            got = db(tone(out + 2 * (N - (int)rates[r] / 2), (int)rates[r] / 2, probe[f], rates[r], NULL) / 0.5);
            if (fabs(got - want) > worst) worst = fabs(got - want);
        }
    printf("  headphone EQ: 8 filters, 4 rates, 12 tones: at most %.4f dB from the formula\n", worst);
    CHECK(worst < 0.1, "%f", worst);
    /* Whatever a file asks for: no tone comes out louder than it went in, heard or not, and also at 32 kHz, where the
     * bands near the top are left out. */
    for (k = 0; k < 600; k++) {
        d.peq.n = 1 + (int)roll(10);
        d.peq.pre_db = (float)roll(30) - 20;
        for (i = 0; i < d.peq.n; i++) {
            eng_peq_band *b = &d.peq.b[i];
            b->type = (uint8_t)roll(3);
            b->f = k % 4 == 1 ? 900 + (float)roll(300) : k % 4 == 2 ? 20 + (float)roll(30) : k % 4 == 3 ? 12000 + (float)roll(8001)
                 : (float)(20 * pow(1000, roll(1001) / 1000.0));   /* also many at one place, and at both ends */
            b->db = (float)roll(401) / 10 - 20;
            b->q = (float)(0.1 * pow(100, roll(1001) / 1000.0));
        }
        eng_dsp_make_plan(&plan, &d);
        CHECK(plan.pre > 0 && plan.pre <= 1 && (d.peq.pre_db > 0 || db((double)plan.pre) < (double)d.peq.pre_db + 0.001), "%g", (double)plan.pre);
        for (r = 0; r < 5; r++) {
            double top = 0, pre = (double)(rates[r] < 44100 ? plan.pre_32k : plan.pre);
            for (f = 0; f <= 1500; f++) {
                double hz = rates[r] / PI * atan(1e-4 * pow(1e6, f / 1500.0)), h;
                h = peq_mag(&d.peq, hz, rates[r]);
                if (h > top) top = h;
            }
            top = db(top * pre);
            if (top > loudest) loudest = top;
            if (d.peq.pre_db >= 0 && rates[r] >= 44100 && top < least) least = top;
        }
    }
    printf("  headphone EQ: 600 wild files: the loudest tone is at %+.3f dB; a file without a preamp gives away at most %.2f dB\n", loudest, -least);
    CHECK(loudest < 0.05, "%g", loudest);
}

static void t_peq_text(void)
{
    static const char *const good[] = {
        "\xef\xbb\xbfPreamp: -6.2 dB\r\n\r\n# made by hand\r\nFilter 1: ON PK Fc 20 Hz Gain -1.3 dB Q 2.000\r\n",
        "Filter: ON PK Fc 1000 Hz Gain +3 dB Q 1", "Preamp: 0 dB", "Filter  1: ON  LSC  Fc   50.0 Hz   Gain  -3.0 dB  Q 10.00   \n\n",
        "Filter 1: OFF HSC Fc 20000 Hz Gain 20 dB Q 0.1\nPreamp: -40 dB",
    };
    static const char *const bad[] = {
        "", "\n\n", "# only a remark", "hello", "Preamp: -6.2", "Preamp: -6.2dB", "Preamp -6.2 dB", "Preamp: -6,2 dB", "Preamp: nan dB", "Preamp: 1e1 dB",
        "Preamp: - dB", "Preamp: -41 dB", "Preamp: 21 dB", "Preamp: -1 dB\nPreamp: -1 dB", "Preamp: -1 dB x", "Preamp: .5 dB", "Preamp: 5. dB",
        "Filter 1: ON PK Fc 19 Hz Gain 1 dB Q 1", "Filter 1: ON PK Fc 20001 Hz Gain 1 dB Q 1", "Filter 1: ON PK Fc 100 Hz Gain 20.1 dB Q 1",
        "Filter 1: ON PK Fc 100 Hz Gain -20.1 dB Q 1", "Filter 1: ON PK Fc 100 Hz Gain 1 dB Q 0", "Filter 1: ON PK Fc 100 Hz Gain 1 dB Q 10.1", "Filter 1: ON PK Fc 100 Hz Gain 1 dB Q -1",
        "Filter 1: ON PK Fc 100 Hz Gain 1 dB", "Filter 1: ON PK Fc 100 kHz Gain 1 dB Q 1", "Filter 1: ON LP Fc 100 Hz Gain 1 dB Q 1", "Filter 1: ON None", "Filter 1: PK Fc 100 Hz Gain 1 dB Q 1",
        "Filter 1 ON PK Fc 100 Hz Gain 1 dB Q 1", "Filter 1: ON PKK Fc 100 Hz Gain 1 dB Q 1", "Filter x: ON PK Fc 100 Hz Gain 1 dB Q 1", "Filter 1: ON PK Fc 1000000000000000000000 Hz Gain 1 dB Q 1",
        "GraphicEQ: 20 0; 21 0",
    };
    eng_peq q, kept;
    char many[1200] = "";
    size_t i, n = sizeof autoeq - 1;
    int k, took = 0;
    for (i = 0; i < sizeof good / sizeof *good; i++) CHECK(eng_peq_parse(good[i], strlen(good[i]), &q) == CORE_OK, "%d", (int)i);
    memset(&kept, 0x5a, sizeof kept);
    for (i = 0; i < sizeof bad / sizeof *bad; i++) {
        q = kept;
        CHECK(eng_peq_parse(bad[i], strlen(bad[i]), &q) == CORE_ERR_CORRUPT && !memcmp(&q, &kept, sizeof q), "%s", bad[i]);
    }
    CHECK(eng_peq_parse("Preamp: -1 dB\0", 14, &q) == CORE_ERR_CORRUPT, "-");
    for (k = 0; k < 11; k++) {
        strcat(many, "Filter 1: ON PK Fc 100 Hz Gain 1 dB Q 1\n");
        CHECK((eng_peq_parse(many, strlen(many), &q) == CORE_OK) == (k < 10), "%d", k);
    }
    /* damaged files. Each in a block of its own size, so that one byte too far is seen */
    for (k = 0; k < 300000; k++) {
        char *t = malloc(n + 8);
        size_t len = n;
        int ops = 1 + (int)roll(k & 1 ? 2 : 12);
        if (!t) return;
        memcpy(t, autoeq, n);
        while (ops--) {
            size_t at = roll((unsigned)len);
            static const char odd[] = "0123456789.-+: \t\r\n#dBHzQONPKLSC\xff";
            switch (roll(5)) {
            case 0: t[at] = odd[roll(sizeof odd)]; break;
            case 1: t[at] = (char)(t[at] ^ 1 << roll(8)); break;
            case 2: if (len > 1) { memmove(t + at, t + at + 1, len - at - 1); len--; } break;
            case 3: if (len < n + 8) { memmove(t + at + 1, t + at, len - at); t[at] = odd[roll(sizeof odd)]; len++; } break;
            default: if (!roll(4)) len = at + 1;
            }
        }
        t = realloc(t, len);
        q = kept;
        if (eng_peq_parse(t, len, &q) == CORE_OK) {
            int ok = q.n >= 0 && q.n <= 10 && q.pre_db >= -40 && q.pre_db <= 20, j;
            for (j = 0; j < q.n; j++) ok &= q.b[j].type < 3 && q.b[j].f >= 20 && q.b[j].f <= 20000 && fabsf(q.b[j].db) <= 20 && q.b[j].q >= 0.0999f && q.b[j].q <= 10;
            CHECK(ok, "round %d", k);
            took++;
        } else CHECK(!memcmp(&q, &kept, sizeof q), "round %d", k);
        free(t);
    }
    printf("  EQ files: 300000 damaged ones, %d still make sense, the rest was refused\n", took);
    CHECK(took > 1000, "%d", took);
}

/* ---- crossfeed ---- */
static void t_cross(void)
{
    static const double level[4] = { 0, 9.5, 6, 4.5 }, probe[7] = { 30, 100, 300, 700, 1500, 5000, 15000 };
    static const uint32_t rates[3] = { 44100, 96000, 192000 };
    double worst = 0, mono = 0, loudest = -99;
    int k, r, f, i, ph;
    for (k = 1; k < 4; k++) {
        eng_dsp d;
        eng_dsp_plan plan;
        double c = pow(10, -level[k] / 20) / (1 + pow(10, -level[k] / 20));
        memset(&d, 0, sizeof d);
        d.width = 100; d.crossfeed = (uint8_t)k;
        eng_dsp_make_plan(&plan, &d);
        for (r = 0; r < 3; r++)
            for (f = 0; f < 7; f++) {
                int len = (int)rates[r] / 4;
                /* a one-pole low-pass by the bilinear transform: 1 / (1 + j u) */
                double u = tan(PI * probe[f] / rates[r]) / tan(PI * 700 / rates[r]), nl, nr, near, far;
                nl = (1 + u * u - c); nr = c * u;                              /* 1 - c / (1 + j u), times 1 + u^2 */
                near = db((double)plan.pre * sqrt(nl * nl + nr * nr) / (1 + u * u));
                far = db((double)plan.pre * c / sqrt(1 + u * u));
                sine(in, N, probe[f], rates[r], 0.5);
                for (i = 0; i < N; i++) in[2 * i + 1] = 0;
                run(&plan, rates[r], N);
                worst = fmax(worst, fabs(db(tone(out + 2 * (N - len), len, probe[f], rates[r], NULL) / 0.5) - near));
                worst = fmax(worst, fabs(db(tone(out + 2 * (N - len) + 1, len, probe[f], rates[r], NULL) / 0.5) - far));
                sine(in, N, probe[f], rates[r], 0.5);                           /* the same on both sides */
                run(&plan, rates[r], N);
                for (i = 0; i < N; i++) mono = fmax(mono, fabs(out[2 * i] - (double)plan.pre * in[2 * i]));
            }
        for (f = 0; f < 24; f++)                                                /* tones from the side, at full level */
            for (ph = 0; ph < 24; ph++) {
                double hz = 200 * pow(20, f / 23.0), top = 0;
                for (i = 0; i < 8192; i++) {
                    in[2 * i] = (int32_t)(2147483000.0 * sin(2 * PI * hz * i / 44100));
                    in[2 * i + 1] = (int32_t)(2147483000.0 * sin(2 * PI * hz * i / 44100 + 2 * PI * ph / 24));
                }
                run(&plan, 44100, 8192);
                for (i = 4096; i < 8192; i++) top = fmax(top, fabs((double)out[2 * i]));
                loudest = fmax(loudest, db(top / 2147483647.0));
            }
    }
    printf("  crossfeed: 3 levels, 3 rates, 7 tones: at most %.4f dB from the formula; the middle is off by %.0f of 2^31; loudest %+.4f dB\n", worst, mono, loudest);
    CHECK(worst < 0.1, "%f", worst);
    CHECK(mono < 256, "%f", mono);               /* -138 dB: the rounding of a float */
    CHECK(loudest < 0.001 && loudest > -0.1, "%f", loudest);
}

/* Everything on, off and changed while a tone plays, in blocks of all sizes: no step bigger than the tone's own. */
static void t_switch(void)
{
    eng_dsp d;
    eng_dsp_plan plan;
    double step = 0, own = 0;
    int i, n, k = 0, same = 1;
    memset(&d, 0, sizeof d);
    d.width = 100;
    eng_dsp_make_plan(&plan, &d);
    sine(in, N, 220, 44100, 0.9);
    for (i = 0; i < N; i++) in[2 * i + 1] /= 2;
    eng_dsp_reset(&st, &plan, 44100, 1.0f);
    for (i = 0; i < N; i += n) {
        n = 1 + (int)roll(k & 1 ? 1024 : 60);
        if (n > N - i) n = N - i;
        if (!st.fade && !roll(4)) {
            k++;
            d.crossfeed = (uint8_t)roll(4);
            d.width = k % 3 ? 100 : 130;
            d.eq_on = k & 1; d.eq[3] = 120;
            if (k % 4 < 2) d.peq.n = 0;
            else CHECK(eng_peq_parse(autoeq, strlen(autoeq), &d.peq) == CORE_OK, "-");
            if (k % 4 == 3) { d.peq.b[0].f = 220; d.peq.b[0].db = 12; }
            d.peq.pre_db = d.peq.n ? -6.8f : 0;
            eng_dsp_make_plan(&plan, &d);
            eng_dsp_change(&st, &plan);
        }
        eng_dsp_run(&st, in + 2 * i, out + 2 * i, n, 1.0f);
    }
    for (i = 2; i < N; i++) {     /* what bends more than a tone can: a click */
        step = fmax(step, fabs((double)out[2 * i] - 2.0 * out[2 * i - 2] + out[2 * i - 4]));
        own = fmax(own, fabs((double)in[2 * i] - 2.0 * in[2 * i - 2] + in[2 * i - 4]));
    }
    printf("  %d changes while a tone plays: the sharpest bend is %.2f times that of the tone\n", k, step / own);
    CHECK(k > 30 && step < 2 * own, "%d %f", k, step / own);
    /* all off again: not one bit differs */
    memset(&d, 0, sizeof d);
    d.width = 100;
    eng_dsp_make_plan(&plan, &d);
    while (st.fade) eng_dsp_run(&st, in, out, 64, 1.0f);
    eng_dsp_change(&st, &plan);
    while (st.fade) eng_dsp_run(&st, in, out, 64, 1.0f);
    CHECK(eng_dsp_idle(&st, 1.0f), "-");
    for (i = 0; i < 2 * N; i++) in[i] = (int32_t)(roll(1u << 24) << 8);       /* and 24-bit samples go through it whole too */
    eng_dsp_run(&st, in, out, 2048, 1.0f);
    for (i = 0; i < 4096; i++) same &= in[i] == out[i];
    CHECK(same, "-");
}

/* ---- DSD gain ---- with the stand-in for core/dsd: the level is the share of ones */
static int dsd_run(uint32_t rate, int gain, const uint8_t *x, int n, int32_t *o)
{
    eng_pipe_key k;
    eng_pipe *p;
    int i, m, c, made = 0;
    memset(&k, 0, sizeof k);
    k.in_rate = rate; k.out_rate = 88200; k.sample = SAMPLE_DSD8; k.channels = 2; k.mode = OUT_PCM; k.speed = 100; k.dsd_gain = (uint32_t)gain;
    p = eng_pipe_new(&k);
    CHECK(p != NULL, "-");
    if (!p) return 0;
    for (i = 0; i < n; i += c) {
        c = 1 + (int)roll(ENG_PIPE_IN);
        if (c > n - i) c = n - i;
        m = eng_pipe_feed(p, x + 2 * i, c, o + 2 * made, ENG_PIPE_OUT);
        CHECK(m >= 0, "%d", m);
        made += m;
    }
    while ((m = eng_pipe_flush(p, o + 2 * made, ENG_PIPE_OUT)) > 0) made += m;
    CHECK(eng_pipe_pending(p) == 0, "-");
    eng_pipe_free(p);
    return made;
}

static void t_dsd_gain(void)
{
    enum { FR = 20000, STEP = 16 };
    uint8_t *x = malloc(2 * FR * STEP);
    int32_t *a = malloc((FR + ENG_PIPE_OUT) * 8), *b = malloc((FR + ENG_PIPE_OUT) * 8);
    int i, j, g, n, m;
    if (!x || !a || !b) return;
    for (g = 1; g <= 6; g++) {
        double want = pow(10, g / 20.0), off = 0, top = 0, jump = 0;
        /* a tone of 441 Hz at -18 dBFS, then twice as loud (-12), then full on (-6: as loud as the stand-in gets), then quiet again */
        for (i = 0; i < FR; i++) {
            double amp = i < 8000 ? 0.25 : i < 10000 ? 0.5 : i < 12000 ? 1.0 : 0.25;
            int ones = (int)lrint(64 + 64 * amp * sin(2 * PI * i / 200));
            for (j = 0; j < STEP; j++, ones -= 8) x[2 * (i * STEP + j)] = x[2 * (i * STEP + j) + 1] = (uint8_t)(ones >= 8 ? 255 : ones <= 0 ? 0 : (1 << ones) - 1);
        }
        n = dsd_run(11289600, 0, x, FR * STEP, a);
        m = dsd_run(11289600, g, x, FR * STEP, b);
        CHECK(n == FR && m == FR, "%d %d", n, m);
        for (i = 0; i < 9700; i++) off = fmax(off, fabs(b[2 * i] - want * a[2 * i]));
        for (i = 0; i < FR; i++) top = fmax(top, fabs((double)b[2 * i]));
        for (i = 1; i < FR; i++) jump = fmax(jump, fabs(((double)b[2 * i] - b[2 * i - 2]) - want * ((double)a[2 * i] - a[2 * i - 2])) / 2147483648.0);
        CHECK(off < 300, "%d dB: %f", g, off);                                  /* exactly the gain asked for, while it fits */
        CHECK(db(top / 2147483648.0) < -0.49 && db(top / 2147483648.0) > (g < 6 ? g - 6.03 : -0.6), "%d dB: %f", g, db(top / 2147483648.0));
        CHECK(jump < 0.01, "%f", jump);
        if (g == 6) printf("  DSD gain 6 dB: a passage at -6 dBFS comes out at %.2f dBFS, and %.2f dB louder than before after it\n", db(top / 2147483648.0), db(b[2 * 15050] / (double)a[2 * 15050]));
    }
    free(x); free(a); free(b);
}

int main(void)
{
    in = calloc(N + 4096, 8);
    out = calloc(8 * N + 65536, 8);
    if (!in || !out) return 2;
    t_eq(); t_noise(); t_saturate(); t_idle(); t_peq(); t_peq_text(); t_cross(); t_switch(); t_dsd_gain(); t_replaygain(); t_resample(); t_stretch(); t_mix();
    printf("test_dsp: %d checks, %d failed\n", checks, fails);
    free(in); free(out);
    return fails != 0;
}

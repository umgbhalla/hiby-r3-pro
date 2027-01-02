/* eng_dsp.c - ReplayGain, listening sliders, ten-band EQ, headphone EQ, stereo width and crossfeed.
 *
 * Runs on the audio thread, after the ring, so a slider is heard after the kernel buffer
 * (about 0.35 s) and not after the whole ring (about 6 s). Everything works on float:
 * see docs/design/core/engine.md for the comparison with fixed point.
 * Filters: the well-known "RBJ cookbook" shapes, as the stock player uses (p37). */
#include "eng_int.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846

enum { SEC_LOW = 0, SEC_PEAK = 1, SEC_HIGH = 2 };

/* ---- presets ----
 * Values: the ten default rows in the data of stock hiby_player 2.2 (address 0xaaffc4).
 * Names: in the order of the stock menu (inferred: nothing in the program ties a name to a row).
 * Row 0 is the user's own, row 9 is empty in stock too. */
const int16_t eng_eq_presets[10][CFG_EQ_BANDS] = {
    {   0,  0,  0,   0,   0,   0,   0,  0,   0,   0 },
    {  30, 10,  0, -20, -40, -40, -20,  0,  10,  20 },
    { -20,  0, 20,  10,   0,   0,   0,  0, -20, -40 },
    {   0, 80, 80,  40,   0,   0,   0,  0,  20,  20 },
    {   0,  0,  0,  40,  40,  40,   0, 20,  30,  40 },
    { -20,  0, 20,  40, -20, -20,   0,  0,  40,  40 },
    { -20, 30, 40,  10, -20, -20,   0,  0,  40,  40 },
    { -60,  0,  0,   0,   0,   0,  20,  0,  20,   0 },
    { -40,  0, 20,  10,   0,   0,   0,  0, -40, -60 },
    {   0,  0,  0,   0,   0,   0,   0,  0,   0,   0 },
};
const char *const eng_eq_preset_names[10] = {
    "Custom", "Pop", "Blues", "Classic", "Jazz", "Rock", "Dance", "Metal", "Voice", "Flat"
};

static const float eq_freq[CFG_EQ_BANDS] = { 31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
#define SVF_BELOW 0.04  /* of the rate: 1.8 kHz at 44.1 kHz */
#define EQ_Q 1.41f  /* one octave. The exact stock band shape was not recovered */

/* The listening sliders (stock: MSEB), from p37 section 2. scale: dB for one stock slider
 * unit. Our sliders count half units: +-200 here is +-100 there, the "excessive" range. */
static const struct { uint8_t slider, type; float f, q, scale; } tone_band[13] = {
    { 0, SEC_HIGH,    33, 0.4425f, -0.06f }, { 0, SEC_HIGH,   231, 0.4425f, -0.06f },
    { 0, SEC_HIGH,  1617, 0.4425f, -0.06f }, { 0, SEC_HIGH, 11319, 0.4425f, -0.06f },
    { 1, SEC_LOW,     70, 0.7289f,  0.25f }, { 2, SEC_PEAK,   100, 0.8571f,  0.2f },
    { 3, SEC_PEAK,   200, 0.6667f,  0.12f }, { 4, SEC_PEAK,   650, 0.4041f,  0.125f },
    { 5, SEC_PEAK,  3000, 1.414f,   0.1f },  { 6, SEC_PEAK,  5800, 0.9991f,  0.1f },
    { 7, SEC_PEAK,  9200, 0.9991f,  0.1f },  { 8, SEC_PEAK,  7500, 0.4041f,  0.1f },
    { 9, SEC_HIGH, 10000, 0.7289f,  0.25f },
};

/* Crossfeed: what differs between left and right gets this much of its low notes taken off, which is the
 * same as giving each ear some of the other side. The notes in the middle stay as they are.
 * part: the sound of the far ear is 9.5, 6 and 4.5 dB below the near one in the bass.
 * pre: a tone that sits between the sides may come out louder than it went in, by 0.58, 0.79 and 0.90 dB. */
#define CROSS_HZ 700.0
static const struct { float part, pre; } cross_level[4] = { { 0, 1 }, { 0.2509f, 0.9351f }, { 0.3339f, 0.9127f }, { 0.3733f, 0.9018f } };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* One section for one rate. Returns 0 when the band does not exist at this rate. */
static int design(const eng_section *s, double rate, double c[5])
{
    double w, sn, cs, al, a = (double)s->a, b0, b1, b2, a0, a1, a2, k;
    if ((double)s->f >= rate * 0.46) return 0;
    w = 2.0 * PI * (double)s->f / rate;
    sn = sin(w); cs = cos(w);
    al = sn / (2.0 * (double)s->q);
    if (s->type == SEC_PEAK) {
        b0 = 1 + al * a; b1 = -2 * cs; b2 = 1 - al * a;
        a0 = 1 + al / a; a1 = -2 * cs; a2 = 1 - al / a;
    } else {
        double sg = s->type == SEC_LOW ? 1.0 : -1.0;
        k = 2 * sqrt(a) * al;
        b0 = a * ((a + 1) - sg * (a - 1) * cs + k);
        b1 = sg * 2 * a * ((a - 1) - sg * (a + 1) * cs);
        b2 = a * ((a + 1) - sg * (a - 1) * cs - k);
        a0 = (a + 1) + sg * (a - 1) * cs + k;
        a1 = -sg * 2 * ((a - 1) + sg * (a + 1) * cs);
        a2 = (a + 1) + sg * (a - 1) * cs - k;
    }
    c[0] = b0 / a0; c[1] = b1 / a0; c[2] = b2 / a0; c[3] = a1 / a0; c[4] = a2 / a0;
    return 1;
}

/* The same curve as a state variable filter (trapezoidal integrators, after A. Simper's published
 * formulas). In float it is far quieter and truer than a biquad for bands that are low compared
 * with the rate: a biquad keeps the small difference between 1 and its poles in 24 bits. */
static void design_svf(const eng_section *s, double rate, double c[6])
{
    double a = (double)s->a, g = tan(PI * (double)s->f / rate), k = 1.0 / (double)s->q;
    c[3] = 1; c[5] = 0;
    if (s->type == SEC_PEAK) { k /= a; c[4] = k * (a * a - 1); }
    else if (s->type == SEC_LOW) { g /= sqrt(a); c[4] = k * (a - 1); c[5] = a * a - 1; }
    else { g *= sqrt(a); c[3] = a * a; c[4] = k * (1 - a) * a; c[5] = 1 - a * a; }
    c[0] = 1 / (1 + g * (g + k));
    c[1] = g * c[0];
    c[2] = g * c[1];
}

/* |H|^2 of n biquads at f */
static double power_at(double c[][5], int n, double f, double rate)
{
    double w = 2 * PI * f / rate, c1 = cos(w), c2 = cos(2 * w), h = 1.0;
    int i;
    for (i = 0; i < n; i++) {
        const double *k = c[i];
        double nu = k[0]*k[0] + k[1]*k[1] + k[2]*k[2] + 2*(k[0]*k[1] + k[1]*k[2])*c1 + 2*k[0]*k[2]*c2;
        double de = 1 + k[3]*k[3] + k[4]*k[4] + 2*(k[3] + k[3]*k[4])*c1 + 2*k[4]*c2;
        if (de > 1e-18) h *= nu / de;
    }
    return h;
}

/* The highest boost of n sections together in dB, 0 or more. */
static float peak_db(const eng_section *s, int n, double rate)
{
    const int points = 160;
    double c[ENG_SECTIONS][5], best = 1.0, at = 0, step, f, h;
    int i, j, m = 0;
    for (i = 0; i < n; i++) m += design(&s[i], rate, c[m]);
    for (j = -1; j <= points; j++) { /* the whole scale with both ends, closer near the upper one: bands that overlap may have their top anywhere */
        f = j < 0 ? 0.0 : j == points ? rate / 2 : rate / PI * atan(1e-4 * pow(1e6, j / (points - 1.0)));
        if ((h = power_at(c, m, f, rate)) > best) { best = h; at = f; }
    }
    for (i = 0; i < n; i++)          /* a narrow band fits between two of those points. A narrow shelf rings beside its own place */
        for (j = -8; j <= 8; j++) {
            f = s[i].type == SEC_PEAK ? 1.0 : s[i].type == SEC_LOW ? 1 / sqrt((double)s[i].a) : sqrt((double)s[i].a);
            f = rate / PI * atan(tan(PI * fmin((double)s[i].f / rate, 0.46)) * f);
            f *= exp2(j / (8.0 * (double)s[i].q));
            if (f < rate / 2 && (h = power_at(c, m, f, rate)) > best) { best = h; at = f; }
        }
    for (step = at * 0.04; step > at * 0.0005; step /= 2) {
        if ((h = power_at(c, m, at + step, rate)) > best) { best = h; at += step; }
        if ((h = power_at(c, m, at - step, rate)) > best) { best = h; at -= step; }
    }
    return best < 1.001 ? 0.0f : (float)(10.0 * log10(best));    /* rounding is no boost */
}

void eng_dsp_make_plan(eng_dsp_plan *p, const eng_dsp *d)
{
    const int cross = clampi(d->crossfeed, 0, 3);
    float low = 0;
    int i;
    memset(p, 0, sizeof *p);
    p->pre = 1.0f;
    p->width = (float)clampi(d->width, 0, 200) / 100.0f;
    p->replaygain = d->replaygain;
    p->cross = cross_level[cross].part;
    if (d->tone_on)
        for (i = 0; i < 13; i++) {
            int v = clampi(d->tone[tone_band[i].slider], -200, 200);
            eng_section *s = &p->s[p->n];
            if (!v) continue;
            s->type = tone_band[i].type;
            s->no = (uint8_t)i;
            s->f = tone_band[i].f;
            s->q = tone_band[i].q;
            s->a = (float)pow(10.0, (double)v * 0.5 * (double)tone_band[i].scale / 40.0);
            p->n++;
        }
    if (d->eq_on)
        for (i = 0; i < CFG_EQ_BANDS; i++) {
            int v = clampi(d->eq[i], -120, 120);
            eng_section *s = &p->s[p->n];
            if (!v) continue;
            s->type = SEC_PEAK;
            s->no = (uint8_t)(13 + i);
            s->f = eq_freq[i];
            s->q = EQ_Q;
            s->a = (float)pow(10.0, (double)v / 400.0);
            p->n++;
        }
    if (p->n) {
        /* Stock: minus the highest boost, minus 3 dB. Here the 3 dB come in gradually, so
         * touching a slider makes no jump, and cuts alone cost nothing. */
        float top = peak_db(p->s, p->n, 48000.0);
        p->pre = powf(10.0f, -(top + (top < 3.0f ? top : 3.0f)) / 20.0f);
    }
    {   /* The headphone EQ takes off what its file says, or its own highest boost when that is more. */
        const eng_section *first = &p->s[p->n];
        float off = -d->peq.pre_db, top;
        int n = 0;
        for (i = 0; i < d->peq.n && i < ENG_PEQ_BANDS; i++) {
            const eng_peq_band *b = &d->peq.b[i];
            eng_section *s = &p->s[p->n];
            if (b->db == 0.0f) continue;
            s->type = b->type;
            s->no = (uint8_t)(13 + CFG_EQ_BANDS + i);
            s->f = b->f;
            s->q = b->q;
            s->a = (float)pow(10.0, (double)b->db / 40.0);
            p->n++; n++;
        }
        if (n) {
            /* the top of the scale bends the curve differently at each rate: the highest of them, and a hair more */
            static const double rates[4] = { 44100, 48000, 88200, 96000 };
            for (top = 0, i = 0; i < 4; i++) top = fmaxf(top, peak_db(first, n, rates[i]));
            if (top > 0.0f && top + 0.03f > off) off = top + 0.03f;
            low = peak_db(first, n, 32000.0) + 0.03f - fmaxf(off, 0.0f);
        }
        if (off > 0.0f) p->pre *= powf(10.0f, -off / 20.0f);
    }
    p->pre *= cross_level[cross].pre;
    p->pre_32k = low > 0.03f ? p->pre * powf(10.0f, -low / 20.0f) : p->pre;
}

static void bank_make(eng_bank *b, const eng_dsp_plan *p, uint32_t rate, const eng_bank *old)
{
    int i, j, n = 0;
    double c0;
    b->pre = rate < 44100 ? p->pre_32k : p->pre;
    b->width = p->width;
    b->cross = p->cross;
    c0 = tan(PI * CROSS_HZ / (double)rate);
    b->lp = (float)(c0 / (1 + c0));
    b->lp_z = old && old->cross != 0.0f ? old->lp_z : 0.0f;
    for (i = 0; i < p->n && i < ENG_SECTIONS; i++) {
        double c[6] = { 0 };
        uint32_t key = (uint32_t)p->s[i].no << 24 | (uint32_t)p->s[i].type << 16 | (uint32_t)p->s[i].f;
        if (!design(&p->s[i], (double)rate, c)) continue;
        b->svf[n] = (double)p->s[i].f < (double)rate * SVF_BELOW;
        if (b->svf[n]) design_svf(&p->s[i], (double)rate, c);
        for (j = 0; j < 6; j++) b->c[n][j] = (float)c[j];
        b->key[n] = key;
        memset(b->z[n], 0, sizeof b->z[n]);
        if (old)  /* the same band goes on with its memory. A biquad's memory fits only the same poles; the
                   * others start empty, which for a high band is over long before it is faded in */
            for (j = 0; j < old->n; j++)
                if (old->key[j] == key && (b->svf[n] || (old->c[j][3] == b->c[n][3] && old->c[j][4] == b->c[n][4])))
                    memcpy(b->z[n], old->z[j], sizeof b->z[n]);
        n++;
    }
    b->n = n;
}

void eng_dsp_reset(eng_dsp_state *s, const eng_dsp_plan *p, uint32_t rate, float gain)
{
    s->cur = s->fade = 0;
    s->rate = rate;
    s->gain = gain;
    bank_make(&s->bank[0], p, rate, NULL);
}

void eng_dsp_change(eng_dsp_state *s, const eng_dsp_plan *p)
{
    bank_make(&s->bank[!s->cur], p, s->rate, &s->bank[s->cur]);
    s->fade = ENG_DSP_FADE;
}

static int bank_idle(const eng_bank *b) { return b->n == 0 && b->pre == 1.0f && b->width == 1.0f && b->cross == 0.0f; }

int eng_dsp_idle(const eng_dsp_state *s, float gain)
{
    return !s->fade && bank_idle(&s->bank[s->cur]) && gain == 1.0f && s->gain == 1.0f;
}

/* Transposed direct form 2, both channels side by side. */
void eng_biquad_float(float *x, int n, const float c[5], float z[4])
{
    const float b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4];
    float l1 = z[0], l2 = z[1], r1 = z[2], r2 = z[3];
    float *e = x + 2 * n;
    while (x != e) {
        float l = x[0], r = x[1];
        float yl = b0 * l + l1, yr = b0 * r + r1;
        l1 = b1 * l - a1 * yl + l2;
        r1 = b1 * r - a1 * yr + r2;
        l2 = b2 * l - a2 * yl;
        r2 = b2 * r - a2 * yr;
        x[0] = yl; x[1] = yr;
        x += 2;
    }
    z[0] = l1; z[1] = l2; z[2] = r1; z[3] = r2;
}

void eng_svf_float(float *x, int n, const float c[6], float z[4])
{
    const float a1 = c[0], a2 = c[1], a3 = c[2], m0 = c[3], m1 = c[4], m2 = c[5];
    float p1 = z[0], p2 = z[1], q1 = z[2], q2 = z[3];
    float *e = x + 2 * n;
    while (x != e) {
        float l = x[0], r = x[1], l3 = l - p2, r3 = r - q2;
        float l1 = a1 * p1 + a2 * l3, r1 = a1 * q1 + a2 * r3;
        float l2 = p2 + a2 * p1 + a3 * l3, r2 = q2 + a2 * q1 + a3 * r3;
        p1 = l1 + l1 - p1; q1 = r1 + r1 - q1;
        p2 = l2 + l2 - p2; q2 = r2 + r2 - q2;
        x[0] = m0 * l + m1 * l1 + m2 * l2;
        x[1] = m0 * r + m1 * r1 + m2 * r2;
        x += 2;
    }
    z[0] = p1; z[1] = p2; z[2] = q1; z[3] = q2;
}

void eng_biquad_q28(int32_t *x, int n, const int32_t c[5], int32_t z[8])
{
    int i, ch;
    for (i = 0; i < n; i++)
        for (ch = 0; ch < 2; ch++) {
            int32_t *s = z + 4 * ch, in = x[2 * i + ch], y;
            int64_t a = (int64_t)c[0] * in + (int64_t)c[1] * s[0] + (int64_t)c[2] * s[1]
                      - (int64_t)c[3] * s[2] - (int64_t)c[4] * s[3];
            y = (int32_t)(a >> 28);
            s[1] = s[0]; s[0] = in; s[3] = s[2]; s[2] = y;
            x[2 * i + ch] = y;
        }
}

static void bank_run(eng_bank *b, float *x, int n)
{
    int i;
    if (b->pre != 1.0f) for (i = 0; i < 2 * n; i++) x[i] *= b->pre;
    for (i = 0; i < b->n; i++) {
        if (b->svf[i]) eng_svf_float(x, n, b->c[i], b->z[i]);
        else eng_biquad_float(x, n, b->c[i], b->z[i]);
    }
    if (b->width != 1.0f) {
        float w = b->width;
        for (i = 0; i < n; i++) {
            float m = (x[2 * i] + x[2 * i + 1]) * 0.5f, d = (x[2 * i + 1] - x[2 * i]) * 0.5f * w;
            x[2 * i] = m - d;
            x[2 * i + 1] = m + d;
        }
    }
    if (b->cross != 0.0f) {
        const float g = b->lp, c = b->cross;
        float z = b->lp_z;
        for (i = 0; i < n; i++) {
            float l = x[2 * i], r = x[2 * i + 1], v = (r - l - z) * g, y = v + z;
            z = y + v;
            y *= c;
            x[2 * i] = l + y;
            x[2 * i + 1] = r - y;
        }
        b->lp_z = z;
    }
}

static int32_t to_s32(float v)
{
    /* MIPS turns every number that is too big into +max, also the negative ones */
    if (v >= 2147483520.0f) return INT32_MAX;
    if (v <= -2147483648.0f) return INT32_MIN;
    return (int32_t)v;
}

/* gain moves from its last value to the new one over the first 512 frames. */
void eng_dsp_run(eng_dsp_state *s, const int32_t *in, int32_t *out, int n, float gain)
{
    int i, ramp = 0;
    float *x = s->a;
    if (n <= 0 || n > ENG_DSP_BLOCK) return;
    if (gain != s->gain) {
        float g = s->gain, step;
        ramp = n < 512 ? n : 512;
        step = (gain - g) / (float)ramp;
        for (i = 0; i < ramp; i++) {
            g += step;
            x[2 * i] = (float)in[2 * i] * g;
            x[2 * i + 1] = (float)in[2 * i + 1] * g;
        }
        s->gain = gain;
    }
    for (i = 2 * ramp; i < 2 * n; i++) x[i] = (float)in[i] * gain;
    if (s->fade) {
        const float step = 1.0f / (float)ENG_DSP_FADE;
        float *y = s->b, t = 1.0f - (float)s->fade * step;
        int m = n < s->fade ? n : s->fade;
        memcpy(y, x, (size_t)n * 2 * sizeof *y);
        bank_run(&s->bank[s->cur], x, n);
        bank_run(&s->bank[!s->cur], y, n);
        for (i = 0; i < m; i++) {
            t += step;
            x[2 * i] += (y[2 * i] - x[2 * i]) * t;
            x[2 * i + 1] += (y[2 * i + 1] - x[2 * i + 1]) * t;
        }
        memcpy(x + 2 * m, y + 2 * m, (size_t)(n - m) * 2 * sizeof *x);
        s->fade -= m;
        if (!s->fade) s->cur = !s->cur;
    } else {
        bank_run(&s->bank[s->cur], x, n);
    }
    for (i = 0; i < 2 * n; i++) out[i] = to_s32(x[i]);
}

float eng_rg_gain(const core_replaygain *rg, int mode)
{
    int cdb;
    unsigned peak;
    float g;
    if (mode == 2 && rg->album_cdb != CORE_GAIN_NONE) { cdb = rg->album_cdb; peak = rg->album_peak; }
    else if (mode && rg->track_cdb != CORE_GAIN_NONE) { cdb = rg->track_cdb; peak = rg->track_peak; }
    else if (mode && rg->album_cdb != CORE_GAIN_NONE) { cdb = rg->album_cdb; peak = rg->album_peak; }
    else return 1.0f;
    cdb = clampi(cdb, -6000, 2000);
    if (cdb == 0) return 1.0f;
    g = powf(10.0f, (float)cdb / 2000.0f);
    /* Louder only as far as the peak allows. No peak in the tag: not louder at all. */
    if (g > 1.0f) {
        float lim = peak ? 4096.0f / (float)peak : 1.0f;
        if (g > lim) g = lim > 1.0f ? lim : 1.0f;
    }
    return g;
}

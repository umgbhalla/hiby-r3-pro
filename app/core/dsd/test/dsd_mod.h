/* dsd_mod.h - a 5th order 1-bit modulator for making test signals. Tests only.
 * NTF = Butterworth high-pass scaled to an out-of-band gain of 1.5 (Lee's rule). */
#include <math.h>
#include <stdint.h>
#include <string.h>

#define DSD_PI 3.14159265358979323846

typedef struct dsd_mod {
    double b[6], a[6], e[5], v[5]; /* NTF = b/a; history of e and of ntf(e) */
} dsd_mod;

static void dsd_mod_mul(double *p, const double *q, int nq)
{
    double r[6] = { 0 };
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < nq && i + j < 6; j++) r[i + j] += p[i] * q[j];
    memcpy(p, r, sizeof r);
}

static double dsd_mod_make(dsd_mod *m, double k) /* returns the out-of-band gain */
{
    memset(m, 0, sizeof *m);
    m->a[0] = m->b[0] = 1.0;
    const double s[2] = { 1.0, -1.0 };
    for (int i = 0; i < 5; i++) dsd_mod_mul(m->b, s, 2);
    double first[2] = { 1.0, (k - 1) / (k + 1) };
    dsd_mod_mul(m->a, first, 2);
    for (int i = 1; i <= 2; i++) {
        double iq = 2.0 * sin((2 * i - 1) * DSD_PI / 10.0), d = 1 + k * iq + k * k;
        double sec[3] = { 1.0, 2 * (k * k - 1) / d, (1 - k * iq + k * k) / d };
        dsd_mod_mul(m->a, sec, 3);
    }
    double den = 0;
    for (int i = 0; i < 6; i++) den += (i & 1) ? -m->a[i] : m->a[i];
    return 32.0 / den;
}

static void dsd_mod_init(dsd_mod *m)
{
    double lo = 1e-4, hi = 1.0;
    for (int i = 0; i < 60; i++) {
        double mid = (lo + hi) / 2;
        if (dsd_mod_make(m, mid) > 1.5) hi = mid; else lo = mid;
    }
    dsd_mod_make(m, lo);
}

static int dsd_mod_bit(dsd_mod *m, double u)
{
    double w = 0; /* (NTF - 1) applied to the quantiser error */
    for (int i = 1; i <= 5; i++) w += m->b[i] * m->e[i - 1] - m->a[i] * m->v[i - 1];
    double y = u + w, q = y >= 0 ? 1.0 : -1.0, e = q - y;
    memmove(m->e + 1, m->e, 4 * sizeof *m->e);
    memmove(m->v + 1, m->v, 4 * sizeof *m->v);
    m->e[0] = e;
    m->v[0] = w + e;
    return q > 0;
}

/* frames bytes of one channel of amp * sin(2 pi f t), into out[0], out[stride], ... */
static void dsd_mod_sine(uint8_t *out, int stride, int frames, double rate, double f, double amp)
{
    dsd_mod m;
    dsd_mod_init(&m);
    for (int i = 0; i < frames; i++) {
        uint8_t v = 0;
        for (int k = 0; k < 8; k++)
            v = (uint8_t)(v << 1 | dsd_mod_bit(&m, amp * sin(2 * DSD_PI * f * (i * 8.0 + k) / rate)));
        out[(size_t)i * (size_t)stride] = v;
    }
}

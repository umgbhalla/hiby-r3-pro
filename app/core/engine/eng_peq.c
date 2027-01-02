/* eng_peq.c - reads a headphone EQ out of a text file, as AutoEq and Equalizer APO write them:
 *   Preamp: -6.2 dB
 *   Filter 1: ON LSC Fc 105 Hz Gain 5.5 dB Q 0.70
 *   Filter 2: ON PK Fc 2100 Hz Gain -3.1 dB Q 1.41
 * The file is a stranger's: every line must be understood whole, or the file is refused. */
#include "engine.h"

#include <string.h>

typedef struct text { const char *p, *end; } text;   /* what is left of one line */

static void blanks(text *t) { while (t->p < t->end && (*t->p == ' ' || *t->p == '\t')) t->p++; }

/* The next word is w, and it ends there. */
static int word(text *t, const char *w)
{
    size_t n = strlen(w);
    const char *e;
    blanks(t);
    if ((size_t)(t->end - t->p) < n || memcmp(t->p, w, n)) return 0;
    e = t->p + n;
    if (e < t->end && *e != ' ' && *e != '\t' && *e != ':') return 0;
    t->p = e;
    return 1;
}

static int colon(text *t) { blanks(t); return t->p < t->end && *t->p++ == ':'; }

static int digits(text *t, int max, double *v)
{
    int n = 0;
    for (; t->p < t->end && *t->p >= '0' && *t->p <= '9'; t->p++, n++) *v = *v * 10 + (*t->p - '0');
    return n > 0 && n <= max ? n : 0;
}

/* Plain numbers only, with a point whatever the language is: no exponent, no "nan". */
static int number(text *t, double lo, double hi, float *out)
{
    double v = 0, part = 0;
    int neg = 0, n;
    blanks(t);
    if (t->p < t->end && (*t->p == '-' || *t->p == '+')) neg = *t->p++ == '-';
    if (!digits(t, 6, &v)) return 0;
    if (t->p < t->end && *t->p == '.') {
        t->p++;
        if (!(n = digits(t, 9, &part))) return 0;
        while (n--) part /= 10;
        v += part;
    }
    if (t->p < t->end && *t->p != ' ' && *t->p != '\t') return 0;
    if (neg) v = -v;
    *out = (float)v;
    return v >= lo && v <= hi;
}

static int filter(text *t, eng_peq *q)
{
    static const char *const kind[3] = { "LSC", "PK", "HSC" };
    eng_peq_band b;
    double no = 0;
    int on;
    memset(&b, 0, sizeof b);
    blanks(t);
    if (t->p < t->end && *t->p != ':' && !digits(t, 3, &no)) return 0;
    if (!colon(t)) return 0;
    on = word(t, "ON");
    if (!on && !word(t, "OFF")) return 0;
    while (!word(t, kind[b.type])) if (++b.type == 3) return 0;
    if (!word(t, "Fc") || !number(t, 20, 20000, &b.f) || !word(t, "Hz")) return 0;
    if (!word(t, "Gain") || !number(t, -20, 20, &b.db) || !word(t, "dB")) return 0;
    if (!word(t, "Q") || !number(t, 0.1, 10, &b.q)) return 0;
    if (!on) return 1;
    if (q->n == ENG_PEQ_BANDS) return 0;
    q->b[q->n++] = b;
    return 1;
}

int eng_peq_parse(const char *s, size_t n, eng_peq *out)
{
    eng_peq q;
    const char *end = s + n;
    int pre = 0, filters = 0;
    memset(&q, 0, sizeof q);
    if (n >= 3 && !memcmp(s, "\xef\xbb\xbf", 3)) s += 3;
    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        text t;
        t.p = s;
        t.end = nl ? nl : end;
        s = nl ? nl + 1 : end;
        if (t.end > t.p && t.end[-1] == '\r') t.end--;
        blanks(&t);
        if (t.p == t.end || *t.p == '#') continue;
        if (word(&t, "Preamp")) {
            if (pre++ || !colon(&t) || !number(&t, -40, 20, &q.pre_db) || !word(&t, "dB")) return CORE_ERR_CORRUPT;
        } else if (word(&t, "Filter")) {
            filters++;
            if (!filter(&t, &q)) return CORE_ERR_CORRUPT;
        } else {
            return CORE_ERR_CORRUPT;
        }
        blanks(&t);
        if (t.p != t.end) return CORE_ERR_CORRUPT;
    }
    if (!pre && !filters) return CORE_ERR_CORRUPT;
    *out = q;
    return CORE_OK;
}

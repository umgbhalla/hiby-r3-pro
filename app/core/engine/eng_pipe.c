/* eng_pipe.c - from what a decoder gives to what the output takes: always 8 bytes a frame.
 *   PCM:  mix to stereo, speed, sample rate
 *   DSD:  to PCM, or packed as DoP or native words
 * It counts exactly which output frame belongs to which input frame. That is what lets the
 * engine run two tracks through one filter without a seam. */
#include "eng_int.h"
#include "dsd.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BOOST_BLOCK 256          /* 2.9 ms at 88.2 kHz */
#define BOOST_TOP   2027355000.0f  /* -0.5 dBFS */

struct eng_pipe {
    eng_pipe_key k;
    eng_rs  *rs;
    eng_st  *st;
    dsd2pcm *d2p;
    uint32_t d2p_rate;
    int      step;              /* DSD bytes per channel for one converted or packed frame */
    int      drop;              /* filter delay still to throw away */
    int      carry;             /* DSD bytes per channel kept for the next call */
    unsigned phase;
    int      in_max;
    float    boost;             /* DSD gain as it is now. Only ever goes down, see louder() */
    int32_t  hold[2 * BOOST_BLOCK];   /* the last block, until the one after it is known */
    int32_t  next[2 * BOOST_BLOCK];
    int      hold_n, next_n;
    int64_t  in_total, out_total;
    uint8_t  dbuf[2 * (ENG_PIPE_IN + 64)];
    int32_t  a[2 * ENG_PIPE_IN];
    int32_t  b[2 * 8192];
};

/* Until device check D1: four bytes of one channel, oldest first. out_dsd_ok() refuses native
 * mode until then, so this is never heard with a wrong guess. */
static const dsd_native_layout native_layout = { 4, 0, 0 };

static float boost_start(const eng_pipe_key *k) { return powf(10.0f, (float)k->dsd_gain / 20.0f); }

eng_pipe *eng_pipe_new(const eng_pipe_key *k)
{
    eng_pipe *p;
    uint32_t mid;
    if (!k->in_rate || !k->out_rate || k->channels < 1 || k->channels > 8) return NULL;
    p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->k = *k;
    p->in_max = ENG_PIPE_IN;
    mid = k->in_rate;
    if (k->sample == SAMPLE_DSD8) {
        uint32_t o = k->out_rate;
        if (k->mode == OUT_DOP) { p->step = 2; return p; }
        if (k->mode == OUT_DSD_NATIVE) { p->step = 4; return p; }
        p->d2p_rate = o == 88200 || o == 176400 || o == 44100 ? o : 44100;
        p->step = (int)(k->in_rate / 8 / p->d2p_rate);
        if (p->step < 1 || p->step > 64 || k->in_rate % (p->d2p_rate * 8)) goto fail;
        p->d2p = dsd2pcm_new(k->in_rate, p->d2p_rate);
        if (!p->d2p) goto fail;
        p->drop = dsd2pcm_delay(p->d2p);
        p->boost = boost_start(k);
        mid = p->d2p_rate;
    } else if (k->speed != 100) {
        p->st = eng_st_new(k->in_rate, k->speed);
        if (!p->st) goto fail;
        p->in_max = ENG_ST_IN;
    }
    if (mid != k->out_rate) {
        int64_t lim;
        p->rs = eng_rs_new(mid, k->out_rate);
        if (!p->rs) goto fail;
        lim = (int64_t)(ENG_PIPE_OUT / (p->st ? 4 : 2)) * mid / k->out_rate;
        if (k->sample == SAMPLE_S32 && p->in_max > lim) p->in_max = lim > 1 ? (int)lim : 1;
    }
    return p;
fail:
    eng_pipe_free(p);
    return NULL;
}

void eng_pipe_free(eng_pipe *p)
{
    if (!p) return;
    eng_rs_free(p->rs);
    eng_st_free(p->st);
    if (p->d2p) dsd2pcm_free(p->d2p);
    free(p);
}

const eng_pipe_key *eng_pipe_get_key(const eng_pipe *p) { return &p->k; }
int eng_pipe_in_max(const eng_pipe *p) { return p->in_max; }
int eng_pipe_direct(const eng_pipe *p)
{
    return p->k.sample == SAMPLE_S32 && p->k.channels == 2 && !p->rs && !p->st;
}

void eng_pipe_reset(eng_pipe *p)
{
    if (p->rs) eng_rs_reset(p->rs);
    if (p->st) eng_st_reset(p->st);
    if (p->d2p) { dsd2pcm_reset(p->d2p); p->drop = dsd2pcm_delay(p->d2p); }
    p->boost = boost_start(&p->k);
    p->hold_n = p->next_n = 0;
    p->carry = 0;
    p->in_total = p->out_total = 0;
}

static int64_t expected(const eng_pipe *p)
{
    int64_t n = p->in_total;
    if (p->k.sample == SAMPLE_DSD8) n = (n + p->step - 1) / p->step;
    else if (p->st) n = (n * 100 + p->k.speed - 1) / p->k.speed;
    return p->rs ? eng_rs_expected(p->rs, n) : n;
}

int eng_pipe_pending(const eng_pipe *p)
{
    int64_t d = expected(p) - p->out_total;
    return d < 0 ? 0 : d > 1000000 ? 1000000 : (int)d;
}

/* More than two channels: front left and right, plus centre and the surround channels of that
 * side at -3 dB, all scaled so that full scale everywhere still fits. The bass channel is left out. */
int eng_to_stereo(const int32_t *in, int ch, int n, int32_t *out)
{
    static const int8_t pos[9][8] = {  /* 0 left, 1 right, 2 both, 3 none. WAV and FLAC order */
        {0}, {2}, {0,1}, {0,1,2}, {0,1,0,1}, {0,1,2,0,1}, {0,1,2,3,0,1}, {0,1,2,3,2,0,1}, {0,1,2,3,0,1,0,1}
    };
    int32_t c[2][8];
    int i, j;
    int64_t sum[2] = { 0, 0 }, top;
    if (ch < 1 || ch > 8) return CORE_ERR_ARG;
    if (ch == 1) { for (i = n - 1; i >= 0; i--) out[2 * i] = out[2 * i + 1] = in[i]; return n; }
    if (ch == 2) { if (out != in) memcpy(out, in, (size_t)n * 8); return n; }
    for (j = 0; j < ch; j++) {
        int32_t g = j < 2 ? 32768 : 23170;
        c[0][j] = pos[ch][j] == 0 || pos[ch][j] == 2 ? g : 0;
        c[1][j] = pos[ch][j] == 1 || pos[ch][j] == 2 ? g : 0;
        sum[0] += c[0][j]; sum[1] += c[1][j];
    }
    top = sum[0] > sum[1] ? sum[0] : sum[1];
    for (i = 0; i < 2; i++) for (j = 0; j < ch; j++) c[i][j] = (int32_t)((int64_t)c[i][j] * 32767 / top);
    for (i = 0; i < n; i++, in += ch) {
        int64_t l = 0, r = 0;
        for (j = 0; j < ch; j++) { l += (int64_t)c[0][j] * in[j]; r += (int64_t)c[1][j] * in[j]; }
        out[2 * i] = (int32_t)(l >> 15);
        out[2 * i + 1] = (int32_t)(r >> 15);
    }
    return n;
}

static int32_t sat(float v) { return v >= 2147483520.0f ? INT32_MAX : v <= -2147483648.0f ? INT32_MIN : (int32_t)v; }

/* DSD gain. A DSD disc may come within 3 dB of full scale, so the gain asked for may not fit. Where it does not, it comes
 * down just before the peak and stays there: one small step, no pumping. Without any room it is 1. Everything comes out
 * one block late. Returns the frames that are ready, at most n + BOOST_BLOCK. */
static int louder(eng_pipe *p, const int32_t *in, int n, int32_t *out)
{
    int at = 0, made = 0, i;
    while (at < n) {
        float top = 1.0f, g, step;
        int c = BOOST_BLOCK - p->next_n;
        if (c > n - at) c = n - at;
        memcpy(p->next + 2 * p->next_n, in + 2 * at, (size_t)c * 8);
        p->next_n += c;
        at += c;
        if (p->next_n < BOOST_BLOCK) break;
        for (i = 0; i < 2 * BOOST_BLOCK; i++) {
            float v = fabsf((float)p->next[i]);
            if (v > top) top = v;
        }
        g = BOOST_TOP / top;
        g = g > p->boost ? p->boost : g < 1.0f ? 1.0f : g;
        step = (g - p->boost) / (float)BOOST_BLOCK;
        for (i = 0; i < p->hold_n; i++) {
            float now = p->boost + step * (float)(i + 1);
            out[2 * (made + i)] = sat((float)p->hold[2 * i] * now);
            out[2 * (made + i) + 1] = sat((float)p->hold[2 * i + 1] * now);
        }
        made += p->hold_n;
        p->boost = g;
        memcpy(p->hold, p->next, sizeof p->hold);
        p->hold_n = BOOST_BLOCK;
        p->next_n = 0;
    }
    return made;
}

static int resample(eng_pipe *p, const int32_t *in, int n, int32_t *out, int max)
{
    int at = 0, made = 0;
    if (!p->rs) {
        if (n > max) return CORE_ERR_ARG;
        if (n && in != out) memcpy(out, in, (size_t)n * 8);
        return n;
    }
    while (at < n) {
        int c = n - at > ENG_RS_IN ? ENG_RS_IN : n - at;
        int m = eng_rs_run(p->rs, in + 2 * at, c, out + 2 * made, max - made);
        if (m < 0) return m;
        made += m;
        at += c;
    }
    return made;
}

/* in NULL: silence */
static int run(eng_pipe *p, const void *in, int n, void *out, int max)
{
    int i, m, ch = p->k.channels;
    if (n < 0 || n > p->in_max) return CORE_ERR_ARG;
    if (p->k.sample == SAMPLE_DSD8) {
        const uint8_t *s = in;
        uint8_t *d = p->dbuf + 2 * p->carry;
        int total = p->carry + n, use = total - total % p->step;
        for (i = 0; i < n; i++) {
            d[2 * i]     = s ? s[i * ch] : DSD_IDLE;
            d[2 * i + 1] = s ? s[i * ch + (ch > 1)] : DSD_IDLE;
        }
        if (p->k.mode == OUT_DOP) {
            m = use / 2 > max ? CORE_ERR_ARG : dsd_pack_dop(p->dbuf, use, out, &p->phase);
        } else if (p->k.mode == OUT_DSD_NATIVE) {
            m = use / 4 > max ? CORE_ERR_ARG : dsd_pack_native(&native_layout, p->dbuf, use, out);
            if (m > 0) m /= 8;
        } else {
            m = dsd2pcm_run(p->d2p, p->dbuf, use, p->a, ENG_PIPE_IN);
            if (m > 0) {
                int cut = m < p->drop ? m : p->drop;
                p->drop -= cut;
                m -= cut;
                if (p->k.dsd_gain) m = resample(p, p->b, louder(p, p->a + 2 * cut, m, p->b), out, max);
                else m = resample(p, p->a + 2 * cut, m, out, max);
            }
        }
        p->carry = total - use;
        memmove(p->dbuf, p->dbuf + 2 * use, (size_t)p->carry * 2);
        return m;
    }
    if (in) eng_to_stereo(in, ch, n, p->a);
    else memset(p->a, 0, (size_t)n * 8);
    if (!p->st) return resample(p, p->a, n, out, max);
    m = eng_st_run(p->st, p->a, n, p->b, (int)(sizeof p->b / 8));
    return m <= 0 ? m : resample(p, p->b, m, out, max);
}

int eng_pipe_feed(eng_pipe *p, const void *in, int n, void *out, int max)
{
    int m = run(p, in, n, out, max);
    if (m < 0) return m;
    p->in_total += n;
    p->out_total += m;
    return m;
}

int eng_pipe_flush(eng_pipe *p, void *out, int max)
{
    int tries, left = eng_pipe_pending(p);
    if (!left) return 0;
    for (tries = 0; tries < 64; tries++) {
        int n = p->in_max > 1024 ? 1024 : p->in_max, m;
        if (p->k.sample == SAMPLE_DSD8 && p->k.mode != OUT_PCM) n = p->step - p->carry;  /* fill up the last word */
        m = run(p, NULL, n, out, max);
        if (m < 0) return m;
        if (m > 0) {
            if (m > left) m = left;
            p->out_total += m;
            return m;
        }
    }
    return 0;
}

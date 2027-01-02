/* mock_kernel.c - see mock_kernel.h. */
#define _GNU_SOURCE
#include "mock_kernel.h"
#include "../out_kabi.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTL_FD  100             /* + card */
#define PCM_FD  200             /* + index in S[] */
#define NEVER   INT64_MAX
#ifndef EBADFD
#define EBADFD  77
#endif

typedef struct {
    int card, dev, open;
    uint64_t formats;
    uint32_t rate_lo, rate_hi, pmin, pmax, bmax;   /* rates; period bytes; buffer bytes */
    uint32_t nmin;
    /* set up */
    int state, fmt, fb;
    uint32_t rate, period, buffer, start_thr, stop_thr, silence, boundary;
    int tstamp_mono;
    uint8_t *ring;
    int64_t appl, hw, played;     /* frames */
    int64_t t0, t_hw;
} stream;

static stream S[5];
static mock_cfg C;
static pthread_mutex_t M = PTHREAD_MUTEX_INITIALIZER;
static int64_t T;                 /* virtual time, us */
static int calls, fds, misclock, last_stream;
static int ctl_open[8];

/* DAC and card */
static int port, powered, muted, vol_l, vol_r, filter_v, cache_l, cache_r, defer;
static int64_t job_at;
static int job_mute;
static int stall_us, stall_n;
static int64_t ctl_fail_at = NEVER;

static int allow_l, allow_r;
static mock_ear ear;
static mock_ev ev[65536];
static int nev, sound_seen;
static int32_t *cap;
static int64_t ncap, maxcap;
static const out_kern *saved;
static const out_kern mock;

static int64_t clock_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void note(mock_ev_type t, int v)
{
    if (nev < (int)(sizeof ev / sizeof *ev)) { ev[nev].type = t; ev[nev].v = v; ev[nev].us = T; nev++; }
}

static int fb_of(int fmt) { return fmt == K_S16_LE || fmt == K_DSD_VENDOR ? 4 : fmt == K_S24_3LE ? 6 : 8; }

static int32_t sample(const stream *s, int64_t frame, int ch)
{
    const uint8_t *p = s->ring + (frame % s->buffer) * s->fb + ch * (s->fb / 2);
    switch (s->fb / 2) {
    case 2:  return (int32_t)((uint32_t)(p[0] | p[1] << 8) << 16);
    case 3:  return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24);
    default: return s->fmt == K_S24_LE ? (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24)
                                       : (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
    }
}

static int is_idle(const stream *s, int32_t v)
{
    if (v == 0) return 1;
    if (s->fmt == K_DSD_VENDOR) return ((uint32_t)v >> 16) == 0x6969u;
    return ((uint32_t)v & 0x00ffff00u) == 0x696900u &&
           (((uint32_t)v >> 24) == 0x05u || ((uint32_t)v >> 24) == 0xfau);
}

static int silence_byte(const stream *s) { return s->fmt == K_DSD_VENDOR ? 0x69 : 0; }

static void queue_job(int mute)
{
    job_mute = mute;
    if (job_at == NEVER) job_at = T + (C.job_delay_us ? C.job_delay_us : 500);
}

static void run_job(void)
{
    job_at = NEVER;
    note(job_mute ? EV_JOB_MUTE : EV_JOB_UNMUTE, 0);
    if (job_mute) {
        vol_l = vol_r = 0xfe;
        muted = 1;
        defer = C.job == MOCK_JOB_CACHED;
    } else {
        muted = 0;
        defer = 0;
        if (C.job == MOCK_JOB_LOUDEST) vol_l = vol_r = 0;
        else { vol_l = cache_l; vol_r = cache_r; }
    }
}

static void stop(stream *s, int st)
{
    if (s->state == K_ST_RUNNING) {
        note(EV_STOP, s->card);
        if (s->card == 0) queue_job(1);
        memset(s->ring, silence_byte(s), (size_t)s->buffer * (size_t)s->fb);
    }
    s->state = st;
}

/* The ear: frames [s->played, to) leave the DAC with the registers as they are now. */
static void hear(stream *s, int64_t to)
{
    int on = s->card == 0 ? powered && !muted : 1;
    int reg = s->card == 0;
    for (; s->played < to; s->played++) {
        int32_t l = sample(s, s->played, 0), r = sample(s, s->played, 1);
        int il = is_idle(s, l), ir = is_idle(s, r);
        if (s->played >= s->appl && (!il || !ir)) ear.stale++;
        if (ncap < maxcap) { cap[ncap * 2] = l; cap[ncap * 2 + 1] = r; ncap++; }
        if (!on || (il && ir)) continue;
        ear.frames++;
        if (reg) {
            if (!il) { if (vol_l < ear.min_att) ear.min_att = vol_l; if (vol_l < allow_l) ear.broke++; }
            if (!ir) { if (vol_r < ear.min_att) ear.min_att = vol_r; if (vol_r < allow_r) ear.broke++; }
        }
        {
            int a = l < 0 ? (int)(-((int64_t)l) >> 16) : l >> 16, b = r < 0 ? (int)(-((int64_t)r) >> 16) : r >> 16;
            if (a > ear.peak) ear.peak = a;
            if (b > ear.peak) ear.peak = b;
        }
    }
}

static void pass(int64_t to)        /* registers do not change in here */
{
    int i;
    if (powered && !muted && (vol_l < allow_l || vol_r < allow_r)) ear.exposed_us += to - T;
    for (i = 0; i < 5; i++) {
        stream *s = &S[i];
        if (s->open && s->state == K_ST_RUNNING) hear(s, (to - s->t0) * s->rate / 1000000);
    }
    T = to;
}

static int64_t next_irq(const stream *s)
{
    return s->t0 + ((s->hw + s->period) * 1000000 + s->rate - 1) / s->rate;
}

static void advance(int64_t to)
{
    while (T < to) {
        int64_t t = to;
        int i;
        if (job_at < t) t = job_at;
        for (i = 0; i < 5; i++)
            if (S[i].open && S[i].state == K_ST_RUNNING && next_irq(&S[i]) < t) t = next_irq(&S[i]);
        if (t < T) t = T;
        pass(t);
        if (job_at <= T) run_job();
        for (i = 0; i < 5; i++) {
            stream *s = &S[i];
            if (!s->open || s->state != K_ST_RUNNING || next_irq(s) > T) continue;
            if (s->silence) {        /* the kernel blanks what was played */
                size_t off = (size_t)(s->hw % s->buffer) * (size_t)s->fb;
                memset(s->ring + off, silence_byte(s), (size_t)s->period * (size_t)s->fb);
            }
            s->hw += s->period;
            s->t_hw = T;
            if (s->buffer - (s->appl - s->hw) >= (int64_t)s->stop_thr) {
                stop(s, K_ST_XRUN);
            }
        }
        if (t == to) break;
    }
}

static void sync_clock(void) { if (C.realtime) advance(clock_us()); }

static int fail_now(void)
{
    calls++;
    if (C.fail_at > 0 && (calls == C.fail_at || (C.fail_sticky && calls > C.fail_at)))
        return C.fail_err ? C.fail_err : EIO;
    return 0;
}

/* ---- control ---- */
static const struct { const char *name; int numid, max, es, cs; } ctl[] = {
    { "Left Playback Volume", 1, 255, 1, 1 }, { "Right Playback Volume", 2, 255, 1, 1 },
    { "Digital Filter", 3, 7, 1, 0 },         { "Digital Filter", 3, 3, 0, 1 },
    { "Hardware Mute", 4, 1, 1, 0 },          { "isDSD", 5, 1, 1, 0 },
    { "DOP_EN", 6, 1, 1, 0 },                 { "Output Port Switch", 7, 6, 1, 1 },
};

static int ctl_find(const k_ctl_id *id)
{
    size_t i;
    for (i = 0; i < sizeof ctl / sizeof *ctl; i++) {
        if (!(C.dac == MOCK_CS43131 ? ctl[i].cs : ctl[i].es)) continue;
        if (id->numid ? (int)id->numid == ctl[i].numid
                      : id->iface == K_IFACE_MIXER && strcmp(id->name, ctl[i].name) == 0) return (int)i;
    }
    return -1;
}

static void set_port(int p)
{
    while (job_at != NEVER) advance(job_at > T ? job_at : T + 1);
    note(EV_PORT, p);
    if (p != port) {
        powered = 0;
        advance(T + 30000);
        port = p;
        if (p >= 1 && p <= 3) {
            advance(T + 60000);
            powered = 1;
            if (C.dac == MOCK_ES9219) { vol_l = vol_r = 0; muted = 0; }
            else { vol_l = vol_r = 0xff; muted = 1; }
        }
    }
}

static int ctl_ioctl(int card, uint32_t req, void *arg)
{
    if (req == K_CTL_CARD_INFO) {
        k_card_info *in = arg;
        memset(in, 0, sizeof *in);
        in->card = card;
        strcpy(in->driver, card == 2 ? "USB-Audio" : card == 0 ? "r3pro" : "sa_spdif");
        return 0;
    }
    if (card != 0) return -ENOENT;
    if (req == K_CTL_ELEM_INFO) {
        k_ctl_info *in = arg;
        int i = ctl_find(&in->id);
        if (i < 0) return -ENOENT;
        in->id.numid = (uint32_t)ctl[i].numid;
        in->type = ctl[i].max == 1 ? K_ELEM_BOOLEAN : K_ELEM_INTEGER;
        in->count = 1;
        in->min = 0;
        in->max = ctl[i].max;
        return 0;
    }
    if (req == K_CTL_ELEM_WRITE) {
        k_ctl_value *v = arg;
        int i = ctl_find(&v->id), x = v->value[0];
        if (i < 0) return -ENOENT;
        if (T >= ctl_fail_at) return -EIO;
        if (stall_us && (stall_n++ & 3) == 0) advance(T + stall_us);
        switch (ctl[i].numid) {
        case 1: note(EV_ATT_L, x); cache_l = x; if (powered && !defer) vol_l = x & 255; break;
        case 2: note(EV_ATT_R, x); cache_r = x; if (powered && !defer) vol_r = x & 255; break;
        case 3: note(EV_FILTER, x); if (x < 0 || x > 7) return -EINVAL; filter_v = x; break;
        case 7: set_port(x); break;
        default: break;
        }
        advance(T + 200);           /* I2C takes time */
        return 0;
    }
    return -ENOTTY;
}

/* ---- pcm ---- */
static int iv_cut(k_interval *i, uint32_t lo, uint32_t hi)
{
    if (i->min < lo) i->min = lo;
    if (i->max > hi) i->max = hi;
    return i->min > i->max ? -EINVAL : 0;
}

static int lowest(const uint32_t *m) { int i; for (i = 0; i < 64; i++) if (m[i >> 5] >> (i & 31) & 1) return i; return -1; }

static const uint32_t alsa_rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000,
                                       176400, 192000, 352800, 384000 };

static int refine(const stream *s, k_hw_params *h)
{
    uint32_t fb, k;
    int f, ok = 0;
    h->mask[K_FORMAT][0] &= (uint32_t)s->formats;
    h->mask[K_FORMAT][1] &= (uint32_t)(s->formats >> 32);
    f = lowest(h->mask[K_FORMAT]);
    if (f < 0 || !(h->mask[K_ACCESS][0] >> K_ACCESS_RW_INTERLEAVED & 1) || !(h->mask[K_SUBFORMAT][0] & 1)) return -EINVAL;
    if (iv_cut(&h->iv[K_CHANNELS], 1, 2) < 0 || iv_cut(&h->iv[K_RATE], s->rate_lo, s->rate_hi) < 0) return -EINVAL;
    for (k = 0; k < sizeof alsa_rates / sizeof *alsa_rates; k++)
        ok |= alsa_rates[k] >= h->iv[K_RATE].min && alsa_rates[k] <= h->iv[K_RATE].max;
    if (!ok) return -EINVAL;
    fb = (uint32_t)fb_of(f);
    if (iv_cut(&h->iv[K_PERIOD_BYTES], s->pmin, s->pmax) < 0 ||
        iv_cut(&h->iv[K_PERIOD_SIZE], (s->pmin + fb - 1) / fb, s->pmax / fb) < 0 ||
        iv_cut(&h->iv[K_PERIODS], s->nmin, 512) < 0 ||
        iv_cut(&h->iv[K_PERIODS], 0, s->bmax / fb / h->iv[K_PERIOD_SIZE].min) < 0 ||
        iv_cut(&h->iv[K_BUFFER_SIZE], h->iv[K_PERIOD_SIZE].min * h->iv[K_PERIODS].min, s->bmax / fb) < 0)
        return -EINVAL;
    return 0;
}

static int hw_params(stream *s, k_hw_params *h)
{
    int r;
    if (s->state == K_ST_RUNNING) return -EBADFD;
    r = refine(s, h);
    if (r < 0) return r;
    s->fmt = lowest(h->mask[K_FORMAT]);
    s->fb = fb_of(s->fmt);
    s->rate = h->iv[K_RATE].min;
    s->period = h->iv[K_PERIOD_SIZE].min;
    s->buffer = s->period * h->iv[K_PERIODS].min;
    if (h->iv[K_CHANNELS].min != 2) abort();
    h->iv[K_RATE].max = s->rate;
    h->iv[K_CHANNELS].max = 2;
    h->iv[K_PERIOD_SIZE].max = s->period;
    h->iv[K_PERIODS].max = h->iv[K_PERIODS].min;
    h->iv[K_BUFFER_SIZE].min = h->iv[K_BUFFER_SIZE].max = s->buffer;
    free(s->ring);
    s->ring = malloc((size_t)s->buffer * (size_t)s->fb);
    if (!s->ring) abort();
    memset(s->ring, 0x55, (size_t)s->buffer * (size_t)s->fb);   /* what DMA memory holds before use */
    s->state = K_ST_SETUP;
    s->silence = 0;
    s->start_thr = 1;
    s->stop_thr = s->buffer;
    s->boundary = s->buffer;
    while ((int64_t)s->boundary * 2 <= (int64_t)INT32_MAX - s->buffer) s->boundary *= 2;
    note(EV_HWPARAMS, (int)s->rate);
    advance(T + 11000);             /* the machine driver waits for the FPGA */
    return 0;
}

static int sw_params(stream *s, k_sw_params *p)
{
    if (s->state < K_ST_SETUP) return -EBADFD;
    if (p->avail_min == 0 || p->tstamp_mode > 1) return -EINVAL;
    if (p->silence_size >= s->boundary) { if (p->silence_threshold) return -EINVAL; }
    else if (p->silence_size > p->silence_threshold || p->silence_threshold > s->buffer) return -EINVAL;
    s->start_thr = p->start_threshold;
    s->stop_thr = p->stop_threshold;
    s->silence = p->silence_size >= s->boundary;
    p->boundary = s->boundary;
    return 0;
}

static int start(stream *s)
{
    int i, ok = 0;
    uint32_t clk = s->fmt == K_DSD_VENDOR ? s->rate * 32 : s->rate;
    static const uint32_t fpga[] = { 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000,
                                     2822400, 5644800, 11289600 };
    if (s->buffer / s->period > 127) return -EINVAL;           /* DMA descriptors */
    for (i = 0; i < 12; i++) ok |= fpga[i] == clk;
    if (!ok && s->card != 2) misclock = 1;
    s->state = K_ST_RUNNING;
    s->t0 = s->t_hw = T;
    note(EV_START, s->card);
    if (s->card == 0) queue_job(0);
    return 0;
}

static int prepare(stream *s)
{
    if (s->state == K_ST_OPEN || s->state == K_ST_RUNNING) return s->state == K_ST_RUNNING ? -EBUSY : -EBADFD;
    s->state = K_ST_PREPARED;
    s->appl = s->hw = s->played = 0;
    if (s->silence) memset(s->ring, silence_byte(s), (size_t)s->buffer * (size_t)s->fb);
    return 0;
}

static int pcm_ioctl(stream *s, uint32_t req, void *arg)
{
    switch (req) {
    case K_PCM_HW_REFINE: return refine(s, arg);
    case K_PCM_HW_PARAMS: return hw_params(s, arg);
    case K_PCM_SW_PARAMS: return sw_params(s, arg);
    case K_PCM_TTSTAMP:   s->tstamp_mono = *(uint32_t *)arg == 1; return 0;
    case K_PCM_PREPARE:   return prepare(s);
    case K_PCM_DROP:
        if (s->state == K_ST_OPEN) return -EBADFD;
        stop(s, K_ST_SETUP);
        return 0;
    case K_PCM_STATUS: {
        k_status *x = arg;
        int64_t off = s->tstamp_mono ? 0 : 1700000000000000;    /* wall clock */
        memset(x, 0, sizeof *x);
        x->state = s->state;
        x->trigger.sec = (int32_t)((s->t0 + off) / 1000000);
        x->trigger.nsec = (int32_t)((s->t0 + off) % 1000000 * 1000);
        x->tstamp.sec = (int32_t)((s->t_hw + off) / 1000000);
        x->tstamp.nsec = (int32_t)((s->t_hw + off) % 1000000 * 1000);
        x->appl_ptr = (uint32_t)(s->appl % s->boundary);
        x->hw_ptr = (uint32_t)(s->hw % s->boundary);
        x->delay = (int32_t)(s->appl - s->hw);
        x->avail = (uint32_t)(s->buffer - (s->appl - s->hw));
        return 0;
    }
    default: return -ENOTTY;
    }
}

/* ---- out_kern ---- */
static int m_open(const char *path)
{
    int c, d, i, r = -ENOENT;
    pthread_mutex_lock(&M);
    sync_clock();
    if ((i = fail_now()) != 0) { pthread_mutex_unlock(&M); return -i; }
    if (sscanf(path, "/dev/snd/controlC%d", &c) == 1) {
        if (c >= 0 && c < 3 && (c != 2 || C.usb)) { ctl_open[c]++; fds++; r = CTL_FD + c; }
    } else if (sscanf(path, "/dev/snd/pcmC%dD%dp", &c, &d) == 2) {
        for (i = 0; i < 5; i++) {
            if (S[i].card != c || S[i].dev != d || (c == 2 && !C.usb)) continue;
            /* the AIC serves card 0 or card 1, not both */
            if (S[i].open || (i == 0 && S[2].open) || (i == 2 && S[0].open)) { r = -EBUSY; break; }
            S[i].open = 1;
            S[i].state = K_ST_OPEN;
            S[i].tstamp_mono = 0;
            last_stream = i;
            fds++;
            note(EV_OPEN, c * 10 + d);
            r = PCM_FD + i;
        }
    }
    pthread_mutex_unlock(&M);
    return r;
}

static int m_close(int fd)
{
    pthread_mutex_lock(&M);
    sync_clock();
    if (fd >= PCM_FD && fd < PCM_FD + 5 && S[fd - PCM_FD].open) {
        stream *s = &S[fd - PCM_FD];
        if (s->state > K_ST_OPEN) stop(s, K_ST_SETUP);
        s->open = 0;
        note(EV_CLOSE, s->card * 10 + s->dev);
        fds--;
    } else if (fd >= CTL_FD && fd < CTL_FD + 8 && ctl_open[fd - CTL_FD] > 0) {
        ctl_open[fd - CTL_FD]--;
        fds--;
    } else {
        fprintf(stderr, "mock: close of %d, which is not open\n", fd);
        abort();
    }
    pthread_mutex_unlock(&M);
    return 0;
}

static int m_ioctl(int fd, uint32_t req, void *arg)
{
    int r, e;
    pthread_mutex_lock(&M);
    sync_clock();
    e = fail_now();
    if (e) r = -e;
    else if (fd >= PCM_FD && fd < PCM_FD + 5 && S[fd - PCM_FD].open) r = pcm_ioctl(&S[fd - PCM_FD], req, arg);
    else if (fd >= CTL_FD && fd < CTL_FD + 8 && ctl_open[fd - CTL_FD] > 0) r = ctl_ioctl(fd - CTL_FD, req, arg);
    else r = -EBADF;
    if (!C.realtime) advance(T + 20);
    pthread_mutex_unlock(&M);
    return r;
}

static int m_writei(int fd, const void *buf, uint32_t frames)
{
    stream *s;
    int64_t room;
    uint32_t i;
    int r, e;
    pthread_mutex_lock(&M);
    sync_clock();
    e = fail_now();
    if (e) { pthread_mutex_unlock(&M); return -e; }
    if (fd < PCM_FD || fd >= PCM_FD + 5 || !S[fd - PCM_FD].open) { pthread_mutex_unlock(&M); return -EBADF; }
    s = &S[fd - PCM_FD];
    if (s->state == K_ST_XRUN) { pthread_mutex_unlock(&M); return -EPIPE; }
    if (s->state != K_ST_PREPARED && s->state != K_ST_RUNNING) { pthread_mutex_unlock(&M); return -EBADFD; }
    room = s->buffer - (s->appl - s->hw);
    if (room <= 0) { pthread_mutex_unlock(&M); return -EAGAIN; }
    if (frames > room) frames = (uint32_t)room;
    for (i = 0; i < frames; i++) {
        memcpy(s->ring + ((s->appl + i) % s->buffer) * s->fb, (const uint8_t *)buf + (size_t)i * (size_t)s->fb, (size_t)s->fb);
        if (!sound_seen && (!is_idle(s, sample(s, s->appl + i, 0)) || !is_idle(s, sample(s, s->appl + i, 1)))) {
            sound_seen = 1;
            note(EV_SOUND, 0);
        }
    }
    s->appl += frames;
    r = (int)frames;
    if (s->state == K_ST_PREPARED && s->appl >= (int64_t)s->start_thr) {
        int q = start(s);
        if (q < 0) r = q;
    }
    if (!C.realtime) advance(T + 20);
    pthread_mutex_unlock(&M);
    return r;
}

static int ready(const stream *s)
{
    if (s->state != K_ST_PREPARED && s->state != K_ST_RUNNING) return 1;
    return s->buffer - (s->appl - s->hw) >= (int64_t)s->period;
}

static int m_wait(int fd, int ms)
{
    int r = 0, e;
    int64_t end;
    stream *s;
    pthread_mutex_lock(&M);
    sync_clock();
    e = fail_now();
    if (e || fd < PCM_FD || fd >= PCM_FD + 5 || !S[fd - PCM_FD].open) {
        pthread_mutex_unlock(&M);
        return e ? -e : -EBADF;
    }
    s = &S[fd - PCM_FD];
    end = T + (int64_t)ms * 1000;
    for (;;) {
        if (ready(s)) { r = 1; break; }
        if (T >= end) break;
        if (C.realtime) {
            struct timespec t = { 0, 1000000 };
            pthread_mutex_unlock(&M);
            nanosleep(&t, NULL);
            pthread_mutex_lock(&M);
            sync_clock();
        } else {
            int64_t t = s->state == K_ST_RUNNING ? next_irq(s) : end;
            advance(t < end ? (t > T ? t : T + 1) : end);
        }
    }
    pthread_mutex_unlock(&M);
    return r;
}

static int64_t m_now(void)
{
    int64_t t;
    if (C.realtime) return clock_us();
    pthread_mutex_lock(&M);
    advance(T + 1);
    t = T;
    pthread_mutex_unlock(&M);
    return t;
}

static void m_sleep(int us)
{
    if (C.realtime) {
        struct timespec t;
        t.tv_sec = us / 1000000;
        t.tv_nsec = (long)(us % 1000000) * 1000;
        nanosleep(&t, NULL);
        return;
    }
    pthread_mutex_lock(&M);
    advance(T + us);
    pthread_mutex_unlock(&M);
}

static const out_kern mock = { m_open, m_close, m_ioctl, m_writei, m_wait, m_now, m_sleep };

void mock_reset(const mock_cfg *c)
{
    int i;
    for (i = 0; i < 5; i++) free(S[i].ring);
    memset(S, 0, sizeof S);
    memset(ctl_open, 0, sizeof ctl_open);
    C = *c;
    T = C.realtime ? clock_us() : 5000000;
    calls = fds = misclock = last_stream = nev = sound_seen = 0;
    /* card 0 device 0: I2S, device 1: DSD. Rates 8k..384k without 64k, period 4 KiB..512 KiB, 2 MiB */
    for (i = 0; i < 5; i++) {
        S[i].formats = 1u << K_S16_LE | 1u << K_S24_LE;
        S[i].rate_lo = 8000; S[i].rate_hi = 384000;
        S[i].pmin = 4096; S[i].pmax = 524288; S[i].bmax = 2097152; S[i].nmin = 4;
    }
    S[1].dev = 1;  S[1].formats = 1ull << K_S16_LE | 1ull << K_DSD_VENDOR;
    S[2].card = 1;
    S[3].card = 2; S[3].formats = 1ull << K_S16_LE | 1ull << K_S24_3LE;
    S[3].rate_lo = 44100; S[3].rate_hi = 96000; S[3].pmin = 64; S[3].pmax = 65536; S[3].bmax = 131072; S[3].nmin = 2;
    S[4].card = 9;
    port = 5;
    powered = 0;
    muted = defer = 0;
    stall_us = stall_n = 0;
    ctl_fail_at = NEVER;
    vol_l = vol_r = cache_l = cache_r = filter_v = 0;
    job_at = NEVER;
    allow_l = allow_r = 0;
    memset(&ear, 0, sizeof ear);
    ear.min_att = 999;
    free(cap);
    maxcap = 4000000;
    cap = malloc((size_t)maxcap * 8);
    if (!cap) abort();
    ncap = 0;
    if (!saved) saved = out_kern_cur;
    out_kern_cur = &mock;
}

void mock_restore(void) { if (saved) out_kern_cur = saved; }

#define LOCKED(x) do { pthread_mutex_lock(&M); sync_clock(); x; pthread_mutex_unlock(&M); } while (0)
void mock_allow(int l, int r) { LOCKED(allow_l = l; allow_r = r); }
mock_ear mock_get_ear(void) { mock_ear e; LOCKED(e = ear); return e; }
int  mock_calls(void) { return calls; }
int  mock_events(const mock_ev **e) { *e = ev; return nev; }
int  mock_running(void)
{
    int i, n = 0;
    LOCKED(for (i = 0; i < 5; i++) n += S[i].open && S[i].state == K_ST_RUNNING);
    return n;
}
int mock_filter(void) { return filter_v; }

int mock_quiet(void)
{
    int q;
    if (mock_running()) return 0;
    LOCKED(q = !powered || muted || (vol_l >= 254 && vol_r >= 254));
    return q;
}
int  mock_fds(void) { return fds; }
void mock_sleep(int us) { m_sleep(us); }
void mock_fail_ctl(int after_us) { ctl_fail_at = after_us < 0 ? NEVER : T + after_us; }
void mock_stall(int us) { stall_us = us; stall_n = 0; }      /* not for tests with threads */
int64_t mock_play_pos(void) { int64_t p; LOCKED(p = S[last_stream].played); return p; }
int  mock_misclocked(void) { return misclock; }
int64_t mock_heard(const int32_t **f) { *f = cap; return ncap; }
const uint8_t *mock_ring(int *bytes)
{
    *bytes = (int)(S[last_stream].buffer * (uint32_t)S[last_stream].fb);
    return S[last_stream].ring;
}

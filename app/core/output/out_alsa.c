/* out_alsa.c - PCM playback through raw kernel calls. Analog, native DSD, S/PDIF and USB.
 *
 * open() only takes memory. The device is opened in configure(), so an idle output holds nothing
 * but a stopped stream, and nothing here allocates on the audio thread. */
#define _GNU_SOURCE
#include "out_internal.h"
#include "out_kabi.h"
#include "out_kern.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

const uint32_t out_rates[OUT_NRATES] = {
    32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000
};

/* Period sizes of the stock player. */
uint32_t out_default_period(uint32_t rate)
{
    return rate <= 48000 ? 4096 : rate <= 96000 ? 8192 : 32768;
}

typedef struct alsa {
    int        card, dev, fd;
    out_params want, got;
    int        fmt;
    int        unit;              /* kernel frames in one of ours: 2 for native DSD, where the kernel
                                   * counts 16-bit words and the engine 32 bits a channel (check D1) */
    uint32_t   buffer, period;    /* kernel frames */
    union {                       /* host and device are both little-endian, as the formats are */
        int32_t w[OUT_CHUNK * 2];
        int16_t h[OUT_CHUNK * 2];
        uint8_t b[OUT_CHUNK * 6];
    } buf;
} alsa;

static atomic_int emerg_pcm = -1;

void out_alsa_emergency_drop(void)
{
    int fd = atomic_load(&emerg_pcm);
    if (fd >= 0) (void)out_kern_cur->ioctl(fd, K_PCM_DROP, NULL);
}

static int map_err(int e)
{
    switch (-e) {
    case EPIPE:
#ifdef ESTRPIPE
    case ESTRPIPE:
#endif
        return CORE_ERR_IO;
    case EBUSY: case EAGAIN: return CORE_ERR_BUSY;
    case EINVAL:             return CORE_ERR_UNSUPP;
    case ENOMEM:             return CORE_ERR_NOMEM;
    default:                 return CORE_ERR_NOENT;   /* gone, or not in a state to play */
    }
}

static int parse_target(const char *t, int *card, int *dev)
{
    /* "C,D", one or two digits each */
    int v[2] = { 0, 0 }, i;
    if (!t) return CORE_ERR_ARG;
    for (i = 0; i < 2; i++) {
        int n = 0;
        while (*t >= '0' && *t <= '9' && n < 2) { v[i] = v[i] * 10 + (*t++ - '0'); n++; }
        if (n == 0 || *t != (i == 0 ? ',' : 0)) return CORE_ERR_ARG;
        t++;
    }
    *card = v[0];
    *dev = v[1];
    return CORE_OK;
}

static int al_open(void **st, const char *target)
{
    alsa *a;
    int card, dev;
    *st = NULL;
    if (parse_target(target, &card, &dev) < 0) return CORE_ERR_ARG;
    a = calloc(1, sizeof *a);
    if (!a) return CORE_ERR_NOMEM;
    (void)mlock(a, sizeof *a);
    a->card = card;
    a->dev = dev;
    a->fd = -1;
    *st = a;
    return CORE_OK;
}

static void shut(alsa *a)
{
    if (a->fd < 0) return;
    atomic_store(&emerg_pcm, -1);
    (void)out_kern_cur->ioctl(a->fd, K_PCM_DROP, NULL);
    out_kern_cur->close(a->fd);
    a->fd = -1;
}

static int dev_open(int card, int dev)
{
    char path[32];
    snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dp", card, dev);
    return out_kern_cur->open(path);
}

static void any(k_hw_params *h)
{
    int i;
    memset(h, 0, sizeof *h);
    memset(h->mask, 0xff, sizeof h->mask);
    for (i = 0; i < K_INTERVALS; i++) h->iv[i].max = UINT32_MAX;
    h->rmask = UINT32_MAX;
    h->info = UINT32_MAX;
}

static void set_mask(k_hw_params *h, int which, unsigned bit)
{
    memset(h->mask[which], 0, sizeof h->mask[which]);
    h->mask[which][bit >> 5] = 1u << (bit & 31);
}

static void set_iv(k_hw_params *h, int which, uint32_t v)
{
    h->iv[which].min = h->iv[which].max = v;
    h->iv[which].flags = K_IV_INTEGER;
}

/* What the hardware allows for this format and rate. */
static int refine(int fd, int fmt, uint32_t rate, uint32_t period, k_hw_params *h)
{
    any(h);
    set_mask(h, K_ACCESS, K_ACCESS_RW_INTERLEAVED);
    set_mask(h, K_FORMAT, (unsigned)fmt);
    set_mask(h, K_SUBFORMAT, 0);
    set_iv(h, K_CHANNELS, 2);
    set_iv(h, K_RATE, rate);
    if (period) set_iv(h, K_PERIOD_SIZE, period);
    return out_kern_cur->ioctl(fd, K_PCM_HW_REFINE, h);
}

static uint32_t clamp_iv(uint32_t v, const k_interval *i)
{
    uint32_t lo = i->min + (i->flags & 1u), hi = i->max - ((i->flags >> 1) & 1u);
    if (hi < lo) hi = lo;
    return v < lo ? lo : v > hi ? hi : v;
}

static int fmt_bits(int fmt) { return fmt == K_S16_LE || fmt == K_DSD_VENDOR ? 16 : 24; }

static int negotiate(alsa *a, const out_params *p)
{
    static const int8_t f16[] = { K_S16_LE, K_S24_LE, K_S32_LE, K_S24_3LE, 0 };
    static const int8_t f24[] = { K_S24_LE, K_S32_LE, K_S24_3LE, K_S16_LE, 0 };
    static const int8_t fdsd[] = { K_DSD_VENDOR, 0 };
    const int8_t *f = p->mode == OUT_DSD_NATIVE ? fdsd : p->bits == 16 && p->mode == OUT_PCM ? f16 : f24;
    k_hw_params h;
    k_sw_params s;
    uint32_t period, periods, bound, one = 1;
    int r = -EINVAL;

    for (; *f; f++) {
        if (p->mode == OUT_DOP && *f == K_S16_LE) continue;   /* would cut the payload */
        r = refine(a->fd, *f, p->rate, 0, &h);
        if (r >= 0) break;
        if (r != -EINVAL) return map_err(r);
    }
    if (!*f) return CORE_ERR_UNSUPP;
    a->fmt = *f;
    a->unit = *f == K_DSD_VENDOR ? 2 : 1;

    period = clamp_iv(p->period_frames ? p->period_frames : out_default_period(p->rate),
                      &h.iv[K_PERIOD_SIZE]);
    r = refine(a->fd, a->fmt, p->rate, period, &h);
    if (r < 0) return map_err(r);
    periods = clamp_iv(p->periods ? p->periods : 4, &h.iv[K_PERIODS]);
    if (periods > 127) periods = 127;       /* the DMA engine's real limit; the driver says 512 */
    if (periods < 2) return CORE_ERR_UNSUPP;
    set_iv(&h, K_PERIODS, periods);
    h.rmask = UINT32_MAX;
    h.cmask = 0;
    r = out_kern_cur->ioctl(a->fd, K_PCM_HW_PARAMS, &h);
    if (r < 0) return map_err(r);
    if (h.iv[K_RATE].min != p->rate || h.iv[K_CHANNELS].min != 2 ||
        h.iv[K_PERIOD_SIZE].min == 0 || h.iv[K_PERIODS].min < 2 || h.iv[K_PERIODS].min > 127 ||
        h.iv[K_BUFFER_SIZE].min < h.iv[K_PERIOD_SIZE].min * 2)
        return CORE_ERR_UNSUPP;
    period = a->period = h.iv[K_PERIOD_SIZE].min;
    a->buffer = h.iv[K_BUFFER_SIZE].min;

    /* Same rule as the kernel: the largest buffer * 2^n that fits a signed 32-bit long. */
    bound = a->buffer;
    while (bound <= (uint32_t)INT32_MAX / 2 && bound * 2 <= (uint32_t)INT32_MAX - a->buffer) bound *= 2;

    memset(&s, 0, sizeof s);
    s.tstamp_mode = 1;
    s.period_step = 1;
    s.avail_min = period;
    s.xfer_align = 1;
    /* The two periods of silence start the stream. A device with room for only two periods takes one:
     * it says "no room" before the second is full, and nothing would ever start it. */
    s.start_threshold = h.iv[K_PERIODS].min > 2 ? period * 2 : period;
    s.stop_threshold = a->buffer;           /* empty: stop, never play old sound again */
    s.silence_size = bound;                 /* the kernel blanks every frame once it was played */
    s.boundary = bound;
    r = out_kern_cur->ioctl(a->fd, K_PCM_SW_PARAMS, &s);
    if (r < 0) return map_err(r);
    (void)out_kern_cur->ioctl(a->fd, K_PCM_TTSTAMP, &one);    /* monotonic; delay() copes without */

    a->got = *p;
    a->got.bits = (uint8_t)fmt_bits(a->fmt);
    a->got.period_frames = period / (uint32_t)a->unit;
    a->got.periods = h.iv[K_PERIODS].min;
    return CORE_OK;
}

static int same(const out_params *a, const out_params *b)
{
    return a->mode == b->mode && a->rate == b->rate && a->bits == b->bits &&
           a->period_frames == b->period_frames && a->periods == b->periods;
}

static int al_configure(void *st, out_params *p)
{
    alsa *a = st;
    int r;

    /* After drop() the stream is still set up: no clock change, so no click and no wait. */
    if (a->fd >= 0 && same(&a->want, p) &&
        out_kern_cur->ioctl(a->fd, K_PCM_PREPARE, NULL) >= 0) {
        *p = a->got;
        return CORE_OK;
    }
    shut(a);
    a->want = *p;
    a->fd = dev_open(a->card, a->dev);
    if (a->fd < 0) { r = map_err(a->fd); a->fd = -1; return r == CORE_ERR_IO ? CORE_ERR_NOENT : r; }
    r = negotiate(a, p);
    if (r == CORE_OK) {
        r = out_kern_cur->ioctl(a->fd, K_PCM_PREPARE, NULL);
        r = r < 0 ? map_err(r) : CORE_OK;
    }
    if (r < 0) { shut(a); return r == CORE_ERR_IO ? CORE_ERR_NOENT : r; }
    atomic_store(&emerg_pcm, a->fd);
    *p = a->got;
    return CORE_OK;
}

static void convert(alsa *a, const int32_t *in, int n)
{
    uint8_t *o = a->buf.b;
    int i;
    n *= 2;
    switch (a->fmt) {
    case K_S16_LE:
        for (i = 0; i < n; i++) a->buf.h[i] = (int16_t)out_round(in[i], 16);
        break;
    case K_S24_3LE:
        for (i = 0; i < n; i++, o += 3) {
            uint32_t v = (uint32_t)out_round(in[i], 8);
            o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); o[2] = (uint8_t)(v >> 16);
        }
        break;
    case K_S24_LE:
        for (i = 0; i < n; i++) a->buf.w[i] = out_round(in[i], 8);
        break;
    default:
        memcpy(a->buf.w, in, (size_t)n * 4);
        break;
    }
}

static int al_write(void *st, const void *frames, int n)
{
    alsa *a = st;
    int r;
    if (a->fd < 0) return CORE_ERR_STATE;
    if (n <= 0) return CORE_ERR_ARG;
    if (n > OUT_CHUNK) n = OUT_CHUNK;
    r = out_kern_cur->wait(a->fd, OUT_WAIT_MS);
    if (r < 0) return map_err(r) == CORE_ERR_IO ? CORE_ERR_IO : CORE_ERR_NOENT;
    if (r == 0) return 0;
    if (a->fmt == K_DSD_VENDOR) {
        r = out_kern_cur->writei(a->fd, frames, (uint32_t)n * 2);
        if (r > 0) r /= 2;
    } else {
        convert(a, frames, n);
        r = out_kern_cur->writei(a->fd, &a->buf, (uint32_t)n);
    }
    if (r == -EAGAIN || r == -EINTR) { out_kern_cur->sleep_us(1000); return 0; }
    if (r < 0) return map_err(r) == CORE_ERR_IO ? CORE_ERR_IO : CORE_ERR_NOENT;
    return r > n ? n : r;
}

/* The kernel's pointer moves once per period. Between moves, the time since the last one tells how
 * far the DAC really is. */
static int al_delay(void *st)
{
    alsa *a = st;
    k_status s;
    k_time t;
    int64_t since;
    int r, moved;

    if (a->fd < 0) return 0;
    memset(&s, 0, sizeof s);
    r = out_kern_cur->ioctl(a->fd, K_PCM_STATUS, &s);
    if (r < 0) return CORE_ERR_NOENT;
    if (s.state != K_ST_RUNNING && s.state != K_ST_PREPARED) return 0;
    if (s.delay <= 0) return 0;
    if (s.delay > (int32_t)a->buffer) s.delay = (int32_t)a->buffer;
    if (s.state != K_ST_RUNNING) return s.delay / a->unit;
    t = s.hw_ptr == 0 ? s.trigger : s.tstamp;
    since = out_kern_cur->now_us() - ((int64_t)t.sec * 1000000 + t.nsec / 1000);
    if (since < 0) since = 0;
    if (since > 2000000) since = 2000000;
    moved = (int)(since * a->got.rate / 1000000);
    if (moved > (int)a->period) moved = (int)a->period;
    return s.delay > moved ? (s.delay - moved) / a->unit : 0;
}

static int al_drop(void *st)
{
    alsa *a = st;
    int r;
    if (a->fd < 0) return CORE_OK;
    r = out_kern_cur->ioctl(a->fd, K_PCM_DROP, NULL);
    if (r < 0) { shut(a); return CORE_ERR_NOENT; }    /* closing stops it too */
    return CORE_OK;
}

/* Not the kernel's drain: on a non-blocking device that returns at once. */
static int al_drain(void *st)
{
    alsa *a = st;
    int64_t end;
    if (a->fd < 0) return CORE_ERR_STATE;
    end = out_kern_cur->now_us() + (int64_t)a->buffer * 1000000 / a->got.rate + 500000;
    while (al_delay(a) > 0 && out_kern_cur->now_us() < end) out_kern_cur->sleep_us(5000);
    return al_drop(a);
}

static void al_close(void *st)
{
    alsa *a = st;
    if (!a) return;
    shut(a);
    free(a);
}

const out_sink_ops out_sink_alsa = {
    "alsa", al_open, al_configure, al_write, al_delay, al_drop, al_drain, al_close
};

/* ---- USB: found by what it is, not by the card number the stock player assumes ---- */
int out_alsa_find_usb(void)
{
    int c;
    for (c = 0; c < 8; c++) {
        char path[32];
        k_card_info in;
        int fd, r;
        snprintf(path, sizeof path, "/dev/snd/controlC%d", c);
        fd = out_kern_cur->open(path);
        if (fd < 0) continue;
        memset(&in, 0, sizeof in);
        r = out_kern_cur->ioctl(fd, K_CTL_CARD_INFO, &in);
        out_kern_cur->close(fd);
        if (r >= 0 && memcmp(in.driver, "USB-Audio", 10) == 0) return c;
    }
    return CORE_ERR_NOENT;
}

uint32_t out_alsa_probe_rates(const char *target)
{
    static const int8_t f[] = { K_S24_LE, K_S32_LE, K_S24_3LE, K_S16_LE };
    k_hw_params h;
    uint32_t set = 0;
    int card, dev, fd;
    size_t i, j;
    if (parse_target(target, &card, &dev) < 0) return 0;
    fd = dev_open(card, dev);
    if (fd < 0) return 0;
    for (i = 0; i < OUT_NRATES; i++)
        for (j = 0; j < sizeof f; j++)
            if (refine(fd, f[j], out_rates[i], 0, &h) >= 0) { set |= 1u << i; break; }
    out_kern_cur->close(fd);
    return set;
}

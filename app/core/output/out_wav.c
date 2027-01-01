/* out_wav.c - the WAV file sink and the null sink. No sound hardware. */
#define _GNU_SOURCE
#include "out_internal.h"
#include "out_kern.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct wav {
    char       path[CORE_PATH];
    int        fd, part;          /* part: how many files were started */
    out_params p;
    uint32_t   bytes;             /* sound data written */
    uint8_t    buf[OUT_CHUNK * 6];
} wav;

static void le(uint8_t *b, uint32_t v, int n) { while (n-- > 0) { *b++ = (uint8_t)v; v >>= 8; } }

static int put_all(int fd, const uint8_t *b, size_t n)
{
    while (n > 0) {
        ssize_t r = write(fd, b, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return CORE_ERR_NOSPC;
        b += r;
        n -= (size_t)r;
    }
    return CORE_OK;
}

static int header(wav *w)
{
    uint8_t h[44];
    uint32_t frame = w->p.bits / 8u * 2u;
    memcpy(h, "RIFF....WAVEfmt ", 16);
    le(h + 4, 36 + w->bytes, 4);
    le(h + 16, 16, 4);
    le(h + 20, 1, 2);
    le(h + 22, 2, 2);
    le(h + 24, w->p.rate, 4);
    le(h + 28, w->p.rate * frame, 4);
    le(h + 32, frame, 2);
    le(h + 34, w->p.bits, 2);
    memcpy(h + 36, "data", 4);
    le(h + 40, w->bytes, 4);
    if (lseek(w->fd, 0, SEEK_SET) < 0) return CORE_ERR_NOSPC;
    if (put_all(w->fd, h, sizeof h) < 0) return CORE_ERR_NOSPC;
    return lseek(w->fd, 0, SEEK_END) < 0 ? CORE_ERR_NOSPC : CORE_OK;
}

static int finish_file(wav *w)
{
    int r;
    if (w->fd < 0) return CORE_OK;
    r = header(w);
    if (close(w->fd) != 0) r = CORE_ERR_NOSPC;
    w->fd = -1;
    return r;
}

static int wav_open(void **st, const char *target)
{
    wav *w;
    *st = NULL;
    if (!target || !*target || strlen(target) >= CORE_PATH - 8) return CORE_ERR_ARG;
    w = calloc(1, sizeof *w);
    if (!w) return CORE_ERR_NOMEM;
    strcpy(w->path, target);
    w->fd = -1;
    *st = w;
    return CORE_OK;
}

/* The first format goes to the named file. A WAV file has one format, so a change starts
 * "name.2", "name.3" ... */
static int wav_configure(void *st, out_params *p)
{
    wav *w = st;
    char name[CORE_PATH + 16];
    int r;
    if (p->mode == OUT_DSD_NATIVE || (p->bits != 16 && p->bits != 24)) return CORE_ERR_UNSUPP;
    if (!p->period_frames) p->period_frames = out_default_period(p->rate);
    if (!p->periods) p->periods = 4;
    if (w->fd >= 0 && w->p.rate == p->rate && w->p.bits == p->bits) { w->p = *p; return CORE_OK; }
    r = finish_file(w);
    if (r < 0) return r;
    if (w->part++ == 0) snprintf(name, sizeof name, "%s", w->path);
    else snprintf(name, sizeof name, "%s.%d", w->path, w->part);
    w->fd = open(name, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (w->fd < 0) return CORE_ERR_NOSPC;
    w->p = *p;
    w->bytes = 0;
    return header(w);
}

static int wav_write(void *st, const void *frames, int n)
{
    wav *w = st;
    const int32_t *in = frames;
    uint8_t *o = w->buf;
    uint32_t size;
    int i, r;
    if (w->fd < 0) return CORE_ERR_STATE;
    if (n <= 0) return CORE_ERR_ARG;
    if (n > OUT_CHUNK) n = OUT_CHUNK;
    for (i = 0; i < n * 2; i++) {
        int b = w->p.bits / 8;
        le(o, (uint32_t)out_round(in[i], 32 - w->p.bits), b);
        o += b;
    }
    size = (uint32_t)(o - w->buf);
    if (w->bytes > UINT32_MAX - 64 - size) return CORE_ERR_NOSPC;
    r = put_all(w->fd, w->buf, size);
    if (r < 0) return r;
    w->bytes += size;
    return n;
}

static int wav_delay(void *st) { (void)st; return 0; }
static int wav_stop(void *st)  { wav *w = st; return w->fd < 0 ? CORE_OK : header(w); }
static void wav_close(void *st)
{
    wav *w = st;
    if (!w) return;
    (void)finish_file(w);
    free(w);
}

const out_sink_ops out_sink_wav = {
    "wav", wav_open, wav_configure, wav_write, wav_delay, wav_stop, wav_stop, wav_close
};

/* ---- silent, in real time -------------------------------------------------
 * Discards the sound at the speed a DAC would play it and runs dry like one, so that load and
 * dropouts can be measured on the device without touching the sound hardware. */
typedef struct paced { out_params p; int64_t t0, sent; } paced;    /* t0 0: not started */

static int64_t mono_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
static int64_t paced_played(const paced *w) { return w->t0 ? (mono_us() - w->t0) * w->p.rate / 1000000 : 0; }

static int paced_open(void **st, const char *target)
{
    (void)target;
    *st = calloc(1, sizeof(paced));
    return *st ? CORE_OK : CORE_ERR_NOMEM;
}
static int paced_configure(void *st, out_params *p)
{
    paced *w = st;
    if (p->mode == OUT_DSD_NATIVE || (p->bits != 16 && p->bits != 24) || !p->rate) return CORE_ERR_UNSUPP;
    if (!p->period_frames) p->period_frames = out_default_period(p->rate);
    if (!p->periods) p->periods = 4;
    w->p = *p;
    w->t0 = w->sent = 0;
    return CORE_OK;
}
static int paced_write(void *st, const void *f, int n)
{
    paced *w = st;
    const int64_t cap = (int64_t)w->p.period_frames * w->p.periods;
    int64_t over;
    (void)f;
    if (n <= 0) return CORE_ERR_ARG;
    if (n > cap) n = (int)cap;
    if (w->t0 && paced_played(w) > w->sent) { w->t0 = w->sent = 0; return CORE_ERR_IO; }   /* ran dry */
    while (w->t0 && (over = w->sent + n - paced_played(w) - cap) > 0)
        out_kern_cur->sleep_us((int)(over * 1000000 / w->p.rate) + 100);
    w->sent += n;
    if (!w->t0 && w->sent >= (int64_t)w->p.period_frames * 2) w->t0 = mono_us();
    return n;
}
static int paced_delay(void *st)
{
    paced *w = st;
    const int64_t d = w->sent - paced_played(w);
    return d > 0 ? (int)d : 0;
}
static int paced_drop(void *st) { paced *w = st; w->t0 = w->sent = 0; return CORE_OK; }
static int paced_drain(void *st)
{
    paced *w = st;
    if (w->t0) while (paced_delay(w) > 0) out_kern_cur->sleep_us(5000);
    return paced_drop(w);
}
static void paced_close(void *st) { free(st); }

const out_sink_ops out_sink_paced = {
    "paced", paced_open, paced_configure, paced_write, paced_delay, paced_drop, paced_drain, paced_close
};

/* ---- null ---------------------------------------------------------------- */
static int null_open(void **st, const char *target)
{
    (void)target;
    *st = NULL;
    return CORE_OK;
}
static int null_configure(void *st, out_params *p)
{
    (void)st;
    if (!p->period_frames) p->period_frames = out_default_period(p->rate);
    if (!p->periods) p->periods = 4;
    return CORE_OK;
}
static int  null_write(void *st, const void *f, int n) { (void)st; (void)f; return n > 0 ? n : CORE_ERR_ARG; }
static int  null_zero(void *st) { (void)st; return 0; }
static void null_close(void *st) { (void)st; }

const out_sink_ops out_sink_null = {
    "null", null_open, null_configure, null_write, null_zero, null_zero, null_zero, null_close
};

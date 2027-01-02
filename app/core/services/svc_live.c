/* svc_live.c - sound from outside: a computer (we are its USB DAC), AirPlay, DLNA.
 *
 * The services thread only notices that sound begins and raises SVC_EV_LIVE. From
 * svc_live_open() on the engine's thread reads it, through a decoder like any file.
 * A remote volume command is ignored: only our own keys and screen change how loud it is. */
#include "svc_int.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define QUIET_END   1000     /* USB: the computer stopped for this long */
#define AIR_END     10000    /* AirPlay: paused for this long */
#define HUSH        700      /* shown as paused after this long without sound */
#define TAG_GAP     700      /* AirPlay: a text after such a gap belongs to a new song */
#define TOLD_MS     10000    /* nobody opened it: tell again */
#define DL_CHUNK    1024
#define DL_NEXT_MS  700      /* dmrd names the next track well within this, if there is one */
#define DL_OPEN_MS  15000    /* from the first byte to a decoder that knows the format */
#define SOCK_DMR_OUT "/dmr_control"

typedef struct ring {        /* DLNA: decoded ahead by a thread of its own */
    pthread_t th;
    pthread_mutex_t mu;
    pthread_cond_t  more, room;
    dec_io   io, top;        /* the connection; the same with a limit, for the decoder */
    int64_t  open_until;     /* 0: open */
    decoder  d;
    uint8_t *buf, *chunk;
    size_t   cap, head, fill, frame;
    int      quit, eof, seeking;
    int64_t  seek_to, next;  /* frames */
} ring;

typedef struct live {
    svc_live kind;
    const svc_os *os;
    uint32_t rate;
    int      h;              /* gadget handle or socket */
    int64_t  quiet;          /* since when nothing came, 0 when sound flows */
    int      ended, hushed;
    unsigned gen;            /* DLNA: which track */
    uint8_t  rest[4];        /* AirPlay: part of a frame */
    size_t   rest_n;
    ring     r;
} live;

/* ---- common ------------------------------------------------------------- */
/* How long a read may wait: about as long as the sound it asks for, 40 to 200 ms. */
static int patience(const live *l, int frames)
{
    int64_t t = (int64_t)frames * 2000 / (int64_t)l->rate;
    return t < 40 ? 40 : t > 200 ? 200 : (int)t;
}

static int silence(const live *l, void *dst, int max, size_t frame)
{
    int n = (int)(l->rate / 5);
    if (n > max) n = max;
    memset(dst, 0, (size_t)n * frame);
    return n;
}

static void hush(live *l, int on)
{
    svc_core *S = &svc_G;
    if (l->hushed == on) return;
    l->hushed = on;
    pthread_mutex_lock(&S->mu);
    S->live_quiet = on;
    pthread_mutex_unlock(&S->mu);
}

static void tell_live(svc_core *S, svc_live kind)
{
    pthread_mutex_lock(&S->mu);
    S->live_pending = 1;
    pthread_mutex_unlock(&S->mu);
    svc_event_out(S, SVC_EV_LIVE, (int32_t)kind, NULL);
}

/* ---- USB ---------------------------------------------------------------- */
static int usb_read(live *l, void *dst, int max)
{
    svc_core *S = &svc_G;
    const svc_os *os = l->os;
    int n = max > 1024 ? 1024 : max;
    int64_t t0 = os->now(os->ctx), until = t0 + patience(l, n);
    for (;;) {
        uint32_t fmt = 0, rate = 0;
        pthread_mutex_lock(&S->mu);
        int stop = S->uac_lent != 1;
        pthread_mutex_unlock(&S->mu);
        if (stop) return 0;
        int r = os->uac_read(os->ctx, l->h, dst, (size_t)n * 8);
        int64_t now = os->now(os->ctx);
        if (r == n * 8) { l->quiet = 0; hush(l, 0); return n; }
        if (r < 0) {
            /* stopped, or a new rate: then this stream is over and a new one begins */
            if (os->uac_format(os->ctx, l->h, &fmt, &rate) == CORE_OK && (fmt != 1 || rate != l->rate)) return 0;
        }
        if (!l->quiet) l->quiet = now;
        if (now - l->quiet >= HUSH) hush(l, 1);
        if (now - l->quiet >= QUIET_END) return 0;
        if (now >= until) return silence(l, dst, max, 8);
        os->pause(os->ctx, 4);
    }
}

/* ---- AirPlay ------------------------------------------------------------ */
static int64_t mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000 + 1;
}

static int air_read(live *l, void *dst, int max)
{
    int32_t *out = dst;
    uint8_t in[4096];
    int64_t until = mono() + patience(l, max);
    size_t want = (size_t)max * 4 < sizeof in ? (size_t)max * 4 : sizeof in;
    for (;;) {
        memcpy(in, l->rest, l->rest_n);
        ssize_t r = recv(l->h, in + l->rest_n, want - l->rest_n, MSG_DONTWAIT);
        int64_t now = mono();
        if (r == 0) return 0;
        if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return 0;
        if (r > 0) {
            size_t have = l->rest_n + (size_t)r, n = have / 4;
            l->quiet = 0;
            hush(l, 0);
            l->rest_n = have - n * 4;
            memcpy(l->rest, in + n * 4, l->rest_n);
            for (size_t i = 0; i < n * 2; i++)
                out[i] = (int32_t)((uint32_t)in[2 * i] << 16 | (uint32_t)in[2 * i + 1] << 24);
            if (n) return (int)n;
            continue;
        }
        if (!l->quiet) l->quiet = now;
        if (now - l->quiet >= HUSH) hush(l, 1);
        if (now - l->quiet >= AIR_END) { l->ended = 1; return 0; }   /* paused: the socket goes back */
        if (now >= until) return silence(l, dst, max, 8);
        struct pollfd p = { .fd = l->h, .events = POLLIN };
        poll(&p, 1, (int)(until - now));
    }
}

/* ---- DLNA --------------------------------------------------------------- */
static void *ring_main(void *arg)
{
    live *l = arg;
    ring *r = &l->r;
    pthread_mutex_lock(&r->mu);
    while (!r->quit) {
        if (r->seeking) {
            int64_t to = r->seek_to;
            r->seeking = 0;
            r->head = r->fill = 0;
            pthread_mutex_unlock(&r->mu);
            int rc = dec_seek(&r->d, to);
            pthread_mutex_lock(&r->mu);
            r->eof = rc < 0;
            if (rc >= 0) r->next = to;
            continue;
        }
        if (r->eof || r->cap - r->fill < DL_CHUNK * r->frame) { pthread_cond_wait(&r->room, &r->mu); continue; }
        pthread_mutex_unlock(&r->mu);
        int n = dec_read(&r->d, r->chunk, DL_CHUNK);
        pthread_mutex_lock(&r->mu);
        if (r->seeking) continue;                  /* this sound is from before the seek */
        if (n <= 0 || n > DL_CHUNK) { r->eof = 1; pthread_cond_signal(&r->more); continue; }
        size_t bytes = (size_t)n * r->frame, tail = (r->head + r->fill) % r->cap, a = r->cap - tail;
        if (a > bytes) a = bytes;
        memcpy(r->buf + tail, r->chunk, a);
        memcpy(r->buf, r->chunk + a, bytes - a);
        r->fill += bytes;
        pthread_cond_signal(&r->more);
    }
    pthread_mutex_unlock(&r->mu);
    return NULL;
}

static void until_ms(struct timespec *t, int ms)
{
#ifdef __linux__
    clock_gettime(CLOCK_MONOTONIC, t);             /* setting the clock must not stretch a wait */
#else
    clock_gettime(CLOCK_REALTIME, t);
#endif
    t->tv_nsec += (long)(ms % 1000) * 1000000;
    t->tv_sec += ms / 1000 + t->tv_nsec / 1000000000;
    t->tv_nsec %= 1000000000;
}

static int dlna_read(live *l, void *dst, int max)
{
    svc_core *S = &svc_G;
    ring *r = &l->r;
    int wait = patience(l, max);
    pthread_mutex_lock(&S->mu);
    int stop = S->dl.active != l->gen, paused = S->dl.paused;
    int64_t seek = -1;
    if (!stop) { seek = r->io.seek ? S->dl.seek : -1; S->dl.seek = -1; }   /* not every server can jump */
    pthread_mutex_unlock(&S->mu);
    if (stop) return 0;
    if (paused) { l->os->pause(l->os->ctx, wait / 2); return silence(l, dst, max, r->frame); }
    pthread_mutex_lock(&r->mu);
    if (seek >= 0) {
        r->seek_to = seek * l->rate;
        r->seeking = 1;
        r->eof = 0;
        r->head = r->fill = 0;
        pthread_cond_signal(&r->room);
    }
    if (!r->fill && !r->eof) {
        struct timespec t;
        until_ms(&t, wait);
        while (!r->fill && !r->eof && pthread_cond_timedwait(&r->more, &r->mu, &t) == 0) { }
    }
    int n = 0;
    if (r->fill) {
        size_t bytes = (size_t)max * r->frame, a;
        if (bytes > r->fill) bytes = r->fill;
        if (bytes > r->cap - r->head) bytes = r->cap - r->head;
        a = bytes;
        memcpy(dst, r->buf + r->head, a);
        r->head = (r->head + a) % r->cap;
        r->fill -= a;
        n = (int)(a / r->frame);
        r->next += n;
        pthread_cond_signal(&r->room);
    } else if (!r->eof) {
        n = silence(l, dst, max, r->frame);
    }
    int eof = !n;
    int64_t pos = r->next / (int64_t)l->rate;
    pthread_mutex_unlock(&r->mu);
    pthread_mutex_lock(&S->mu);
    if (S->dl.active == l->gen) {
        S->dl.pos = pos < INT32_MAX ? (int32_t)pos : INT32_MAX;
        if (eof && !l->ended) S->dl.finished = l->ended = 1;
    }
    pthread_mutex_unlock(&S->mu);
    return n;
}

static void dlna_free(live *l)
{
    ring *r = &l->r;
    dec_close(&r->d);
    svc_http_close(&r->io);
    free(r->buf);
    free(r->chunk);
}

void svc_live_drop(svc_core *S)
{
    S->dl.active = 0;
    if (S->dl.opening) svc_http_cancel(S->dl.opening);
}

/* A server that sends a byte now and then would keep dec_open busy for ever. */
static int64_t top_read(void *ctx, void *dst, size_t n)
{
    ring *r = ctx;
    if (r->open_until && mono() > r->open_until) return CORE_ERR_TIMEOUT;
    return r->io.read(r->io.ctx, dst, n);
}
static int top_seek(void *ctx, int64_t pos) { ring *r = ctx; return r->io.seek(r->io.ctx, pos); }

static int dlna_open(live *l, dec_info *info)
{
    svc_core *S = &svc_G;
    ring *r = &l->r;
    char url[sizeof S->dl.url], ext[8] = "";
    pthread_mutex_lock(&S->mu);
    memcpy(url, S->dl.url, sizeof url);
    pthread_mutex_unlock(&S->mu);
    if (!url[0]) return CORE_ERR_STATE;
    int rc = svc_http_open(url, &r->io);
    if (rc) return rc;
    pthread_mutex_lock(&S->mu);
    if (S->dl.active != l->gen) svc_http_cancel(&r->io);      /* the remote did not wait */
    else S->dl.opening = &r->io;
    pthread_mutex_unlock(&S->mu);
    r->top = (dec_io){ .ctx = r, .read = top_read, .seek = r->io.seek ? top_seek : NULL, .size = r->io.size };
    r->open_until = mono() + DL_OPEN_MS;
    url[strcspn(url, "?#")] = 0;
    const char *dot = strrchr(url, '.');
    if (dot && strlen(dot + 1) < sizeof ext && !strchr(dot, '/'))
        for (int i = 0; dot[1 + i]; i++) ext[i] = (char)(dot[1 + i] >= 'A' && dot[1 + i] <= 'Z' ? dot[1 + i] + 32 : dot[1 + i]);
    rc = dec_open(&r->d, &r->top, ext);
    r->open_until = 0;
    pthread_mutex_lock(&S->mu);
    if (S->dl.opening == &r->io) S->dl.opening = NULL;
    pthread_mutex_unlock(&S->mu);
    if (rc < 0) { svc_http_close(&r->io); return rc; }
    *info = r->d.info;
    uint32_t fps = core_frames_per_sec(&info->fmt);
    r->frame = (size_t)info->fmt.channels * (info->fmt.sample == SAMPLE_DSD8 ? 1 : 4);
    if (!r->frame || fps < 4000 || fps > 1000000) { dlna_free(l); return CORE_ERR_UNSUPP; }
    l->rate = fps;
    r->cap = 3 * fps * r->frame;                   /* three seconds, at most 1.5 MB: the engine holds only one */
    if (r->cap > 1572864) r->cap = 1572864;
    if (r->cap < 2 * DL_CHUNK * r->frame) r->cap = 2 * DL_CHUNK * r->frame;
    r->cap -= r->cap % r->frame;
    r->buf = malloc(r->cap);
    r->chunk = malloc(DL_CHUNK * r->frame);
    if (!r->buf || !r->chunk) { dlna_free(l); return CORE_ERR_NOMEM; }
    pthread_mutex_init(&r->mu, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
#ifdef __linux__
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
#endif
    pthread_cond_init(&r->more, &ca);
    pthread_cond_init(&r->room, NULL);
    pthread_condattr_destroy(&ca);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 131072);        /* decoders and the name lookup run on it */
    int e = pthread_create(&r->th, &at, ring_main, l);
    pthread_attr_destroy(&at);
    if (e) { dlna_free(l); return CORE_ERR_NOMEM; }
    return CORE_OK;
}

/* ---- the decoder the engine sees ---------------------------------------- */
static int live_read(void *state, void *dst, int max)
{
    live *l = state;
    if (max <= 0) return CORE_ERR_ARG;
    switch (l->kind) {
    case LIVE_USB:     return usb_read(l, dst, max);
    case LIVE_AIRPLAY: return air_read(l, dst, max);
    default:           return dlna_read(l, dst, max);
    }
}

static int live_seek(void *state, int64_t frame) { (void)state; (void)frame; return CORE_ERR_UNSUPP; }

static void live_close(void *state)
{
    svc_core *S = &svc_G;
    live *l = state;
    if (!l) return;
    if (l->kind == LIVE_USB) {
        l->os->uac_close(l->os->ctx, l->h);
        pthread_mutex_lock(&S->mu);
        S->uac_lent = 0;
        pthread_mutex_unlock(&S->mu);
    } else if (l->kind == LIVE_AIRPLAY) {
        pthread_mutex_lock(&S->mu);
        if (l->ended && S->running && S->air_fd < 0) { S->air_fd = l->h; S->air_told = 0; l->h = -1; }
        pthread_mutex_unlock(&S->mu);
        if (l->h >= 0) close(l->h);
    } else {
        ring *r = &l->r;
        svc_http_cancel(&r->io);
        pthread_mutex_lock(&r->mu);
        r->quit = 1;
        pthread_cond_signal(&r->room);
        pthread_mutex_unlock(&r->mu);
        pthread_join(r->th, NULL);
        pthread_mutex_destroy(&r->mu);
        pthread_cond_destroy(&r->more);
        pthread_cond_destroy(&r->room);
        dlna_free(l);
        pthread_mutex_lock(&S->mu);
        if (S->dl.active == l->gen) { S->dl.active = 0; if (!l->ended) S->dl.say = 2; }
        pthread_mutex_unlock(&S->mu);
    }
    free(l);
    pthread_mutex_lock(&S->mu);
    if (S->live_open) S->live_open--;
    S->live_closed = 1;
    pthread_mutex_unlock(&S->mu);
    svc_kick();
}

static const dec_ops live_ops = { "live", NULL, NULL, live_read, live_seek, live_close };

static void format_text(char *dst, size_t cap, svc_live kind, const dec_info *in)
{
    static const char *const names[CODEC_COUNT] = { "", "PCM", "FLAC", "ALAC", "APE", "WavPack", "MP1", "MP2", "MP3",
                                                    "AAC", "Vorbis", "Opus", "WMA", "DSD", "DSD" };
    const core_format *f = &in->fmt;
    unsigned c = (unsigned)in->codec;
    int lossless = c >= CODEC_PCM && c <= CODEC_WAVPACK;
    dst[0] = 0;
    if (c >= CODEC_COUNT) c = 0;
    if (f->sample == SAMPLE_DSD8) { svc_copy(dst, cap, "DSD"); return; }
    if (kind == LIVE_USB) snprintf(dst, cap, "%g kHz", f->rate / 1000.0);       /* how many bits are real is not known */
    else if (kind == LIVE_AIRPLAY) snprintf(dst, cap, "%d bit, %g kHz", f->bits, f->rate / 1000.0);
    else if (lossless && f->bits) snprintf(dst, cap, "%s %d bit, %g kHz", names[c], f->bits, f->rate / 1000.0);
    else snprintf(dst, cap, "%s%s%g kHz", names[c], names[c][0] ? ", " : "", f->rate / 1000.0);
}

int svc_live_open(svc_live kind, decoder *out)
{
    svc_core *S = &svc_G;
    int rc = CORE_OK;
    if (!out) return CORE_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (kind != LIVE_USB && kind != LIVE_AIRPLAY && kind != LIVE_DLNA) return CORE_ERR_ARG;
    live *l = calloc(1, sizeof *l);
    if (!l) return CORE_ERR_NOMEM;
    l->kind = kind;
    l->h = -1;
    dec_info in = { .codec = CODEC_PCM, .fmt = { .rate = 44100, .channels = 2, .bits = 16, .sample = SAMPLE_S32 }, .frames = -1 };
    pthread_mutex_lock(&S->mu);
    if (!S->running) rc = CORE_ERR_STATE;
    l->os = S->os;
    if (!rc && kind == LIVE_USB) {
        if (S->uac_lent) rc = CORE_ERR_BUSY;
        else if (S->uac < 0) rc = CORE_ERR_STATE;
        else { l->h = S->uac; S->uac = -1; S->uac_lent = 1; S->uac_told = 0; }
    } else if (!rc && kind == LIVE_AIRPLAY) {
        if (S->air_fd < 0) rc = CORE_ERR_STATE;
        else { l->h = S->air_fd; S->air_fd = -1; S->air_told = 0; }
        /* the texts come with the sound; much older ones are of an earlier visit */
        if (!rc && l->os->now(l->os->ctx) - S->air_tag_at > AIR_END) memset(&S->tag[LIVE_AIRPLAY], 0, sizeof S->tag[0]);
    } else if (!rc) {
        /* a track that still plays sees that it is not the active one any more, and ends */
        if (!++S->dl.gen) S->dl.gen = 1;
        l->gen = S->dl.active = S->dl.gen;
        S->dl.finished = S->dl.asked = 0;
        S->dl.seek = -1;
        S->dl.pos = S->dl.dur = S->dl.can_seek = 0;
    }
    if (!rc) { S->live_quiet = 0; S->live_fmt[0] = 0; }
    if (S->running) S->live_pending = 0;
    if (!rc) S->live_open++;
    pthread_mutex_unlock(&S->mu);
    if (rc) { free(l); return rc; }

    if (kind == LIVE_USB) {
        uint32_t fmt = 0, rate = 0;
        rc = l->os->uac_format(l->os->ctx, l->h, &fmt, &rate);
        if (!rc && (fmt != 1 || rate < 8000 || rate > 384000)) rc = CORE_ERR_UNSUPP;
        in.fmt.rate = l->rate = rate;
        in.fmt.bits = 32;
        if (rc) { live_close(l); return rc; }
    } else if (kind == LIVE_AIRPLAY) {
        l->rate = 44100;
    } else {
        rc = dlna_open(l, &in);
        pthread_mutex_lock(&S->mu);
        if (S->dl.active == l->gen) S->dl.say = rc ? 2 : 1;
        if (rc) { if (S->dl.active == l->gen) S->dl.active = 0; S->live_open--; }
        else if (in.frames > 0) S->dl.dur = (int32_t)(in.frames / l->rate < INT32_MAX ? in.frames / l->rate : INT32_MAX);
        pthread_mutex_unlock(&S->mu);
        svc_kick();
        if (rc) { free(l); return rc; }
    }
    char text[sizeof S->live_fmt];
    format_text(text, sizeof text, kind, &in);
    pthread_mutex_lock(&S->mu);
    if (kind != LIVE_DLNA || S->dl.active == l->gen) {
        memcpy(S->live_fmt, text, sizeof text);
        S->dl.can_seek = kind == LIVE_DLNA && l->r.io.seek && S->dl.dur > 0;
    }
    pthread_mutex_unlock(&S->mu);
    out->ops = &live_ops;
    out->state = l;
    out->info = in;
    out->info.exact_seek = 0;
    return CORE_OK;
}

/* ---- for the screen and the keys ---- any thread */
void svc_live_get(svc_live kind, svc_live_info *o)
{
    svc_core *S = &svc_G;
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->position_ms = o->duration_ms = -1;
    if (kind != LIVE_USB && kind != LIVE_AIRPLAY && kind != LIVE_DLNA) return;
    pthread_mutex_lock(&S->mu);
    if (S->running) {
        memcpy(o->title, S->tag[kind].title, sizeof o->title);
        memcpy(o->artist, S->tag[kind].artist, sizeof o->artist);
        memcpy(o->format, S->live_fmt, sizeof o->format);
        o->paused = kind == LIVE_DLNA ? S->dl.paused != 0 : S->live_quiet != 0;
        if (kind == LIVE_DLNA) {
            o->position_ms = (int64_t)S->dl.pos * 1000;
            if (S->dl.dur > 0) o->duration_ms = (int64_t)S->dl.dur * 1000;
            o->can_seek = S->dl.can_seek != 0;
        }
    }
    pthread_mutex_unlock(&S->mu);
}

/* dmrd knows no "pause" from us: the remote goes on saying PLAYING, with a time that stands still.
 * So "on" stays, and a new track from the remote begins at once. */
int svc_live_pause(svc_live kind, int on)
{
    svc_core *S = &svc_G;
    if (kind != LIVE_DLNA) return CORE_ERR_UNSUPP;
    pthread_mutex_lock(&S->mu);
    int rc = S->running && S->dl.active ? CORE_OK : CORE_ERR_STATE;
    if (!rc && on) S->dl.paused = 1;
    else if (!rc && S->dl.paused) {
        S->dl.paused = 0;
        if (!S->dl.on) S->dl.say = 1;              /* the remote had paused: it shows that we go on */
        S->dl.on = 1;
    }
    pthread_mutex_unlock(&S->mu);
    svc_kick();
    return rc;
}

int svc_live_seek(svc_live kind, int64_t ms)
{
    svc_core *S = &svc_G;
    if (kind != LIVE_DLNA) return CORE_ERR_UNSUPP;
    if (ms < 0) return CORE_ERR_ARG;
    pthread_mutex_lock(&S->mu);
    int rc = !S->running || !S->dl.active ? CORE_ERR_STATE : !S->dl.can_seek ? CORE_ERR_UNSUPP : CORE_OK;
    if (!rc) {
        int64_t s = ms / 1000;
        if (s >= S->dl.dur) s = S->dl.dur - 1;
        S->dl.seek = s;
        S->dl.pos = (int32_t)s;
    }
    pthread_mutex_unlock(&S->mu);
    svc_kick();
    return rc;
}

/* ---- services thread ---------------------------------------------------- */
void svc_live_stop_usb(svc_core *S)
{
    pthread_mutex_lock(&S->mu);
    int h = S->uac;
    S->uac = -1;
    S->uac_told = 0;
    if (S->uac_lent) S->uac_lent = 2;
    pthread_mutex_unlock(&S->mu);
    if (h >= 0) S->os->uac_close(S->os->ctx, h);
}

/* True when sound waits in the gadget. Takes a few ms of it: it is the fade-in of a fresh stream. */
static int usb_sound(svc_core *S)
{
    uint8_t b[2048];
    uint32_t fmt, rate;
    int r = S->os->uac_read(S->os->ctx, S->uac, b, sizeof b);
    if (r < 0 && S->os->uac_format(S->os->ctx, S->uac, &fmt, &rate) == CORE_OK)
        r = S->os->uac_read(S->os->ctx, S->uac, b, sizeof b);      /* the first read after a change always fails */
    return r > 0;
}

static void usb_tick(svc_core *S)
{
    int tell = 0;
    if (S->st.usb_mode != USB_DAC || S->usb_busy || !S->st.usb_connected) {
        svc_live_stop_usb(S);
        return;
    }
    if (S->now < S->uac_poll) { svc_wake_at(S, S->uac_poll); return; }
    S->uac_poll = S->now + 250;                    /* only while we are a DAC, so on the computer's power */
    pthread_mutex_lock(&S->mu);
    if (!S->uac_lent) {
        if (S->uac < 0) S->uac = S->os->uac_open(S->os->ctx);
        if (S->uac >= 0 && (!S->uac_told || S->now - S->uac_told > TOLD_MS) && usb_sound(S)) {
            S->uac_told = S->now;
            tell = 1;
        }
    }
    pthread_mutex_unlock(&S->mu);
    if (tell) tell_live(S, LIVE_USB);
    svc_wake_at(S, S->uac_poll);
}

void svc_on_airplay(svc_core *S, int fd)
{
    pthread_mutex_lock(&S->mu);
    int old = S->air_fd;
    S->air_fd = fd;
    S->air_told = 0;
    pthread_mutex_unlock(&S->mu);
    if (old >= 0) close(old);
}

/* shairport sends "AIRPLAY:TITLE:<bytes>:<text>", each text over a connection of its own, in the order the phone has. */
void svc_on_air_text(svc_core *S, const char *t)
{
    static const char *const key[2] = { "AIRPLAY:TITLE:", "AIRPLAY:ARTIST:" };
    int which = svc_starts(t, key[0]) ? 0 : svc_starts(t, key[1]) ? 1 : -1;
    if (which < 0) return;
    const char *v = strchr(t + strlen(key[which]), ':');
    if (!v) return;
    S->now = S->os->now(S->os->ctx);
    pthread_mutex_lock(&S->mu);
    if (S->now - S->air_tag_at > TAG_GAP) memset(&S->tag[LIVE_AIRPLAY], 0, sizeof S->tag[0]);
    S->air_tag_at = S->now;
    if (which) svc_clean(S->tag[LIVE_AIRPLAY].artist, sizeof S->tag[0].artist, v + 1);
    else svc_clean(S->tag[LIVE_AIRPLAY].title, sizeof S->tag[0].title, v + 1);
    pthread_mutex_unlock(&S->mu);
}

static void air_tick(svc_core *S)
{
    int tell = 0, dead = -1;
    pthread_mutex_lock(&S->mu);
    if (S->air_fd >= 0) {
        uint8_t b;
        ssize_t r = recv(S->air_fd, &b, 1, MSG_PEEK | MSG_DONTWAIT);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) { dead = S->air_fd; S->air_fd = -1; }
        else if (r > 0 && (!S->air_told || S->now - S->air_told > TOLD_MS)) { S->air_told = S->now; tell = 1; }
    }
    pthread_mutex_unlock(&S->mu);
    if (dead >= 0) close(dead);
    if (tell) tell_live(S, LIVE_AIRPLAY);
}

static void tell_work(svc_core *S, svc_job *j) { j->rc = S->os->ask(S->os->ctx, SOCK_DMR_OUT, j->s1, NULL, 0, 1000); }

static void dlna_tick(svc_core *S)
{
    svc_job j = { .work = tell_work };
    pthread_mutex_lock(&S->mu);
    int fin = S->dl.finished, say = S->dl.say, dur = S->dl.dur && !S->dl.told ? S->dl.dur : 0;
    S->dl.finished = S->dl.say = 0;
    if (dur) S->dl.told = 1;
    /* dmrd takes up a next track on "play_finish", but without one it goes on saying PLAYING */
    if (fin) S->dl.stop_at = S->now + DL_NEXT_MS;
    else if (S->dl.stop_at && S->now >= S->dl.stop_at) { S->dl.stop_at = 0; say = 2; }
    if (say == 2) S->dl.on = 0;
    int go = S->dl.active && S->dl.on && !S->dl.paused && !fin && !say, pos = -1;
    if (go && S->now >= S->dl.pos_at) { pos = S->dl.pos; S->dl.pos_at = S->now + 1000; }
    int64_t next = go ? S->dl.pos_at : 0;
    if (S->dl.stop_at && (!next || S->dl.stop_at < next)) next = S->dl.stop_at;
    pthread_mutex_unlock(&S->mu);
    if (next) svc_wake_at(S, next);
    /* the remote shows this time; dmrd does not count by itself */
    if (pos >= 0) { snprintf(j.s1, sizeof j.s1, "set_position@%d@%d", pos, pos); svc_job_add(S, &j); }
    if (dur) { snprintf(j.s1, sizeof j.s1, "set_duration@%d", dur); svc_job_add(S, &j); }
    /* Until "play" comes dmrd says TRANSITIONING to the remote, and refuses pause and the next play. */
    if (say) { svc_copy(j.s1, sizeof j.s1, say == 1 ? "play" : "stop"); svc_job_add(S, &j); }
    if (fin) { svc_copy(j.s1, sizeof j.s1, "play_finish"); svc_job_add(S, &j); }
}

void svc_live_tick(svc_core *S)
{
    pthread_mutex_lock(&S->mu);
    int over = S->live_closed && !S->live_open && !S->live_pending;
    S->live_closed = 0;
    pthread_mutex_unlock(&S->mu);
    if (over) svc_event_out(S, SVC_EV_LIVE, LIVE_NONE, NULL);
    usb_tick(S);
    air_tick(S);
    dlna_tick(S);
}

void svc_on_dmr(svc_core *S, const char *t, char *reply, size_t cap)
{
    int start = 0;
    if (cap) reply[0] = 0;
    S->now = S->os->now(S->os->ctx);
    pthread_mutex_lock(&S->mu);
    if (svc_starts(t, "set_uri:")) {
        S->dl.stop_at = S->dl.pos_at = 0;
        S->dl.url[0] = 0;
        if (strlen(t + 8) < sizeof S->dl.url) svc_copy(S->dl.url, sizeof S->dl.url, t + 8);
        svc_live_drop(S);                          /* the old track ends here */
        S->dl.pos = S->dl.dur = S->dl.paused = S->dl.told = S->dl.say = 0;
        S->dl.seek = -1;
        memset(&S->tag[LIVE_DLNA], 0, sizeof S->tag[0]);           /* its "set_meta" come after it */
        start = S->dl.url[0] && S->dl.on && !S->dl.asked;       /* while one plays, dmrd sends no "play" for the new one */
    } else if (svc_starts(t, "set_meta:title:")) {
        svc_clean(S->tag[LIVE_DLNA].title, sizeof S->tag[0].title, t + 15);
    } else if (svc_starts(t, "set_meta:artist:")) {
        svc_clean(S->tag[LIVE_DLNA].artist, sizeof S->tag[0].artist, t + 16);
    } else if (svc_starts(t, "play")) {
        start = S->dl.url[0] && !S->dl.active && !S->dl.asked;
        S->dl.paused = 0;
        S->dl.on = 1;
    } else if (svc_starts(t, "pause")) {
        S->dl.paused = 1;
        S->dl.on = 0;
    } else if (svc_starts(t, "stop")) {
        svc_live_drop(S);
        S->dl.paused = S->dl.on = S->dl.asked = 0;
        S->dl.stop_at = 0;
        S->dl.pos = 0;
    } else if (svc_starts(t, "seek@")) {
        long s = svc_num(t + 5, -1);
        if (s >= 0 && s < 360000) S->dl.seek = s;
    } else if (svc_starts(t, "get_position_info")) {
        snprintf(reply, cap, "%d@%d", (int)S->dl.pos, (int)S->dl.dur);
    } else if (svc_starts(t, "get_volume")) {
        snprintf(reply, cap, "%d", (int)cfg_get(CFG_VOLUME));
    }
    if (start) S->dl.asked = 1;
    pthread_mutex_unlock(&S->mu);
    if (start) tell_live(S, LIVE_DLNA);
    else svc_kick();                               /* the time goes on, or stops */
}

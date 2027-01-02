/* output.c - the volume safety state machine (docs/design/CORE-SPEC.md, section 4).
 *
 * This is the only code that changes volume, port or stream state. Two locks:
 *   io   the stream: sink, parameters, counters. The audio thread holds it while it works, at most
 *        one sink call (20 ms) or one pause (10 ms) past a request to stop.
 *   mix  the DAC's volume. Held for single register writes and for a port change, never while
 *        sound is written. Changing the volume needs only this one.
 * Order: io before mix. A stop first raises halt_pending, then writes the quiet volume (mix), then
 * takes io. Nothing may make the volume louder while halt_pending is up: every such write looks at
 * it under mix. */
#define _GNU_SOURCE
#include "out_extra.h"
#include "out_internal.h"
#include "out_kern.h"

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define TICK_US      10000
#define STEP_UP      8          /* register steps per tick, 4 dB */
#define SETTLE_MS    150
#define AGAIN_US     50000      /* after a start, write the volume again this often ... */
#define AGAIN_FOR_US 1000000    /* ... for this long, in case the kernel's unmute job is late ... */
#define AGAIN_SLOW_US 1000000   /* ... and this often for as long as it plays */
#define FADE_MS      50
#define STUCK_US     2000000    /* a sink that takes nothing for this long has failed */
#define GAIN_BLOCK   64         /* frames between two points of the digital gain */
#define UNITY        0x80000000u

struct output {
    pthread_mutex_t io, mix;
    pthread_cond_t  resumed;             /* with io: halt_pending went back to 0 */
    atomic_int      halt_pending, state, port;
    atomic_uint     underruns;
    atomic_int      dig_l, dig_r;        /* attenuation the digital gain moves to */
    atomic_int      dop;                 /* a stream that can carry no volume runs or is about to, on a digital port */

    /* set once */
    const out_mixer_ops *mx;
    const out_sink_ops  *test_sink;
    char     test_target[CORE_PATH];
    int      settle_ms, raw;
    uint32_t gain[257];                  /* Q31 by attenuation step. 255 and up: silence */

    /* under mix */
    void    *mx_st;
    int      mx_ok;
    int      percent, high, balance, filter;
    int      cur_l, cur_r, tgt_l, tgt_r;
    int      live;                       /* the register follows tgt */
    int64_t  last_up;                    /* when it last got louder */

    /* under io */
    const out_sink_ops *sk;
    void       *sk_st;
    int         active;                  /* the sink may hold a running stream */
    out_params  want, got;
    int64_t     t_start;
    int64_t     again_at;                /* when to repeat the volume, 0: never */
    int         late_ramp;
    int64_t     run_frames, max_heard, call_base;
    int         pad;                     /* silence after the sound */
    int         fade_pos, fade_len;
    int64_t     pos_l, pos_r;            /* digital attenuation now, Q16 steps */
    unsigned    dop_odd;
    int32_t     work[OUT_CHUNK * 2];
};

static int is_digital(core_port p) { return p == PORT_SPDIF || p == PORT_USB_DAC || p == PORT_BLUETOOTH; }
static int is_analog(core_port p)  { return p == PORT_HEADPHONE || p == PORT_LINEOUT || p == PORT_BALANCED; }
static int virtual_sink(const out_sink_ops *s) { return s == &out_sink_wav || s == &out_sink_null; }
static int64_t now_us(void) { return out_kern_cur->now_us(); }
static core_port cur_port(const output *o) { return (core_port)atomic_load(&o->port); }
static void set_state(output *o, out_state s) { atomic_store(&o->state, (int)s); }

/* ---- what fits ----------------------------------------------------------- */
static atomic_uint usb_rates;            /* from the descriptor, read at out_route */

/* out_rates[]: bit 0 is 32000, then 44.1 and 48 kHz multiples take turns. */
#define RATES_441 0x0aau
#define RATES_48  0x154u

uint32_t out_pick_rate(core_port port, uint32_t rate)
{
    uint32_t allow, set, top = 0;
    int i;

    switch (port) {
    case PORT_SPDIF:     allow = 0x7f; break;             /* stock limit 192 kHz */
    case PORT_BLUETOOTH: allow = 0x06; break;
    case PORT_USB_DAC:   allow = atomic_load(&usb_rates); if (!allow) allow = 0x06; break;
    default:             allow = 0x1ff; break;
    }
    for (i = 0; i < OUT_NRATES; i++)
        if (out_rates[i] == rate && (allow >> i & 1)) return rate;
    set = allow & (rate != 0 && rate % 11025 == 0 ? RATES_441 : RATES_48);
    if (!set) set = allow & (RATES_441 | RATES_48);
    if (!set) return 32000;                               /* 32000 otherwise only for itself */
    for (i = 1; i < OUT_NRATES; i++) {
        if (!(set >> i & 1)) continue;
        top = out_rates[i];
        if (top >= rate) break;
    }
    return top;
}

static int rate_ok(core_port port, uint32_t rate)
{
    return rate != 0 && out_pick_rate(port, rate) == rate;
}

int out_dsd_ok(core_port port, out_mode mode, uint32_t dsd_rate)
{
    if (mode == OUT_PCM) return 1;
    if (mode != OUT_DOP) return 0;                        /* native: not before device check D1 */
    if (dsd_rate != 2822400 && dsd_rate != 5644800) return 0;
    if (port == PORT_OFF || port == PORT_BLUETOOTH || (unsigned)port >= PORT_COUNT) return 0;
    return rate_ok(port, dsd_rate / 16);
}

/* ---- volume ---------------------------------------------------------------- */

/* mix held. Quiet register, and nobody may raise it until it is live again. */
static int quiet(output *o)
{
    o->live = 0;
    o->cur_l = o->cur_r = OUT_ATT_QUIET;
    return o->mx_ok ? o->mx->set_att(o->mx_st, OUT_ATT_QUIET, OUT_ATT_QUIET) : CORE_OK;
}

/* mix held. Works out where the volume should be. */
static void retarget(output *o)
{
    core_port p = cur_port(o);
    int l, r;
    if (p == PORT_LINEOUT) {
        l = r = OUT_ATT_LINE;
    } else {
        l = r = out_volume_att(o->percent, o->high);
        if (o->balance < 0) r -= 2 * o->balance;
        else l += 2 * o->balance;
        if (l > OUT_ATT_QUIET) l = OUT_ATT_QUIET;
        if (r > OUT_ATT_QUIET) r = OUT_ATT_QUIET;
    }
    atomic_store(&o->dig_l, l);
    atomic_store(&o->dig_r, r);
    o->tgt_l = is_digital(p) ? OUT_ATT_QUIET : l;
    o->tgt_r = is_digital(p) ? OUT_ATT_QUIET : r;
}

static int toward(int cur, int tgt, int may_rise, int *rose)
{
    if (tgt >= cur) return tgt;
    if (!may_rise) return cur;
    *rose = 1;
    return tgt > cur - STEP_UP ? tgt : cur - STEP_UP;
}

/* mix held. One step: quieter at once, louder by one tick's worth. 1: arrived, 0: more to do. */
static int vol_step(output *o)
{
    int64_t t = now_us();
    int rose = 0, l, r, e;
    int may = o->raw || t - o->last_up >= TICK_US;
    l = toward(o->cur_l, o->tgt_l, may, &rose);
    r = toward(o->cur_r, o->tgt_r, may, &rose);
    if (l != o->cur_l || r != o->cur_r) {
        e = o->mx_ok ? o->mx->set_att(o->mx_st, l, r) : CORE_OK;
        if (e < 0) return e;
        o->cur_l = l;
        o->cur_r = r;
        if (rose) o->last_up = now_us();     /* after the write, which may have taken long */
    }
    return l == o->tgt_l && r == o->tgt_r;
}

/* ---- stopping -------------------------------------------------------------- */

/* io held. The quiet volume was written already; qerr is how that went. */
static void stop_stream(output *o, out_state final, int qerr)
{
    if (o->active && o->sk->drop(o->sk_st) < 0) final = OUT_FAULT;
    o->active = 0;
    atomic_store(&o->dop, 0);
    if (qerr < 0) {
        final = OUT_FAULT;
        pthread_mutex_lock(&o->mix);
        if (o->mx_ok && quiet(o) < 0) (void)o->mx->set_port(o->mx_st, PORT_OFF);
        pthread_mutex_unlock(&o->mix);
    }
    if (final == OUT_FAULT && o->sk) {
        o->sk->close(o->sk_st);
        o->sk = NULL;
        o->sk_st = NULL;
    }
    if (atomic_load(&o->state) != OUT_FAULT) set_state(o, final);
}

/* io held, audio thread. Quiet, stop, and hand the error on. */
static int fail(output *o, out_state final, int err)
{
    int q;
    pthread_mutex_lock(&o->mix);
    q = quiet(o);
    pthread_mutex_unlock(&o->mix);
    stop_stream(o, final, q);
    return err;
}

/* io held, audio thread. Sleeps until whoever asked for the stop has finished it. */
static int yield_to_halt(output *o)
{
    while (atomic_load(&o->halt_pending) != 0) pthread_cond_wait(&o->resumed, &o->io);
    return CORE_ERR_CANCEL;
}

/* Control side. On return io is held, the volume is quiet, and the audio thread is out of the way.
 * end_stop() lets it go on. */
static int begin_stop(output *o)
{
    int q;
    atomic_fetch_add(&o->halt_pending, 1);
    pthread_mutex_lock(&o->mix);
    q = quiet(o);
    pthread_mutex_unlock(&o->mix);
    pthread_mutex_lock(&o->io);
    return q;
}

static void end_stop(output *o)
{
    if (atomic_fetch_sub(&o->halt_pending, 1) == 1) pthread_cond_broadcast(&o->resumed);
    pthread_mutex_unlock(&o->io);
}

/* ---- feeding the sink ------------------------------------------------------ */

static int volume_service(output *o);

/* io held. All n frames, or an error. sound: count them as music. */
static int feed(output *o, const void *frames, int n, int sound, int *taken)
{
    const uint8_t *p = frames;
    int64_t last = now_us();
    *taken = 0;
    while (n > 0) {
        int r;
        if (atomic_load(&o->halt_pending)) return CORE_ERR_CANCEL;
        r = o->sk->write(o->sk_st, p, n);
        if (r < 0) return r;
        if (r > n) return CORE_ERR_NOENT;
        if (r == 0) {
            if (now_us() - last > STUCK_US) return CORE_ERR_TIMEOUT;
            if (atomic_load(&o->state) == OUT_RUNNING && (r = volume_service(o)) < 0) return r;
            continue;
        }
        last = now_us();
        p += r * 8;
        n -= r;
        *taken += r;
        if (sound) o->run_frames += r;
    }
    return CORE_OK;
}

/* Silence in the stream's own language: zeros, or the DSD idle pattern. */
static void fill_idle(output *o, int32_t *b, int n)
{
    int i;
    if (o->got.mode == OUT_PCM) {
        memset(b, 0, (size_t)n * 8);
    } else if (o->got.mode == OUT_DOP) {
        for (i = 0; i < n; i++) {
            uint32_t v = (o->dop_odd++ & 1 ? 0xfa000000u : 0x05000000u) | 0x696900u;
            b[i * 2] = b[i * 2 + 1] = (int32_t)v;
        }
    } else {
        memset(b, 0x69, (size_t)n * 8);
    }
}

static int feed_idle(output *o, int n)
{
    int taken, r;
    while (n > 0) {
        int c = n < OUT_CHUNK ? n : OUT_CHUNK;
        fill_idle(o, o->work, c);
        r = feed(o, o->work, c, 0, &taken);
        if (r < 0) return r;
        n -= c;
    }
    return CORE_OK;
}

/* ---- the safe start --------------------------------------------------------- */

typedef struct silence { int64_t sent; int ticks; } silence;

/* One tick of waiting with silence flowing. Keeps between one and two and a half periods queued. */
static int tick(output *o, silence *s)
{
    int64_t goal;
    int period = (int)o->got.period_frames, d, r;
    if (atomic_load(&o->halt_pending)) return CORE_ERR_CANCEL;
    s->ticks++;
    goal = (int64_t)s->ticks * TICK_US * o->got.rate / 1000000 + period + period / 2;
    if (!virtual_sink(o->sk)) {
        d = o->sk->delay(o->sk_st);
        if (d < 0) return d;
        if (d < period && goal < s->sent + period / 2) goal = s->sent + period / 2;
    }
    if (goal > s->sent) {
        int n = (int)((goal - s->sent + 1) & ~(int64_t)1);   /* even: keeps the DoP marker order */
        r = feed_idle(o, n);
        if (r < 0) return r;
        s->sent += n;
    }
    out_kern_cur->sleep_us(TICK_US);
    return CORE_OK;
}

/* io held, sink open, nothing running. CORE_OK: RUNNING, volume in place. Errors leave it quiet and
 * stopped. CORE_ERR_IO: this thread got no time and the silence ran dry; may be tried again. */
static int arm(output *o)
{
    silence s = { 0, 0 };
    out_params p = o->want;
    int r, done;

    set_state(o, OUT_ARMING);
    pthread_mutex_lock(&o->mix);
    r = o->mx_ok || !is_analog(cur_port(o)) ? quiet(o) : CORE_ERR_UNSAFE;
    pthread_mutex_unlock(&o->mix);
    if (r < 0) return fail(o, OUT_FAULT, r);

    o->active = 1;
    r = o->sk->configure(o->sk_st, &p);
    if (r < 0) return fail(o, r == CORE_ERR_UNSUPP ? OUT_CLOSED : OUT_FAULT, r);
    o->got = p;
    o->run_frames = o->max_heard = o->call_base = 0;
    o->pad = 0;
    o->dop_odd = 0;
    o->late_ramp = 0;
    o->fade_pos = 0;
    o->fade_len = o->raw || p.mode != OUT_PCM ? 0 : (int)(p.rate * FADE_MS / 1000);

    if (!o->raw) {
        r = feed_idle(o, (int)p.period_frames * 2);          /* this starts the stream */
        s.sent = (int64_t)p.period_frames * 2;
        o->t_start = now_us();
        o->again_at = o->t_start + AGAIN_US;
        set_state(o, OUT_SETTLING);
        /* The unmute job may come at any moment in here and set the loudest volume. Nothing but
         * silence flows, and the quiet volume goes out again every tick. */
        while (r >= 0) {
            int64_t t = now_us();      /* before the write: nothing that lands in time is missed */
            pthread_mutex_lock(&o->mix);
            r = atomic_load(&o->halt_pending) ? CORE_ERR_CANCEL : quiet(o);
            pthread_mutex_unlock(&o->mix);
            if (r < 0 || t - o->t_start >= (int64_t)o->settle_ms * 1000) break;
            r = tick(o, &s);
        }
        if (r < 0) goto out;
    } else {
        o->t_start = now_us();
        o->again_at = 0;
    }

    if (p.mode != OUT_PCM && !is_digital(cur_port(o)) && !o->raw) {
        o->late_ramp = 1;       /* DSD cannot be faded: the register does it once the sound is there */
    } else {
        for (done = 0; !done;) {
            pthread_mutex_lock(&o->mix);
            r = atomic_load(&o->halt_pending) ? CORE_ERR_CANCEL : vol_step(o);
            if (r == 1) { o->live = 1; done = 1; }
            pthread_mutex_unlock(&o->mix);
            if (r >= 0 && !done && !o->raw) r = tick(o, &s);
            if (r < 0) goto out;
        }
    }
    o->pos_l = (int64_t)atomic_load(&o->dig_l) << 16;        /* the fade covers this one */
    o->pos_r = (int64_t)atomic_load(&o->dig_r) << 16;
    set_state(o, OUT_RUNNING);
    return CORE_OK;
out:
    if (r == CORE_ERR_IO) atomic_fetch_add(&o->underruns, 1);
    return fail(o, r == CORE_ERR_CANCEL || r == CORE_ERR_IO ? OUT_CLOSED : OUT_FAULT, r);
}

int out_start(output *o, out_params *p)
{
    core_port port;
    int r;

    if (!o || !p || (unsigned)p->mode > OUT_DSD_NATIVE || (p->bits != 16 && p->bits != 24) ||
        p->period_frames > 65536 || p->periods > 127)
        return CORE_ERR_ARG;
    pthread_mutex_lock(&o->io);
    port = cur_port(o);
    if (atomic_load(&o->halt_pending)) { r = yield_to_halt(o); goto done; }
    if (!o->sk || port == PORT_OFF || atomic_load(&o->state) == OUT_FAULT) { r = CORE_ERR_STATE; goto done; }
    if (atomic_load(&o->state) == OUT_RUNNING) {
        if (p->mode == o->want.mode && p->rate == o->want.rate && p->bits == o->want.bits) {
            *p = o->got;
            r = CORE_OK;
            goto done;
        }
        (void)fail(o, OUT_CLOSED, 0);
        if (atomic_load(&o->state) == OUT_FAULT) { r = CORE_ERR_STATE; goto done; }
    }
    if (!rate_ok(port, p->rate)) { r = CORE_ERR_UNSUPP; goto done; }
    if (p->mode != OUT_PCM && !out_dsd_ok(port, p->mode, p->rate * 16)) { r = CORE_ERR_UNSUPP; goto done; }
    if (p->mode == OUT_DOP && is_digital(port)) {
        /* The flag first, then the look. out_set_volume writes the volume first and then looks at the
         * flag, so one of the two always sees the other. */
        atomic_store(&o->dop, 1);
        if (atomic_load(&o->dig_l) != 0 || atomic_load(&o->dig_r) != 0) { atomic_store(&o->dop, 0); r = CORE_ERR_UNSAFE; goto done; }
    }
    o->want = *p;
    if (is_digital(port) && !virtual_sink(o->sk)) {
        /* The volume of these ports is worked into the samples, so what is queued stays as loud as it
         * was. Half of the stock size: a turn down is heard after 0.19 s at most. */
        uint32_t most = out_default_period(p->rate) / (p->rate > 96000 ? 4 : 2);
        if (!o->want.period_frames || o->want.period_frames > most) o->want.period_frames = most;
        if (!o->want.periods || o->want.periods > 4) o->want.periods = 4;
    }
    r = arm(o);
    if (r == CORE_OK) *p = o->got;
    else if (r == CORE_ERR_CANCEL) r = yield_to_halt(o);
done:
    pthread_mutex_unlock(&o->io);
    return r;
}

/* ---- sound ------------------------------------------------------------------- */

static uint32_t gain_at(const output *o, int64_t pos)
{
    int i = (int)(pos >> 16);
    int64_t a, b;
    if (i >= OUT_ATT_QUIET) return 0;
    a = o->gain[i];
    b = o->gain[i + 1];
    return (uint32_t)(a + (((b - a) * (pos & 0xffff)) >> 16));
}

static int64_t slide(int64_t pos, int64_t tgt, int64_t up)
{
    if (tgt >= pos) return tgt;                /* quieter: within this block */
    return pos - up > tgt ? pos - up : tgt;
}

static int32_t mul31(int32_t x, int64_t g) { return (int32_t)(((int64_t)x * g) >> 31); }

/* Fade-in and digital volume. Returns in when there is nothing to do: the samples stay exact. */
static const int32_t *shape(output *o, const int32_t *in, int n)
{
    int digital = is_digital(cur_port(o));
    int64_t tl = 0, tr = 0;
    int i, done = 0;

    if (o->got.mode != OUT_PCM) {
        if (o->got.mode == OUT_DOP && digital && (atomic_load(&o->dig_l) || atomic_load(&o->dig_r))) {
            fill_idle(o, o->work, n);          /* no volume is possible, so it is silence */
            return o->work;
        }
        return in;
    }
    if (digital) {
        tl = (int64_t)atomic_load(&o->dig_l) << 16;
        tr = (int64_t)atomic_load(&o->dig_r) << 16;
    }
    if (o->fade_pos >= o->fade_len && (!digital || (tl == 0 && tr == 0 && o->pos_l == 0 && o->pos_r == 0)))
        return in;

    while (done < n) {
        int b = n - done < GAIN_BLOCK ? n - done : GAIN_BLOCK;
        int64_t gl = UNITY, gr = UNITY, dl = 0, dr = 0;
        const int32_t *s = in + done * 2;
        int32_t *d = o->work + done * 2;
        if (digital) {
            int64_t up = (int64_t)b * (STEP_UP * (1000000 / TICK_US)) * 65536 / o->got.rate;
            int64_t nl = slide(o->pos_l, tl, up), nr = slide(o->pos_r, tr, up);
            gl = gain_at(o, o->pos_l);
            gr = gain_at(o, o->pos_r);
            dl = ((int64_t)gain_at(o, nl) - gl) / b;
            dr = ((int64_t)gain_at(o, nr) - gr) / b;
            o->pos_l = nl;
            o->pos_r = nr;
            if (dl == 0) gl = gain_at(o, nl);
            if (dr == 0) gr = gain_at(o, nr);
        }
        for (i = 0; i < b; i++) {
            int32_t l = s[i * 2], r = s[i * 2 + 1];
            if (o->fade_pos < o->fade_len) {
                int64_t f = ((int64_t)o->fade_pos++ << 31) / o->fade_len;
                l = mul31(l, f);
                r = mul31(r, f);
            }
            if (digital) {
                l = mul31(l, gl);
                r = mul31(r, gr);
                gl += dl;
                gr += dr;
            }
            d[i * 2] = l;
            d[i * 2 + 1] = r;
        }
        done += b;
    }
    return o->work;
}

/* io held. Between writes: repeat the volume in case the kernel's unmute job ran late, and raise it
 * for DSD. Skipped when the control side is busy with the volume: that is a write too. */
static int volume_service(output *o)
{
    int r = CORE_OK, due;
    int64_t t;
    if (!o->again_at && !o->late_ramp) return CORE_OK;
    t = now_us();
    due = o->again_at != 0 && t >= o->again_at;
    if (!due && !o->late_ramp) return CORE_OK;
    if (o->late_ramp && !due) {
        int d = o->sk->delay(o->sk_st);
        if (d < 0) return d;
        if (d >= o->run_frames) return CORE_OK;              /* still the leading silence */
    }
    if (pthread_mutex_trylock(&o->mix) != 0) return CORE_OK;
    if (atomic_load(&o->halt_pending)) {
        r = CORE_ERR_CANCEL;
    } else {
        if (due) {
            if (o->mx_ok) r = o->mx->set_att(o->mx_st, o->cur_l, o->cur_r);
            o->again_at = t + (t - o->t_start < AGAIN_FOR_US ? AGAIN_US : AGAIN_SLOW_US);
        }
        if (r >= 0 && o->late_ramp && o->sk->delay(o->sk_st) < o->run_frames) {
            r = vol_step(o);
            if (r == 1) { o->live = 1; o->late_ramp = 0; }
        }
        if (r < 0) (void)quiet(o);           /* here, so that nobody turns it up before the stream is stopped */
    }
    pthread_mutex_unlock(&o->mix);
    return r < 0 ? r : CORE_OK;
}

int out_write(output *o, const void *frames, int n)
{
    const uint8_t *in = frames;
    int done = 0, r = CORE_OK;

    if (!o || n < 0 || (!frames && n > 0)) return CORE_ERR_ARG;
    pthread_mutex_lock(&o->io);
    if (atomic_load(&o->halt_pending)) { r = yield_to_halt(o); goto done; }
    if (atomic_load(&o->state) != OUT_RUNNING) { r = CORE_ERR_STATE; goto done; }
    o->call_base = o->run_frames;

    while (done < n) {
        int c = n - done < OUT_CHUNK ? n - done : OUT_CHUNK, taken = 0;
        const void *b = in + (size_t)done * 8;
        if (o->late_ramp && c > 256) c = 256;                /* come back often enough to raise it */
        r = volume_service(o);
        /* After a stop the caller may go on with either marker. Two equal ones in a row can make a DAC
         * drop out of DSD, so one idle frame goes between. */
        if (r >= 0 && done == 0 && o->got.mode == OUT_DOP && !o->raw &&
            (((const int32_t *)frames)[0] < 0) != (int)(o->dop_odd & 1))
            r = feed_idle(o, 1);
        if (r >= 0) {
            b = shape(o, b, c);
            r = feed(o, b, c, 1, &taken);
        }
        done += taken;
        if (r == CORE_ERR_CANCEL) { r = yield_to_halt(o); break; }
        if (r == CORE_ERR_IO) {
            /* The stream ran dry, so all that was taken has been heard. Only a full safe start may
             * follow, because a restart also triggers the kernel's unmute job. The caller fills its
             * own buffer first and then calls out_start. */
            atomic_fetch_add(&o->underruns, 1);
            r = fail(o, OUT_CLOSED, r);
            break;
        }
        if (r < 0) { r = fail(o, OUT_FAULT, r); break; }
    }
    if (r >= 0) o->call_base = o->run_frames;
    if (r >= 0 && o->got.mode == OUT_DOP && n > 0)           /* go on with the other marker */
        o->dop_odd = ((const int32_t *)frames)[(n - 1) * 2] > 0 ? 1 : 0;
done:
    pthread_mutex_unlock(&o->io);
    return r < 0 ? r : n;
}

/* io held. Frames of sound that were played. Never goes back while a stream runs. */
static int64_t heard(output *o)
{
    int64_t h;
    int d = o->active ? o->sk->delay(o->sk_st) : 0;
    if (d < 0) d = 0;
    h = o->run_frames + o->pad - d;
    if (h > o->run_frames) h = o->run_frames;
    if (h < o->max_heard) h = o->max_heard;
    o->max_heard = h;
    return h;
}

int out_delay(output *o)
{
    int d = 0;
    if (!o) return CORE_ERR_ARG;
    pthread_mutex_lock(&o->io);
    if (atomic_load(&o->state) == OUT_RUNNING) d = (int)(o->run_frames - heard(o));
    pthread_mutex_unlock(&o->io);
    return d;
}

int out_finish(output *o)
{
    int r;
    int64_t end;
    if (!o) return CORE_ERR_ARG;
    pthread_mutex_lock(&o->io);
    if (atomic_load(&o->halt_pending)) { r = yield_to_halt(o); goto done; }
    if (atomic_load(&o->state) != OUT_RUNNING) { r = CORE_ERR_STATE; goto done; }
    if (!o->raw) {
        /* Silence behind the sound: the last part-filled period gets played, and the stream does
         * not run dry while the tail is still sounding. */
        r = feed_idle(o, (int)o->got.period_frames * 2);
        if (r == CORE_ERR_IO) r = CORE_OK;                   /* it ran dry, so all was heard */
        else if (r >= 0) o->pad = (int)o->got.period_frames * 2;
        end = now_us() + (int64_t)o->got.period_frames * (o->got.periods + 4) * 1000000 / o->got.rate + 1000000;
        while (r >= 0 && heard(o) < o->run_frames) {
            if (atomic_load(&o->halt_pending)) { r = CORE_ERR_CANCEL; break; }
            if (now_us() > end) { r = CORE_ERR_TIMEOUT; break; }
            r = volume_service(o);
            out_kern_cur->sleep_us(TICK_US);
        }
        if (r >= 0) out_kern_cur->sleep_us(TICK_US);         /* the DAC's own delay */
    } else {
        r = o->sk->drain(o->sk_st);
    }
    if (r == CORE_ERR_CANCEL) { r = yield_to_halt(o); goto done; }
    r = fail(o, r < 0 ? OUT_FAULT : OUT_CLOSED, r);
    if (r >= 0) r = atomic_load(&o->state) == OUT_FAULT ? CORE_ERR_IO : CORE_OK;
done:
    pthread_mutex_unlock(&o->io);
    return r;
}

/* ---- control side --------------------------------------------------------------- */

static int halt(output *o, out_state final, int *unheard)
{
    int q;
    int64_t t = now_us(), left = 0;
    q = begin_stop(o);
    if (o->active) {
        /* What ran out between the quiet volume and now was not heard. */
        left = o->call_base - (heard(o) - (now_us() - t) * o->got.rate / 1000000);
        if (left < 0) left = 0;
        if (left > o->call_base) left = o->call_base;
    }
    stop_stream(o, final, q);
    o->run_frames = o->max_heard = o->call_base = 0;
    o->pad = 0;
    if (unheard) *unheard = (int)left;
    q = atomic_load(&o->state) == OUT_FAULT ? CORE_ERR_IO : CORE_OK;
    end_stop(o);
    return q;
}

int out_halt(output *o, int *unheard)
{
    if (unheard) *unheard = 0;
    return o ? halt(o, OUT_CLOSED, unheard) : CORE_ERR_ARG;
}

int out_set_volume(output *o, int percent, int high_gain, int balance)
{
    int r = CORE_OK;
    if (!o) return CORE_ERR_ARG;
    if (balance < -10) balance = -10;
    if (balance > 10) balance = 10;

    pthread_mutex_lock(&o->mix);
    o->percent = percent;
    o->high = high_gain != 0;
    o->balance = balance;
    retarget(o);
    while (o->live) {
        r = vol_step(o);
        if (r != 0) break;
        pthread_mutex_unlock(&o->mix);       /* a stop or a newer volume gets in between two steps */
        out_kern_cur->sleep_us(TICK_US);
        pthread_mutex_lock(&o->mix);
    }
    if (r < 0) (void)quiet(o);               /* before anybody else gets the lock and turns it up */
    pthread_mutex_unlock(&o->mix);
    if (r < 0) { (void)halt(o, OUT_FAULT, NULL); return r; }

    /* Never io here: the audio thread holds it nearly all the time while it plays, and on one core the
     * volume would wait for seconds. */
    if (atomic_load(&o->dop) && (atomic_load(&o->dig_l) || atomic_load(&o->dig_r))) return CORE_ERR_UNSAFE;
    return CORE_OK;
}

int out_set_filter(output *o, int choice)
{
    int r = CORE_OK;
    if (!o || choice < 0 || choice > 7) return CORE_ERR_ARG;
    pthread_mutex_lock(&o->mix);
    o->filter = choice;
    if (o->mx_ok) r = o->mx->set_filter(o->mx_st, choice);
    pthread_mutex_unlock(&o->mix);
    return r;
}

static int open_sink(output *o, core_port port, const char *target)
{
    char usb[8];
    int r;
    if (port == PORT_OFF) return CORE_OK;
    if (o->test_sink) {
        o->sk = o->test_sink;
        target = o->test_target[0] ? o->test_target : NULL;
        if (port == PORT_USB_DAC) atomic_store(&usb_rates, 0x1ff);
    } else if (port == PORT_BLUETOOTH) {
        o->sk = &out_sink_bt;
    } else if (port == PORT_USB_DAC) {
        int card = out_alsa_find_usb();
        uint32_t rates;
        if (card < 0) return CORE_ERR_NOENT;
        snprintf(usb, sizeof usb, "%d,0", card);
        target = usb;
        rates = out_alsa_probe_rates(target);
        if (!rates) return CORE_ERR_UNSUPP;
        atomic_store(&usb_rates, rates);
        o->sk = &out_sink_alsa;
    } else {
        o->sk = &out_sink_alsa;
        target = port == PORT_SPDIF ? "1,0" : "0,0";
    }
    r = o->sk->open(&o->sk_st, target);
    if (r < 0) { o->sk = NULL; o->sk_st = NULL; }
    return r;
}

int out_route(output *o, core_port port, const char *target)
{
    int r, q;
    if (!o || (unsigned)port >= PORT_COUNT) return CORE_ERR_ARG;
    if (port == PORT_BLUETOOTH && !o->test_sink && !out_bt_addr_ok(target)) return CORE_ERR_ARG;

    q = begin_stop(o);
    stop_stream(o, OUT_CLOSED, q);
    if (o->sk) { o->sk->close(o->sk_st); o->sk = NULL; o->sk_st = NULL; }
    o->run_frames = o->max_heard = o->call_base = 0;
    o->pad = 0;

    pthread_mutex_lock(&o->mix);
    atomic_store(&o->port, (int)port);
    r = CORE_OK;
    if (o->mx_ok) {
        r = quiet(o);                        /* before the switch: never skip it */
        if (r >= 0) {
            r = o->mx->set_port(o->mx_st, port);
            q = quiet(o);                    /* the ES9219 comes out of a switch at full level */
            if (r >= 0) r = q;
        }
        if (r >= 0) r = o->mx->set_filter(o->mx_st, o->filter);
    } else if (is_analog(port) || port == PORT_SPDIF) {
        r = CORE_ERR_UNSAFE;
    }
    pthread_mutex_unlock(&o->mix);
    if (r >= 0) r = open_sink(o, port, target);

    pthread_mutex_lock(&o->mix);
    if (r < 0) {
        atomic_store(&o->port, (int)PORT_OFF);
        if (o->mx_ok) { (void)quiet(o); (void)o->mx->set_port(o->mx_st, PORT_OFF); }
    }
    retarget(o);
    pthread_mutex_unlock(&o->mix);
    set_state(o, r < 0 ? OUT_FAULT : OUT_CLOSED);
    end_stop(o);
    return r;
}

/* ---- life ------------------------------------------------------------------------ */

output *out_new(const out_config *c)
{
    output *o;
    double g = (double)UNITY;
    int i;

    if (c && c->settle_ms < 0 && !(c->settle_ms == OUT_SETTLE_NONE && virtual_sink(c->test_sink))) return NULL;
    if (c && c->test_target && strlen(c->test_target) >= CORE_PATH) return NULL;
    o = calloc(1, sizeof *o);
    if (!o) return NULL;
    (void)mlock(o, sizeof *o);                  /* no page fault while playing; fine if refused */
    if (pthread_mutex_init(&o->io, NULL) != 0) { free(o); return NULL; }
    if (pthread_mutex_init(&o->mix, NULL) != 0) { pthread_mutex_destroy(&o->io); free(o); return NULL; }
    if (pthread_cond_init(&o->resumed, NULL) != 0) {
        pthread_mutex_destroy(&o->io);
        pthread_mutex_destroy(&o->mix);
        free(o);
        return NULL;
    }
    o->mx = c && c->mixer ? c->mixer : &out_mixer_es9218;
    o->test_sink = c ? c->test_sink : NULL;
    if (c && c->test_target) strcpy(o->test_target, c->test_target);
    o->raw = c && c->settle_ms == OUT_SETTLE_NONE;
    o->settle_ms = c && c->settle_ms > 0 ? (c->settle_ms > 2000 ? 2000 : c->settle_ms) : SETTLE_MS;
    for (i = 0; i < OUT_ATT_QUIET; i++) {       /* 0.5 dB a step */
        o->gain[i] = (uint32_t)(g + 0.5);
        g *= 0.94406087628592338036;
    }
    o->percent = 0;
    o->filter = 2;
    o->last_up = now_us() - TICK_US;
    atomic_store(&o->port, (int)PORT_OFF);
    set_state(o, OUT_CLOSED);
    o->mx_ok = o->mx->open(&o->mx_st) >= 0;
    (void)quiet(o);
    retarget(o);
    return o;
}

void out_free(output *o)
{
    if (!o) return;
    (void)out_route(o, PORT_OFF, NULL);
    if (o->mx_ok) o->mx->close(o->mx_st);
    pthread_cond_destroy(&o->resumed);
    pthread_mutex_destroy(&o->mix);
    pthread_mutex_destroy(&o->io);
    free(o);
}

out_state out_get_state(const output *o) { return o ? (out_state)atomic_load(&o->state) : OUT_CLOSED; }
core_port out_get_port(const output *o)  { return o ? cur_port(o) : PORT_OFF; }
uint32_t  out_underruns(const output *o) { return o ? atomic_load(&o->underruns) : 0; }

/* ---- when the program dies --------------------------------------------------------- */

void out_emergency_quiet(void)
{
    out_mixer_emergency();
    out_alsa_emergency_drop();
}

/* SIGXCPU: the kernel sends it to a real-time thread that runs for 3 s without a pause. */
static const int guard_sig[] = { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP,
                                 SIGSYS, SIGXCPU };
#define GUARDS (int)(sizeof guard_sig / sizeof *guard_sig)
static struct sigaction guard_old[sizeof guard_sig / sizeof *guard_sig];

static void on_signal(int sig)
{
    int i;
    out_emergency_quiet();
    for (i = 0; i < GUARDS; i++)
        if (guard_sig[i] == sig) { sigaction(sig, &guard_old[i], NULL); break; }
    raise(sig);          /* delivered as it was before, once this handler returns */
}

int out_install_guard(void)
{
    static atomic_flag once = ATOMIC_FLAG_INIT;
    struct sigaction sa;
    int i;
    if (atomic_flag_test_and_set(&once)) return CORE_OK;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sa.sa_flags = SA_ONSTACK;
    sigfillset(&sa.sa_mask);
    for (i = 0; i < GUARDS; i++)
        if (sigaction(guard_sig[i], &sa, &guard_old[i]) != 0) return CORE_ERR_STATE;
    return CORE_OK;
}

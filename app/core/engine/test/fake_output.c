/* See fake_output.h. It also checks the rules the engine must keep: one audio thread, no write
 * before a start, no start with new parameters while running. */
#include "fake_output.h"
#include "eng_int.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct output {
    pthread_mutex_t m;
    double    speed;
    out_state st;
    core_port port;
    out_params p;
    int32_t  *log; int64_t n, cap;
    fake_run *run; int n_run, cap_run;
    int64_t   written;              /* in this run */
    double    t0;                   /* when the first frame of the run was heard, us */
    int       fail_after, fail_err, fail_start, fail_start_err, viol, halts;
    _Atomic uint32_t halt_gen;
    pthread_t audio; int have_audio;
    uint32_t  xruns;
};
static int allow_dop, allow_native;

static uint32_t ld_halt(output *o) { return atomic_load(&o->halt_gen); }

static double us(void) { return (double)eng_now_us(); }

output *fake_new(double speed)
{
    output *o = calloc(1, sizeof *o);
    pthread_mutex_init(&o->m, NULL);
    o->speed = speed;
    o->port = PORT_HEADPHONE;
    o->fail_after = -1;
    return o;
}
void out_free(output *o) { if (o) { pthread_mutex_destroy(&o->m); free(o->log); free(o->run); free(o); } }
void fake_allow_dsd(int dop, int native) { allow_dop = dop; allow_native = native; }
int64_t fake_heard(output *o, const int32_t **f) { int64_t n; pthread_mutex_lock(&o->m); *f = o->log; n = o->n; pthread_mutex_unlock(&o->m); return n; }
int fake_runs(output *o, const fake_run **r) { *r = o->run; return o->n_run; }
void fake_fail_write(output *o, int after, int err) { pthread_mutex_lock(&o->m); o->fail_after = after; o->fail_err = err; pthread_mutex_unlock(&o->m); }
void fake_fail_start(output *o, int times, int err) { pthread_mutex_lock(&o->m); o->fail_start = times; o->fail_start_err = err; pthread_mutex_unlock(&o->m); }
int fake_violations(const output *o) { return o->viol; }
int fake_halts(const output *o) { return o->halts; }
void fake_stall(output *o, int ms) { pthread_mutex_lock(&o->m); o->t0 -= ms * 1000.0; pthread_mutex_unlock(&o->m); }

static void viol(output *o, const char *what) { o->viol++; fprintf(stderr, "fake output: %s\n", what); }

static void who(output *o)
{
    if (!o->have_audio) { o->audio = pthread_self(); o->have_audio = 1; }
    else if (!pthread_equal(o->audio, pthread_self())) viol(o, "audio call from a second thread");
}

static int64_t delay(output *o)
{
    double played;
    if (o->speed <= 0 || o->st != OUT_RUNNING || !o->written) return 0;
    played = (us() - o->t0) * o->speed * o->p.rate / 1e6;
    if (played >= (double)o->written) return 0;
    return o->written - (int64_t)played;
}

int out_start(output *o, out_params *p)
{
    int r = CORE_OK;
    pthread_mutex_lock(&o->m);
    who(o);
    if (o->st == OUT_RUNNING) {
        if (p->rate != o->p.rate || p->mode != o->p.mode) viol(o, "new parameters while running");
    } else if (o->st == OUT_FAULT) {
        r = CORE_ERR_STATE;
    } else if (o->fail_start > 0) {
        o->fail_start--;
        o->st = OUT_FAULT;
        r = o->fail_start_err;
    } else {
        if (p->period_frames * p->periods == 0) viol(o, "no period");
        o->p = *p;
        o->st = OUT_RUNNING;
        o->written = 0;
        if (o->n_run == o->cap_run) { o->cap_run = o->cap_run * 2 + 8; o->run = realloc(o->run, (size_t)o->cap_run * sizeof *o->run); }
        o->run[o->n_run].p = *p;
        o->run[o->n_run++].at = o->n;
    }
    pthread_mutex_unlock(&o->m);
    return r;
}

static void wait_us(output *o, double t) { (void)o; if (t > 0) usleep((useconds_t)(t > 20000 ? 20000 : t < 50 ? 50 : t)); }

int out_write(output *o, const void *f, int n)
{
    uint32_t g = ld_halt(o);
    int64_t d;
    if (n <= 0) { pthread_mutex_lock(&o->m); viol(o, "empty write"); pthread_mutex_unlock(&o->m); return 0; }
    for (;;) {
        pthread_mutex_lock(&o->m);
        who(o);
        if (ld_halt(o) != g || o->st == OUT_CLOSED) { pthread_mutex_unlock(&o->m); return CORE_ERR_CANCEL; }
        if (o->st != OUT_RUNNING) { pthread_mutex_unlock(&o->m); return CORE_ERR_STATE; }
        if (o->fail_after == 0) { o->fail_after = -1; o->st = OUT_FAULT; pthread_mutex_unlock(&o->m); return o->fail_err; }
        d = delay(o);
        if (o->speed <= 0 || d + n <= (int64_t)(o->p.period_frames * o->p.periods) || d == 0) break;
        pthread_mutex_unlock(&o->m);
        wait_us(o, (double)(d + n - o->p.period_frames * o->p.periods) * 1e6 / (o->p.rate * o->speed));
    }
    if (o->fail_after > 0) o->fail_after--;
    if (o->speed > 0 && d == 0) {
        if (o->written) {            /* ran dry: as the real output, closed and the caller starts again */
            o->xruns++;
            o->st = OUT_CLOSED;
            pthread_mutex_unlock(&o->m);
            return CORE_ERR_IO;
        }
        o->t0 = us();
    }
    if (o->n + n > o->cap) { o->cap = (o->n + n) * 2; o->log = realloc(o->log, (size_t)o->cap * 8); }
    memcpy(o->log + 2 * o->n, f, (size_t)n * 8);
    o->n += n;
    o->written += n;
    pthread_mutex_unlock(&o->m);
    return n;
}

int out_finish(output *o)
{
    uint32_t g = ld_halt(o);
    for (;;) {
        int64_t d;
        pthread_mutex_lock(&o->m);
        who(o);
        if (ld_halt(o) != g || o->st != OUT_RUNNING) { pthread_mutex_unlock(&o->m); return CORE_ERR_CANCEL; }
        d = delay(o);
        if (d == 0) { o->st = OUT_CLOSED; pthread_mutex_unlock(&o->m); return CORE_OK; }
        pthread_mutex_unlock(&o->m);
        wait_us(o, (double)d * 1e6 / (o->p.rate * o->speed));
    }
}

int out_delay(output *o)
{
    int64_t d;
    pthread_mutex_lock(&o->m);
    who(o);
    d = delay(o);
    pthread_mutex_unlock(&o->m);
    return (int)d;
}

int out_halt(output *o, int *unheard)
{
    int64_t d;
    pthread_mutex_lock(&o->m);
    atomic_fetch_add(&o->halt_gen, 1u);
    d = delay(o);
    o->n -= d;                       /* what was not heard is not in the log */
    if (o->st != OUT_FAULT) o->st = OUT_CLOSED;
    o->halts++;
    pthread_mutex_unlock(&o->m);
    if (unheard) *unheard = (int)d;
    return CORE_OK;
}

int out_route(output *o, core_port port, const char *t)
{
    (void)t;
    out_halt(o, NULL);
    pthread_mutex_lock(&o->m);
    o->port = port;
    o->st = OUT_CLOSED;
    pthread_mutex_unlock(&o->m);
    return CORE_OK;
}
out_state out_get_state(const output *o) { out_state s; output *w = (output *)(uintptr_t)o; pthread_mutex_lock(&w->m); s = o->st; pthread_mutex_unlock(&w->m); return s; }
core_port out_get_port(const output *o) { core_port s; output *w = (output *)(uintptr_t)o; pthread_mutex_lock(&w->m); s = o->port; pthread_mutex_unlock(&w->m); return s; }
uint32_t out_underruns(const output *o) { uint32_t s; output *w = (output *)(uintptr_t)o; pthread_mutex_lock(&w->m); s = o->xruns; pthread_mutex_unlock(&w->m); return s; }

int out_set_volume(output *o, int p, int h, int b) { (void)o; (void)p; (void)h; (void)b; return 0; }
int out_set_filter(output *o, int c) { (void)o; (void)c; return 0; }

uint32_t out_pick_rate(core_port port, uint32_t r)
{
    static const uint32_t ok[] = { 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    unsigned i;
    if (port == PORT_BLUETOOTH) return r % 11025 == 0 ? 44100 : 48000;
    for (i = 0; i < 9; i++) if (ok[i] == r) return r;
    if (r == 64000) return 96000;
    return r % 11025 == 0 ? 44100 : 48000;
}
int out_dsd_ok(core_port port, out_mode m, uint32_t rate)
{
    (void)port;
    return (m == OUT_DOP && allow_dop && rate <= 5644800) || (m == OUT_DSD_NATIVE && allow_native);
}

/* output_trace.c - runs the real app/core/output code on its mock kernel and writes down the order
 * of what it did, for OutputTrace.tla. Host only.
 *
 *   output_trace SCENARIO SEED > OutputTraceData.tla
 *
 * The recorder sits in out_kern, the door to the kernel. One lock is held around each call, so the
 * log has one true order. Time is the mock's own clock, so a run does not depend on the host's speed.
 * Scenarios: plain, route, fail, deadctl, late, dry, two. run_output.sh runs them all; ../Output.md tells what came out. */
#define _GNU_SOURCE
#include "mock_kernel.c"            /* as source: the log also holds the registers themselves */
#include "../out_extra.h"

#include <sched.h>
#include <stdatomic.h>
#include <unistd.h>

#define LIMIT 420                   /* events. After that every thread ends its work */
#define MAXLOG 4000

typedef struct { char k[5]; char w; char v[8]; int ok, start, tick, l, r, gone; } entry;
static entry lg[MAXLOG];
static atomic_int nlg;
static int on, prepared[5];
static int64_t T0_us;
static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER;
static const out_kern *in;
static __thread char me = 'A';
static __thread unsigned rs = 1;

static int rnd(int n) { rs = rs * 1103515245u + 12345u; return (int)(rs >> 16) % n; }

/* lets the host's scheduler mix the threads */
static void jitter(void)
{
    int x = rnd(8);
    if (x == 0) usleep((useconds_t)rnd(200));
    else if (x < 4) sched_yield();
}

static int64_t at;                  /* when it happened, if not now */
static entry *put_log(const char *k, const char *v, int ok)
{
    static entry none;
    entry *e = &none;
    int n = atomic_load(&nlg);
    if (!on || n >= MAXLOG) return e;
    e = &lg[n];
    memset(e, 0, sizeof *e);
    snprintf(e->k, sizeof e->k, "%s", k);
    snprintf(e->v, sizeof e->v, "%s", v);
    e->w = me;
    e->ok = ok;
    e->tick = (int)(((at ? at : T) - T0_us) / 10000);
    e->l = e->r = -1;
    atomic_store(&nlg, n + 1);
    return e;
}

/* 255 is step 32, 8 register steps are one. The kernel's own "mute" value is 254. */
static int step(int att) { return att >= 254 ? 32 : (att + 1) / 8; }
static const char *num(int x) { static char b[12]; snprintf(b, sizeof b, "%d", x); return b; }

/* What the mock noted since event number from. quiet_stop: the stop belongs to the call itself. */
static void news(int from, int quiet_stop)
{
    int i;
    for (i = from; i < nev; i++) {
        at = ev[i].us;              /* a port change takes 90 ms, and the kernel's job may run inside */
        switch (ev[i].type) {
        case EV_ATT_L: put_log("L", num(step(ev[i].v)), 1); break;
        case EV_ATT_R: put_log("R", num(step(ev[i].v)), 1); break;
        case EV_PORT:  put_log("P", num(ev[i].v), 1); break;
        case EV_JOB_UNMUTE: put_log("J", "loud", 1)->w = 'K'; break;      /* the kernel did this */
        case EV_JOB_MUTE:   put_log("J", "mute", 1)->w = 'K'; break;
        case EV_STOP: if (!quiet_stop) put_log("X", "", 1)->w = 'K'; quiet_stop = 0; break;
        default: break;
        }
    }
    at = 0;
}

static void regs(int n0)            /* after the last event of this call the registers were so */
{
    int n = atomic_load(&nlg);
    if (on && n > n0 && powered && !defer) { lg[n - 1].l = step(vol_l); lg[n - 1].r = step(vol_r); }
}

#define ENTER int n0, e0; jitter(); pthread_mutex_lock(&big); n0 = atomic_load(&nlg); e0 = nev; (void)e0
#define LEAVE regs(n0); pthread_mutex_unlock(&big)

static int r_open(const char *p) { int r; ENTER; r = in->open(p); news(e0, 0); LEAVE; return r; }

static int r_close(int fd)
{
    int r;
    ENTER;
    if (fd >= PCM_FD && prepared[fd - PCM_FD]) {
        /* shut(): DROP, then close. The stream stopped at the DROP, so that is where "closed" goes */
        int i;
        for (i = atomic_load(&nlg) - 1; i >= 0 && lg[i].w != me; i--) { }
        if (i >= 0 && !strcmp(lg[i].k, "D")) strcpy(lg[i].k, "C");
        else put_log("C", "", 1);
        prepared[fd - PCM_FD] = 0;
    }
    r = in->close(fd);
    news(e0, 1);
    LEAVE;
    return r;
}

static int r_ioctl(int fd, uint32_t req, void *arg)
{
    int r;
    ENTER;
    r = in->ioctl(fd, req, arg);
    if (fd < PCM_FD && req == K_CTL_ELEM_WRITE && r < 0) {
        const k_ctl_value *v = arg;
        const char *k = v->id.numid == 1 ? "L" : v->id.numid == 2 ? "R" : v->id.numid == 7 ? "P" : NULL;
        if (k) put_log(k, num(v->id.numid == 7 ? (int)v->value[0] : step((int)v->value[0])), 0);
    }
    if (req == K_PCM_PREPARE && r >= 0) { put_log("O", "", 1); prepared[fd - PCM_FD] = 1; }
    if (req == K_PCM_DROP && r >= 0 && prepared[fd - PCM_FD]) put_log("D", "", 1);
    news(e0, req == K_PCM_DROP);
    LEAVE;
    return r;
}

static int r_writei(int fd, const void *buf, uint32_t n)
{
    int r, i, music = 0;
    ENTER;
    r = in->writei(fd, buf, n);
    for (i = 0; i < r * fb_of(S[fd - PCM_FD].fmt); i++) music |= ((const uint8_t *)buf)[i] != 0;
    if (r > 0) {
        entry *e = put_log("W", music ? "M" : "S", 1);
        for (i = e0; i < nev; i++) if (ev[i].type == EV_START) e->start = 1;
    }
    news(e0, 0);
    LEAVE;
    return r;
}

static int r_wait(int fd, int ms)
{
    int r;
    ENTER;
    r = in->wait(fd, ms);
    news(e0, 0);
    if (r == 0) put_log("F", "", 1);
    LEAVE;
    return r;
}

static int64_t r_now(void) { int64_t t; ENTER; t = in->now_us(); news(e0, 0); LEAVE; return t; }
static void r_sleep(int us) { ENTER; in->sleep_us(us); news(e0, 0); LEAVE; }
static const out_kern rec = { r_open, r_close, r_ioctl, r_writei, r_wait, r_now, r_sleep };

/* ---- the program that is watched ---- */
static output *o;
static atomic_int audio_done;
static int naps;                    /* dry: the audio thread loses the CPU now and then */

static void say(const char *k, const char *v, int ok)
{
    pthread_mutex_lock(&big);
    put_log(k, v, ok);
    pthread_mutex_unlock(&big);
}
static int full(void) { return atomic_load(&nlg) >= LIMIT; }

static void *audio(void *arg)
{
    static int32_t b[1024 * 2];
    int i, k, r;
    me = 'A';
    rs = *(unsigned *)arg * 31u + 1u;
    for (i = 0; i < 2048; i++) b[i] = 0x12345600 + i * 256;
    while (!full()) {
        out_params p;
        memset(&p, 0, sizeof p);
        p.rate = rnd(3) ? 44100 : 48000;
        p.bits = 24;
        p.period_frames = 1024;     /* one write is one period, as one chunk in the model */
        p.periods = 4;
        say("call", "start", 1);
        r = out_start(o, &p);
        say("ret", "", r >= 0);
        if (r < 0) { r_sleep(10000); continue; }
        k = 1 + rnd(12);
        for (i = 0; i < k && r >= 0; i++) {
            if (naps && rnd(4) == 0) { r_sleep(150000); }
            say("call", "write", 1);
            r = out_write(o, b, 1024);
            say("ret", "", r >= 0);
        }
        if (rnd(3)) {
            say("call", "finish", 1);
            r = out_finish(o);
            say("ret", "", r >= 0);
        }
    }
    atomic_store(&audio_done, 1);
    return NULL;
}

static const int percents[] = { 0, 69, 77, 85, 93 };    /* registers 255, 31, 23, 15, 7 with high gain */
typedef struct { char id; unsigned seed; int halt, route, vol, gap; } who;

static void *control(void *arg)
{
    const who *w = arg;
    me = w->id;
    rs = w->seed;
    while (!atomic_load(&audio_done)) {
        int want = atomic_load(&nlg) + rnd(w->gap) + 1, x = rnd(w->halt + w->route + w->vol), r;
        while (atomic_load(&nlg) < want && !atomic_load(&audio_done)) usleep(20);
        if (full()) { usleep(100); continue; }
        if (x < w->halt) {
            say("call", "halt", 1);
            r = out_halt(o, NULL);
        } else if (x < w->halt + w->route) {
            core_port p = rnd(5) == 0 ? PORT_OFF : rnd(2) ? PORT_HEADPHONE : PORT_BALANCED;
            say("call", p == PORT_OFF ? "off" : "route", 1);
            r = out_route(o, p, NULL);
        } else {
            int v = percents[rnd(5)];
            char s[8];
            snprintf(s, sizeof s, "v%d", step(out_volume_att(v, 1)));
            say("call", s, 1);
            r = out_set_volume(o, v, 1, 0);
        }
        say("ret", "", r >= 0);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    const char *sc = argc > 1 ? argv[1] : "plain";
    unsigned seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 500, 0, 0, 0, 0, 0 };
    out_config c = { NULL, NULL, NULL, 50 };
    who w1 = { '1', seed * 7 + 3, 1, 0, 0, 120 }, w2 = { '2', seed * 13 + 5, 0, 0, 1, 40 };
    pthread_t a, b, d;
    int i, n, r;
    rs = seed;
    if (!strcmp(sc, "route")) { w1.route = 2; w1.gap = 80; }
    if (!strcmp(sc, "fail")) { w1.route = 1; m.fail_at = 40 + (int)(seed * 37 % 400); }
    if (!strcmp(sc, "deadctl")) w1.route = 1;
    if (!strcmp(sc, "late")) m.job_delay_us = 20000;
    if (!strcmp(sc, "dry")) naps = 1;
    if (!strcmp(sc, "two")) { w1.route = 1; w1.vol = 1; w1.gap = 60; w2.halt = 2; w2.gap = 60; }
    mock_reset(&m);
    in = out_kern_cur;
    out_kern_cur = &rec;
    o = out_new(&c);
    if (!o) return 2;
    T0_us = T - T % 10000;
    on = 1;
    me = '1';
    say("call", "route", 1);
    r = out_route(o, PORT_HEADPHONE, NULL);
    say("ret", "", r >= 0);
    if (!strcmp(sc, "deadctl")) mock_fail_ctl((int)(300000 + seed * 77777 % 900000));
    pthread_create(&a, NULL, audio, &seed);
    pthread_create(&b, NULL, control, &w1);
    pthread_create(&d, NULL, control, &w2);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    pthread_join(d, NULL);
    on = 0;
    n = atomic_load(&nlg);
    out_free(o);
    printf("---- MODULE OutputTraceData ----\nEXTENDS Integers\n\\* %s, seed %u. Written by output_trace.c.\nLog == <<\n", sc, seed);
    for (i = 0; i < n; i++)
        printf("  [k |-> \"%s\", w |-> \"%c\", v |-> \"%s\", ok |-> %s, start |-> %s, t |-> %d, l |-> %d, r |-> %d]%s\n",
               lg[i].k, lg[i].w, lg[i].v, lg[i].ok ? "TRUE" : "FALSE", lg[i].start ? "TRUE" : "FALSE",
               lg[i].tick, lg[i].l, lg[i].r, i + 1 < n ? "," : "");
    printf(">>\n====\n");
    return 0;
}

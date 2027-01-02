/* engine.c - the threads that play the queue.
 *
 *   control  takes commands, decides what plays, talks to the output's control side
 *   decode   file -> decoder -> eng_pipe -> ring, always as far ahead as the ring allows
 *   audio    ring -> gain and EQ -> out_write. Takes no lock, opens no file, allocates nothing
 *
 * The ring carries 8-byte frames and a list of "segments": where in the ring a track starts and
 * everything needed to show it. A segment passes three hands in order: decode pushes it, audio
 * reports when its first frame is heard, control announces it and frees the slot.
 *
 * Stopping is a handshake: control asks the audio thread to park, halts the output, and waits for
 * the answer. Only then may anybody touch the ring from outside. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "eng_int.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RING_FRAMES 262144u            /* 2 MiB. A power of two */
#define RING_MASK   (RING_FRAMES - 1u)
#define SEGS        16
#define SEG(e, i)   (&(e)->seg[(i) & (SEGS - 1)])
#define CMDS        32
#define NOTES       16
#define PIECE       4096u              /* most frames decode writes into the ring in one go */
#define MAX_FAILS   10                 /* bad tracks in a row before it stops */
#define STARVE_MS   60                 /* less than this left in the output: stop cleanly */
#define NORMAL      (CMDS - 8)         /* commands that may wait. The places behind are for those that must get through */
#ifndef URL_OPEN_MS
#define URL_OPEN_MS 15000              /* a server that sends its first bytes slower than this is given up */
#endif

/* Counted by the output itself. In output/out_extra.h until it moves to output.h. */
extern uint32_t out_underruns(const output *o);

typedef struct seg {
    uint32_t    start;       /* ring place of its first frame */
    uint32_t    rate;        /* frames per second on the wire */
    uint8_t     mode;        /* out_mode */
    uint8_t     fresh;       /* the output must be restarted here */
    uint8_t     straight;    /* samples went into the ring unchanged */
    uint16_t    speed;
    uint8_t     dsd_gain;    /* dB that DSD was asked to get on its way to PCM */
    core_id     id;
    core_codec  codec;
    core_format file;
    core_replaygain rg;
    int64_t     base_ms, dur_ms;
} seg;

enum { A_PARK = 0, A_RUN = 1, A_FADE = 2 };
enum { F_STARTED = 1, F_ENDED = 2, F_FAILED = 4, F_STARVED = 8 };
enum { C_PLAY = 1, C_PAUSE, C_STOP, C_NEXT, C_PREV, C_JUMP, C_SEEK, C_NEWQ, C_CURGONE, C_DSP, C_DSDMODE,
       C_ROUTE, C_RELEASE, C_LIVE, C_QUIT };
enum { J_NONE = 0, J_OPEN, J_CLOSE, J_LIVE, J_FLUSH };
enum { N_ERROR = 1, N_OPENED, N_LOST };
enum { P_IDLE = 0, P_READ, P_NEXT, P_END };

typedef struct cmd { int type, a, b; int64_t v; char s[64]; decoder live; } cmd;
typedef struct note { int type, err; core_id id; uint32_t gen; } note;
typedef struct job { int type; int64_t ms; decoder live; } job;

/* What the audio thread tells everybody, 32-bit words behind a sequence counter. */
enum { PW_GEN = 0, PW_SEG, PW_LO, PW_HI, PW_TLO, PW_THI, PW_AHEAD, PW_RUN, PW_COUNT };
#define PLAN_WORDS ((sizeof(eng_dsp_plan) + 3) / 4)

typedef struct stream { dec_io src; uint8_t head[4096]; size_t n, at; struct engine *e; uint64_t until; } stream;

/* Everything that only the decode thread touches. */
typedef struct dstate {
    int       phase, fails;
    decoder   d;
    int       open, url, live;
    core_id   id;
    eng_file  f;
    dec_io    io;
    stream    s;
    char      path[CORE_PATH];
    int64_t   pos, end;              /* decoder frames in the whole file; end -1: unknown */
    int64_t   made;                  /* frames of this track so far */
    int64_t   began;                 /* where in the track this run began, ms */
    eng_pipe *pipe;
    uint8_t  *fbuf, *in, *out;
    uint32_t  job;
    uint32_t  burst;                 /* frames written since the last sleep */
    eng_source src;
} dstate;

struct engine {
    output   *out;
    eng_hooks hooks;
    int     (*url_open)(const char *, dec_io *);
    void    (*url_close)(dec_io *);
    void    (*url_cancel)(dec_io *);
    pthread_t ta, td, tc;
    pthread_mutex_t lk;
    eng_sig   sa, sd, sc;
    _Atomic uint32_t quit;

    /* ---- ring ---- */
    uint8_t  *ring;
    _Atomic uint32_t head, tail;     /* frames, free running */
    _Atomic uint32_t eof;            /* nothing follows head */
    _Atomic uint32_t keep;           /* frames behind tail that are not overwritten: what the output may give back */
    _Atomic uint32_t dark;           /* the screen is off: decode may work in long bursts */
    _Atomic uint32_t sleepy;         /* decode waits until the ring has drained to this fill + 1 */
    seg       seg[SEGS];
    _Atomic uint32_t n_push, n_heard, n_ctl;
    _Atomic uint32_t gen;            /* job number that filled the ring */

    /* ---- taking frames back out of the ring: decode asks, audio answers ---- */
    _Atomic uint32_t cut_req, cut_res, cut_seg, cut_at;

    /* ---- control to audio ---- */
    _Atomic uint32_t a_req, a_ack;   /* number * 4 + mode */
    _Atomic uint32_t a_rewind, a_short, a_fade_ms, a_fadein_ms;
    _Atomic uint32_t plan_seq, plan_w[PLAN_WORDS];
    /* ---- audio to all ---- */
    _Atomic uint32_t flags;
    _Atomic int32_t  a_err;
    _Atomic uint32_t pub_seq, pub[PW_COUNT];
    _Atomic uint32_t starved, cuts, late_cuts, opens, restarts, realtime;

    /* ---- under lk ---- */
    eng_queue q;
    int32_t   cur;
    int32_t   dec_idx, end_x;        /* queue index being decoded; the track that was tried last at the end */
    int32_t   go_idx;                /* where a jump goes that control has not made yet */
    uint32_t  n_go;                  /* jumps to another track so far */
    dec_io   *url_io;                /* the address being read: control may cancel it */
    float     pre;                   /* how much quieter the EQ makes everything, to have room for its boosts */
    int       curgone;               /* C_CURGONE commands on their way */
    int32_t   segq[SEGS], segx[SEGS];/* queue index of each segment; the index that was tried first for it */
    int       plan_dirty;
    eng_repeat rep;
    int       shuffle_on, gapless, fade_ms;
    eng_dsp   dsp;
    out_mode  dsd_mode;
    int       dop_no;                /* this output refused DoP */
    eng_state st;
    seg       now;
    int64_t   hold_ms;               /* the place to show and to start from while nothing runs */
    int       live, newq;            /* newq: C_NEWQ commands on their way. Until then indexes are the new queue's */
    uint32_t  last_seg; int64_t last_ms;
    job       job;
    _Atomic uint32_t job_seq, job_done;
    cmd       cmds[CMDS];
    int       c_at, c_n;
    _Atomic uint32_t c_posted, c_done;
    note      notes[NOTES];
    int       n_at, n_n;
    core_port port;
    char      target[64];

    dstate    D;
    eng_dsp_state fx;                /* audio thread */
    int32_t   abuf[2 * ENG_DSP_BLOCK];
};

/* ======================= small helpers ======================= */

static uint32_t ld(const _Atomic uint32_t *p) { return atomic_load_explicit(p, memory_order_acquire); }
static void st32(_Atomic uint32_t *p, uint32_t v) { atomic_store_explicit(p, v, memory_order_release); }

static void words_put(_Atomic uint32_t *s, _Atomic uint32_t *w, const uint32_t *v, size_t n)
{
    uint32_t q = atomic_load_explicit(s, memory_order_relaxed);
    size_t i;
    atomic_store_explicit(s, q + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (i = 0; i < n; i++) atomic_store_explicit(&w[i], v[i], memory_order_relaxed);
    atomic_store_explicit(s, q + 2, memory_order_release);
}

/* 0: a write was going on. The real-time side then just tries again later and never spins. */
static uint32_t words_get(const _Atomic uint32_t *s, const _Atomic uint32_t *w, uint32_t *v, size_t n)
{
    uint32_t q = ld(s);
    size_t i;
    if (q & 1u) return 0;
    for (i = 0; i < n; i++) v[i] = atomic_load_explicit(&w[i], memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    return atomic_load_explicit(s, memory_order_relaxed) == q ? q : 0;
}

static void lock(engine *e) { pthread_mutex_lock(&e->lk); }
static void unlock(engine *e) { pthread_mutex_unlock(&e->lk); }

static void refs(engine *e, eng_refs *r)
{
    int i;
    r->n = 0;
    r->ix[r->n++] = &e->cur;
    r->ix[r->n++] = &e->dec_idx;
    r->ix[r->n++] = &e->end_x;
    r->ix[r->n++] = &e->go_idx;
    for (i = 0; i < SEGS; i++) { r->ix[r->n++] = &e->segq[i]; r->ix[r->n++] = &e->segx[i]; }
    for (i = 0; i < e->c_n; i++) {
        cmd *m = &e->cmds[(e->c_at + i) % CMDS];
        if (m->type == C_JUMP) r->ix[r->n++] = &m->a;
    }
}

static void period_for(uint32_t rate, uint32_t *frames, uint32_t *count)
{
    *frames = rate <= 48000 ? 4096 : rate <= 96000 ? 8192 : 32768;
    *count = 4;
}

static void add_note(engine *e, int type, core_id id, int err, uint32_t gen)
{
    note *n;
    lock(e);
    if (e->n_n == NOTES) { e->n_at = (e->n_at + 1) % NOTES; e->n_n--; }
    n = &e->notes[(e->n_at + e->n_n++) % NOTES];
    n->type = type; n->id = id; n->err = err; n->gen = gen;
    unlock(e);
    eng_sig_post(&e->sc);
}

/* ======================= audio thread ======================= */

typedef struct astate {
    uint32_t gen, req, sw;           /* sw: segment being written */
    int      started, ended, parked, buffered, fading;
    uint32_t heard;                  /* ring place */
    uint64_t played;                 /* frames of the heard segment */
    uint32_t hs;
    uint32_t plan_seen;
    eng_dsp_plan plan;
    int      plan_have;
    float    rg;
    uint32_t rate; uint8_t mode;
    uint32_t fade_left, fade_all, in_left, in_all, in_ms;
    int      bad_start;
} astate;

static void a_flag(engine *e, uint32_t f)
{
    atomic_fetch_or(&e->flags, f);
    eng_sig_post(&e->sc);
}

static void a_publish(engine *e, astate *a, uint32_t ahead, int running)
{
    uint32_t w[PW_COUNT], tail = atomic_load_explicit(&e->tail, memory_order_relaxed), heard = tail - ahead;
    uint32_t n = ld(&e->n_push), hs = a->hs;
    uint64_t t = eng_now_us();
    int next = 0;
    if (!n || ld(&e->n_heard) == 0) return;
    while (hs + 1 < n && hs + 1 <= a->sw && (int32_t)(heard - SEG(e, hs + 1)->start) > 0) hs++;
    if (hs != a->hs) {
        a->hs = hs;
        a->heard = heard;
        a->played = heard - SEG(e, hs)->start;
        next = 1;
    } else if ((int32_t)(heard - a->heard) > 0) {  /* never backwards */
        a->played += heard - a->heard;
        a->heard = heard;
    }
    w[PW_GEN] = a->gen; w[PW_SEG] = hs;
    w[PW_LO] = (uint32_t)a->played; w[PW_HI] = (uint32_t)(a->played >> 32);
    w[PW_TLO] = (uint32_t)t; w[PW_THI] = (uint32_t)(t >> 32);
    w[PW_AHEAD] = ahead; w[PW_RUN] = (uint32_t)running;
    words_put(&e->pub_seq, e->pub, w, PW_COUNT);
    if (next) {
        st32(&e->n_heard, hs + 1);
        eng_sig_post(&e->sc);
    }
}

/* < 0: we are being stopped. The output may be halted already and then says 0, which must not
 * be read as "all of it was heard". Control changes a_req before it halts, so this order is safe. */
static int a_ahead(engine *e, astate *a)
{
    int d = out_delay(e->out);
    uint32_t most = atomic_load_explicit(&e->tail, memory_order_relaxed) - a->heard;
    if (ld(&e->a_req) != a->req) return -1;
    if (d > 0) a->buffered = 1;
    if (d < 0) d = 0;
    return (uint32_t)d > most ? (int)most : d;
}

/* Frames the output took but nobody heard go back into the ring. Returns how many of them are
 * written over already. Decode may be writing one piece right now, so behind "keep" a piece less
 * than the free room is good. */
static uint32_t a_rewind(engine *e, astate *a, uint32_t n)
{
    uint32_t tail = atomic_load_explicit(&e->tail, memory_order_relaxed), head = ld(&e->head);
    uint32_t most = tail - a->heard, room = RING_FRAMES - (head - tail), keep = ld(&e->keep);
    uint32_t good = room > PIECE ? room - PIECE : 0, lost = 0;
    if (keep > room) keep = room;
    if (good < keep) good = keep;
    if (n > most) n = most;
    if (n > good) { lost = n - good; n = good; }
    tail -= n;
    st32(&e->tail, tail);
    while (a->sw > a->hs && (int32_t)(tail - SEG(e, a->sw)->start) < 0) a->sw--;
    return lost;
}

static void a_cut(engine *e, astate *a)
{
    uint32_t k, at;
    if (!ld(&e->cut_req)) return;
    st32(&e->cut_req, 0);
    k = ld(&e->cut_seg);
    at = ld(&e->cut_at);
    if (!a->ended && a->sw < k && (int32_t)(at - atomic_load_explicit(&e->tail, memory_order_relaxed)) >= 0) {
        /* decode is waiting for the answer, so its side of the ring may be changed here */
        st32(&e->head, at);
        st32(&e->n_push, k);
        st32(&e->eof, 0);
        st32(&e->cut_res, 1);
    } else {
        st32(&e->cut_res, 2);
    }
    eng_sig_post(&e->sd);
}

static void a_wake_decode(engine *e)
{
    uint32_t lvl = atomic_load(&e->sleepy);
    if (lvl && ld(&e->head) - atomic_load_explicit(&e->tail, memory_order_relaxed) < lvl) {
        atomic_store(&e->sleepy, 0u);
        eng_sig_post(&e->sd);
    }
}

static void a_plan(engine *e, astate *a)
{
    union { eng_dsp_plan p; uint32_t w[PLAN_WORDS]; } u;
    uint32_t s = ld(&e->plan_seq);
    if (s == a->plan_seen || !(s = words_get(&e->plan_seq, e->plan_w, u.w, PLAN_WORDS))) return;
    a->plan_seen = s;
    a->plan = u.p;
    a->plan_have = 1;
    if (a->started && a->mode == OUT_PCM) {
        eng_dsp_plan p = a->plan;
        if (a->rate > ENG_DSP_MAX_RATE) { p.n = 0; p.width = 1.0f; }   /* see a_start */
        eng_dsp_change(&e->fx, &p);
    }
    a->rg = eng_rg_gain(&SEG(e, a->sw)->rg, a->plan.replaygain);
}

static void a_fail(engine *e, astate *a, int err)
{
    a->started = 0;
    a->parked = 1;
    if (a->fading) { a->fading = 0; st32(&e->a_ack, a->req); }   /* control waits for the end of the fade */
    atomic_store(&e->a_err, err);
    a_flag(e, F_FAILED);
}

static void a_request(engine *e, astate *a)
{
    uint32_t r = ld(&e->a_req), n;
    if (r == a->req) return;
    a->req = r;
    if (ld(&e->gen) != a->gen) {     /* the ring was refilled while we were parked */
        a->gen = ld(&e->gen);
        a->sw = a->hs = 0;
        a->heard = 0;
        a->played = 0;
        a->ended = 0;
    }
    switch (r & 3u) {
    case A_PARK:
        a->parked = 1;
        a->started = a->fading = 0;
        /* first request: only stop. Second: the number of frames nobody heard, plus one */
        if ((n = atomic_exchange(&e->a_rewind, 0u))) {
            n = a_rewind(e, a, n - 1);
            if (n) st32(&e->a_short, 1);        /* needs a seek */
            a_publish(e, a, n, 0);
        }
        st32(&e->a_ack, r);
        eng_sig_post(&e->sc);
        break;
    case A_RUN:
        a->parked = a->fading = 0;
        a->in_ms = ld(&e->a_fadein_ms);
        a->in_left = 0;
        a->bad_start = 0;
        break;
    default:
        if (a->started && a->mode == OUT_PCM) {
            a->fading = 1;
            a->fade_all = a->fade_left = (uint32_t)((uint64_t)ld(&e->a_fade_ms) * a->rate / 1000u);
        } else {
            a->parked = 1;
            st32(&e->a_ack, r);
            eng_sig_post(&e->sc);
        }
    }
}

/* An underrun or an interruption leaves the output closed but healthy: start again, from where
 * the ring stands. Anything else is a fault, and only a new route gets it going. */
static int a_again(engine *e, astate *a, int err)
{
    return (err == CORE_ERR_CANCEL || err == CORE_ERR_IO) && out_get_state(e->out) == OUT_CLOSED && ++a->bad_start < 5;
}

static void a_start(engine *e, astate *a)
{
    const seg *s = SEG(e, a->sw);
    out_params p;
    int r;
    memset(&p, 0, sizeof p);
    p.mode = (out_mode)s->mode;
    p.rate = s->rate;
    p.bits = s->mode == OUT_DSD_NATIVE ? 32 : 24;
    period_for(s->rate, &p.period_frames, &p.periods);
    r = out_start(e->out, &p);
    if (ld(&e->a_req) != a->req) return;  /* stopped meanwhile; the request is handled next */
    if (r < 0) {
        if (!a_again(e, a, r)) a_fail(e, a, r);
        return;
    }
    a->started = 1;
    a->rate = s->rate;
    a->mode = s->mode;
    a->buffered = 0;
    a_plan(e, a);
    a->rg = eng_rg_gain(&s->rg, a->plan.replaygain);
    if (a->mode == OUT_PCM) {
        eng_dsp_plan pl = a->plan;
        /* No filters at this rate, but what they take off for safety stays off: otherwise a track at
         * 192 kHz would be up to 15 dB louder than the one before it. */
        if (a->rate > ENG_DSP_MAX_RATE) { pl.n = 0; pl.width = 1.0f; }
        a->in_all = a->in_left = (uint32_t)((uint64_t)a->in_ms * a->rate / 1000u);
        a->in_ms = 0;
        eng_dsp_reset(&e->fx, &pl, a->rate, a->in_left ? 0.0f : a->rg);
    }
    if (ld(&e->n_heard) == 0) {      /* the first sound of this run. Empty tracks before it were stepped over */
        a->hs = a->sw;
        a->heard = atomic_load_explicit(&e->tail, memory_order_relaxed);
        a->played = 0;
        st32(&e->n_heard, a->sw + 1u);
    }
    a_publish(e, a, 0, 1);
    a_flag(e, F_STARTED);
}

/* The ring is empty but the track is not over. */
static void a_starve(engine *e, astate *a)
{
    uint32_t left, low = a->rate * STARVE_MS / 1000u;
    int unheard = 0, ms, d = a_ahead(e, a);
    if (d < 0) return;
    left = (uint32_t)d;
    a_publish(e, a, left, 1);
    if (!a->buffered) { eng_sig_wait(&e->sa, 200); return; }  /* a file or null sink: nothing can run dry */
    if (left > low) {
        ms = (int)((left - low) * 1000u / a->rate);
        eng_sig_wait(&e->sa, ms < 2 ? 2 : ms > 100 ? 100 : ms);
        return;
    }
    out_halt(e->out, &unheard);
    a->started = 0;
    left = unheard > 0 ? a_rewind(e, a, (uint32_t)unheard) : 0;
    atomic_fetch_add(&e->starved, 1u);
    if (ld(&e->a_req) != a->req) return;  /* control halted it too and may have the count: it reports */
    a_publish(e, a, left, 0);
    a_flag(e, F_STARVED);
}

static void a_step(engine *e, astate *a)
{
    uint32_t eof = ld(&e->eof), head = ld(&e->head), n_push = ld(&e->n_push);
    uint32_t tail = atomic_load_explicit(&e->tail, memory_order_relaxed), n, max;
    const void *src;
    float g;
    int r;
    n = head - tail;
    if (n_push == 0 || n == 0) {
        if (!eof) {
            uint32_t hd = ld(&e->n_heard);
            if (!a->started) {
                eng_sig_wait(&e->sa, -1);
            } else if (n_push + 1 - (hd ? hd - 1 : 0) > SEGS) {
                out_finish(e->out);      /* tiny tracks hold every slot: more comes only after they are heard */
                a->started = 0;
                if (ld(&e->a_req) == a->req) a_publish(e, a, 0, 0);
            } else {
                a_starve(e, a);
            }
            return;
        }
        if (a->started) { out_finish(e->out); a->started = 0; }
        if (ld(&e->a_req) != a->req) return;
        a_publish(e, a, 0, 0);
        a->ended = a->parked = 1;
        if (a->fading) { a->fading = 0; st32(&e->a_ack, a->req); }
        a_flag(e, F_ENDED);
        return;
    }
    if (a->sw + 1 < n_push) {
        const seg *nx = SEG(e, a->sw + 1);
        if (nx->start == tail) {
            if (nx->fresh && a->started) {
                out_finish(e->out);      /* lets the old track play out */
                a->started = 0;
                if (ld(&e->a_req) != a->req) return;
                a_publish(e, a, 0, 0);
            }
            a->sw++;
            a->rg = eng_rg_gain(&nx->rg, a->plan.replaygain);
            return;
        }
        if (n > nx->start - tail) n = nx->start - tail;
    }
    if (!a->started) {
        uint32_t c = ld(&e->n_ctl);
        /* A quarter of a second first, unless the whole track is there or tiny tracks fill all slots. */
        if (!eof && a->sw + 1 == n_push && head - tail < SEG(e, a->sw)->rate / 4u && n_push + 1 - (c ? c - 1 : 0) <= SEGS) { eng_sig_wait(&e->sa, -1); return; }
        a_start(e, a);
        return;
    }
    if (!e->fx.fade || a->mode != OUT_PCM) a_plan(e, a);   /* one change at a time */
    max = RING_FRAMES - (tail & RING_MASK);
    if (n > max) n = max;
    src = e->ring + (size_t)(tail & RING_MASK) * 8;
    max = a->rate <= 48000 ? 1024 : a->rate <= 96000 ? 2048 : 4096;
    if (a->mode == OUT_PCM) {
        if (a->fading || a->in_left) max = 512;
        g = a->rg;
        if (a->fading) {
            if (!a->fade_left) {
                out_finish(e->out);
                a->started = 0;
                if (ld(&e->a_req) != a->req) return;
                a->parked = 1;
                a_publish(e, a, 0, 0);
                st32(&e->a_ack, a->req);
                eng_sig_post(&e->sc);
                return;
            }
            if (n > max) n = max;
            a->fade_left -= n < a->fade_left ? n : a->fade_left;
            g *= (float)a->fade_left / (float)a->fade_all;
        } else if (a->in_left) {
            if (n > max) n = max;
            a->in_left -= n < a->in_left ? n : a->in_left;
            g *= 1.0f - (float)a->in_left / (float)a->in_all;
        }
        if (!eng_dsp_idle(&e->fx, g)) {
            if (max > ENG_DSP_BLOCK) max = ENG_DSP_BLOCK;
            if (n > max) n = max;
            eng_dsp_run(&e->fx, src, e->abuf, (int)n, g);
            src = e->abuf;
        }
    }
    if (n > max) n = max;
    r = out_write(e->out, src, (int)n);
    if (r < 0) {
        a->started = 0;
        if (ld(&e->a_req) != a->req) return;             /* we were halted on purpose */
        if (!a_again(e, a, r)) a_fail(e, a, r);
        return;
    }
    a->bad_start = 0;
    if ((uint32_t)r < n) n = (uint32_t)r;
    atomic_store(&e->tail, tail + n);
    a_wake_decode(e);
    if ((r = a_ahead(e, a)) >= 0) a_publish(e, a, (uint32_t)r, 1);
}

static void *audio_main(void *arg)
{
    engine *e = arg;
    astate a;
    memset(&a, 0, sizeof a);
    a.parked = 1;
    a.plan.pre = a.plan.width = 1.0f;
    a.rg = 1.0f;
    eng_self_flush_denormals();
    st32(&e->realtime, eng_self_realtime() == 0);
    while (!ld(&e->quit)) {
        a_cut(e, &a);
        a_request(e, &a);
        if (a.parked) eng_sig_wait(&e->sa, -1);
        else a_step(e, &a);
    }
    return NULL;
}

/* ======================= decode thread ======================= */

static int job_waiting(engine *e, const dstate *D) { return ld(&e->job_seq) != D->job; }

static int64_t s_read(void *ctx, void *dst, size_t n)
{
    stream *s = ctx;
    if (s->at < s->n) {
        if (n > s->n - s->at) n = s->n - s->at;
        memcpy(dst, s->head + s->at, n);
        s->at += n;
        return (int64_t)n;
    }
    /* A server that sends a byte now and then never makes a single read fail, but it must not keep the
     * next command waiting. */
    if (ld(&s->e->quit) || job_waiting(s->e, &s->e->D)) return CORE_ERR_CANCEL;
    if (s->until && eng_now_us() > s->until) return CORE_ERR_TIMEOUT;
    return s->src.read(s->src.ctx, dst, n);
}

static void d_url(engine *e, dec_io *io) { lock(e); e->url_io = io; unlock(e); }

static void d_close(engine *e, dstate *D)
{
    if (D->open) dec_close(&D->d);
    if (D->url) d_url(e, NULL);
    if (D->url && e->url_close) e->url_close(&D->s.src);
    else if (D->open && !D->live) eng_file_close(&D->f);
    D->open = D->url = D->live = 0;
    D->id = 0;
    D->path[0] = 0;
}

static void d_pipe_drop(dstate *D) { eng_pipe_free(D->pipe); D->pipe = NULL; }

/* Takes back what was decoded after the start of segment k. 1: done, 0: too late. */
static int d_cut(engine *e, uint32_t k, uint32_t at)
{
    uint32_t r;
    st32(&e->cut_res, 0);
    st32(&e->cut_seg, k);
    st32(&e->cut_at, at);
    st32(&e->cut_req, 1);
    eng_sig_post(&e->sa);
    /* The audio thread always answers: it is parked, asleep, or in a write of at most 2 s. */
    while (!(r = ld(&e->cut_res)) && !ld(&e->quit)) eng_sig_wait(&e->sd, 100);
    atomic_fetch_add(r == 1 ? &e->cuts : &e->late_cuts, 1u);
    eng_sig_post(&e->sd);       /* the wait may have taken the post of a new job */
    return r == 1;
}

/* lk held. How a DSD file goes out. Not as DSD when EQ or ReplayGain make the other tracks quieter:
 * nothing can be taken off a DSD stream, so it would jump out of the queue, louder than all the rest. */
static out_mode dsd_out(const engine *e, uint32_t rate, const core_replaygain *rg)
{
    if (e->dop_no || e->pre < 1.0f || eng_rg_gain(rg, e->dsp.replaygain) < 1.0f) return OUT_PCM;
    return e->dsd_mode != OUT_PCM && out_dsd_ok(e->port, e->dsd_mode, rate) == 1 ? e->dsd_mode : OUT_PCM;
}

/* lk held. */
static int old_dsd_gain(const engine *e, const seg *s)
{
    return s->file.sample == SAMPLE_DSD8 && s->mode == OUT_PCM && s->dsd_gain != e->dsp.dsd_gain;
}

/* The queue or a mode changed: is what comes next in the ring still right? 1: no, and it was
 * taken out; the phase is then P_NEXT. */
static int d_check(engine *e, dstate *D)
{
    uint32_t k, n, c, at;
    lock(e);
    if (!e->plan_dirty) { unlock(e); return 0; }
    e->plan_dirty = 0;
    n = ld(&e->n_push);
    c = ld(&e->n_ctl);
    if (D->phase == P_IDLE || D->live || n == 0) { unlock(e); return 0; }
    k = c ? c : 1;
again:
    for (; k < n; k++) {
        if (e->segq[(k - 1) % SEGS] < 0) { unlock(e); return 0; }  /* the control thread jumps away */
        if (eng_q_next(&e->q, e->segq[(k - 1) % SEGS], e->rep, 0) != e->segx[k % SEGS]) break;
        if (SEG(e, k)->mode != OUT_PCM && dsd_out(e, SEG(e, k)->file.rate, &SEG(e, k)->rg) != SEG(e, k)->mode) break;
        if (old_dsd_gain(e, SEG(e, k))) break;
    }
    if (k == n && (D->phase != P_END || e->segq[(n - 1) % SEGS] < 0 ||
                   eng_q_next(&e->q, e->segq[(n - 1) % SEGS], e->rep, 0) == e->end_x)) { unlock(e); return 0; }
    unlock(e);
    at = ld(&e->head);
    if (k < n && (int32_t)(SEG(e, k)->start - at) < 0) at = SEG(e, k)->start;
    if (!d_cut(e, k, at)) {
        if (k >= n) return 0;
        k++;              /* that one will be heard. What follows it may still be wrong */
        lock(e);
        goto again;
    }
    d_pipe_drop(D);
    lock(e);
    e->dec_idx = e->segq[(k - 1) % SEGS];
    unlock(e);
    D->fails = 0;
    D->phase = P_NEXT;
    return 1;
}

/* Waits until n frames fit. < 0: give up, something else has to be done first. */
static int d_space(engine *e, dstate *D, uint32_t n)
{
    for (;;) {
        uint32_t fill, max = RING_FRAMES - ld(&e->keep), low;
        if (D->live && ld(&e->n_push)) {
            /* Somebody elsewhere presses pause or jumps: no more than about a second may be on its way already. */
            uint32_t cap = SEG(e, ld(&e->n_push) - 1)->rate + 2 * PIECE;
            if (cap < n + PIECE) cap = n + PIECE;
            if (max > cap) max = cap;
        }
        if (ld(&e->quit) || job_waiting(e, D)) return -1;
        if (d_check(e, D)) return -1;
        fill = ld(&e->head) - ld(&e->tail);
        if (fill + n <= max) {
            /* This thread goes before the one that draws. Once half the ring is full there is time: give way after each
             * piece, for an eighth of what the piece plays. Below half it runs flat out, lit or not. */
            uint32_t s = ld(&e->n_push), ms = s ? PIECE * 125u / SEG(e, s - 1)->rate : 0;
            if (ld(&e->dark) || fill <= max / 2 || D->burst < PIECE) return 0;
            D->burst = 0;
            eng_sig_wait(&e->sd, ms ? (int)ms : 1);
            continue;
        }
        /* Dark: sleep until half the ring is empty. Few wake-ups, and the card is read in bursts. Lit: top up piece by piece. */
        low = ld(&e->dark) ? max / 2 : max - PIECE;
        if (low + n > max) low = max - n;
        atomic_store(&e->sleepy, low + 1u);
        fill = ld(&e->head) - atomic_load(&e->tail);
        if (fill > low) eng_sig_wait(&e->sd, -1);
        atomic_store(&e->sleepy, 0u);
        D->burst = 0;
    }
}

static void d_pushed(engine *e, uint32_t n)
{
    uint32_t h = atomic_load_explicit(&e->head, memory_order_relaxed), old = h - ld(&e->tail), s;
    st32(&e->head, h + n);
    e->D.burst += n;
    /* The audio thread sleeps when it has nothing, or too little to start. */
    s = ld(&e->n_push);
    if (s && old < SEG(e, s - 1)->rate / 4u + 8192u) eng_sig_post(&e->sa);
}

static int d_put(engine *e, dstate *D, const uint8_t *p, int n)
{
    while (n > 0) {
        uint32_t c = (uint32_t)n, h = ld(&e->head) & RING_MASK;
        if (c > PIECE) c = PIECE;
        if (c > RING_FRAMES - h) c = RING_FRAMES - h;
        if (d_space(e, D, c) < 0) return -1;
        memcpy(e->ring + (size_t)h * 8, p, (size_t)c * 8);
        d_pushed(e, c);
        p += (size_t)c * 8;
        n -= (int)c;
    }
    return 0;
}

static int d_drain_pipe(engine *e, dstate *D)
{
    int n;
    while (D->pipe && (n = eng_pipe_flush(D->pipe, D->out, ENG_PIPE_OUT)) > 0)
        if (d_put(e, D, D->out, n) < 0) return -1;
    d_pipe_drop(D);
    return 0;
}

static int d_choose(engine *e, const core_format *f, const core_replaygain *rg, int live, eng_pipe_key *k)
{
    core_port port; out_mode want; int speed, gain;
    lock(e);
    port = e->port;
    want = f->sample == SAMPLE_DSD8 ? dsd_out(e, f->rate, rg) : OUT_PCM;
    speed = live ? 100 : e->dsp.speed;
    gain = e->dsp.dsd_gain;
    unlock(e);
    memset(k, 0, sizeof *k);
    k->in_rate = f->rate;
    k->sample = f->sample;
    k->channels = f->channels;
    k->speed = 100;
    k->mode = OUT_PCM;
    if (f->sample == SAMPLE_DSD8) {
        if (want != OUT_PCM) {
            k->mode = (uint8_t)want;
            k->out_rate = f->rate / (want == OUT_DOP ? 16 : 32);
        } else {
            k->out_rate = out_pick_rate(port, 88200);
            k->dsd_gain = (uint32_t)gain;
        }
    } else {
        k->out_rate = out_pick_rate(port, f->rate);
        if (f->rate <= 48000 && speed >= 50 && speed <= 200) k->speed = (uint16_t)speed;
    }
    return k->out_rate ? CORE_OK : CORE_ERR_UNSUPP;
}

/* Puts the decoder at the right place of track id. Nothing goes into the ring yet. */
static int d_open(engine *e, dstate *D, core_id id, int64_t ms)
{
    int64_t start, end, want;
    uint32_t fps;
    int r, fresh = 0;
    memset(&D->src, 0, sizeof D->src);
    D->src.len75 = -1;
    if (!e->hooks.resolve || e->hooks.resolve(e->hooks.ctx, id, &D->src) < 0) return CORE_ERR_NOENT;
    D->src.path[CORE_PATH - 1] = 0;
    if (!D->src.path[0] || D->src.start75 < 0) return CORE_ERR_NOENT;
    if (!D->open || D->url || D->live || strcmp(D->path, D->src.path)) {
        char ext[8];
        d_close(e, D);
        eng_file_ext(D->src.path, ext);
        atomic_fetch_add(&e->opens, 1u);
        if (!strncmp(D->src.path, "http://", 7) || !strncmp(D->src.path, "https://", 8)) {
            int64_t got = 0;
            if (!e->url_open) return CORE_ERR_UNSUPP;
            D->s.n = D->s.at = 0;
            D->s.e = e;
            D->s.until = eng_now_us() + URL_OPEN_MS * 1000u;
            if ((r = e->url_open(D->src.path, &D->s.src)) < 0) return r;
            D->url = 1;
            d_url(e, &D->s.src);
            memset(&D->io, 0, sizeof D->io);
            D->io.ctx = &D->s;
            D->io.read = s_read;
            D->io.size = -1;
            got = dec_io_full(&D->io, D->s.head, sizeof D->s.head);
            if (got < 0) { d_close(e, D); return (int)got; }
            D->s.n = (size_t)got;
            r = eng_dec_open_head(&D->d, &D->io, ext, D->s.head, D->s.n);
            D->s.until = 0;
        } else {
            if ((r = eng_file_open(&D->f, D->src.path, D->fbuf, &D->io)) < 0) return r;
            r = dec_open(&D->d, &D->io, ext);
            if (r < 0) eng_file_close(&D->f);
        }
        if (r < 0) { d_close(e, D); return r; }
        D->open = 1;
        D->pos = 0;
        fresh = 1;
        memcpy(D->path, D->src.path, sizeof D->path);
    }
    /* The same rounding for the end of one track and the start of the next: they meet exactly. */
    fps = core_frames_per_sec(&D->d.info.fmt);
    start = (int64_t)D->src.start75 * fps / 75;
    end = D->d.info.frames >= 0 ? D->d.info.frames : -1;
    if (D->src.len75 >= 0) {
        int64_t x = ((int64_t)D->src.start75 + D->src.len75) * fps / 75;
        if (end < 0 || x < end) end = x;
    }
    if (end >= 0 && start >= end) { d_close(e, D); return CORE_ERR_CORRUPT; }
    if (ms < 0) ms = 0;
    want = ms > INT64_MAX / 1600000 ? INT64_MAX : start + ms * (int64_t)fps / 1000;
    if (end >= 0 && want > end) want = end;
    if (want != D->pos) {
        r = D->url ? CORE_ERR_UNSUPP : dec_seek(&D->d, want);
        if (r < 0 && want != start) {  /* better from the start than not at all */
            want = start;
            r = fresh && start == 0 ? CORE_OK : D->url ? CORE_ERR_UNSUPP : dec_seek(&D->d, start);
        }
        if (r < 0) { d_close(e, D); return r; }
    }
    D->pos = want;
    D->end = end;
    D->made = 0;
    D->id = id;
    D->began = fps ? (want - start) * 1000 / fps : 0;
    return CORE_OK;
}

/* Connects an opened decoder to the ring as a new segment. < 0: interrupted or failed. */
static int d_attach(engine *e, dstate *D, int first)
{
    const core_format *f = &D->d.info.fmt;
    eng_pipe_key k;
    uint32_t n, p, c, keep;
    int r, same, gapless, fresh;
    seg *s;
    if ((r = d_choose(e, f, &D->src.rg, D->live, &k)) < 0) return r;
    lock(e); gapless = e->gapless; unlock(e);
    same = D->pipe && !memcmp(eng_pipe_get_key(D->pipe), &k, sizeof k);
    if (!same || !gapless) {
        if (d_drain_pipe(e, D) < 0) return CORE_ERR_CANCEL;
        D->pipe = eng_pipe_new(&k);
        if (!D->pipe) return CORE_ERR_UNSUPP;
    }
    for (;;) {  /* a free slot: the heard segment and everything after it stay */
        if (ld(&e->quit) || job_waiting(e, D)) return CORE_ERR_CANCEL;
        if (d_check(e, D)) return CORE_ERR_CANCEL;
        n = ld(&e->n_push);
        c = ld(&e->n_ctl);
        if (n + 1 - (c ? c - 1 : 0) <= SEGS) break;
        eng_sig_wait(&e->sd, -1);
    }
    fresh = 0;
    if (n) {
        const seg *o = SEG(e, n - 1);
        fresh = !gapless || o->rate != k.out_rate || o->mode != k.mode;
    }
    period_for(k.out_rate, &p, &c);
    keep = p * c < RING_FRAMES / 4 ? p * c : RING_FRAMES / 4;
    if (n && keep < ld(&e->keep) && ld(&e->head) != ld(&e->tail)) keep = ld(&e->keep);
    st32(&e->keep, keep);
    s = SEG(e, n);
    memset(s, 0, sizeof *s);
    s->start = ld(&e->head) + (uint32_t)eng_pipe_pending(D->pipe);
    s->rate = k.out_rate;
    s->mode = k.mode;
    s->fresh = (uint8_t)fresh;
    s->speed = k.speed;
    s->dsd_gain = (uint8_t)k.dsd_gain;
    s->straight = k.mode == OUT_PCM && k.sample == SAMPLE_S32 && k.speed == 100 && k.in_rate == k.out_rate && k.channels <= 2;
    if (k.mode != OUT_PCM) s->straight = 1;
    s->id = D->id;
    s->codec = D->d.info.codec;
    s->file = *f;
    s->rg.track_cdb = s->rg.album_cdb = CORE_GAIN_NONE;
    s->dur_ms = -1;
    if (!D->live) {
        uint32_t fps = core_frames_per_sec(f);
        s->rg = D->src.rg;
        if (k.dsd_gain) {   /* its peaks are higher now: ReplayGain has less room to make it louder */
            double up = pow(10.0, k.dsd_gain / 20.0);
            s->rg.track_peak = (uint16_t)fmin(s->rg.track_peak * up + 0.5, 65535.0);
            s->rg.album_peak = (uint16_t)fmin(s->rg.album_peak * up + 0.5, 65535.0);
        }
        if (D->end >= 0) s->dur_ms = (D->end - (int64_t)D->src.start75 * fps / 75) * 1000 / fps;
        s->base_ms = D->began;
    }
    lock(e);
    if (n && eng_q_next(&e->q, e->segq[(n - 1) % SEGS], e->rep, 0) != e->end_x) {
        /* the queue changed while this track was opened: look again */
        e->dec_idx = e->segq[(n - 1) % SEGS];
        D->phase = e->dec_idx < 0 ? P_IDLE : P_NEXT;
        unlock(e);
        return CORE_ERR_CANCEL;
    }
    e->segq[n % SEGS] = D->live ? -1 : e->dec_idx;
    e->segx[n % SEGS] = e->end_x;
    if (first) {
        e->now = *s;
        if (!D->live && e->dec_idx >= 0) e->cur = e->dec_idx;   /* -1: the queue or the place changed meanwhile */
    }
    st32(&e->n_push, n + 1);
    unlock(e);
    eng_sig_post(&e->sa);
    if (first) add_note(e, N_OPENED, D->id, 0, D->job);
    D->phase = P_READ;
    return CORE_OK;
}

static void d_end(engine *e, dstate *D)
{
    if (d_drain_pipe(e, D) < 0) return;  /* phase stays P_NEXT: it is tried again */
    st32(&e->eof, 1);
    D->phase = P_END;
    eng_sig_post(&e->sa);
}

static int gone(const char *path) { return path[0] == '/' && access(path, R_OK) != 0; }

/* Opens the track at dec_idx (move 0) or the one after it, and goes on past bad ones. */
static void d_advance(engine *e, dstate *D, int move, int64_t ms, int first)
{
    int32_t idx;
    core_id id = 0;
    char last[CORE_PATH];
    int r;
    memcpy(last, D->path, sizeof last);
    lock(e);
    if (move) e->dec_idx = e->dec_idx < 0 ? -1 : eng_q_next(&e->q, e->dec_idx, e->rep, 0);
    e->end_x = e->dec_idx;                           /* the one that is tried first */
    unlock(e);
    for (;;) {
        lock(e);
        idx = e->dec_idx;
        if (idx >= 0 && idx < e->q.n) id = e->q.it[idx].id;
        else idx = -1;
        unlock(e);
        if (idx < 0 || D->fails >= MAX_FAILS) { d_end(e, D); return; }
        r = d_open(e, D, id, ms);
        if (r >= 0) r = d_attach(e, D, first);
        if (r >= 0) return;
        if (r == CORE_ERR_CANCEL) return;            /* a new job, or d_check set the phase */
        /* The card went away: stop here with the place kept, not ten tracks later. */
        if ((r == CORE_ERR_NOENT || r == CORE_ERR_IO) && last[0] && gone(last)) {
            d_close(e, D);
            D->phase = P_IDLE;
            add_note(e, N_LOST, id, CORE_ERR_IO, D->job);
            return;
        }
        add_note(e, N_ERROR, id, r, D->job);
        D->fails++;
        ms = 0;
        if (ld(&e->quit) || job_waiting(e, D)) return;
        lock(e);
        e->dec_idx = e->dec_idx < 0 ? -1 : eng_q_next(&e->q, e->dec_idx, e->rep, 1);
        unlock(e);
    }
}

static void d_read(engine *e, dstate *D)
{
    int direct = eng_pipe_direct(D->pipe), want, n, max;
    uint32_t h = ld(&e->head) & RING_MASK;
    void *dst = D->in;
    want = eng_pipe_in_max(D->pipe);
    if (D->end >= 0 && want > D->end - D->pos) want = (int)(D->end - D->pos);
    if (want <= 0) n = 0;
    else {
        if (direct) {
            if ((uint32_t)want > RING_FRAMES - h) want = (int)(RING_FRAMES - h);
            if (d_space(e, D, (uint32_t)want) < 0) return;
            dst = e->ring + (size_t)h * 8;
        } else if (d_space(e, D, 4096) < 0) {
            return;
        }
        n = dec_read(&D->d, dst, want);
        if (n > want) n = CORE_ERR_CORRUPT;
    }
    if (n > 0) {
        D->pos += n;
        D->made += n;
        if (D->made > 4096) D->fails = 0;
        if (direct) { d_pushed(e, (uint32_t)n); return; }
        max = eng_pipe_feed(D->pipe, dst, n, D->out, ENG_PIPE_OUT);
        if (max > 0) { d_put(e, D, D->out, max); return; }
        if (max == 0) return;
        n = max;
    }
    if (n < 0) {
        if (n == CORE_ERR_IO && gone(D->path)) {
            core_id id = D->id;
            d_close(e, D);
            D->phase = P_IDLE;
            add_note(e, N_LOST, id, CORE_ERR_IO, D->job);
            return;
        }
        add_note(e, N_ERROR, D->id, n, D->job);
        D->fails++;
        d_close(e, D);
    } else if (D->made == 0 && D->began == 0 && !D->live) {
        /* an empty track: counts as bad, or a queue of them would spin for ever */
        add_note(e, N_ERROR, D->id, CORE_ERR_CORRUPT, D->job);
        D->fails++;
    }
    if (D->live) {
        d_close(e, D);
        D->phase = P_NEXT;
        lock(e); e->dec_idx = e->end_x = -1; unlock(e);
        d_end(e, D);
        return;
    }
    D->phase = P_NEXT;
}

static void d_job(engine *e, dstate *D)
{
    job j;
    uint32_t seq;
    lock(e);
    j = e->job;
    seq = e->job_seq;
    e->job.type = J_NONE;
    memset(&e->job.live, 0, sizeof e->job.live);
    e->plan_dirty = 0;
    e->dec_idx = j.type == J_OPEN ? e->cur : -1;
    /* the audio thread is parked and the control thread waits: the ring is ours */
    st32(&e->head, 0); st32(&e->tail, 0); st32(&e->eof, 0); st32(&e->keep, 0);
    st32(&e->n_push, 0); st32(&e->n_heard, 0); st32(&e->n_ctl, 0);
    st32(&e->gen, seq);
    unlock(e);
    D->job = seq;
    D->fails = 0;
    if (j.type != J_FLUSH) d_pipe_drop(D);
    if (j.type == J_CLOSE || j.type == J_LIVE) { d_close(e, D); D->phase = P_IDLE; }
    if (j.type == J_LIVE) {
        D->d = j.live;
        D->open = D->live = 1;
        D->pos = D->made = D->began = 0;
        D->end = -1;
    }
    st32(&e->job_done, seq);
    eng_sig_post(&e->sc);
    if (j.type == J_OPEN) {
        D->phase = P_IDLE;
        d_advance(e, D, 0, j.ms, 1);
    } else if (j.type == J_FLUSH && !(D->live && D->open)) {
        D->phase = P_IDLE;                  /* the source ended while it was paused */
        st32(&e->eof, 1);
        eng_sig_post(&e->sa);
    } else if (j.type == J_LIVE || j.type == J_FLUSH) {
        d_pipe_drop(D);
        if (d_attach(e, D, 1) < 0) {
            if (job_waiting(e, D)) return;
            d_close(e, D);
            D->phase = P_IDLE;
            add_note(e, N_ERROR, 0, CORE_ERR_UNSUPP, D->job);
            st32(&e->eof, 1);
            eng_sig_post(&e->sa);
        }
    }
}

static void *decode_main(void *arg)
{
    engine *e = arg;
    dstate *D = &e->D;
    eng_self_nice(-10);
    eng_self_flush_denormals();
    while (!ld(&e->quit)) {
        if (job_waiting(e, D)) { d_job(e, D); continue; }
        d_check(e, D);
        switch (D->phase) {
        case P_READ: d_read(e, D); break;
        case P_NEXT: d_advance(e, D, 1, 0, 0); break;
        default:     eng_sig_wait(&e->sd, -1);
        }
    }
    lock(e);
    if (e->job.type == J_LIVE) dec_close(&e->job.live);
    e->job.type = J_NONE;
    unlock(e);
    d_close(e, D);
    d_pipe_drop(D);
    return NULL;
}

/* ======================= control thread ======================= */

typedef struct cstate {
    int      go; int64_t go_ms; int go_fade;   /* a jump to e->go_idx that waits for more commands */
    int      need_job;                /* the decoder is closed or the ring is stale */
    int      ended;
    uint64_t retry_at, failed_at;
    int      fails;
    eng_state told; core_id told_id; int32_t told_idx;
    int64_t  live_ms;                 /* the queue's place while a live source plays */
    int      quit;
} cstate;

static void c_event(engine *e, eng_event_type t, core_id id, int32_t v)
{
    eng_event ev = { t, id, v };
    if (e->hooks.event) e->hooks.event(e->hooks.ctx, &ev);
}

static void c_state(engine *e, eng_state s) { lock(e); e->st = s; unlock(e); }

/* Tells the audio thread what to do. wait: until it has done so. */
static int c_audio(engine *e, uint32_t mode, int wait_ms)
{
    uint32_t r = ((ld(&e->a_req) >> 2) + 1u) << 2 | mode;
    uint64_t end = eng_now_us() + (uint64_t)wait_ms * 1000u;
    st32(&e->a_req, r);
    eng_sig_post(&e->sa);
    if (!wait_ms) return 0;
    while (ld(&e->a_ack) != r) {
        uint64_t now = eng_now_us();
        if (now >= end) { eng_sig_post(&e->sc); return CORE_ERR_TIMEOUT; }
        eng_sig_wait(&e->sc, (int)((end - now) / 1000u) + 1);
    }
    eng_sig_post(&e->sc);       /* the wait may have taken the post of a command or a flag */
    return 0;
}

static int c_route_again(engine *e) { return out_route(e->out, e->port, e->target[0] ? e->target : NULL); }

static void c_run(engine *e)
{
    /* A new try after a fault, because the user asks for it. If it fails the start will say so. */
    if (out_get_state(e->out) == OUT_FAULT) c_route_again(e);
    c_audio(e, A_RUN, 0);
}

static int64_t where(engine *e, int extrapolate)  /* ms in the track; lk is held */
{
    uint32_t w[PW_COUNT], s = 0;
    int i;
    const seg *n = &e->now;
    for (i = 0; i < 100 && !s; i++) s = words_get(&e->pub_seq, e->pub, w, PW_COUNT);
    if (e->hold_ms >= 0 || !s || w[PW_GEN] != ld(&e->job_seq) || !n->rate) return e->hold_ms >= 0 ? e->hold_ms : n->base_ms;
    if (w[PW_SEG] + 1 == ld(&e->n_ctl) || ld(&e->n_ctl) == 0) {
        uint64_t played = (uint64_t)w[PW_HI] << 32 | w[PW_LO];
        int64_t ms;
        if (extrapolate && w[PW_RUN]) {
            uint64_t age = eng_now_us() - ((uint64_t)w[PW_THI] << 32 | w[PW_TLO]);
            uint64_t more = age > 2000000u ? w[PW_AHEAD] : age * n->rate / 1000000u;
            played += more > w[PW_AHEAD] ? w[PW_AHEAD] : more;
        }
        ms = n->base_ms + (int64_t)(played * 10u * n->speed / n->rate);
        return n->dur_ms >= 0 && ms > n->dur_ms ? n->dur_ms : ms;
    }
    /* the next track is heard already, its event is on the way */
    return w[PW_SEG] + 1 > ld(&e->n_ctl) && n->dur_ms >= 0 ? n->dur_ms : n->base_ms;
}

static void c_told(engine *e, cstate *c, core_id id, int32_t idx, int always)
{
    if (!always && id == c->told_id && idx == c->told_idx) return;
    c->told_id = id;
    c->told_idx = idx;
    c_event(e, ENG_EV_TRACK, id, idx);
}

/* Takes in the tracks whose first sample was heard since the last look. 1: the next of them is no
 * longer in the queue. It stays, c_heard decides. */
static int c_take(engine *e, cstate *c)
{
    for (;;) {
        uint32_t k;
        int32_t idx;
        int live;
        lock(e);
        k = ld(&e->n_ctl);
        if (e->newq || k >= ld(&e->n_heard)) { unlock(e); return 0; }
        idx = e->segq[k % SEGS];
        live = e->live;
        if (!live && idx < 0) { unlock(e); return 1; }
        e->now = *SEG(e, k);
        e->hold_ms = -1;
        if (!live) e->cur = idx;
        st32(&e->n_ctl, k + 1);
        unlock(e);
        eng_sig_post(&e->sd);
        if (live) continue;
        c_told(e, c, SEG(e, k)->id, idx, k > 0);  /* repeat one: each round counts */
    }
}

/* Silence now. Afterwards both other threads leave the ring alone. */
static void c_stop_audio(engine *e, cstate *c)
{
    int unheard = 0, more = 0;
    uint32_t r = ((ld(&e->a_req) >> 2) + 1u) << 2 | A_PARK;
    st32(&e->a_req, r);
    eng_sig_post(&e->sa);
    out_halt(e->out, &unheard);               /* first the silence, then the book-keeping */
    while (ld(&e->a_ack) != r) eng_sig_wait(&e->sc, 50);
    /* It may have been between two calls and started the stream again. Cheap when it did not. */
    if (out_get_state(e->out) != OUT_CLOSED && out_get_state(e->out) != OUT_FAULT) {
        out_halt(e->out, &more);
        if (more > 0) unheard += more;
    }
    st32(&e->a_short, 0);
    st32(&e->a_rewind, (unheard > 0 ? (uint32_t)unheard : 0u) + 1u);
    c_audio(e, A_PARK, 5000);
    if (ld(&e->a_short)) c->need_job = 1;
    atomic_store(&e->flags, 0u);
    c->retry_at = 0;
    c_take(e, c);   /* a track that began in this moment counts, or the place would be the old track's end */
}

/* Hands the decode thread a new start. The audio thread is parked. */
static void c_job(engine *e, int type, int64_t ms, const decoder *live)
{
    uint32_t s;
    lock(e);
    s = ld(&e->job_seq) + 1u;
    e->job.type = type;
    e->job.ms = ms;
    if (live) e->job.live = *live;
    e->n_n = 0;
    st32(&e->job_seq, s);
    if (e->url_io && e->url_cancel) e->url_cancel(e->url_io);   /* or a silent server holds it up for seconds */
    unlock(e);
    atomic_fetch_add(&e->restarts, 1u);
    eng_sig_post(&e->sd);
    /* It answers before it opens anything; only a read that hangs can hold it up. */
    while (ld(&e->job_done) != s) eng_sig_wait(&e->sc, 50);
    eng_sig_post(&e->sc);
}

/* These make it quiet, or must reach the output in any case: a fade does not hold them up, and a full
 * list of commands does not turn them away. */
static int must_pass(int type) { return type == C_PAUSE || type == C_STOP || type == C_ROUTE || type == C_RELEASE || type == C_QUIT; }

/* Fades out before a skip, and gives up at once when a command comes that wants silence now or a
 * different source: a pulled plug must not wait for the end of a fade of up to 3 s. */
static void c_fade(engine *e, int ms)
{
    uint32_t r = ((ld(&e->a_req) >> 2) + 1u) << 2 | A_FADE;
    uint64_t end = eng_now_us() + (uint64_t)(ms + 2500) * 1000u, now;
    st32(&e->a_fade_ms, (uint32_t)ms);
    st32(&e->a_req, r);
    eng_sig_post(&e->sa);
    while (ld(&e->a_ack) != r && (now = eng_now_us()) < end) {
        int i, hurry = 0;
        lock(e);
        for (i = 0; i < e->c_n; i++) {
            int t = e->cmds[(e->c_at + i) % CMDS].type;
            hurry |= must_pass(t) || t == C_LIVE || t == C_NEWQ;
        }
        unlock(e);
        if (hurry) break;
        eng_sig_wait(&e->sc, (int)((end - now) / 1000u) + 1);
    }
    eng_sig_post(&e->sc);       /* the wait may have taken the post of a command or a flag */
}

static void c_end_live(engine *e, cstate *c)
{
    lock(e);
    e->live = 0;
    if (e->cur >= 0 && e->cur < e->q.n) e->now.id = e->q.it[e->cur].id;
    e->hold_ms = c->live_ms;
    unlock(e);
    c->need_job = 1;
}

/* Starts the track at the current index. play 0: only gets it ready. */
static void c_start(engine *e, cstate *c, int64_t ms, int play, int fadein)
{
    core_id id = 0;
    int32_t idx;
    lock(e);
    if (e->cur < 0 && e->q.n) e->cur = 0;
    idx = e->cur;
    if (idx >= 0) id = e->q.it[idx].id;
    if (id != e->now.id) { memset(&e->now, 0, sizeof e->now); e->now.dur_ms = -1; }
    e->now.id = id;
    e->hold_ms = ms;
    e->live = 0;
    unlock(e);
    c->need_job = 0;
    c->ended = 0;
    if (idx < 0) { c_state(e, ENG_STOPPED); return; }
    c_job(e, J_OPEN, ms, NULL);
    c_told(e, c, id, idx, 0);
    st32(&e->a_fadein_ms, (uint32_t)fadein);
    if (play) { c_state(e, ENG_LOADING); c_run(e); }
    else c_state(e, ENG_PAUSED);
}

static void c_queue_end(engine *e, cstate *c)
{
    c->ended = 1;
    lock(e);
    e->hold_ms = 0;
    e->st = ENG_STOPPED;
    unlock(e);
    c->need_job = 1;
}

static void c_notes(engine *e, cstate *c)
{
    note n;
    for (;;) {
        int have = 0, idx;
        lock(e);
        if (e->n_n) { n = e->notes[e->n_at]; e->n_at = (e->n_at + 1) % NOTES; e->n_n--; have = 1; }
        idx = e->cur;
        unlock(e);
        if (!have) return;
        if (n.gen != ld(&e->job_seq)) continue;
        if (n.type == N_ERROR) {
            c_event(e, ENG_EV_ERROR, n.id, n.err);
        } else if (n.type == N_OPENED) {
            if (!e->live) c_told(e, c, n.id, idx, 0);
        } else {
            int64_t ms;
            c_stop_audio(e, c);
            lock(e); ms = where(e, 0); e->hold_ms = ms; unlock(e);
            c->need_job = 1;
            c_state(e, ENG_PAUSED);
            c_event(e, ENG_EV_ERROR, n.id, n.err);
        }
    }
}

static void c_heard(engine *e, cstate *c)
{
    while (c_take(e, c)) {  /* removed from the queue when it was too late to take it back */
        uint32_t k;
        int due;
        lock(e);
        k = ld(&e->n_ctl);
        e->now = *SEG(e, k);
        e->hold_ms = -1;
        st32(&e->n_ctl, k + 1);
        due = e->curgone;   /* the current track itself: C_CURGONE is on its way and knows where to go */
        if (!due) e->go_idx = eng_q_next(&e->q, e->cur, e->rep, 1);
        unlock(e);
        eng_sig_post(&e->sd);
        if (due) continue;
        c->go = 1; c->go_ms = 0; c->go_fade = 0;
        return;
    }
}

static void c_flags(engine *e, cstate *c)
{
    uint32_t f = atomic_exchange(&e->flags, 0u);
    if (f & (F_STARTED | F_STARVED)) {
        lock(e);
        if (e->st == ENG_LOADING || e->st == ENG_PLAYING) e->st = f & F_STARTED ? ENG_PLAYING : ENG_LOADING;
        unlock(e);
    }
    if (f & F_ENDED) {
        if (e->live) {
            c_end_live(e, c);
            c_state(e, ENG_PAUSED);
        } else {
            c_queue_end(e, c);
            c->told = ENG_STOPPED;
            c_event(e, ENG_EV_STATE, 0, ENG_STOPPED);
            c_event(e, ENG_EV_END, 0, 0);
        }
    }
    if (f & F_FAILED) {
        int err = atomic_load(&e->a_err);
        uint64_t now = eng_now_us();
        int64_t ms;
        int dop;
        c_stop_audio(e, c);
        lock(e);
        ms = where(e, 0);
        dop = err == CORE_ERR_UNSAFE && e->now.mode == OUT_DOP && !e->dop_no;
        if (dop) e->dop_no = 1;
        unlock(e);
        if (dop) { c_start(e, c, ms, 1, 0); return; }   /* this output will not take it: as PCM then */
        if (now - c->failed_at > 10000000u) c->fails = 0;
        c->failed_at = now;
        if (err != CORE_ERR_UNSAFE && c->fails++ == 0) {
            c->retry_at = now + 1000000u;
            c_state(e, ENG_LOADING);
        } else {
            c_state(e, ENG_PAUSED);
            c_event(e, ENG_EV_ERROR, 0, err);
        }
    }
}

static void c_retry(engine *e, cstate *c)
{
    int r;
    c->retry_at = 0;
    r = c_route_again(e);  /* the only way out of OUT_FAULT */
    if (r < 0) {
        c_state(e, ENG_PAUSED);
        c_event(e, ENG_EV_ERROR, 0, r);
        return;
    }
    c_run(e);
}

static void c_go(engine *e, cstate *c, int hurry)
{
    eng_state s;
    int fade, newq;
    int32_t idx;
    core_id id = 0;
    c->go = 0;
    lock(e);
    s = e->st;
    fade = e->fade_ms;
    idx = e->go_idx;
    /* With a new queue the index means another track. Its C_NEWQ is next and stops everything. */
    if (e->newq || (s == ENG_STOPPED && idx < 0)) { unlock(e); return; }
    if (s == ENG_STOPPED) {
        idx = idx < e->q.n ? idx : e->q.n - 1;
        e->n_go += idx != e->cur;
        e->cur = idx;
        e->dec_idx = -1;
        e->hold_ms = c->go_ms;
        if (idx >= 0) id = e->q.it[idx].id;
        if (id != e->now.id) { memset(&e->now, 0, sizeof e->now); e->now.dur_ms = -1; e->now.id = id; }
        unlock(e);
        c->ended = 0;
        c_told(e, c, id, idx, 0);
        return;
    }
    unlock(e);
    if (s == ENG_PLAYING && c->go_fade && fade > 0 && !hurry) {
        c_fade(e, fade);
    } else {
        fade = 0;
    }
    c_stop_audio(e, c);
    lock(e);
    newq = e->newq;
    idx = e->go_idx;              /* read again: an edit may have moved it during the fade */
    if (!newq && idx >= 0) {
        idx = idx < e->q.n ? idx : e->q.n - 1;
        e->n_go += idx != e->cur;
        e->cur = idx;
        e->dec_idx = -1;          /* decode may still be busy with the old place and must not write cur */
    }
    unlock(e);
    if (newq) return;
    if (idx < 0) {                /* next after the last track */
        c_job(e, J_CLOSE, 0, NULL);
        c_queue_end(e, c);
        c->told = ENG_STOPPED;
        c_event(e, ENG_EV_STATE, 0, ENG_STOPPED);
        c_event(e, ENG_EV_END, 0, 0);
        return;
    }
    c_start(e, c, c->go_ms, s != ENG_PAUSED, fade);
}

static void c_dsp(engine *e, cstate *c)
{
    union { eng_dsp_plan p; uint32_t w[PLAN_WORDS]; } u;
    eng_dsp d;
    int restart = 0;
    int64_t ms = 0;
    eng_state s;
    memset(&u, 0, sizeof u);
    lock(e); d = e->dsp; unlock(e);
    eng_dsp_make_plan(&u.p, &d);
    lock(e);
    s = e->st;
    e->pre = u.p.pre;
    e->plan_dirty = 1;          /* a DSD track that is ready may have to go out in another way now */
    if (!e->live && s != ENG_STOPPED && e->now.rate && e->now.file.sample == SAMPLE_DSD8 && !c->need_job &&
        (dsd_out(e, e->now.file.rate, &e->now.rg) != e->now.mode || old_dsd_gain(e, &e->now))) restart = 1;
    if (!e->live && s != ENG_STOPPED && e->now.rate && e->now.file.sample == SAMPLE_S32 && e->now.file.rate <= 48000 &&
        e->now.speed != d.speed && !c->need_job) restart = 1;
    unlock(e);
    eng_sig_post(&e->sd);
    /* Quieter first when the stream stops anyway, or the last piece of it would get the new plan late. */
    if (restart) c_stop_audio(e, c);
    words_put(&e->plan_seq, e->plan_w, u.w, PLAN_WORDS);
    if (restart) {  /* the speed, the DSD gain, or PCM instead of DSD, is worked into the ring */
        lock(e); ms = where(e, 0); unlock(e);
        c_start(e, c, ms, s != ENG_PAUSED, 0);
    }
}

/* Returns what the output said. */
static int c_route(engine *e, cstate *c, const cmd *m)
{
    eng_state s;
    eng_pipe_key k;
    seg now;
    int r, play, stale;
    int64_t ms;
    lock(e); s = e->st; unlock(e);
    play = (s == ENG_PLAYING || s == ENG_LOADING) && m->b;
    c_stop_audio(e, c);
    r = out_route(e->out, (core_port)m->a, m->s[0] ? m->s : NULL);
    lock(e);
    ms = where(e, 0);
    e->port = (core_port)m->a;
    memcpy(e->target, m->s, sizeof e->target);
    e->dop_no = 0;
    unlock(e);
    c->fails = 0;
    if (s == ENG_STOPPED) { if (r < 0) c_event(e, ENG_EV_ERROR, 0, r); return r; }
    lock(e);
    if (!e->live) e->hold_ms = ms;
    now = e->now;
    unlock(e);
    stale = !now.rate || d_choose(e, &now.file, &now.rg, e->live, &k) < 0 || k.out_rate != now.rate || k.mode != now.mode;
    if (stale || ld(&e->n_push) > ld(&e->n_ctl)) c->need_job = 1;
    else if (!c->need_job) { lock(e); e->hold_ms = -1; unlock(e); }   /* need_job from before: hold_ms is the only record of the place */
    if (r < 0) {
        c_state(e, ENG_PAUSED);
        c_event(e, ENG_EV_ERROR, 0, r);
        return r;
    }
    if (!play) { c_state(e, ENG_PAUSED); return r; }
    if (e->live) {
        if (c->need_job) { c->need_job = 0; c_job(e, J_FLUSH, 0, NULL); }
        c_state(e, ENG_LOADING);
        c_run(e);
    } else if (c->need_job) {
        c_start(e, c, ms, 1, 0);
    } else {
        c_state(e, ENG_LOADING);
        c_run(e);
    }
    return r;
}

static void c_do(engine *e, cstate *c, cmd *m)
{
    eng_state s;
    int64_t ms;
    int32_t cur;
    int live;
    lock(e);
    s = e->st;
    cur = c->go ? e->go_idx : e->cur;
    live = e->live;
    unlock(e);
    switch (m->type) {
    case C_PLAY:
        st32(&e->a_fadein_ms, 0);
        if (live && s == ENG_PAUSED) {                  /* go on with the live source, without the old rest */
            c_job(e, J_FLUSH, 0, NULL);
            c_state(e, ENG_LOADING);
            c_run(e);
        } else if (live) {
            c_stop_audio(e, c);
            c_job(e, J_CLOSE, 0, NULL);
            c_end_live(e, c);
            lock(e); ms = e->hold_ms; unlock(e);
            c_start(e, c, ms < 0 ? 0 : ms, 1, 0);
        } else if (s == ENG_STOPPED || (s == ENG_PAUSED && c->need_job)) {
            lock(e);
            if (c->ended && !e->newq) { e->cur = e->q.n ? 0 : -1; e->dec_idx = -1; }
            ms = e->hold_ms < 0 ? 0 : e->hold_ms;
            unlock(e);
            c_start(e, c, ms, 1, 0);
        } else if (s == ENG_PAUSED) {
            c_state(e, ENG_LOADING);
            c_run(e);
        }
        break;
    case C_PAUSE:
        if (s != ENG_PLAYING && s != ENG_LOADING) break;
        c_stop_audio(e, c);
        if (c->need_job) { lock(e); e->hold_ms = where(e, 0); unlock(e); }
        c_state(e, ENG_PAUSED);
        break;
    case C_STOP:
        if (s == ENG_STOPPED) break;
        c_stop_audio(e, c);
        c_job(e, J_CLOSE, 0, NULL);
        if (live) c_end_live(e, c);
        lock(e); e->hold_ms = live ? c->live_ms : 0; e->st = ENG_STOPPED; unlock(e);
        c->need_job = 1;
        break;
    case C_NEXT:
        if (live) break;
        lock(e);
        cur = eng_q_next(&e->q, c->go ? e->go_idx : e->cur, e->rep, 1);
        if (cur >= 0 || s != ENG_STOPPED) e->go_idx = cur;
        unlock(e);
        if (cur < 0 && s == ENG_STOPPED) break;
        c->go = c->go_fade = 1; c->go_ms = 0;
        break;
    case C_PREV:
        if (live) break;
        lock(e);
        ms = c->go ? c->go_ms : where(e, 1);
        cur = c->go ? e->go_idx : e->cur;
        if (ms <= 3000) cur = eng_q_prev(&e->q, cur, e->rep);
        if (cur >= 0) e->go_idx = cur;
        unlock(e);
        if (cur < 0) break;
        c->go = c->go_fade = 1; c->go_ms = 0;
        break;
    case C_JUMP:
        if (live) { c_stop_audio(e, c); c_job(e, J_CLOSE, 0, NULL); c_end_live(e, c); }
        c->go = c->go_fade = 1; c->go_ms = 0;   /* go_idx: set when the command was taken out */
        break;
    case C_SEEK:
        if (live || cur < 0) break;
        if (!c->go) { c->go_fade = 0; lock(e); e->go_idx = e->cur; unlock(e); }
        c->go = 1; c->go_ms = m->v < 0 ? 0 : m->v;
        break;
    case C_NEWQ:
        if (!live && s != ENG_STOPPED) {
            c_stop_audio(e, c);
            c_job(e, J_CLOSE, 0, NULL);
            c_state(e, ENG_STOPPED);
        }
        c->go = 0;
        c->ended = 0;
        c->need_job = 1;
        c->told_id = 0;
        c->live_ms = 0;
        lock(e);
        if (!live) {
            e->hold_ms = 0;
            memset(&e->now, 0, sizeof e->now);
            e->now.dur_ms = -1;
            if (e->cur >= 0) e->now.id = e->q.it[e->cur].id;
            st32(&e->n_ctl, ld(&e->n_heard));   /* what the old queue played last is not news any more */
        }
        e->newq--;
        unlock(e);
        break;
    case C_CURGONE: {
        int moved;
        lock(e); e->curgone--; moved = (uint32_t)m->v != e->n_go; unlock(e);
        if (moved) break;       /* a jump went to another track since then. That one plays on */
        if (live || s == ENG_STOPPED) {
            lock(e);
            if (!live) { e->hold_ms = 0; if (e->cur >= 0) e->now.id = e->q.it[e->cur].id; }
            c->live_ms = 0;
            unlock(e);
            break;
        }
        lock(e); e->go_idx = e->cur; unlock(e);
        c->go = 1; c->go_fade = 0; c->go_ms = 0;
        break;
    }
    case C_DSP: c_dsp(e, c); break;
    case C_DSDMODE:
        lock(e);
        e->dop_no = 0;
        live = live || e->now.file.sample != SAMPLE_DSD8 || !e->now.rate;
        unlock(e);
        if (live || s == ENG_STOPPED || c->need_job) break;
        c_stop_audio(e, c);
        lock(e); ms = where(e, 0); unlock(e);
        c_start(e, c, ms, s != ENG_PAUSED, 0);
        break;
    case C_ROUTE: {
        int r = c_route(e, c, m);
        if (m->v) c_event(e, ENG_EV_ROUTED, (core_id)m->v, r < 0 ? r : CORE_OK);
        break;
    }
    case C_RELEASE:
        c_stop_audio(e, c);
        lock(e); ms = where(e, 0); unlock(e);
        c_job(e, J_CLOSE, 0, NULL);
        if (live) { c_end_live(e, c); ms = c->live_ms; }
        lock(e);
        e->hold_ms = ms;
        if (s != ENG_STOPPED) e->st = ENG_PAUSED;
        unlock(e);
        c->need_job = 1;
        break;
    case C_LIVE:
        if (!live) {
            c_stop_audio(e, c);
            lock(e); c->live_ms = where(e, 0); unlock(e);
        } else {
            c_stop_audio(e, c);
        }
        lock(e);
        e->live = m->a;
        memset(&e->now, 0, sizeof e->now);
        e->now.dur_ms = -1;
        e->hold_ms = 0;
        unlock(e);
        c->go = 0;
        c_job(e, J_LIVE, 0, &m->live);
        c->told_id = 0;
        if (m->b) { c_state(e, ENG_PAUSED); break; }     /* C_PLAY goes on from here as after a pause */
        c_state(e, ENG_LOADING);
        c_run(e);
        break;
    case C_QUIT:
        c_stop_audio(e, c);
        c->quit = 1;
        break;
    default: break;
    }
}

static void *control_main(void *arg)
{
    engine *e = arg;
    cstate c;
    memset(&c, 0, sizeof c);
    c.need_job = 1;
    eng_self_nice(-5);
    while (!c.quit) {
        int ms = -1, have, n_done = 0;
        cmd m;
        eng_state s;
        lock(e); have = e->c_n; unlock(e);
        if (c.retry_at) {
            uint64_t now = eng_now_us();
            ms = now >= c.retry_at ? 0 : (int)((c.retry_at - now) / 1000u) + 1;
        }
        if (!have && !c.go) eng_sig_wait(&e->sc, ms);
        c_notes(e, &c);
        lock(e); have = e->newq; unlock(e);
        if (!have) { c_heard(e, &c); c_flags(e, &c); }
        for (;;) {
            lock(e);
            have = e->c_n;
            if (have) {
                m = e->cmds[e->c_at];
                memset(&e->cmds[e->c_at], 0, sizeof m);
                e->c_at = (e->c_at + 1) % CMDS;
                e->c_n--;
                if (m.type == C_JUMP) e->go_idx = m.a;   /* from here on refs() moves this one along */
            }
            unlock(e);
            if (!have) break;
            /* A jump waits for the commands behind it, unless one of them needs its result. */
            if (c.go && m.type != C_NEXT && m.type != C_PREV && m.type != C_JUMP && m.type != C_SEEK && m.type != C_NEWQ)
                c_go(e, &c, must_pass(m.type) || m.type == C_LIVE);
            c_do(e, &c, &m);
            n_done++;
            if (c.quit) break;
        }
        if (c.quit) break;
        if (c.go) c_go(e, &c, 0);
        if (c.retry_at && eng_now_us() >= c.retry_at) c_retry(e, &c);
        lock(e); s = e->st; unlock(e);
        if (s != c.told) { c.told = s; c_event(e, ENG_EV_STATE, 0, (int32_t)s); }
        atomic_fetch_add(&e->c_done, (uint32_t)n_done);
    }
    st32(&e->quit, 1);
    lock(e);
    if (e->url_io && e->url_cancel) e->url_cancel(e->url_io);
    unlock(e);
    eng_sig_post(&e->sa);
    eng_sig_post(&e->sd);
    return NULL;
}

/* ======================= public calls ======================= */

static cmd *pending(engine *e, int i) { return &e->cmds[(e->c_at + i) % CMDS]; }

/* lk held. Every place is taken, and the new command must get in: takes out the one that is missed least.
 * First a play, then another step in the queue: the new command is behind them and stops what they start.
 * Else there are more of these commands than kinds of them, and the older of two equal ones goes. */
static void make_room(engine *e, int *resume)
{
    int i, j, at = -1;
    for (i = 0; i < e->c_n && at < 0; i++) if (pending(e, i)->type == C_PLAY) at = i;
    for (i = 0; i < e->c_n && at < 0; i++) {
        int t = pending(e, i)->type;
        if (t == C_NEXT || t == C_PREV || t == C_JUMP || t == C_SEEK) at = i;
    }
    for (i = 0; i < e->c_n && at < 0; i++)
        for (j = i + 1; j < e->c_n && at < 0 && must_pass(pending(e, i)->type); j++)
            if (pending(e, j)->type == pending(e, i)->type) at = i;
    if (at < 0) return;
    if (pending(e, at)->type == C_ROUTE && !pending(e, at)->b) *resume = 0;
    for (; at + 1 < e->c_n; at++) *pending(e, at) = *pending(e, at + 1);
    e->c_n--;
}

static int put(engine *e, const cmd *m)   /* lk is held */
{
    int i, lim, resume = 1, room = 1;
    if (e->c_n) {  /* only the last of several seeks counts, and a second pause right behind the first is the same */
        cmd *l = pending(e, e->c_n - 1);
        if (l->type == m->type && (m->type == C_SEEK || m->type == C_JUMP || must_pass(m->type))) {
            int b = l->b;
            *l = *m;
            if (m->type == C_ROUTE) l->b &= b;   /* one of them wanted it to stay quiet */
            return CORE_OK;
        }
    }
    if (m->type == C_DSP || m->type == C_DSDMODE)   /* they carry nothing, control looks up the newest values */
        for (i = 0; i < e->c_n; i++) if (pending(e, i)->type == m->type) return CORE_OK;
    lim = m->type == C_QUIT ? CMDS : must_pass(m->type) || m->type == C_DSP || m->type == C_DSDMODE ? CMDS - 1 : NORMAL;
    if (e->c_n >= lim) {
        if (!must_pass(m->type)) return CORE_ERR_BUSY;
        i = e->c_n;
        make_room(e, &resume);
        if (e->c_n == i) return CORE_ERR_BUSY;
        room = 0;                 /* it takes the other one's place in the count too */
    }
    e->cmds[(e->c_at + e->c_n) % CMDS] = *m;
    if (!resume) pending(e, e->c_n)->b &= m->type != C_ROUTE;
    e->c_n++;
    if (room) atomic_fetch_add(&e->c_posted, 1u);
    return CORE_OK;
}

static int post(engine *e, const cmd *m)
{
    int r;
    lock(e);
    r = put(e, m);
    unlock(e);
    if (r == CORE_OK) eng_sig_post(&e->sc);
    return r;
}

static int simple(engine *e, int type, int a, int b, int64_t v)
{
    cmd m;
    if (!e) return CORE_ERR_ARG;
    memset(&m, 0, sizeof m);
    m.type = type; m.a = a; m.b = b; m.v = v;
    return post(e, &m);
}

engine *eng_new(output *out, const eng_hooks *hooks)
{
    engine *e;
    uint32_t i;
    if (!out || !hooks) return NULL;
    e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->out = out;
    e->hooks = *hooks;
    e->ring = malloc((size_t)RING_FRAMES * 8);
    e->D.fbuf = malloc(ENG_FILE_BUF);
    e->D.in = malloc(ENG_PIPE_IN * 8 * sizeof(int32_t));
    e->D.out = malloc((size_t)ENG_PIPE_OUT * 8);
    e->D.f.fd = -1;
    if (!e->ring || !e->D.fbuf || !e->D.in || !e->D.out) goto fail;
    memset(e->ring, 0, (size_t)RING_FRAMES * 8);   /* all pages are there before the music starts */
    eng_lock_memory(e->ring, (size_t)RING_FRAMES * 8);
    if (pthread_mutex_init(&e->lk, NULL)) goto fail;
    eng_sig_init(&e->sa); eng_sig_init(&e->sd); eng_sig_init(&e->sc);
    e->cur = e->dec_idx = e->end_x = e->go_idx = -1;
    for (i = 0; i < SEGS; i++) e->segq[i] = e->segx[i] = -1;
    e->gapless = 1;
    e->dsp.speed = e->dsp.width = 100;
    e->pre = 1.0f;
    e->hold_ms = 0;
    e->now.dur_ms = -1;
    e->port = out_get_port(out);
    e->q.rng = (uint32_t)eng_now_us() | 1u;
    if (eng_thread(&e->ta, 64 * 1024, audio_main, e) < 0) goto fail2;
    if (eng_thread(&e->td, 128 * 1024, decode_main, e) < 0) { st32(&e->quit, 1); eng_sig_post(&e->sa); pthread_join(e->ta, NULL); goto fail2; }
    if (eng_thread(&e->tc, 64 * 1024, control_main, e) < 0) {
        st32(&e->quit, 1);
        eng_sig_post(&e->sa); eng_sig_post(&e->sd);
        pthread_join(e->ta, NULL); pthread_join(e->td, NULL);
        goto fail2;
    }
    return e;
fail2:
    pthread_mutex_destroy(&e->lk);
    eng_sig_free(&e->sa); eng_sig_free(&e->sd); eng_sig_free(&e->sc);
fail:
    free(e->ring); free(e->D.fbuf); free(e->D.in); free(e->D.out);
    free(e);
    return NULL;
}

void eng_free(engine *e)
{
    cmd m;
    if (!e) return;
    memset(&m, 0, sizeof m);
    m.type = C_QUIT;
    post(e, &m);
    pthread_join(e->tc, NULL);
    pthread_join(e->ta, NULL);
    pthread_join(e->td, NULL);
    while (e->c_n) {  /* a live source that never got its turn */
        cmd *l = &e->cmds[e->c_at];
        if (l->type == C_LIVE) dec_close(&l->live);
        e->c_at = (e->c_at + 1) % CMDS;
        e->c_n--;
    }
    pthread_mutex_destroy(&e->lk);
    eng_sig_free(&e->sa); eng_sig_free(&e->sd); eng_sig_free(&e->sc);
    eng_q_free(&e->q);
    free(e->ring); free(e->D.fbuf); free(e->D.in); free(e->D.out);
    free(e);
}

void eng_set_url_opener(engine *e, int (*open)(const char *, dec_io *), void (*close)(dec_io *), void (*cancel)(dec_io *))
{
    e->url_open = open;
    e->url_close = close;
    e->url_cancel = cancel;
}

/* ---- queue ---- changed at once, in the caller's thread. The decode thread then checks whether
 * what it has prepared is still right. */

static void changed(engine *e) { eng_sig_post(&e->sd); eng_sig_post(&e->sc); c_event(e, ENG_EV_QUEUE, 0, 0); }

static void shuffle_now(engine *e)
{
    eng_refs r;
    int32_t pin[3];
    int n = 0;
    uint32_t k = ld(&e->n_ctl), end = ld(&e->n_push);
    refs(e, &r);
    if (e->cur >= 0) pin[n++] = e->cur;
    for (k = k ? k : 1; !e->live && k < end && n < 3; k++) {  /* decoded already: stays the next one */
        int32_t x = e->segq[k % SEGS];
        int i, seen = x < 0;
        for (i = 0; i < n; i++) seen |= pin[i] == x;
        if (seen) break;
        pin[n++] = x;
    }
    eng_q_shuffle(&e->q, pin, n, &r);
}

int eng_set_queue(engine *e, const core_id *ids, int n, int start)
{
    int r, i;
    cmd m;
    if (!e || n < 0 || (n && (start < 0 || start >= n))) return CORE_ERR_ARG;
    lock(e);
    if (e->c_n >= NORMAL) { unlock(e); return CORE_ERR_BUSY; }
    r = eng_q_set(&e->q, ids, n);
    if (r >= 0) {
        for (i = 0; i < SEGS; i++) e->segq[i] = e->segx[i] = -1;
        e->dec_idx = e->end_x = -1;
        e->cur = n ? start : -1;
        if (e->shuffle_on && n) {
            eng_refs rf;
            int32_t pin = e->cur;
            refs(e, &rf);
            eng_q_shuffle(&e->q, &pin, 1, &rf);
        }
        e->hold_ms = 0;
        /* In the same breath as the change: no other command can come between, and there is room. */
        memset(&m, 0, sizeof m);
        m.type = C_NEWQ;
        e->newq++;
        put(e, &m);
    }
    unlock(e);
    if (r < 0) return r;
    changed(e);
    return CORE_OK;
}

int eng_insert(engine *e, const core_id *ids, int n, int at)
{
    eng_refs rf;
    int r;
    if (!e) return CORE_ERR_ARG;
    lock(e);
    refs(e, &rf);
    if (at == -1) at = e->q.n;
    else if (at == -2) at = e->cur + 1;
    r = eng_q_insert(&e->q, ids, n, at, &rf);
    if (e->cur < 0 && e->q.n) e->cur = 0;
    e->plan_dirty = 1;
    unlock(e);
    if (r >= 0 && n) changed(e);
    return r;
}

int eng_remove(engine *e, int index)
{
    eng_refs rf;
    int r, i, gone_now, go_gone, after;
    cmd m;
    if (!e) return CORE_ERR_ARG;
    lock(e);
    if (e->c_n >= NORMAL) { unlock(e); return CORE_ERR_BUSY; }
    refs(e, &rf);
    gone_now = index == e->cur;
    go_gone = index == e->go_idx;
    r = eng_q_remove(&e->q, index, &rf);
    if (r < 0) { unlock(e); return r; }
    after = index < e->q.n ? index : e->q.n - 1;     /* whoever wanted the removed track gets this one */
    if (go_gone) e->go_idx = after;
    for (i = 0; i < e->c_n; i++) {
        cmd *j = &e->cmds[(e->c_at + i) % CMDS];
        if (j->type == C_JUMP && j->a < 0) j->a = after;
    }
    if (gone_now) {
        e->cur = after;
        memset(&m, 0, sizeof m);
        m.type = C_CURGONE;
        m.v = (int64_t)e->n_go;
        e->curgone++;
        put(e, &m);
    }
    e->plan_dirty = 1;
    unlock(e);
    changed(e);
    return r;
}

int eng_move(engine *e, int from, int to)
{
    eng_refs rf;
    int r;
    if (!e) return CORE_ERR_ARG;
    lock(e);
    refs(e, &rf);
    r = eng_q_move(&e->q, from, to, &rf);
    e->plan_dirty = 1;
    unlock(e);
    if (r >= 0 && from != to) changed(e);
    return r;
}

int eng_get_queue(engine *e, int first, core_id *out, int max)
{
    int i, n = 0;
    if (!e || first < 0 || max < 0 || (max && !out)) return CORE_ERR_ARG;
    lock(e);
    for (i = first; i < e->q.n && n < max; i++) out[n++] = e->q.it[i].id;
    unlock(e);
    return n;
}

static int in_live(engine *e) { int r; lock(e); r = e->live; unlock(e); return r; }

int eng_jump(engine *e, int index)
{
    int n;
    if (!e) return CORE_ERR_ARG;
    lock(e); n = e->q.n; unlock(e);
    return index < 0 || index >= n ? CORE_ERR_ARG : simple(e, C_JUMP, index, 0, 0);
}

int eng_play(engine *e)    { return simple(e, C_PLAY, 0, 0, 0); }
int eng_pause(engine *e)   { return simple(e, C_PAUSE, 0, 0, 0); }
int eng_stop(engine *e)    { return simple(e, C_STOP, 0, 0, 0); }
int eng_next(engine *e)    { return e && in_live(e) ? CORE_ERR_STATE : simple(e, C_NEXT, 0, 0, 0); }
int eng_prev(engine *e)    { return e && in_live(e) ? CORE_ERR_STATE : simple(e, C_PREV, 0, 0, 0); }
int eng_seek(engine *e, int64_t ms) { return e && in_live(e) ? CORE_ERR_STATE : simple(e, C_SEEK, 0, 0, ms); }
int eng_release(engine *e) { return simple(e, C_RELEASE, 0, 0, 0); }

static int post_live(engine *e, svc_live kind, const decoder *live, int paused)
{
    cmd m;
    int r;
    if (!e || !live || !live->ops || kind == LIVE_NONE) return CORE_ERR_ARG;
    memset(&m, 0, sizeof m);
    m.type = C_LIVE;
    m.a = (int)kind;
    m.b = paused;
    m.live = *live;
    r = post(e, &m);
    if (r < 0) dec_close(&m.live);  /* it is ours from the moment of the call */
    return r;
}

int eng_play_live(engine *e, svc_live kind, const decoder *live) { return post_live(e, kind, live, 0); }
int eng_load_live(engine *e, svc_live kind, const decoder *live) { return post_live(e, kind, live, 1); }

int eng_set_modes(engine *e, int shuffle, eng_repeat repeat, int gapless, int fade_ms)
{
    int q = 0;
    if (!e || (unsigned)repeat > ENG_REPEAT_ONE) return CORE_ERR_ARG;
    lock(e);
    if (!!shuffle != e->shuffle_on) {
        eng_refs r;
        e->shuffle_on = !!shuffle;
        refs(e, &r);
        if (shuffle) shuffle_now(e);
        else eng_q_unshuffle(&e->q, &r);
        q = 1;
    }
    e->rep = repeat;
    e->gapless = !!gapless;
    e->fade_ms = fade_ms < 0 ? 0 : fade_ms > 3000 ? 3000 : fade_ms;
    e->plan_dirty = 1;
    unlock(e);
    eng_sig_post(&e->sd);
    if (q) changed(e);
    return CORE_OK;
}

int eng_set_dsp(engine *e, const eng_dsp *dsp)
{
    if (!e || !dsp) return CORE_ERR_ARG;
    lock(e);
    e->dsp = *dsp;
    if (e->dsp.speed < 50 || e->dsp.speed > 200) e->dsp.speed = 100;
    if (e->dsp.dsd_gain > 6) e->dsp.dsd_gain = 6;
    if (e->dsp.peq.n < 0 || e->dsp.peq.n > ENG_PEQ_BANDS) e->dsp.peq.n = 0;
    unlock(e);
    return simple(e, C_DSP, 0, 0, 0);
}

int eng_set_dsd_mode(engine *e, out_mode mode)
{
    if (!e || (unsigned)mode > OUT_DSD_NATIVE) return CORE_ERR_ARG;
    lock(e); e->dsd_mode = mode; unlock(e);
    return simple(e, C_DSDMODE, 0, 0, 0);
}

void eng_set_screen(engine *e, int lit)
{
    if (!e) return;
    atomic_store(&e->dark, lit ? 0u : 1u);
    eng_sig_post(&e->sd);            /* it may sleep until the ring is half empty */
}

int eng_reroute(engine *e, core_port port, const char *target, int resume) { return eng_reroute_no(e, port, target, resume, 0); }

int eng_reroute_no(engine *e, core_port port, const char *target, int resume, uint32_t no)
{
    cmd m;
    size_t n = target ? strlen(target) : 0;
    if (!e || (unsigned)port >= PORT_COUNT || n >= sizeof m.s) return CORE_ERR_ARG;
    memset(&m, 0, sizeof m);
    m.type = C_ROUTE;
    m.a = (int)port;
    m.b = !!resume;
    m.v = no;
    if (n) memcpy(m.s, target, n);
    return post(e, &m);
}

void eng_get_status(engine *e, eng_status *o)
{
    const seg *s;
    int shaped, i;
    memset(o, 0, sizeof *o);
    lock(e);
    s = &e->now;
    o->state = e->st;
    o->live = (uint8_t)e->live;
    o->index = e->live ? -1 : e->cur;
    o->count = e->q.n;
    o->id = e->live ? 0 : e->cur >= 0 && e->cur < e->q.n ? e->q.it[e->cur].id : 0;
    o->position_ms = where(e, 1);
    /* Small corrections of the clock must not show as a step back. */
    if (e->st == ENG_PLAYING && ld(&e->n_ctl) + (ld(&e->job_seq) << 8) == e->last_seg && o->position_ms < e->last_ms && e->last_ms - o->position_ms < 300)
        o->position_ms = e->last_ms;
    e->last_seg = ld(&e->n_ctl) + (ld(&e->job_seq) << 8);
    e->last_ms = o->position_ms;
    o->duration_ms = s->rate || e->live ? s->dur_ms : -1;
    o->codec = s->codec;
    o->file = s->file;
    o->out_rate = s->rate;
    o->out = (out_mode)s->mode;
    shaped = e->dsp.eq_on || e->dsp.tone_on;
    if (shaped) {
        for (i = 0, shaped = 0; i < CFG_EQ_BANDS; i++) shaped |= e->dsp.eq_on && e->dsp.eq[i];
        for (i = 0; i < CFG_TONE_BANDS; i++) shaped |= e->dsp.tone_on && e->dsp.tone[i];
    }
    shaped |= e->dsp.width != 100;
    for (i = 0; i < e->dsp.peq.n; i++) shaped |= e->dsp.peq.b[i].db != 0.0f;
    o->dsp_bypassed = s->rate && shaped && (s->rate > ENG_DSP_MAX_RATE || s->mode != OUT_PCM);
    /* Above the limit of the EQ its filters are out, but what it takes off for its boosts is not. Crossfeed has no limit. */
    o->bit_perfect = s->rate && s->straight && (!shaped || o->dsp_bypassed) && (s->mode != OUT_PCM || !e->dsp.crossfeed) &&
                     (s->mode != OUT_PCM || (eng_rg_gain(&s->rg, e->dsp.replaygain) == 1.0f && e->pre == 1.0f));
    o->shuffle = (uint8_t)e->shuffle_on;
    o->repeat = e->rep;
    unlock(e);
    o->underruns = atomic_load(&e->starved) + out_underruns(e->out);
}

int eng_sync(engine *e, int ms)
{
    uint32_t want = ld(&e->c_posted);
    uint64_t end = eng_now_us() + (uint64_t)ms * 1000u;
    while ((int32_t)(ld(&e->c_done) - want) < 0) {
        if (eng_now_us() >= end) return CORE_ERR_TIMEOUT;
        usleep(2000);
    }
    return CORE_OK;
}

int eng_get_unshuffled(engine *e, core_id *out, int max, int *current)
{
    int i, n;
    lock(e);
    n = e->q.n < max ? e->q.n : max;
    for (i = 0; i < e->q.n; i++)
        if (e->q.it[i].orig < (uint32_t)n) out[e->q.it[i].orig] = e->q.it[i].id;
    if (current) *current = e->cur >= 0 && e->cur < e->q.n ? (int)e->q.it[e->cur].orig : -1;
    unlock(e);
    return n;
}

void eng_get_counters(engine *e, eng_counters *c)
{
    c->starved = atomic_load(&e->starved);
    c->cuts = atomic_load(&e->cuts);
    c->late_cuts = atomic_load(&e->late_cuts);
    c->opens = atomic_load(&e->opens);
    c->restarts = atomic_load(&e->restarts);
    c->realtime = (int)atomic_load(&e->realtime);
}

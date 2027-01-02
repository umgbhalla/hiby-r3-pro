/* eng_int.h - shared inside core/engine only. Names start with eng_ or dec_io_. */
#ifndef ENG_INT_H
#define ENG_INT_H

#include "engine.h"

#include <pthread.h>
#include <stdatomic.h>

/* ======== eng_os.c: threads, sleeping, time ======== */

/* One thread sleeps on it, any thread wakes it. A post is never lost. eng_sig_post takes no
 * lock on Linux, so the real-time thread may call it. */
typedef struct eng_sig {
    _Atomic uint32_t v;
#ifndef __linux__
    pthread_mutex_t m;
    pthread_cond_t  c;
#endif
} eng_sig;

void     eng_sig_init(eng_sig *s);
void     eng_sig_free(eng_sig *s);
void     eng_sig_post(eng_sig *s);
int      eng_sig_wait(eng_sig *s, int ms);  /* ms < 0: no limit. 1: posted, 0: time is over */

int      eng_thread(pthread_t *t, size_t stack, void *(*fn)(void *), void *arg);
int      eng_self_realtime(void);           /* 0: SCHED_FIFO was given. Falls back to nice -15 */
void     eng_self_nice(int n);
void     eng_self_flush_denormals(void);
void     eng_lock_memory(void *p, size_t n);
uint64_t eng_now_us(void);

/* ======== eng_queue.c: the play queue. Plain data, the caller locks ======== */

typedef struct eng_item {
    core_id  id;
    uint32_t orig;   /* place in the unshuffled order; always a permutation of 0..n-1 */
} eng_item;

typedef struct eng_queue {
    eng_item *it;    /* in play order */
    int       n, cap;
    int       shuffled;
    uint32_t  rng;
} eng_queue;

/* ix points at indexes that other code holds (the current track, tracks already decoded).
 * Each edit moves them along with their item. An index whose item was removed becomes -1. */
typedef struct eng_refs { int32_t *ix[72]; int n; } eng_refs;

void eng_q_free(eng_queue *q);
int  eng_q_set(eng_queue *q, const core_id *ids, int n);
int  eng_q_insert(eng_queue *q, const core_id *ids, int n, int at, const eng_refs *r);
int  eng_q_remove(eng_queue *q, int index, const eng_refs *r);
int  eng_q_move(eng_queue *q, int from, int to, const eng_refs *r);
/* pin: items that go first, in this order (the current track, then what is decoded already). */
void eng_q_shuffle(eng_queue *q, const int32_t *pin, int n_pin, const eng_refs *r);
void eng_q_unshuffle(eng_queue *q, const eng_refs *r);
int  eng_q_next(const eng_queue *q, int i, eng_repeat rep, int user);  /* -1: nothing follows */
int  eng_q_prev(const eng_queue *q, int i, eng_repeat rep);

/* ======== eng_dsp.c: gain, tone, EQ, width. Runs on the audio thread ======== */

#define ENG_DSP_MAX_RATE 96000u
#define ENG_DSP_BLOCK    2048          /* frames in one eng_dsp_run */
#define ENG_DSP_FADE     1024          /* frames in which a changed plan takes over */
#define ENG_SECTIONS     (CFG_EQ_BANDS + 13 + ENG_PEQ_BANDS)

typedef struct eng_section { uint8_t type, no; float f, q, a; } eng_section;  /* no: which slider, band or filter. a = 10^(dB/40) */

/* Made by the control thread: everything that needs pow() and does not depend on the rate. */
typedef struct eng_dsp_plan {
    int         n;
    float       pre;         /* linear, 1 or less */
    float       pre_32k;     /* the same at 32 kHz: a band near the top is left out there, also one that cuts, so the rest may need more */
    float       width;       /* 1 is unchanged */
    float       cross;       /* crossfeed, 0 is none */
    uint8_t     replaygain;
    eng_section s[ENG_SECTIONS];
} eng_dsp_plan;

typedef struct eng_bank {
    int     n;
    float   pre, width, cross;
    float   lp, lp_z;                  /* crossfeed: its one low-pass */
    uint32_t key[ENG_SECTIONS];
    uint8_t svf[ENG_SECTIONS];
    float   c[ENG_SECTIONS][6];        /* biquad: b0 b1 b2 a1 a2. svf: a1 a2 a3 m0 m1 m2 */
    float   z[ENG_SECTIONS][4];        /* left, right: two each */
} eng_bank;

typedef struct eng_dsp_state {
    eng_bank bank[2];
    int      cur, fade;                /* fade: frames until bank[!cur] has taken over */
    float    gain;                     /* gain at the end of the last block */
    uint32_t rate;
    float    a[ENG_DSP_BLOCK * 2], b[ENG_DSP_BLOCK * 2];
} eng_dsp_state;

void  eng_dsp_make_plan(eng_dsp_plan *p, const eng_dsp *d);
void  eng_dsp_reset(eng_dsp_state *s, const eng_dsp_plan *p, uint32_t rate, float gain);
void  eng_dsp_change(eng_dsp_state *s, const eng_dsp_plan *p);   /* crossfades. Not while s->fade */
int   eng_dsp_idle(const eng_dsp_state *s, float gain);          /* 1: samples would not change */
void  eng_dsp_run(eng_dsp_state *s, const int32_t *in, int32_t *out, int n, float gain);
float eng_rg_gain(const core_replaygain *rg, int mode);          /* linear */
/* fixed-point twin of one section, only to compare speed (test/bench_dsp.c) */
void  eng_biquad_q28(int32_t *x, int n, const int32_t c[5], int32_t z[8]);
void  eng_biquad_float(float *x, int n, const float c[5], float z[4]);
void  eng_svf_float(float *x, int n, const float c[6], float z[4]);

/* ======== eng_resample.c, eng_stretch.c ======== stereo int32_t ======== */

typedef struct eng_rs eng_rs;
eng_rs  *eng_rs_new(uint32_t in_rate, uint32_t out_rate);
void     eng_rs_free(eng_rs *r);
void     eng_rs_reset(eng_rs *r);
/* in NULL: silence. Takes all n (n <= ENG_RS_IN) and returns frames written. */
#define ENG_RS_IN 2048
int      eng_rs_run(eng_rs *r, const int32_t *in, int n, int32_t *out, int max);
int      eng_rs_out_max(const eng_rs *r, int n);
int      eng_rs_delay_in(const eng_rs *r);   /* frames of silence that push the last sample out */
int64_t  eng_rs_expected(const eng_rs *r, int64_t in);  /* output frames that belong to in frames */

typedef struct eng_st eng_st;
eng_st  *eng_st_new(uint32_t rate, int percent);
void     eng_st_free(eng_st *s);
void     eng_st_reset(eng_st *s);
#define ENG_ST_IN 1024
int      eng_st_run(eng_st *s, const int32_t *in, int n, int32_t *out, int max);  /* in NULL: silence */
int      eng_st_out_max(const eng_st *s);    /* most frames one eng_st_run can write */

/* ======== eng_pipe.c: decoder output to ring frames (8 bytes) ======== */

#define ENG_PIPE_IN   2048    /* most frames in one eng_pipe_feed (bytes per channel for DSD) */
#define ENG_PIPE_OUT  16384   /* most frames one call can write */

typedef struct eng_pipe_key {
    uint32_t    in_rate, out_rate;   /* DSD: bit clock, and frames on the wire */
    core_sample sample;
    uint8_t     channels;
    uint8_t     mode;                /* out_mode */
    uint16_t    speed;
    uint32_t    dsd_gain;            /* dB, only for DSD to PCM */
} eng_pipe_key;

typedef struct eng_pipe eng_pipe;
eng_pipe *eng_pipe_new(const eng_pipe_key *k);
void      eng_pipe_free(eng_pipe *p);
const eng_pipe_key *eng_pipe_get_key(const eng_pipe *p);
int       eng_pipe_direct(const eng_pipe *p);     /* 1: decode straight into the ring */
int       eng_pipe_in_max(const eng_pipe *p);     /* frames to ask the decoder for */
int       eng_pipe_feed(eng_pipe *p, const void *in, int n, void *out, int max);
/* End of a track that nothing continues. Call until it returns 0. */
int       eng_pipe_flush(eng_pipe *p, void *out, int max);
int       eng_pipe_pending(const eng_pipe *p);    /* output frames still owed for what was fed */
void      eng_pipe_reset(eng_pipe *p);
int       eng_to_stereo(const int32_t *in, int channels, int n, int32_t *out);

/* ======== eng_file.c ======== */

typedef struct eng_file {
    int      fd;
    int64_t  size, pos;        /* pos: next byte the decoder gets */
    int64_t  buf_pos;          /* file place of buf[0] */
    size_t   buf_len;
    int64_t  ahead;            /* read-ahead was asked for up to here */
    uint8_t *buf;
} eng_file;
#define ENG_FILE_BUF   (64 * 1024)
#define ENG_FILE_AHEAD (512 * 1024)
int  eng_file_open(eng_file *f, const char *path, uint8_t *buf, dec_io *io);
void eng_file_close(eng_file *f);
void eng_file_ext(const char *path, char ext[8]);

/* dec_open.c: for a stream that cannot seek. head: its first bytes, which io gives again. */
int  eng_dec_open_head(decoder *d, const dec_io *io, const char *ext, const uint8_t *head, size_t n);

/* ======== private engine calls, for player.c ======== */

/* How to open http:// addresses. Without it they are CORE_ERR_UNSUPP. Set before playing.
 * cancel: from any thread, makes a read that waits give up. May be NULL. */
void eng_set_url_opener(engine *e, int (*open)(const char *url, dec_io *io), void (*close)(dec_io *io), void (*cancel)(dec_io *io));
/* eng_reroute with a number of the caller's. When the output has moved, or could not, ENG_EV_ROUTED brings it back.
 * By then the state is ENG_LOADING when sound is to go on, and ENG_PLAYING follows once it does. 0: no event.
 * A later route may push out one that still waits: give it the number too while you wait for the event. */
int  eng_reroute_no(engine *e, core_port port, const char *target, int resume, uint32_t no);
/* eng_play_live, but it stays paused until eng_play. */
int  eng_load_live(engine *e, svc_live kind, const decoder *live);
/* Waits until every command posted so far has been carried out. Not for the UI thread. */
int  eng_sync(engine *e, int ms);
/* The queue as it is without shuffle, and where the current track is in it (-1: none). */
int  eng_get_unshuffled(engine *e, core_id *out, int max, int *current);
/* Counts of things that should not happen, for tests and the log. */
typedef struct eng_counters { uint32_t starved, cuts, late_cuts, opens, restarts; int realtime; } eng_counters;
void eng_get_counters(engine *e, eng_counters *c);

#endif

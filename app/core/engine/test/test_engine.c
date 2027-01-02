/* test_engine.c - the engine with made-up decoders and a made-up output. Every frame is checked. */
#include "fake_output.h"
#include "eng_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern _Atomic int fake_open_count;
extern _Atomic uint32_t fake_read_frames;
static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s: %s\n", __FILE__, __LINE__, __func__, #c); } } while (0)

/* ---- harness ---- */
#define IDS 64
#define EVENTS 200000
typedef struct rig {
    output *o; engine *e;
    pthread_mutex_t m;
    eng_event ev[EVENTS]; int n_ev;
    eng_source src[IDS];
} rig;
static char dir[256];

static int resolve(void *c, core_id id, eng_source *s) { rig *r = c; if (id >= IDS || !r->src[id].path[0]) return CORE_ERR_NOENT; *s = r->src[id]; return 0; }
static void on_event(void *c, const eng_event *v) { rig *r = c; pthread_mutex_lock(&r->m); if (r->n_ev < EVENTS) r->ev[r->n_ev++] = *v; pthread_mutex_unlock(&r->m); }
static int count(rig *r, eng_event_type t) { int i, n = 0; pthread_mutex_lock(&r->m); for (i = 0; i < r->n_ev; i++) n += r->ev[i].type == t; pthread_mutex_unlock(&r->m); return n; }
static int find(rig *r, eng_event_type t, int k, eng_event *o) { int i, ok = 0; pthread_mutex_lock(&r->m); for (i = 0; i < r->n_ev && !ok; i++) if (r->ev[i].type == t && k-- == 0) { *o = r->ev[i]; ok = 1; } pthread_mutex_unlock(&r->m); return ok; }

static rig *rig_new(double speed)
{
    static const eng_hooks h0;
    rig *r = calloc(1, sizeof *r);
    eng_hooks h = h0;
    h.ctx = r; h.resolve = resolve; h.event = on_event;
    pthread_mutex_init(&r->m, NULL);
    r->o = fake_new(speed);
    r->e = eng_new(r->o, &h);
    return r;
}
static void rig_free(rig *r)
{
    eng_free(r->e);
    CHECK(fake_violations(r->o) == 0);
    CHECK(atomic_load(&fake_open_count) == 0);
    out_free(r->o);
    pthread_mutex_destroy(&r->m);
    free(r);
}
static void track(rig *r, int id, unsigned rate, unsigned ch, long long frames, long long err, unsigned slow, unsigned kind)
{
    FILE *f;
    eng_source *s = &r->src[id];
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s/t%d.fake", dir, id);
    s->len75 = -1;
    s->rg.track_cdb = s->rg.album_cdb = CORE_GAIN_NONE;
    f = fopen(s->path, "w");
    fprintf(f, "FAKE %u %u 24 %lld %d %lld %u %u\n", rate, ch, frames, id, err, slow, kind);
    fclose(f);
}
static eng_status st(rig *r) { eng_status s; eng_get_status(r->e, &s); return s; }
static int wait_state(rig *r, eng_state s, int ms) { while (ms > 0 && st(r).state != s) { usleep(1000); ms--; } return st(r).state == s; }
static int wait_id(rig *r, core_id id, int ms) { while (ms > 0 && (st(r).id != id || st(r).state != ENG_PLAYING)) { usleep(1000); ms--; } return st(r).id == id; }
static int wait_pos(rig *r, int64_t p, int ms) { while (ms > 0 && st(r).position_ms < p) { usleep(500); ms--; } return st(r).position_ms >= p; }
static int wait_ev(rig *r, eng_event_type t, int n, int ms) { while (ms > 0 && count(r, t) < n) { usleep(1000); ms--; } return count(r, t) >= n; }
static void queue(rig *r, int n, const core_id *ids, int start) { CHECK(eng_set_queue(r->e, ids, n, start) == CORE_OK); }

static int32_t pat(int id, int64_t p) { return (int32_t)((uint32_t)id << 24 ^ (uint32_t)p); }
/* frames [from, to) of track id must be next in what was heard */
static int64_t expect(rig *r, int64_t at, int id, int64_t from, int64_t to)
{
    const int32_t *f;
    int64_t n = fake_heard(r->o, &f), i;
    for (i = from; i < to; i++, at++) {
        if (at >= n) { printf("  short: track %d frame %lld of %lld\n", id, (long long)i, (long long)to); CHECK(0); return at; }
        if (f[2 * at] != pat(id, i) || f[2 * at + 1] != (pat(id, i) ^ 0x5a5a5a5a)) {
            printf("  at %lld: track %d frame %lld wanted, got track %d frame %d\n", (long long)at, id, (long long)i,
                   (int)((uint32_t)f[2 * at] >> 24), f[2 * at] & 0xffffff);
            CHECK(0);
            return at;
        }
    }
    CHECK(1);
    return at;
}
static int64_t heard(rig *r) { const int32_t *f; return fake_heard(r->o, &f); }

/* ---- tests ---- */
static void t_gapless(void)
{
    rig *r = rig_new(0);
    core_id q[3] = { 1, 2, 3 };
    const fake_run *run;
    eng_event ev;
    int64_t at;
    track(r, 1, 44100, 2, 100001, -1, 0, 0); track(r, 2, 44100, 2, 77777, -1, 0, 0); track(r, 3, 44100, 2, 50003, -1, 0, 2);
    queue(r, 3, q, 0);
    CHECK(st(r).state == ENG_STOPPED && st(r).id == 1 && st(r).count == 3);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    at = expect(r, 0, 1, 0, 100001); at = expect(r, at, 2, 0, 77777); at = expect(r, at, 3, 0, 50003);
    CHECK(at == heard(r));
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.rate == 44100 && run[0].p.bits == 24);
    CHECK(count(r, ENG_EV_TRACK) == 3);
    CHECK(find(r, ENG_EV_TRACK, 2, &ev) && ev.id == 3 && ev.value == 2);
    CHECK(st(r).state == ENG_STOPPED);
    rig_free(r);
}

static void t_rates(void)
{
    rig *r = rig_new(0);
    core_id q[4] = { 1, 2, 3, 4 };
    const fake_run *run;
    int64_t at;
    track(r, 1, 44100, 2, 60000, -1, 0, 0); track(r, 2, 96000, 2, 90000, -1, 0, 0);
    track(r, 3, 96000, 2, 1, -1, 0, 0); track(r, 4, 192000, 2, 300000, -1, 0, 0);
    queue(r, 4, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    at = expect(r, 0, 1, 0, 60000); at = expect(r, at, 2, 0, 90000); at = expect(r, at, 3, 0, 1); at = expect(r, at, 4, 0, 300000);
    CHECK(at == heard(r));
    CHECK(fake_runs(r->o, &run) == 3 && run[1].at == 60000 && run[1].p.rate == 96000 && run[2].at == 150001);
    CHECK(count(r, ENG_EV_TRACK) == 4);
    rig_free(r);
}

static void t_pause_exact(void)
{
    rig *r = rig_new(20);
    core_id q[2] = { 1, 2 };
    int i;
    int64_t at, p = 0;
    track(r, 1, 44100, 2, 600000, -1, 0, 0); track(r, 2, 44100, 2, 300000, -1, 0, 0);
    queue(r, 2, q, 0);
    for (i = 0; i < 12; i++) {
        int64_t a, b;
        CHECK(eng_play(r->e) == CORE_OK);
        CHECK(wait_state(r, ENG_PLAYING, 3000));
        usleep(40000);
        eng_pause(r->e);
        CHECK(wait_state(r, ENG_PAUSED, 3000));
        a = st(r).position_ms; usleep(3000); b = st(r).position_ms;
        CHECK(a == b);
        CHECK(a >= p || st(r).id == 2);
        p = a;
        if (st(r).id == 1) {
            CHECK(llabs(a - heard(r) * 1000 / 44100) <= 1);
            if (llabs(a - heard(r) * 1000 / 44100) > 1) printf("  shown %lld heard %lld\n", (long long)a, (long long)(heard(r) * 1000 / 44100));
        }
    }
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    at = expect(r, 0, 1, 0, 600000); at = expect(r, at, 2, 0, 300000);
    CHECK(at == heard(r));
    rig_free(r);
}

static void t_position(void)
{
    rig *r = rig_new(10);
    core_id q[2] = { 1, 2 };
    eng_status s;
    int64_t last = -1;
    core_id id = 1;
    int back = 0;
    track(r, 1, 48000, 2, 480000, -1, 0, 0); track(r, 2, 48000, 2, 480000, -1, 0, 0);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 3000));
    do {
        s = st(r);
        if (s.id != id) { id = s.id; last = -1; }
        if (s.state == ENG_PLAYING && s.position_ms < last) { back++; printf("  back from %lld to %lld\n", (long long)last, (long long)s.position_ms); }
        last = s.position_ms;
        usleep(200);
    } while (s.state == ENG_PLAYING);
    CHECK(back == 0);
    CHECK(id == 2);
    s = st(r);
    CHECK(s.file.rate == 48000 && s.out_rate == 48000 && s.codec == CODEC_FLAC);
    rig_free(r);
}

static void t_seek(void)
{
    rig *r = rig_new(20);
    core_id q[1] = { 1 };
    int64_t at, n;
    track(r, 1, 44100, 2, 4410000, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_seek(r->e, 30000);                     /* resume position: set before the first play */
    usleep(20000);
    CHECK(st(r).position_ms == 30000 && st(r).state == ENG_STOPPED);
    eng_play(r->e);
    CHECK(wait_pos(r, 30500, 3000));
    eng_seek(r->e, 10000); eng_seek(r->e, 20000); eng_seek(r->e, 60000);
    usleep(5000);
    CHECK(wait_state(r, ENG_PLAYING, 3000) && wait_pos(r, 60200, 3000));
    CHECK(st(r).duration_ms == 100000);
    eng_pause(r->e);
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    n = heard(r);
    eng_seek(r->e, 90000);
    usleep(50000);
    CHECK(st(r).position_ms == 90000 && st(r).state == ENG_PAUSED && heard(r) == n);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    {
        const int32_t *f;
        int64_t i, jumps = 0, tgt[3] = { 30000LL * 441 / 10, 60000LL * 441 / 10, 90000LL * 441 / 10 };
        int64_t total = fake_heard(r->o, &f);
        CHECK(total > 0 && f[0] == pat(1, tgt[0]));
        for (i = 1; i < total; i++)
            if (f[2 * i] != f[2 * i - 2] + 1) {
                jumps++;
                CHECK(f[2 * i] == pat(1, tgt[1]) || f[2 * i] == pat(1, tgt[2]) || f[2 * i] == pat(1, 441000) || f[2 * i] == pat(1, 882000));
            }
        CHECK(jumps >= 2 && jumps <= 4);
        at = total;
        CHECK(f[2 * at - 2] == pat(1, 4409999));
    }
    rig_free(r);
}

static void t_skip(void)
{
    rig *r = rig_new(20);
    core_id q[4] = { 1, 2, 3, 4 };
    int i;
    for (i = 1; i <= 4; i++) track(r, i, 44100, 2, 441000, -1, 0, 0);
    queue(r, 4, q, 1);
    eng_play(r->e);
    CHECK(wait_id(r, 2, 2000));
    eng_next(r->e);
    CHECK(wait_id(r, 3, 2000));
    eng_prev(r->e);                       /* early in the track: the one before */
    CHECK(wait_id(r, 2, 2000));
    CHECK(wait_pos(r, 3500, 2000));
    eng_prev(r->e);                       /* after 3 s: the same one again */
    usleep(30000);
    CHECK(wait_state(r, ENG_PLAYING, 2000) && st(r).id == 2 && st(r).position_ms < 3000);
    eng_jump(r->e, 3);
    CHECK(wait_id(r, 4, 2000));
    eng_pause(r->e);
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    eng_prev(r->e);
    usleep(50000);
    CHECK(st(r).state == ENG_PAUSED && st(r).id == 3 && st(r).position_ms == 0 && st(r).duration_ms == 10000);
    eng_play(r->e);
    CHECK(wait_id(r, 3, 2000));
    eng_next(r->e); eng_next(r->e);       /* past the end */
    CHECK(wait_ev(r, ENG_EV_END, 1, 3000));
    CHECK(wait_state(r, ENG_STOPPED, 2000));
    eng_play(r->e);                       /* starts again at the top */
    CHECK(wait_id(r, 1, 2000) && st(r).index == 0);
    eng_stop(r->e);
    CHECK(wait_state(r, ENG_STOPPED, 2000) && st(r).count == 4 && st(r).position_ms == 0);
    CHECK(eng_jump(r->e, 4) == CORE_ERR_ARG && eng_jump(r->e, -1) == CORE_ERR_ARG);
    rig_free(r);
}

/* The next track is in the ring for seconds before it is heard. Changing the queue must still work. */
static void t_edit_late(void)
{
    rig *r = rig_new(4);
    core_id q[2] = { 1, 2 }, three = 3;
    const fake_run *run;
    eng_counters c;
    int64_t at;
    track(r, 1, 44100, 2, 441000, -1, 0, 0); track(r, 2, 44100, 2, 88200, -1, 0, 0); track(r, 3, 44100, 2, 44100, -1, 0, 0);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 6500, 4000));       /* track 2 is decoded already */
    CHECK(eng_insert(r->e, &three, 1, -2) == CORE_OK);
    CHECK(wait_ev(r, ENG_EV_END, 1, 6000));
    at = expect(r, 0, 1, 0, 441000); at = expect(r, at, 3, 0, 44100); at = expect(r, at, 2, 0, 88200);
    CHECK(at == heard(r));
    CHECK(fake_runs(r->o, &run) == 1);    /* and it stays gapless */
    eng_get_counters(r->e, &c);
    CHECK(c.cuts >= 1 && c.late_cuts == 0);
    rig_free(r);

    /* something added while the last track is playing out */
    r = rig_new(4);
    track(r, 1, 44100, 2, 220500, -1, 0, 0); track(r, 3, 44100, 2, 44100, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 2500, 4000));
    eng_insert(r->e, &three, 1, -1);
    CHECK(wait_ev(r, ENG_EV_END, 1, 6000));
    at = expect(r, 0, 1, 0, 220500); at = expect(r, at, 3, 0, 44100);
    CHECK(at == heard(r) && fake_runs(r->o, &run) == 1);
    rig_free(r);

    /* taking the decoded next one out, and then the playing one */
    r = rig_new(4);
    {
        core_id q3[3] = { 1, 2, 3 };
        track(r, 1, 44100, 2, 220500, -1, 0, 0); track(r, 2, 44100, 2, 88200, -1, 0, 0); track(r, 3, 44100, 2, 88200, -1, 0, 0);
        queue(r, 3, q3, 0);
        eng_play(r->e);
        CHECK(wait_pos(r, 2000, 4000));
        CHECK(eng_remove(r->e, 1) == CORE_OK);
        CHECK(wait_id(r, 3, 4000));
        at = expect(r, 0, 1, 0, 220500);
        CHECK(st(r).index == 1 && st(r).count == 2);
        CHECK(eng_insert(r->e, q3 + 1, 1, -1) == CORE_OK);
        CHECK(eng_remove(r->e, 1) == CORE_OK);
        CHECK(wait_id(r, 2, 3000) && st(r).index == 1);
        CHECK(eng_remove(r->e, 1) == CORE_OK && eng_remove(r->e, 0) == CORE_OK);
        CHECK(wait_state(r, ENG_STOPPED, 3000) && st(r).count == 0 && st(r).index == -1 && st(r).id == 0);
    }
    rig_free(r);
}

static void t_repeat(void)
{
    rig *r = rig_new(0);
    core_id q[2] = { 1, 2 };
    int64_t at;
    int i;
    track(r, 1, 44100, 2, 50000, -1, 2000, 0); track(r, 2, 44100, 2, 30000, -1, 2000, 0);
    queue(r, 2, q, 0);
    eng_set_modes(r->e, 0, ENG_REPEAT_ALL, 1, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_TRACK, 5, 10000));
    eng_set_modes(r->e, 0, ENG_REPEAT_ONE, 1, 0);
    CHECK(wait_ev(r, ENG_EV_TRACK, 9, 10000));
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 0);
    CHECK(wait_ev(r, ENG_EV_END, 1, 10000));
    at = expect(r, 0, 1, 0, 50000); at = expect(r, at, 2, 0, 30000); at = expect(r, at, 1, 0, 50000); at = expect(r, at, 2, 0, 30000);
    {
        eng_event a, b;
        CHECK(find(r, ENG_EV_TRACK, 7, &a) && find(r, ENG_EV_TRACK, 8, &b) && a.id == b.id);
    }
    rig_free(r);

    /* very short tracks in a loop: more segments than slots */
    r = rig_new(0);
    for (i = 1; i <= 5; i++) track(r, i, 44100, 2, 10 + i, -1, 0, 0);
    { core_id s[5] = { 1, 2, 3, 4, 5 }; queue(r, 5, s, 0); }
    eng_set_modes(r->e, 0, ENG_REPEAT_ALL, 1, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_TRACK, 2000, 10000));
    eng_stop(r->e);
    CHECK(wait_state(r, ENG_STOPPED, 2000));
    for (at = 0, i = 0; i < 1500; i++) { int id = 1 + i % 5; int f = fails; at = expect(r, at, id, 0, 10 + id); if (fails != f) break; }
    rig_free(r);
}

static void t_shuffle(void)
{
    rig *r = rig_new(4);
    core_id q[20], g[20];
    int i, same = 0, seen = 0;
    for (i = 0; i < 20; i++) { q[i] = (core_id)i + 1; track(r, i + 1, 44100, 2, 441000, -1, 0, 0); }
    queue(r, 20, q, 7);
    eng_play(r->e);
    CHECK(wait_id(r, 8, 2000));
    eng_set_modes(r->e, 1, ENG_REPEAT_OFF, 1, 0);
    CHECK(st(r).index == 0 && st(r).id == 8 && st(r).shuffle == 1);
    CHECK(eng_get_queue(r->e, 0, g, 20) == 20 && g[0] == 8);
    for (i = 0; i < 20; i++) { same += g[i] == q[i]; seen |= 1 << g[i]; }
    CHECK(seen == 0x1ffffe && same < 10);
    CHECK(eng_get_queue(r->e, 15, g, 20) == 5);
    usleep(50000);
    CHECK(st(r).id == 8 && st(r).state == ENG_PLAYING);   /* the music did not notice */
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 0);
    CHECK(eng_get_queue(r->e, 0, g, 20) == 20 && !memcmp(g, q, sizeof q) && st(r).index == 7);
    eng_stop(r->e);
    rig_free(r);
}

static void t_bad_files(void)
{
    rig *r = rig_new(0);
    core_id q[16];
    eng_event ev;
    int i;
    int64_t at;
    track(r, 1, 44100, 2, 44100, -1, 0, 0);
    track(r, 2, 44100, 2, 44100, -1, 0, 5);      /* damaged at open */
    track(r, 3, 44100, 2, 0, -1, 0, 0);          /* empty */
    track(r, 4, 44100, 2, 44100, 20000, 0, 0);   /* damaged in the middle */
    track(r, 5, 44100, 2, 44100, -1, 0, 6);      /* 200 channels */
    track(r, 6, 44100, 2, 44100, -1, 0, 0); remove(r->src[6].path);
    track(r, 7, 44100, 2, 44100, -1, 0, 0);
    for (i = 0; i < 7; i++) q[i] = (core_id)i + 1;
    queue(r, 7, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    at = expect(r, 0, 1, 0, 44100); at = expect(r, at, 4, 0, 20000); at = expect(r, at, 7, 0, 44100);
    CHECK(at == heard(r));
    CHECK(count(r, ENG_EV_ERROR) == 5 && count(r, ENG_EV_TRACK) == 3);
    CHECK(find(r, ENG_EV_ERROR, 0, &ev) && ev.id == 2 && ev.value == CORE_ERR_CORRUPT);
    CHECK(find(r, ENG_EV_ERROR, 4, &ev) && ev.id == 6 && ev.value == CORE_ERR_NOENT);
    rig_free(r);

    /* nothing but bad ones, for ever: it must give up */
    r = rig_new(0);
    for (i = 0; i < 3; i++) { q[i] = (core_id)i + 1; track(r, i + 1, 44100, 2, 1000, -1, 0, i == 1 ? 0 : 5); }
    remove(r->src[2].path);
    queue(r, 3, q, 1);
    eng_set_modes(r->e, 0, ENG_REPEAT_ALL, 1, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    CHECK(count(r, ENG_EV_ERROR) == 10 && st(r).state == ENG_STOPPED && st(r).index == 1);
    rig_free(r);
}

static void t_card_gone(void)
{
    rig *r = rig_new(10);
    core_id q[3] = { 1, 2, 3 };
    int64_t p;
    track(r, 1, 192000, 2, 3840000, 1000001, 0, 0); track(r, 2, 44100, 2, 44100, -1, 0, 0); track(r, 3, 44100, 2, 44100, -1, 0, 0);
    queue(r, 3, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 1000, 3000));
    remove(r->src[1].path); remove(r->src[2].path); remove(r->src[3].path);
    CHECK(wait_state(r, ENG_PAUSED, 5000));
    p = st(r).position_ms;
    CHECK(st(r).id == 1 && st(r).count == 3 && p > 1000 && p <= 5300);
    CHECK(wait_ev(r, ENG_EV_ERROR, 1, 1000));
    track(r, 1, 192000, 2, 3840000, -1, 0, 0);          /* the card is back */
    eng_play(r->e);
    CHECK(wait_pos(r, p + 200, 3000) && st(r).id == 1 && st(r).state == ENG_PLAYING);
    eng_release(r->e);
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    usleep(20000);
    CHECK(atomic_load(&fake_open_count) == 0);          /* the file is closed: the card can be unmounted */
    p = st(r).position_ms;
    CHECK(p > 1000);
    eng_play(r->e);
    CHECK(wait_pos(r, p + 100, 3000));
    rig_free(r);
}

static void t_output_fails(void)
{
    rig *r = rig_new(20);
    core_id q[1] = { 1 };
    track(r, 1, 44100, 2, 4410000, -1, 0, 0);
    queue(r, 1, q, 0);
    fake_fail_write(r->o, 30, CORE_ERR_IO);
    eng_play(r->e);
    CHECK(wait_pos(r, 300, 2000));
    usleep(300000);
    CHECK(wait_state(r, ENG_LOADING, 2000));            /* one new try after a second */
    CHECK(wait_state(r, ENG_PLAYING, 2000) && count(r, ENG_EV_ERROR) == 0);
    fake_fail_write(r->o, 5, CORE_ERR_IO);
    CHECK(wait_state(r, ENG_PAUSED, 2000));             /* again within 10 s: enough */
    CHECK(wait_ev(r, ENG_EV_ERROR, 1, 100));
    { eng_event ev; CHECK(find(r, ENG_EV_ERROR, 0, &ev) && ev.id == 0 && ev.value == CORE_ERR_IO); }
    eng_reroute(r->e, PORT_HEADPHONE, NULL, 0);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 2000));
    eng_pause(r->e);
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    fake_fail_start(r->o, 1, CORE_ERR_UNSAFE);          /* an unknown DAC: no second try */
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_ERROR, 2, 2000) && st(r).state == ENG_PAUSED);
    rig_free(r);
}

static void t_slow_decoder(void)
{
    rig *r = rig_new(10);
    core_id q[1] = { 1 };
    /* 1000 frames in 4 ms or more: slower than ten times real time at 44.1 kHz */
    track(r, 1, 44100, 2, 88200, -1, 4000, 0);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 8000));
    CHECK(expect(r, 0, 1, 0, 88200) == heard(r));       /* gaps, but nothing lost and nothing twice */
    CHECK(st(r).underruns > 0);
    rig_free(r);
}

static void t_cue(void)
{
    rig *r = rig_new(0);
    core_id q[4] = { 10, 11, 12, 11 };
    eng_counters c;
    int64_t a, b, d, at;
    int i;
    track(r, 1, 44100, 2, 441000, -1, 0, 0);
    for (i = 10; i < 13; i++) r->src[i] = r->src[1];
    r->src[10].start75 = 0;   r->src[10].len75 = 101;
    r->src[11].start75 = 101; r->src[11].len75 = 173;
    r->src[12].start75 = 274; r->src[12].len75 = -1;
    a = 101 * 44100 / 75; b = 274 * 44100 / 75; d = 441000;
    queue(r, 4, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    at = expect(r, 0, 1, 0, d); at = expect(r, at, 1, a, b);
    CHECK(at == heard(r) && count(r, ENG_EV_TRACK) == 4);
    eng_get_counters(r->e, &c);
    CHECK(c.opens == 1);
    rig_free(r);
}

static double tone_error(const int32_t *f, int64_t n, double rate)
{
    /* best fit of a 1 kHz sine and cosine, then what is left over, in dB against the tone */
    double ss = 0, cc = 0, e = 0, w = 2 * 3.14159265358979 * 1000 / rate, p = 0;
    int64_t i;
    for (i = 0; i < n; i++) { double x = f[2 * i] / 2147483648.0; ss += x * sin(w * (double)i); cc += x * cos(w * (double)i); }
    ss *= 2.0 / (double)n; cc *= 2.0 / (double)n;
    for (i = 0; i < n; i++) { double y = ss * sin(w * (double)i) + cc * cos(w * (double)i), x = f[2 * i] / 2147483648.0 - y; e += x * x; p += y * y; }
    return 10 * log10(e / p + 1e-30);
}

static void t_resampled(void)
{
    rig *r = rig_new(0);
    core_id q[2] = { 1, 2 };
    const fake_run *run;
    const int32_t *f;
    int64_t n;
    double err;
    track(r, 1, 22050, 2, 22050 * 2, -1, 0, 1); track(r, 2, 22050, 1, 22050, -1, 0, 1);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(n == 44100 * 3);
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.rate == 44100);
    CHECK(st(r).bit_perfect == 0);
    err = tone_error(f + 2 * 44100, 44100 - 441, 44100);
    printf("  22.05 to 44.1 kHz, 1 kHz tone: error %.1f dB\n", err);
    CHECK(err < -90);
    /* same pipe, mono does not match: the second track got its own filter, still no gap */
    rig_free(r);

    r = rig_new(0);
    track(r, 1, 22050, 2, 22050 * 2, -1, 0, 1); track(r, 2, 22050, 2, 22050, -1, 0, 1);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(n == 44100 * 3);
    err = tone_error(f + 2 * 441, n - 882, 44100);      /* whole periods: the join must not show at all */
    printf("  the same across a track boundary: error %.1f dB\n", err);
    CHECK(err < -90);
    rig_free(r);
}

static void t_dsd(void)
{
    rig *r = rig_new(0);
    core_id q[2] = { 1, 2 };
    const fake_run *run;
    const int32_t *f;
    int64_t n, i;
    int bad = 0;
    track(r, 1, 2822400, 2, 352800, -1, 0, 4); track(r, 2, 2822400, 2, 352801, -1, 0, 4);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.rate == 88200 && run[0].p.mode == OUT_PCM);
    CHECK(n == 88200 * 2 + 1);
    rig_free(r);

    fake_allow_dsd(1, 0);
    r = rig_new(0);
    track(r, 1, 2822400, 2, 352800, -1, 0, 4); track(r, 2, 2822400, 2, 352800, -1, 0, 4);
    queue(r, 2, q, 0);
    eng_set_dsd_mode(r->e, OUT_DOP);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.rate == 176400 && run[0].p.mode == OUT_DOP && n == 176400 * 2);
    for (i = 0; i < n; i++) {
        uint32_t v = (uint32_t)f[2 * i];
        int64_t p = i % 176400 * 2;
        unsigned id = i < 176400 ? 1 : 2;
        bad += v >> 24 != (i & 1 ? 0xFAu : 0x05u) || (v >> 16 & 255) != (uint8_t)(p * 7 + id) || (v >> 8 & 255) != (uint8_t)((p + 1) * 7 + id);
    }
    CHECK(bad == 0);
    rig_free(r);

    r = rig_new(0);                                     /* an output that will not take DoP: PCM instead */
    track(r, 1, 2822400, 2, 352800, -1, 0, 4);
    queue(r, 1, q, 0);
    eng_set_dsd_mode(r->e, OUT_DOP);
    fake_fail_start(r->o, 1, CORE_ERR_UNSAFE);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.mode == OUT_PCM && count(r, ENG_EV_ERROR) == 0);
    rig_free(r);

    fake_allow_dsd(0, 1);
    r = rig_new(0);
    track(r, 1, 2822400, 2, 352802, -1, 0, 4);
    queue(r, 1, q, 0);
    eng_set_dsd_mode(r->e, OUT_DSD_NATIVE);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(fake_runs(r->o, &run) == 1 && run[0].p.rate == 88200 && n == 88201);
    if (n == 88201) {
        const uint8_t *b = (const uint8_t *)f;
        CHECK(b[0] == 1 && b[1] == 8 && b[2] == 15 && b[3] == 22 && b[4] == 2);
        CHECK(b[88200 * 8 + 2] == 0x69 && b[88200 * 8 + 3] == 0x69);   /* filled up with DSD silence, not zeros */
    }
    CHECK(st(r).out == OUT_PCM || st(r).out == OUT_DSD_NATIVE);
    rig_free(r);
    fake_allow_dsd(0, 0);
}

static void t_live(void)
{
    rig *r = rig_new(20);
    core_id q[1] = { 1 };
    decoder d;
    dec_io io;
    static uint8_t buf[ENG_FILE_BUF];
    eng_file f;
    int64_t p, n;
    const int32_t *s;
    track(r, 1, 44100, 2, 4410000, -1, 0, 0); track(r, 2, 48000, 2, 96000, -1, 0, 3);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 2000, 3000));
    CHECK(eng_file_open(&f, r->src[2].path, buf, &io) == CORE_OK && dec_open(&d, &io, "fake") == CORE_OK);
    CHECK(eng_play_live(r->e, LIVE_AIRPLAY, &d) == CORE_OK);
    usleep(30000);
    CHECK(wait_state(r, ENG_PLAYING, 2000) && st(r).live == LIVE_AIRPLAY && st(r).index == -1 && st(r).out_rate == 48000);
    CHECK(eng_next(r->e) == CORE_ERR_STATE && eng_seek(r->e, 5) == CORE_ERR_STATE);
    CHECK(wait_state(r, ENG_PAUSED, 4000));             /* the source ended: back to the queue, waiting */
    p = st(r).position_ms;
    CHECK(st(r).live == 0 && st(r).id == 1 && p >= 2000 && p < 6000);
    n = fake_heard(r->o, &s);
    CHECK(s[2 * n - 2] == pat(2, 95999));
    eng_play(r->e);
    CHECK(wait_pos(r, p + 100, 2000) && st(r).id == 1);
    eng_file_close(&f);
    rig_free(r);
}

static void t_route(void)
{
    rig *r = rig_new(20);
    core_id q[1] = { 1 };
    const fake_run *run;
    int n;
    int64_t p;
    track(r, 1, 88200, 2, 8820000, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 500, 2000));
    eng_reroute(r->e, PORT_BLUETOOTH, "AA:BB:CC:DD:EE:FF", 1);
    usleep(20000);
    CHECK(wait_state(r, ENG_PLAYING, 2000));
    n = fake_runs(r->o, &run);
    CHECK(run[n - 1].p.rate == 44100);
    p = st(r).position_ms;
    CHECK(p >= 500);
    eng_reroute(r->e, PORT_HEADPHONE, NULL, 0);         /* headphones pulled: quiet, place kept */
    CHECK(wait_state(r, ENG_PAUSED, 2000) && st(r).position_ms >= p);
    p = st(r).position_ms;
    eng_play(r->e);
    CHECK(wait_pos(r, p + 50, 2000));
    n = fake_runs(r->o, &run);
    CHECK(run[n - 1].p.rate == 88200);
    rig_free(r);
}

static void t_sound(void)
{
    rig *r = rig_new(20);
    core_id q[2] = { 1, 2 };
    eng_dsp d;
    const int32_t *f;
    int64_t n, i, peak = 0;
    memset(&d, 0, sizeof d);
    d.speed = d.width = 100;
    track(r, 1, 44100, 2, 2205000, -1, 0, 1); track(r, 2, 44100, 2, 441000, -1, 0, 1);
    r->src[1].rg.track_cdb = -602; r->src[1].rg.track_peak = 4096;
    queue(r, 2, q, 0);
    eng_set_dsp(r->e, &d);
    eng_play(r->e);
    CHECK(wait_pos(r, 1000, 2000) && st(r).bit_perfect == 1);
    d.replaygain = 1;
    eng_set_dsp(r->e, &d);
    CHECK(wait_pos(r, 20000, 4000) && st(r).bit_perfect == 0);
    eng_pause(r->e);
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    n = fake_heard(r->o, &f);
    for (i = n - 4410; i < n; i++) if (llabs(f[2 * i]) > peak) peak = llabs(f[2 * i]);
    CHECK(fabs((double)peak / 1073741824.0 - 0.5) < 0.005);      /* -6.02 dB */
    for (i = 1, peak = 0; i < n; i++) if (llabs((int64_t)f[2 * i] - f[2 * i - 2]) > peak) peak = llabs((int64_t)f[2 * i] - f[2 * i - 2]);
    CHECK((double)peak < 1073741824.0 * 0.1425 * 1.02);          /* no step bigger than the tone's own */
    d.eq_on = 1; d.eq[5] = 60;
    eng_set_dsp(r->e, &d);
    eng_play(r->e);
    CHECK(wait_pos(r, st(r).position_ms + 2000, 3000));
    d.speed = 200;
    eng_set_dsp(r->e, &d);
    usleep(50000);
    CHECK(wait_state(r, ENG_PLAYING, 2000) && st(r).bit_perfect == 0);
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 500);
    n = heard(r);
    eng_next(r->e);
    CHECK(wait_id(r, 2, 4000));
    eng_stop(r->e);
    CHECK(wait_state(r, ENG_STOPPED, 2000));
    n = fake_heard(r->o, &f);
    CHECK(n > 0);
    rig_free(r);
}

/* Crossfeed, headphone EQ and DSD gain: each alone ends "bit perfect", and when it is off again every bit is as in the file. */
static void t_extras(void)
{
    static const char eq[] = "Preamp: 0 dB\nFilter 1: ON PK Fc 1000 Hz Gain -6 dB Q 1\n";
    rig *r;
    core_id q[1] = { 1 };
    eng_dsp d, off;
    const int32_t *f;
    int32_t *plain;
    int64_t n, i, bad = 0;
    int k;
    memset(&off, 0, sizeof off);
    off.speed = off.width = 100;
    for (k = 0; k < 2; k++) {
        r = rig_new(5);
        track(r, 1, k ? 192000 : 44100, 2, 9000000, -1, 0, 1);
        queue(r, 1, q, 0);
        eng_set_dsp(r->e, &off);
        eng_play(r->e);
        CHECK(wait_pos(r, 300, 3000) && st(r).bit_perfect == 1);
        d = off; d.crossfeed = 1;
        eng_set_dsp(r->e, &d); eng_sync(r->e, 1000);
        CHECK(st(r).bit_perfect == 0 && st(r).dsp_bypassed == 0);       /* works at every rate */
        eng_set_dsp(r->e, &off); eng_sync(r->e, 1000);
        CHECK(st(r).bit_perfect == 1);
        d = off;
        CHECK(eng_peq_parse(eq, sizeof eq - 1, &d.peq) == CORE_OK);
        eng_set_dsp(r->e, &d); eng_sync(r->e, 1000);
        CHECK(st(r).bit_perfect == k && st(r).dsp_bypassed == k);       /* only cuts: above 96 kHz nothing is done at all */
        d = off; d.peq.pre_db = -3;
        eng_set_dsp(r->e, &d); eng_sync(r->e, 1000);
        CHECK(st(r).bit_perfect == 0);
        eng_set_dsp(r->e, &off); eng_sync(r->e, 1000);
        CHECK(st(r).bit_perfect == 1);
        rig_free(r);
    }

    r = rig_new(0);     /* DSD as PCM, plain and 6 dB louder */
    track(r, 1, 2822400, 2, 352800, -1, 0, 4);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    n = fake_heard(r->o, &f);
    CHECK(n == 88200);
    plain = calloc((size_t)n + 1, 8);
    if (!plain) exit(2);
    memcpy(plain, f, (size_t)n * 8);
    rig_free(r);
    r = rig_new(0);
    track(r, 1, 2822400, 2, 352800, -1, 0, 4);
    queue(r, 1, q, 0);
    d = off; d.dsd_gain = 6;
    eng_set_dsp(r->e, &d);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000) && st(r).bit_perfect == 0);
    CHECK(fake_heard(r->o, &f) == n);
    for (i = 0; i < 2 * n; i++) bad += fabs(f[i] - pow(10, 0.3) * plain[i]) > 300;
    CHECK(bad == 0);
    rig_free(r);
    free(plain);

    r = rig_new(20);    /* changed while it plays: goes on at the same place */
    track(r, 1, 2822400, 2, 352800 * 60, -1, 0, 4);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 5000, 3000));
    eng_set_dsp(r->e, &d); eng_sync(r->e, 3000);
    CHECK(wait_state(r, ENG_PLAYING, 2000) && st(r).position_ms >= 5000 && st(r).position_ms < 30000 && st(r).bit_perfect == 0);
    rig_free(r);
}

static void t_dsp_limit(void)
{
    rig *r = rig_new(0);
    core_id q[1] = { 1 };
    eng_dsp d;
    memset(&d, 0, sizeof d);
    d.speed = d.width = 100; d.eq_on = 1; d.eq[0] = 50;
    track(r, 1, 192000, 2, 400000, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_set_dsp(r->e, &d);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    {   /* above 96 kHz the bands stay out, and the room below full scale that a band 5 dB up needs (5 and 3 dB) stays in: no jump in loudness */
        const int32_t *f;
        int64_t n = fake_heard(r->o, &f), i;
        double k = pow(10.0, -8.0 / 20.0), worst = 0;
        CHECK(n == 400000);
        for (i = 0; i < n; i++) worst = fmax(worst, fabs(f[2 * i] - k * pat(1, i)));
        if (worst > 600) printf("  off by %.0f\n", worst);
        CHECK(worst <= 600);                             /* 24 bits and dither */
    }
    CHECK(st(r).dsp_bypassed == 1 && st(r).bit_perfect == 0);
    rig_free(r);
}

/* A skip fades for seconds. Whoever presses pause, or pulls the plug, must not wait for the end of it. */
static void t_hurry(void)
{
    rig *r = rig_new(1);
    core_id q[3] = { 1, 2, 3 };
    uint64_t t;
    int i;
    for (i = 1; i < 4; i++) track(r, i, 44100, 2, 4410000, -1, 0, 1);
    queue(r, 3, q, 0);
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 3000);
    for (i = 0; i < 3; i++) {
        eng_play(r->e);
        CHECK(wait_state(r, ENG_PLAYING, 3000));
        usleep(100000);
        eng_jump(r->e, i == 0 ? 1 : 2);
        usleep(50000);
        t = eng_now_us();
        CHECK((i == 1 ? eng_stop(r->e) : i == 2 ? eng_release(r->e) : eng_pause(r->e)) == CORE_OK);
        CHECK(eng_sync(r->e, 9000) == CORE_OK && st(r).state != ENG_PLAYING);
        CHECK(eng_now_us() - t < 1000000);
    }
    rig_free(r);

    /* the output dies while it fades */
    r = rig_new(1);
    for (i = 1; i < 4; i++) track(r, i, 44100, 2, 4410000, -1, 0, 1);
    queue(r, 3, q, 0);
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 3000);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 3000));
    usleep(100000);
    eng_next(r->e);
    usleep(50000);
    t = eng_now_us();
    fake_fail_write(r->o, 0, CORE_ERR_IO);
    CHECK(eng_sync(r->e, 9000) == CORE_OK);
    CHECK(eng_now_us() - t < 1500000);
    fake_fail_write(r->o, -1, 0);
    rig_free(r);
}

/* Each press that is taken is kept, and pause, stop and a new port are always taken. */
static void t_full(void)
{
    rig *r = rig_new(20);
    core_id q[2] = { 1, 2 };
    int i, k = 0;
    track(r, 1, 44100, 2, 44100000, -1, 0, 0); track(r, 2, 44100, 2, 441000, -1, 400000, 0);
    queue(r, 2, q, 0);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 3000));
    eng_next(r->e);                       /* the second one takes long */
    usleep(50000);
    for (i = 0; i < 200; i++) k += (i & 1 ? eng_play(r->e) : eng_seek(r->e, i)) == CORE_ERR_BUSY;
    CHECK(k > 0);
    for (i = 0; i < 50; i++) {
        CHECK(eng_reroute(r->e, i & 1 ? PORT_LINEOUT : PORT_BLUETOOTH, NULL, 0) == CORE_OK);
        CHECK(eng_pause(r->e) == CORE_OK);
    }
    while (eng_sync(r->e, 9000) == CORE_ERR_BUSY) usleep(1000);
    CHECK(out_get_port(r->o) == PORT_LINEOUT && st(r).state != ENG_PLAYING);
    rig_free(r);
}

/* The track that plays is taken out of the queue, and a jump comes before the engine gets to it. */
static void t_gone_and_jump(void)
{
    rig *r = rig_new(20);
    core_id q[6] = { 1, 2, 3, 4, 5, 6 };
    int i, bad = 0;
    for (i = 1; i <= 6; i++) track(r, i, 44100, 2, 4410000, -1, 0, 0);
    for (i = 0; i < 300; i++) {
        queue(r, 6, q, 0);
        eng_play(r->e);
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
        eng_jump(r->e, 3);                /* track 4, half a minute in */
        eng_seek(r->e, 30000);
        if (i & 1) usleep((unsigned)(i * 37 % 400));
        eng_remove(r->e, 0);              /* track 1: gone whether it is still the current one or not */
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
        bad += st(r).id != 4 || st(r).position_ms < 30000;
    }
    if (bad) printf("  %d of 300 ended elsewhere\n", bad);
    CHECK(bad == 0);
    rig_free(r);
}

/* ---- a server that is slow in two ways ---- */
static _Atomic int u_cancel, u_silent;
static int64_t u_read(void *c, void *d, size_t n)
{
    int i;
    (void)c;
    if (!n) return 0;
    for (i = 0; i < (u_silent ? 5000 : 50) && !atomic_load(&u_cancel); i++) usleep(1000);
    if (atomic_load(&u_cancel)) return CORE_ERR_CANCEL;
    if (u_silent) return CORE_ERR_TIMEOUT;
    *(char *)d = 'x';
    return 1;
}
static int u_open(const char *u, dec_io *io) { (void)u; memset(io, 0, sizeof *io); io->read = u_read; io->size = -1; io->ctx = io; atomic_store(&u_cancel, 0); return CORE_OK; }
static void u_close(dec_io *io) { (void)io; }
static void u_stop(dec_io *io) { (void)io; atomic_store(&u_cancel, 1); }

static void t_url(void)
{
    rig *r = rig_new(20);
    core_id q[2] = { 1, 2 };
    uint64_t t;
    int k;
    eng_set_url_opener(r->e, u_open, u_close, u_stop);
    track(r, 2, 44100, 2, 4410000, -1, 0, 0);
    r->src[1] = r->src[2];
    snprintf(r->src[1].path, sizeof r->src[1].path, "http://radio.invalid/x");
    for (k = 0; k < 2; k++) {
        atomic_store(&u_silent, k);
        queue(r, 2, q, 0);
        eng_play(r->e);
        usleep(200000);
        t = eng_now_us();
        eng_jump(r->e, 1);
        CHECK(wait_id(r, 2, 9000));
        if (eng_now_us() - t > 1000000) printf("  %s server: the jump took %llu ms\n", k ? "silent" : "trickling", (unsigned long long)(eng_now_us() - t) / 1000);
        CHECK(eng_now_us() - t < 1000000);
        eng_stop(r->e);
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
    }
    /* left alone: it is given up after URL_OPEN_MS, here 1.5 s */
    atomic_store(&u_silent, 0);
    queue(r, 1, q, 0);
    k = count(r, ENG_EV_ERROR);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_ERROR, k + 1, 6000));
    /* and the engine ends at once while it waits */
    atomic_store(&u_silent, 1);
    queue(r, 1, q, 0);
    eng_play(r->e);
    usleep(200000);
    t = eng_now_us();
    rig_free(r);
    CHECK(eng_now_us() - t < 1000000);
}

static void t_underrun(void)
{
    rig *r = rig_new(5);
    core_id q[1] = { 1 };
    track(r, 1, 44100, 2, 441000, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 2000, 3000));
    fake_stall(r->o, 2000);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    CHECK(expect(r, 0, 1, 0, 441000) == heard(r));
    { unsigned u = st(r).underruns; if (u != 1) printf("  %u underruns: 1 was made on purpose, more come from a busy computer\n", u); CHECK(u >= 1); }
    rig_free(r);
}

/* Watches for ms: the most frames decoded in one go (until nothing more came for 2 ms), and the least that lay ready. */
static void watch(rig *r, int ms, int64_t from, int64_t *most, int64_t *least)
{
    uint64_t end = eng_now_us() + (uint64_t)ms * 1000u, quiet = eng_now_us();
    int64_t last = atomic_load(&fake_read_frames), first = last;
    *most = 0; *least = INT64_MAX;
    while (eng_now_us() < end) {
        int64_t n = atomic_load(&fake_read_frames), left = n - from - heard(r);
        uint64_t now = eng_now_us();
        if (n != last) { if (now - quiet > 2000) first = last; last = n; quiet = now; }
        if (n - first > *most) *most = n - first;
        if (left < *least) *least = left;
        usleep(200);
    }
}

/* While the screen is lit the decoder works in small pieces and keeps the ring full. In the dark it works in bursts. */
static void t_screen(void)
{
    rig *r = rig_new(1);
    core_id q[1] = { 1 };
    int64_t from = atomic_load(&fake_read_frames), most, least;
    track(r, 1, 96000, 2, 9600000, -1, 0, 0);
    queue(r, 1, q, 0);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 3000));
    usleep(900000);
    watch(r, 2000, from, &most, &least);
    printf("  lit:  %lld frames in one go, never less than %lld ready\n", (long long)most, (long long)least);
    CHECK(most > 0 && most <= 3 * 4096 && least >= 210000);   /* the ring, without what is kept for going back */
    eng_set_screen(r->e, 0);
    watch(r, 3200, from, &most, &least);
    printf("  dark: %lld frames in one go, never less than %lld ready\n", (long long)most, (long long)least);
    CHECK(most >= 100000 && least >= 100000);
    usleep(700000);                                          /* part of the way down */
    eng_set_screen(r->e, 1);                                 /* the filling up must not hold the screen up either */
    watch(r, 1500, from, &most, &least);
    printf("  lit again: %lld frames in one go\n", (long long)most);
    CHECK(most <= 3 * 4096);
    CHECK(st(r).underruns == 0);
    rig_free(r);
}

static void t_stress(int seconds)
{
    rig *r = rig_new(50);
    core_id q[12];
    eng_dsp d;
    unsigned x = (unsigned)eng_now_us();  /* another order each time */
    uint64_t end = eng_now_us() + (uint64_t)seconds * 1000000u;
    int i, n = 0;
    eng_counters c;
    memset(&d, 0, sizeof d);
    d.speed = d.width = 100;
    for (i = 0; i < 12; i++) {
        static const unsigned rate[6] = { 44100, 48000, 96000, 22050, 192000, 44100 };
        q[i] = (core_id)i + 1;
        track(r, i + 1, rate[i % 6], i == 5 ? 6 : 2, 30000 + 20000 * i, i == 7 ? 5000 : -1, i == 9 ? 300 : 0, i == 8 ? 5 : 0);
    }
    track(r, 13, 2822400, 2, 300000, -1, 0, 4);
    queue(r, 12, q, 0);
    eng_play(r->e);
    while (eng_now_us() < end) {
        core_id id, got[16];
        x = x * 1103515245u + 12345u;
        id = (x >> 8) % 13 + 1;
        n++;
        switch ((x >> 16) % 24) {
        case 0: case 1: eng_play(r->e); break;
        case 2: eng_pause(r->e); break;
        case 3: case 4: eng_next(r->e); break;
        case 5: eng_prev(r->e); break;
        case 6: case 7: eng_seek(r->e, (x >> 8) % 3000); break;
        case 8: eng_jump(r->e, (int)((x >> 8) % 12)); break;
        case 9: case 10: eng_insert(r->e, &id, 1, (int)((x >> 9) % 4) - 2); break;
        case 11: case 12: eng_remove(r->e, (int)((x >> 9) % 12)); break;
        case 13: eng_move(r->e, (int)((x >> 9) % 12), (int)((x >> 13) % 12)); break;
        case 14: eng_set_modes(r->e, x >> 9 & 1, (eng_repeat)((x >> 10) % 3), (x >> 12 & 3) != 0, x >> 14 & 1 ? 100 : 0); break;
        case 15: d.eq_on = x >> 9 & 1; d.eq[(x >> 10) % 10] = (int16_t)((int)(x >> 14) % 120); d.replaygain = (x >> 9) % 3; eng_set_dsp(r->e, &d); break;
        case 16: d.speed = x >> 9 & 1 ? 150 : 100; d.dsd_gain = (x >> 10) % 7; d.crossfeed = x >> 14 & 3; d.peq.n = x >> 16 & 1; d.peq.b[0] = (eng_peq_band){ 1, 300, 6, 2 }; eng_set_dsp(r->e, &d); break;
        case 17: eng_reroute(r->e, x >> 9 & 1 ? PORT_HEADPHONE : PORT_BLUETOOTH, NULL, x >> 10 & 1); break;
        case 18: if (x >> 9 & 1) eng_release(r->e); else eng_stop(r->e); break;
        case 19: if (x >> 9 & 1) { eng_set_queue(r->e, q, 12, (int)((x >> 10) % 12)); eng_play(r->e); } break;
        case 20: fake_fail_write(r->o, 3, CORE_ERR_IO); break;
        case 21: fake_stall(r->o, 100); break;
        default: { eng_status s = st(r); if (s.count > 0 && s.index >= s.count) CHECK(0); (void)eng_get_queue(r->e, 0, got, 16); usleep((x >> 8) % 20000); }
        }
        if (x % 7 == 0) usleep((x >> 8) % 3000);
    }
    /* and after all that it still plays a queue from start to end */
    fake_fail_write(r->o, -1, 0);
    while (eng_stop(r->e) < 0) usleep(1000);
    while (eng_reroute(r->e, PORT_HEADPHONE, NULL, 0) < 0) usleep(1000);
    d.speed = 100; d.eq_on = 0; d.replaygain = 0; d.crossfeed = 0; d.peq.n = 0;
    while (eng_set_dsp(r->e, &d) < 0) usleep(1000);
    eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 0);
    CHECK(eng_sync(r->e, 10000) == CORE_OK);   /* or an end from before counts as the new one */
    i = count(r, ENG_EV_END);
    while (eng_set_queue(r->e, q, 1, 0) < 0) usleep(1000);
    while (eng_play(r->e) < 0) usleep(1000);
    CHECK(wait_ev(r, ENG_EV_END, i + 1, 15000));
    CHECK(wait_state(r, ENG_STOPPED, 1000));
    if (st(r).state != ENG_STOPPED) printf("  state %d pos %lld out %d\n", (int)st(r).state, (long long)st(r).position_ms, (int)out_get_state(r->o));
    { const int32_t *f; int64_t k = fake_heard(r->o, &f); CHECK(k >= 30000 && f[2 * k - 2] == pat(1, 29999) && f[2 * (k - 30000)] == pat(1, 0)); }
    eng_get_counters(r->e, &c);
    printf("  stress: %d calls in %d s, %d events, %u restarts, %u cuts (%u late), %u starved\n", n, seconds, r->n_ev, c.restarts, c.cuts, c.late_cuts, c.starved);
    rig_free(r);
}

/* Each of these went wrong once: found by docs/design/tla/Engine.tla, then seen in the real engine. */
static void t_model(void)
{
    rig *r;
    core_id q[20], b[6] = { 1, 2, 3, 4, 5, 6 };
    int i, bad;
    int64_t at;

    /* a start at the very end: nothing of track 1 is heard, so track 2 must be the one that is shown */
    r = rig_new(20);
    track(r, 1, 44100, 2, 441000, -1, 0, 0); track(r, 2, 44100, 2, 441000, -1, 0, 0);
    queue(r, 2, b, 0);
    eng_seek(r->e, 10000);
    eng_play(r->e);
    CHECK(wait_id(r, 2, 3000) && wait_pos(r, 1000, 3000) && st(r).index == 1);
    rig_free(r);

    /* the last 0.18 s at 192 kHz, then 44.1 kHz: less than is waited for before a start */
    r = rig_new(20);
    track(r, 1, 192000, 2, 3840000, -1, 0, 0); track(r, 2, 44100, 2, 441000, -1, 0, 0);
    queue(r, 2, b, 0);
    eng_seek(r->e, 19820);
    eng_play(r->e);
    CHECK(wait_id(r, 2, 3000) && wait_pos(r, 500, 3000));
    rig_free(r);

    /* released, then another output, then play: from the same place */
    r = rig_new(20);
    track(r, 1, 44100, 2, 4410000, -1, 0, 0);
    queue(r, 1, b, 0);
    eng_play(r->e);
    CHECK(wait_pos(r, 2000, 3000));
    eng_release(r->e);
    eng_reroute(r->e, PORT_BLUETOOTH, NULL, 1);
    CHECK(eng_sync(r->e, 2000) == CORE_OK && st(r).state == ENG_PAUSED && st(r).position_ms >= 2000);
    at = heard(r);
    eng_play(r->e);
    CHECK(wait_state(r, ENG_PLAYING, 2000) && wait_pos(r, 2000, 1000));
    usleep(20000);
    eng_pause(r->e);                      /* the fake output's list is read without a lock */
    CHECK(wait_state(r, ENG_PAUSED, 2000));
    { const int32_t *f; int64_t n = fake_heard(r->o, &f); CHECK(n > at && llabs((int64_t)(f[2 * at] & 0xffffff) - at) < 100); }
    rig_free(r);

    /* next, and at once a new queue: it starts where it was told to */
    r = rig_new(50);
    for (i = 1; i <= 6; i++) track(r, i, 44100, 2, 4410000, -1, 0, 0);
    for (i = bad = 0; i < 60; i++) {
        core_id want = b[1 + i % 5];
        eng_next(r->e);
        if (i % 3 == 0) usleep((useconds_t)(i * 7 % 50));
        queue(r, 6, b, 1 + i % 5);
        eng_play(r->e);
        if (i % 4 == 0) usleep(2000);
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
        bad += !wait_id(r, want, 2000);
    }
    CHECK(bad == 0);
    if (bad) printf("  new queue: %d of 60 started at the wrong track\n", bad);

    /* next, and at once an earlier row goes away: the track stays the chosen one */
    for (i = bad = 0; i < 40; i++) {
        queue(r, 6, b, 2);
        eng_play(r->e);
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
        if (i & 1) eng_next(r->e); else eng_jump(r->e, 3);
        eng_remove(r->e, 0);
        CHECK(eng_sync(r->e, 3000) == CORE_OK);
        bad += st(r).id != 4 || st(r).index != 2;
    }
    CHECK(bad == 0);
    if (bad) printf("  jump and remove: %d of 40 wrong\n", bad);
    rig_free(r);

    /* tracks so short that all slots are full before anything is heard, on an output that plays in real time */
    r = rig_new(1);
    for (i = 0; i < 20; i++) { q[i] = (core_id)i + 1; track(r, i + 1, 44100, 2, 10 + i, -1, 0, 0); }
    queue(r, 20, q, 0);
    eng_play(r->e);
    CHECK(wait_ev(r, ENG_EV_END, 1, 5000));
    for (at = 0, i = 0; i < 20; i++) at = expect(r, at, i + 1, 0, 10 + i);
    CHECK(at == heard(r) && count(r, ENG_EV_TRACK) == 20);
    rig_free(r);
}

static void t_args(void)
{
    rig *r = rig_new(0);
    core_id q[1] = { 1 };
    int i, busy = 0;
    CHECK(eng_new(NULL, NULL) == NULL);
    CHECK(eng_set_queue(r->e, q, -1, 0) == CORE_ERR_ARG && eng_set_queue(r->e, q, 1, 1) == CORE_ERR_ARG);
    CHECK(eng_set_queue(r->e, NULL, 0, 0) == CORE_OK);
    CHECK(eng_play(r->e) == CORE_OK && eng_next(r->e) == CORE_OK && eng_prev(r->e) == CORE_OK);
    usleep(20000);
    CHECK(st(r).state == ENG_STOPPED && st(r).index == -1);
    CHECK(eng_remove(r->e, 0) == CORE_ERR_ARG && eng_move(r->e, 0, 0) == CORE_ERR_ARG && eng_insert(r->e, q, 1, 5) == CORE_ERR_ARG);
    CHECK(eng_play_live(r->e, LIVE_USB, NULL) == CORE_ERR_ARG);
    {
        core_id *big = calloc(ENG_QUEUE_MAX + 1, sizeof *big);
        CHECK(eng_set_queue(r->e, big, ENG_QUEUE_MAX + 1, 0) == CORE_ERR_NOSPC);
        CHECK(eng_set_queue(r->e, big, ENG_QUEUE_MAX, 5) == CORE_OK && eng_insert(r->e, q, 1, -1) == CORE_ERR_NOSPC);
        free(big);
    }
    for (i = 0; i < 2000; i++) busy += (i & 1 ? eng_play(r->e) : eng_pause(r->e)) == CORE_ERR_BUSY;
    CHECK(busy >= 0);
    rig_free(r);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } t[] = {
        { "gapless", t_gapless }, { "rates", t_rates }, { "pause", t_pause_exact }, { "position", t_position }, { "seek", t_seek },
        { "skip", t_skip }, { "edit", t_edit_late }, { "repeat", t_repeat }, { "shuffle", t_shuffle }, { "bad", t_bad_files },
        { "card", t_card_gone }, { "output", t_output_fails }, { "slow", t_slow_decoder }, { "cue", t_cue }, { "resample", t_resampled },
        { "dsd", t_dsd }, { "live", t_live }, { "route", t_route }, { "sound", t_sound }, { "extras", t_extras }, { "limit", t_dsp_limit },
        { "underrun", t_underrun }, { "screen", t_screen },
        { "hurry", t_hurry }, { "full", t_full }, { "gonejump", t_gone_and_jump }, { "url", t_url }, { "model", t_model }, { "args", t_args }
    };
    const char *only = argc > 1 ? argv[1] : NULL, *tmp = getenv("TMPDIR");
    unsigned i;
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(dir, sizeof dir, "%s/engtest.XXXXXX", tmp ? tmp : "/tmp");
    if (!mkdtemp(dir)) return 2;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!only || !strcmp(only, t[i].name)) { int f = fails; uint64_t a = eng_now_us(); t[i].fn(); printf("%-9s %s  %llu ms\n", t[i].name, f == fails ? "ok" : "FAILED", (unsigned long long)(eng_now_us() - a) / 1000); }
    if (!only || !strcmp(only, "stress")) { int f = fails; t_stress(argc > 2 ? atoi(argv[2]) : 5); printf("stress    %s\n", f == fails ? "ok" : "FAILED"); }
    for (i = 0; i < IDS; i++) { char p[300]; snprintf(p, sizeof p, "%s/t%u.fake", dir, i); remove(p); }
    rmdir(dir);
    printf("test_engine: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}

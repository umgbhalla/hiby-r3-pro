/* test_hearing.c - what reaches the ear: the engine with made-up decoders on the REAL output, in front of the mock
 * sound kernel of output/test. The engine tests have a made-up output and the output tests have no engine, and
 * the faults checked here were in neither alone. */
#include "eng_int.h"
#include "mock_kernel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s: %s\n", __FILE__, __LINE__, __func__, #c); } } while (0)

static char dir[256];
static eng_source src[8];

static int resolve(void *c, core_id id, eng_source *s) { (void)c; if (id >= 8 || !src[id].path[0]) return CORE_ERR_NOENT; *s = src[id]; return 0; }

static void track(int id, unsigned rate, int seconds, unsigned slow, unsigned kind)   /* see fake_decoder.c */
{
    FILE *f;
    eng_source *s = &src[id];
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s/t%d.fake", dir, id);
    s->len75 = -1;
    s->rg.track_cdb = s->rg.album_cdb = CORE_GAIN_NONE;
    f = fopen(s->path, "w");
    if (!f) exit(2);
    fprintf(f, "FAKE %u 2 24 %lld %d -1 %u %u\n", rate, (long long)seconds * (kind == 4 ? rate / 8 : rate), id, slow, kind);
    fclose(f);
}

typedef struct rig { output *o; engine *e; } rig;

static rig up(core_port port, int volume)
{
    static const eng_hooks h0;
    eng_hooks h = h0;
    mock_cfg c = { .realtime = 1, .usb = 1 };
    out_config oc;
    rig r;
    memset(&oc, 0, sizeof oc);
    mock_reset(&c);
    r.o = out_new(&oc);
    CHECK(r.o && out_route(r.o, port, NULL) == 0 && out_set_volume(r.o, volume, 1, 0) == 0);
    h.resolve = resolve;
    r.e = eng_new(r.o, &h);
    return r;
}
static void down(rig *r) { eng_free(r->e); out_free(r->o); CHECK(mock_quiet()); mock_restore(); }

static eng_status st(rig *r) { eng_status s; eng_get_status(r->e, &s); return s; }
static int wait_state(rig *r, eng_state s, int ms) { while (ms > 0 && st(r).state != s) { usleep(1000); ms--; } return st(r).state == s; }
static int peak_of(const int32_t *f, int64_t a, int64_t b) { int p = 0; for (; a < b; a++) { int v = abs(f[2 * a] >> 16); if (v > p) p = v; } return p; }

/* The same tone at 44.1 and at 192 kHz with an equaliser on. Its bands stop above 96 kHz, and the room it takes
 * below full scale must stay: else the next track of an album jumps up by 6 dB and more with nobody touching volume. */
static void t_eq_step(void)
{
    rig r = up(PORT_HEADPHONE, 50);
    core_id q[2] = { 1, 2 };
    eng_dsp d;
    const int32_t *f;
    int64_t n;
    int i, p1, p2;
    memset(&d, 0, sizeof d);
    d.speed = d.width = 100;
    d.eq_on = 1;
    for (i = 0; i < CFG_EQ_BANDS; i++) d.eq[i] = eng_eq_presets[1][i];
    eng_set_dsp(r.e, &d);
    track(1, 44100, 2, 0, 1);
    track(2, 192000, 4, 0, 1);
    eng_set_queue(r.e, q, 2, 0);
    eng_play(r.e);
    CHECK(wait_state(&r, ENG_PLAYING, 3000));
    usleep(1000000);
    eng_pause(r.e);                                   /* nobody writes the list while we read it */
    CHECK(wait_state(&r, ENG_PAUSED, 3000));
    n = mock_heard(&f);
    p1 = peak_of(f, n - 4410, n);
    eng_play(r.e);
    for (i = 0; i < 5000 && (st(&r).id != 2 || st(&r).state != ENG_PLAYING); i++) usleep(1000);
    usleep(1000000);
    eng_pause(r.e);
    CHECK(wait_state(&r, ENG_PAUSED, 3000));
    n = mock_heard(&f);
    p2 = peak_of(f, n - 19200, n);
    CHECK(p1 > 100 && p2 > 100);
    printf("  44.1 kHz peak %d, then 192 kHz peak %d: %+.1f dB\n", p1, p2, 20 * log10((double)p2 / (p1 ? p1 : 1)));
    CHECK(p2 < 16384 * 0.51);                         /* the tone is at 16384: the 6 dB this curve needs are kept. The
                                                       * 5 dB it takes off at 1 kHz are missing, and only those */
    down(&r);
}

/* Pause, as the unplug handler sends it, during a skip that fades for three seconds. */
static void t_pause_in_fade(void)
{
    rig r = up(PORT_HEADPHONE, 50);
    core_id q[2] = { 1, 2 };
    uint64_t t;
    track(1, 44100, 60, 0, 1);
    track(2, 44100, 60, 0, 1);
    eng_set_modes(r.e, 0, ENG_REPEAT_OFF, 1, 3000);
    eng_set_queue(r.e, q, 2, 0);
    eng_play(r.e);
    CHECK(wait_state(&r, ENG_PLAYING, 3000));
    usleep(400000);
    eng_next(r.e);
    usleep(100000);
    t = eng_now_us();
    CHECK(eng_pause(r.e) == CORE_OK);
    while (!mock_quiet() && eng_now_us() - t < 9000000) usleep(500);
    printf("  quiet %llu ms after the pause\n", (unsigned long long)(eng_now_us() - t) / 1000);
    CHECK(eng_now_us() - t < 300000);
    down(&r);
}

/* The card is slow and somebody keeps pressing. Pause and the change of port must still be taken. */
static void t_full_queue(void)
{
    rig r = up(PORT_HEADPHONE, 50);
    core_id q[2] = { 1, 2 };
    int i, k = 0;
    track(1, 44100, 60, 0, 1);
    track(2, 44100, 60, 700000, 1);
    eng_set_queue(r.e, q, 2, 0);
    eng_play(r.e);
    CHECK(wait_state(&r, ENG_PLAYING, 3000));
    usleep(200000);
    eng_next(r.e);
    usleep(50000);
    for (i = 0; i < 100; i++) k += (i & 1 ? eng_play(r.e) : eng_seek(r.e, i)) < 0;
    CHECK(k > 0);                                     /* it is full */
    CHECK(eng_pause(r.e) == CORE_OK);
    CHECK(eng_reroute(r.e, PORT_LINEOUT, NULL, 0) == CORE_OK);
    CHECK(eng_sync(r.e, 9000) == CORE_OK || eng_sync(r.e, 9000) == CORE_OK);
    CHECK(out_get_port(r.o) == PORT_LINEOUT && st(&r).state != ENG_PLAYING);
    down(&r);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } t[] = {
        { "eqstep", t_eq_step }, { "fadepause", t_pause_in_fade }, { "fullqueue", t_full_queue }
    };
    const char *tmp = getenv("TMPDIR");
    unsigned i;
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(dir, sizeof dir, "%s/hearing.XXXXXX", tmp ? tmp : "/tmp");
    if (!mkdtemp(dir)) return 2;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        if (argc < 2 || !strcmp(argv[1], t[i].name)) { int f = fails; t[i].fn(); printf("%-10s %s\n", t[i].name, f == fails ? "ok" : "FAILED"); }
    for (i = 0; i < 8; i++) { char p[300]; snprintf(p, sizeof p, "%s/t%u.fake", dir, i); remove(p); }
    rmdir(dir);
    printf("test_hearing: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}

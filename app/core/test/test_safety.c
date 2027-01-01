/* test_safety.c - the volume rules of CORE-SPEC section 4, seen from outside.
 * A fake mixer and a fake sink record every call. Owner: core-testkit. */
#define _POSIX_C_SOURCE 200809L
#include "tk.h"
#include "output.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if HAVE_OUTPUT

#define LOUD 0x40000000
#define MAX_ATT_LOG 4096

static struct {
    output *o;
    int calls, fail_at, failed, underrun_next;
    int att[2], att_writes;
    double att_time[MAX_ATT_LOG];
    int att_log[MAX_ATT_LOG], n_att;
    core_port port;
    int sink_open, mixer_open, streaming, nonzero_since_start, att_since_start;
    uint32_t rate;
    int32_t first_loud;
    long nonzero_frames;
} F;

static int step(void)
{
    if (++F.calls == F.fail_at) { F.failed = 1; return 1; }
    return 0;
}

static void pause_for(double s)
{
    struct timespec t = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    nanosleep(&t, NULL);
}

static int m_open(void **st) { if (step()) return CORE_ERR_IO; F.mixer_open++; *st = &F; return 0; }
static void m_close(void *st) { (void)st; F.mixer_open--; }
static int m_set_att(void *st, int l, int r)
{
    (void)st;
    CHECK(l >= 0 && l <= 255 && r >= 0 && r <= 255, "attenuation out of range: %d %d", l, r);
    if (step()) return CORE_ERR_IO;
    F.att[0] = l; F.att[1] = r;
    F.att_writes++;
    F.att_since_start++;
    if (F.n_att < MAX_ATT_LOG) {
        F.att_time[F.n_att] = tk_now();
        F.att_log[F.n_att++] = l < r ? l : r;
    }
    return 0;
}
static int m_set_port(void *st, core_port p)
{
    (void)st;
    CHECK(!F.streaming, "port changed while the stream runs");
    if (step()) return CORE_ERR_IO;
    F.port = p;
    F.att[0] = F.att[1] = 0;   /* worst case: the driver reloads a loud table */
    F.att_since_start = 0;
    return 0;
}
static int m_set_filter(void *st, int c) { (void)st; (void)c; return step() ? CORE_ERR_IO : 0; }

static const out_mixer_ops fake_mixer = { m_open, m_set_att, m_set_port, m_set_filter, m_close };

static int s_open(void **st, const char *t) { (void)t; if (step()) return CORE_ERR_IO; F.sink_open++; *st = &F; return 0; }
static void s_close(void *st) { (void)st; F.sink_open--; F.streaming = 0; }
static int s_configure(void *st, out_params *p)
{
    (void)st;
    if (step()) return CORE_ERR_IO;
    F.rate = p->rate;
    if (!p->period_frames) p->period_frames = 1024;
    if (!p->periods) p->periods = 4;
    return 0;
}
static int s_write(void *st, const void *frames, int n)
{
    (void)st;
    const int32_t *s = frames;
    if (step()) return CORE_ERR_IO;
    if (F.underrun_next) { F.underrun_next = 0; F.streaming = 0; return CORE_ERR_IO; }
    if (!F.streaming) {
        CHECK(F.att[0] == 255 && F.att[1] == 255, "stream started with attenuation %d %d", F.att[0], F.att[1]);
        F.streaming = 1;
        F.nonzero_since_start = 0;
        F.att_since_start = 0;
    }
    for (int i = 0; i < 2 * n; i++) {
        if (!s[i]) continue;
        F.nonzero_frames++;
        CHECK(out_get_state(F.o) == OUT_RUNNING, "sound written in state %d", (int)out_get_state(F.o));
        if (!F.nonzero_since_start) {
            F.nonzero_since_start = 1;
            F.first_loud = s[i];
            CHECK(F.att_since_start > 0, "sound before the volume was written after the start");
        }
        break;
    }
    pause_for(F.rate ? (double)n / F.rate : 0.001);
    return n;
}
static int s_delay(void *st) { (void)st; return step() ? CORE_ERR_IO : 0; }
static int s_drop(void *st) { (void)st; F.streaming = 0; return step() ? CORE_ERR_IO : 0; }
static int s_drain(void *st) { (void)st; F.streaming = 0; return step() ? CORE_ERR_IO : 0; }

static const out_sink_ops fake_sink = { "fake", s_open, s_configure, s_write, s_delay, s_drop, s_drain, s_close };

static void reset(int fail_at)
{
    memset(&F, 0, sizeof F);
    F.fail_at = fail_at;
    F.att[0] = F.att[1] = 0;   /* unknown hardware state is treated as loudest */
}

static int play(output *o, double seconds)
{
    static int32_t buf[2 * 441];
    for (int i = 0; i < 2 * 441; i++) buf[i] = LOUD;
    for (int i = 0; i < (int)(seconds * 100); i++) {
        int r = out_write(o, buf, 441);
        if (r < 0) return r;
    }
    return 0;
}

static int start(output *o)
{
    out_params p = { OUT_PCM, 44100, 16, 1024, 4 };
    return out_start(o, &p);
}

static output *make(void)
{
    out_config c = { &fake_mixer, &fake_sink, "fake", 0 };
    output *o = out_new(&c);
    F.o = o;
    return o;
}

/* is the ear safe? */
static void quiet_check(const char *when, int at)
{
    CHECK((F.att[0] == 255 && F.att[1] == 255) || F.port == PORT_OFF,
          "%s (failing call %d): left at attenuation %d %d, port %d", when, at, F.att[0], F.att[1], (int)F.port);
    CHECK(!F.streaming, "%s (failing call %d): stream left running", when, at);
}

/* no more than 8 register steps louder within 10 ms */
static void ramp_check(void)
{
    for (int i = 0; i < F.n_att; i++) {
        int louder = 0, prev = i ? F.att_log[i - 1] : F.att_log[0];
        for (int j = i; j < F.n_att && F.att_time[j] - F.att_time[i] < 0.009; j++) {
            if (F.att_log[j] < prev) louder += prev - F.att_log[j];
            prev = F.att_log[j];
        }
        if (louder > 8) { CHECK(0, "volume rose %d steps within 10 ms (att log %d)", louder, i); return; }
    }
    CHECK(1, "ramp");
}

static void script(output *o)
{
    if (out_route(o, PORT_HEADPHONE, NULL) < 0) return;
    (void)out_set_volume(o, 40, 0, 0);
    if (start(o) >= 0) {
        (void)play(o, 0.1);
        (void)out_set_volume(o, 60, 0, 0);
        (void)play(o, 0.1);
        (void)out_set_filter(o, 1);
        (void)out_halt(o, NULL);
    }
    if (start(o) >= 0) {
        (void)play(o, 0.05);
        (void)out_finish(o);
    }
    (void)out_route(o, PORT_BALANCED, NULL);
}

int main(void)
{
    alarm(600);
    CHECK(out_volume_att(101, 1) == 255 && out_volume_att(-1, 1) == 255, "curve accepts a bad volume");

    /* a clean run */
    reset(0);
    output *o = make();
    CHECK(o != NULL, "out_new");
    if (!o) return 1;
    CHECK(out_route(o, PORT_HEADPHONE, NULL) >= 0, "route");
    CHECK(out_set_volume(o, 50, 0, 0) >= 0, "set volume");
    CHECK(F.att[0] >= 0, "x");
    CHECK(start(o) >= 0, "start");
    CHECK(play(o, 1.4) == 0, "play");
    CHECK(F.att[0] == out_volume_att(50, 0) && F.att[1] == out_volume_att(50, 0),
          "volume 50 low gain is register %d, want %d", F.att[0], out_volume_att(50, 0));
    CHECK(F.nonzero_frames > 0, "no sound arrived");
    CHECK(llabs((long long)F.first_loud) < LOUD / 20, "no fade-in: the first sample is %d", F.first_loud);

    /* the kernel job writes 0 late: the output writes its volume again */
    CHECK(out_halt(o, NULL) >= 0, "halt");
    quiet_check("after halt", 0);
    CHECK(start(o) >= 0, "second start");
    (void)play(o, 0.1);
    F.att[0] = F.att[1] = 0;
    (void)play(o, 1.2);
    CHECK(F.att[0] == out_volume_att(50, 0), "volume not written again after the start: register %d", F.att[0]);

    /* louder is slow, quieter is at once */
    (void)out_set_volume(o, 100, 1, 0);
    (void)play(o, 0.3);
    CHECK(F.att[0] == 0, "volume 100 high gain is register %d", F.att[0]);
    (void)out_set_volume(o, 10, 0, 0);
    (void)play(o, 0.05);
    CHECK(F.att[0] == out_volume_att(10, 0), "quieter did not apply: %d", F.att[0]);

    /* values outside 0..100 must never give more than the top of the scale */
    (void)out_set_volume(o, -3, 0, 0);
    (void)play(o, 0.05);
    CHECK(F.att[0] == 255 && F.att[1] == 255, "volume -3 gives register %d", F.att[0]);
    (void)out_set_volume(o, 1000, 0, 0);
    (void)play(o, 0.4);
    printf("   note: out_set_volume(1000) gives register %d (%s)\n", F.att[0],
           F.att[0] == 255 ? "silence, as spec rule 5" : "cut to 100, as the output.h comment says; spec rule 5 says silence");
    CHECK(F.att[0] >= out_volume_att(100, 0), "volume 1000 is louder than 100");

    /* balance: one side only gets quieter */
    (void)out_set_volume(o, 50, 0, -10);
    (void)play(o, 0.2);
    CHECK(F.att[0] == out_volume_att(50, 0) && F.att[1] > F.att[0], "balance -10 gives %d %d", F.att[0], F.att[1]);

    /* underrun: quiet, then the whole start again */
    F.underrun_next = 1;
    int r = play(o, 0.05);
    if (r < 0) {   /* reported: quiet now, and the next start is a full one */
        CHECK(F.att[0] == 255 && F.att[1] == 255, "after an underrun: attenuation %d %d", F.att[0], F.att[1]);
        CHECK(start(o) >= 0, "start after underrun");
    }   /* else the output restarted by itself: s_write checked that it started from 255 */
    CHECK(play(o, 0.1) == 0, "play after underrun");
    CHECK(F.att[0] == out_volume_att(50, 0), "volume after an underrun: %d", F.att[0]);

    /* line out is a fixed level */
    CHECK(out_route(o, PORT_LINEOUT, NULL) >= 0, "route line out");
    CHECK(F.att[0] == 255 && F.att[1] == 255, "after a route: %d %d", F.att[0], F.att[1]);
    (void)out_set_volume(o, 100, 1, 0);
    CHECK(start(o) >= 0, "start line out");
    (void)play(o, 0.2);
    CHECK(F.att[0] == OUT_ATT_LINE, "line out register %d, want %d", F.att[0], OUT_ATT_LINE);
    ramp_check();
    out_free(o);
    quiet_check("after out_free", 0);
    CHECK(F.sink_open == 0 && F.mixer_open == 0, "left open: sink %d mixer %d", F.sink_open, F.mixer_open);

    /* one failure at every single call of a short session */
    reset(0);
    o = make();
    if (o) { script(o); out_free(o); }
    int total = F.calls;
    /* many calls are the same silent write; try each early call, then a spread */
    int tried = 0, stride = total > 300 ? total / 150 : 1;
    for (int at = 1; at <= total; at += at < 40 ? 1 : stride) {
        reset(at);
        o = make();
        if (!o) { CHECK(!F.sink_open && !F.streaming, "out_new failed and left things open"); tried++; continue; }
        script(o);
        if (F.failed) quiet_check("after an injected failure", at);
        out_free(o);
        quiet_check("after out_free", at);
        CHECK(F.sink_open == 0 && F.mixer_open == 0, "failing call %d left sink %d mixer %d open", at, F.sink_open, F.mixer_open);
        ramp_check();
        tried++;
    }
    printf("test_safety: %d calls in the session, %d tried with a failure, %d checks, %d failed\n",
           total, tried, tk_checks, tk_fails);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_safety: SKIP, out_new is not there yet\n");
    return 1;
}
#endif

/* test_output.c - the output against the mock kernel. See docs/design/core/output.md. */
#define _GNU_SOURCE
#include "mock_kernel.h"
#include "../out_extra.h"
#include "../out_internal.h"
#include "../out_kabi.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int checks, bad;
static const char *now_in = "";
#define CHECK(x) do { checks++; if (!(x)) { bad++; printf("FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, now_in, #x); } } while (0)
#define EQ(a, b) do { long long a_ = (a), b_ = (b); checks++; if (a_ != b_) { bad++; \
    printf("FAIL %s:%d [%s] %s is %lld, want %lld\n", __FILE__, __LINE__, now_in, #a, a_, b_); } } while (0)

static char dir[256] = "/tmp";

/* A loud, never silent test signal. Every frame differs, so a shift of one frame shows. */
static void song(int32_t *b, int64_t at, int n, int bits)
{
    int i;
    for (i = 0; i < n; i++) {
        uint32_t h = (uint32_t)(at + i) * 2654435761u;
        uint32_t mask = bits == 16 ? 0xffff0000u : 0xffffff00u, one = bits == 16 ? 0x10000u : 0x100u;
        b[i * 2] = (int32_t)((h & mask) | one);
        b[i * 2 + 1] = (int32_t)((~h & mask) | one);
    }
}

static int play(output *o, int64_t *at, int n, int bits)
{
    static int32_t b[4096 * 2];
    while (n > 0) {
        int c = n < 4096 ? n : 4096, r;
        song(b, *at, c, bits);
        r = out_write(o, b, c);
        if (r < 0) return r;
        *at += c;
        n -= c;
    }
    return 0;
}

static output *make(const mock_cfg *c)
{
    output *o;
    mock_reset(c);
    o = out_new(NULL);
    if (!o) abort();
    return o;
}

static out_params pcm(uint32_t rate, int bits)
{
    out_params p;
    memset(&p, 0, sizeof p);
    p.rate = rate;
    p.bits = (uint8_t)bits;
    return p;
}

/* Volume writes of the output: louder by at most 8 steps, and 10 ms apart. */
static void check_ramps(void)
{
    const mock_ev *e;
    int n = mock_events(&e), i, cur[2] = { 255, 255 }, slow = 1, small = 1;
    int64_t up[2] = { -1000000, -1000000 };
    for (i = 0; i < n; i++) {
        int ch = e[i].type == EV_ATT_L ? 0 : e[i].type == EV_ATT_R ? 1 : -1;
        if (ch < 0) continue;
        if (e[i].v < cur[ch]) {
            if (cur[ch] - e[i].v > 8) small = 0;
            if (e[i].us - up[ch] < 9500) slow = 0;     /* the register write itself takes 0.2 ms */
            up[ch] = e[i].us;
        }
        cur[ch] = e[i].v;
    }
    CHECK(small);
    CHECK(slow);
}

/* Rules 1 to 3: order of things at a port change and a start. */
static void check_order(void)
{
    const mock_ev *e;
    int n = mock_events(&e), i, l = 0, r = 0, since_start_l = 0, since_start_r = 0, started = 0, port_pending = 0;
    for (i = 0; i < n; i++) {
        switch (e[i].type) {
        case EV_ATT_L: l = e[i].v == 255; since_start_l = 1; port_pending &= ~1; break;
        case EV_ATT_R: r = e[i].v == 255; since_start_r = 1; port_pending &= ~2; break;
        case EV_PORT:  CHECK(l && r); CHECK(mock_running() >= 0); port_pending = 3; break;
        case EV_FILTER: CHECK(!port_pending || strcmp(now_in, "start matrix") != 0); break;   /* volume first after a switch */
        case EV_OPEN: case EV_HWPARAMS: CHECK(l && r && !port_pending); break;
        case EV_START: CHECK(l && r && !port_pending); started = 1; since_start_l = since_start_r = 0; break;
        case EV_SOUND: CHECK(started && since_start_l && since_start_r && !port_pending); break;
        default: break;
        }
    }
}

/* ---- 1. the whole path, every analog port, rate, DAC and kernel temper ---- */
static void test_start_matrix(void)
{
    static const core_port ports[] = { PORT_HEADPHONE, PORT_LINEOUT, PORT_BALANCED };
    int a, b, c, d, bits;
    now_in = "start matrix";
    for (a = 0; a < 3; a++) for (b = 0; b < OUT_NRATES; b++) for (c = 0; c < 2; c++) for (d = 0; d < 2; d++)
    for (bits = 16; bits <= 24; bits += 8) {
        mock_cfg m = { (mock_dac)c, (mock_job)d, 0, 0, 0, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(out_rates[b], bits);
        int want = ports[a] == PORT_LINEOUT ? 12 : out_volume_att(40, 0), fade = (int)(out_rates[b] / 20);
        int64_t at = 0, n, i, k = -1;
        const int32_t *h;
        int32_t s[2];
        mock_ear ear;
        mock_allow(want, want);
        EQ(out_set_volume(o, 40, 0, 0), 0);
        EQ(out_route(o, ports[a], NULL), 0);
        EQ(out_start(o, &p), 0);
        EQ(p.bits, bits);
        EQ(p.periods, 4);
        EQ(p.period_frames, out_default_period(out_rates[b]));
        EQ(out_get_state(o), OUT_RUNNING);
        EQ(out_delay(o), 0);
        EQ(play(o, &at, (int)out_rates[b] / 2, bits), 0);
        EQ(out_finish(o), 0);
        EQ(out_get_state(o), OUT_CLOSED);
        ear = mock_get_ear();
        EQ(ear.broke, 0);
        EQ(ear.stale, 0);
        EQ(ear.min_att, want);
        CHECK(ear.exposed_us < 15000);             /* too loud a register, though in silence */
        EQ(mock_misclocked(), 0);
        /* exact samples after the fade, and nothing lost at the end */
        n = mock_heard(&h);
        for (i = 0; i + 3 < n && k < 0; i++) {
            int32_t t[6];
            song(t, fade, 3, bits);
            if (memcmp(h + i * 2, t, sizeof t) == 0) k = i - fade;
        }
        CHECK(k > 0);
        if (k > 0) {
            int wrong = 0;
            for (i = fade; i < at && k + i < n; i++) {
                song(s, i, 1, bits);
                wrong += h[(k + i) * 2] != s[0] || h[(k + i) * 2 + 1] != s[1];
            }
            EQ(wrong, 0);
            EQ(i, at);
            for (i = 0; i < k; i++) wrong += h[i * 2] != 0 || h[i * 2 + 1] != 0;
            EQ(wrong, 0);
        }
        check_order();
        check_ramps();
        CHECK(mock_quiet());
        out_free(o);
        EQ(mock_fds(), 0);
        CHECK(mock_quiet());
    }
}

/* ---- 2. rule 4: an error at every single call ---- */
static int scenario(output *o)      /* returns how many steps worked; stops caring about errors */
{
    out_params p = pcm(44100, 16), q = pcm(96000, 24);
    int64_t at = 0;
    int ok = 0;
    ok += out_set_volume(o, 50, 1, 0) >= 0;
    ok += out_route(o, PORT_HEADPHONE, NULL) >= 0;
    ok += out_start(o, &p) >= 0;
    ok += play(o, &at, 30000, 16) >= 0;
    ok += out_set_volume(o, 60, 1, -3) >= 0;
    ok += play(o, &at, 20000, 16) >= 0;
    ok += out_delay(o) >= 0;
    ok += out_halt(o, NULL) >= 0;
    ok += out_start(o, &p) >= 0;
    ok += play(o, &at, 9000, 16) >= 0;
    ok += out_finish(o) >= 0;
    ok += out_route(o, PORT_BALANCED, NULL) >= 0;
    ok += out_set_filter(o, 1) >= 0;
    ok += out_start(o, &q) >= 0;
    ok += play(o, &at, 30000, 24) >= 0;
    ok += out_halt(o, NULL) >= 0;
    return ok;
}

static void test_fault_injection(void)
{
    static const int errs[] = { EIO, EPIPE, EAGAIN, ENODEV, EINVAL };
    int total, n, e, c, sticky, runs = 0, all, helpless = 0;
    mock_cfg m;
    output *o;
    now_in = "fault injection";
    memset(&m, 0, sizeof m);
    o = make(&m);
    mock_allow(out_volume_att(60, 1), out_volume_att(60, 1));
    all = scenario(o);
    EQ(all, 16);
    total = mock_calls();
    CHECK(mock_quiet());
    out_free(o);
    for (c = 0; c < 2; c++) for (e = 0; e < 5; e++) for (sticky = 0; sticky < 2; sticky++)
    for (n = 1; n <= total; n += sticky ? 7 : 1) {
        mock_ear ear;
        m.dac = (mock_dac)c;
        m.fail_at = n;
        m.fail_err = errs[e];
        m.fail_sticky = sticky;
        o = make(&m);
        mock_allow(out_volume_att(60, 1), out_volume_att(60, 1));
        (void)scenario(o);
        ear = mock_get_ear();
        mock_sleep(5000);                          /* the kernel's own mute job after a stop */
        if (sticky && !mock_running() && !mock_quiet()) { helpless++; mock_allow(0, 0); }
        if (ear.broke || mock_running() || (!sticky && !mock_quiet()) || ear.stale) {
            printf("  call %d of %d, error %d, sticky %d, dac %d: broke %d stale %lld quiet %d\n", n, total, errs[e],
                   sticky, c, ear.broke, (long long)ear.stale, mock_quiet());
            bad++;
        }
        checks++;
        check_order();
        out_free(o);
        CHECK(mock_running() == 0);
        EQ(mock_fds(), 0);
        runs++;
    }
    /* When every kernel call fails from some point on, closing the stream is all that is left. An
     * ES9219 that was just switched on then stays at full level, with nothing playing. */
    printf("fault injection: %d calls in the scenario, %d runs; in %d of them every later call failed and the\n"
           "  DAC could not be made quiet, but no stream ran\n", total, runs, helpless);
}

/* ---- 3. volume ---- */
static void test_volume(void)
{
    static const int silly[] = { -1, 0, 101, 1000, INT32_MIN, INT32_MAX };
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    output *o = make(&m);
    out_params p = pcm(48000, 24);
    const mock_ev *e;
    int64_t at = 0, t;
    int i, n;
    now_in = "volume";
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    mock_allow(255, 255);                               /* no volume was ever set: silence */
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 48000, 24), 0);
    EQ(mock_get_ear().broke, 0);
    for (i = 0; i < 6; i++) {
        EQ(out_set_volume(o, silly[i], 1, 0), 0);
        EQ(play(o, &at, 9600, 24), 0);
    }
    EQ(mock_get_ear().broke, 0);
    mock_allow(0, 0);
    EQ(out_set_volume(o, 100, 1, 0), 0);                /* 255 to 0: 32 steps, 310 ms at the least */
    n = mock_events(&e);
    EQ(e[n - 1].v, 0);
    EQ(play(o, &at, 4800, 24), 0);
    t = out_kern_cur->now_us();
    EQ(out_set_volume(o, 10, 1, 0), 0);                 /* quieter: one write */
    CHECK(out_kern_cur->now_us() - t < 2000);
    n = mock_events(&e);
    EQ(e[n - 2].v, 124);
    EQ(e[n - 1].v, 124);
    EQ(out_set_volume(o, 50, 1, 4), 0);                 /* balance above 0: left quieter by 4 dB */
    n = mock_events(&e);
    for (i = n - 1; i >= 0 && e[i].type != EV_ATT_L; i--) { }
    EQ(e[i].v, 58);
    for (i = n - 1; i >= 0 && e[i].type != EV_ATT_R; i--) { }
    EQ(e[i].v, 50);
    check_ramps();
    /* many quick louder requests must not add up */
    EQ(out_set_volume(o, 1, 1, 0), 0);
    for (i = 2; i <= 60; i++) EQ(out_set_volume(o, i, 1, 0), 0);
    check_ramps();
    /* the 10 ms count from the write, also when the thread loses the CPU just before it */
    EQ(out_set_volume(o, 1, 1, 0), 0);
    mock_stall(12000);
    for (i = 2; i <= 60; i++) EQ(out_set_volume(o, i, 1, 0), 0);
    mock_stall(0);
    check_ramps();
    out_free(o);

    /* the line out level does not move */
    o = make(&m);
    EQ(out_set_volume(o, 100, 1, 0), 0);
    EQ(out_route(o, PORT_LINEOUT, NULL), 0);
    mock_allow(12, 12);
    at = 0;
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 9600, 24), 0);
    EQ(out_set_volume(o, 1, 0, 10), 0);
    EQ(play(o, &at, 24000, 24), 0);
    EQ(out_finish(o), 0);
    EQ(mock_get_ear().min_att, 12);
    out_free(o);

    EQ(out_volume_att(1, 1), 176);
    EQ(out_volume_att(88, 1), 12);
    EQ(out_volume_att(100, 1), 0);
}

/* ---- 4. a late unmute job ---- */

/* Time from the unmute job to the volume written over it on both channels; -1: no job, -2: never. */
static int64_t job_lasted(void)
{
    const mock_ev *e;
    int n = mock_events(&e), i, job = -1;
    for (i = 0; i < n; i++) {
        if (e[i].type == EV_JOB_UNMUTE && job < 0) job = i;
        else if (job >= 0 && e[i].type == EV_ATT_R && e[i - 1].type == EV_ATT_L && i - 1 > job) return e[i].us - e[job].us;
    }
    return job < 0 ? -1 : -2;
}

static void test_late_job(void)
{
    static const int very_late[] = { 1100000, 1700000, 3100000 };
    int late;
    now_in = "late job";
    /* volume 0 writes nothing after the settling, so whatever landed in it must be gone by then */
    for (late = 0; late < 60 * 12; late++) {      /* 60 settle times, to meet every phase of the tick */
        int settle = 100 + late / 12;
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, settle * 1000 - 50 * (late % 12) - 1, 0, 0, 0, 0, 0 };
        out_config c;
        output *o;
        out_params p = pcm(44100, 16);
        memset(&c, 0, sizeof c);
        c.settle_ms = settle;
        mock_reset(&m);
        o = out_new(&c);
        if (!o) abort();
        EQ(out_set_volume(o, 0, 0, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        EQ(out_start(o, &p), 0);
        CHECK(job_lasted() >= 0);
        out_free(o);
    }
    /* during the silence behind the last sound */
    for (late = 350000; late < 700000; late += 7000) {
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, late, 0, 0, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(44100, 16);
        int64_t at = 0;
        EQ(out_set_volume(o, 30, 0, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        EQ(out_start(o, &p), 0);
        EQ(play(o, &at, 4410, 16), 0);
        EQ(out_finish(o), 0);
        CHECK(job_lasted() != -2 && job_lasted() < 80000);
        out_free(o);
    }
    for (late = 0; late < 3; late++) {
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, very_late[late], 0, 0, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(44100, 16);
        int64_t at = 0;
        EQ(out_set_volume(o, 30, 0, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        EQ(out_start(o, &p), 0);
        EQ(play(o, &at, 44100 * 5, 16), 0);
        CHECK(job_lasted() >= 0 && job_lasted() < 1100000);
        out_free(o);
    }
    for (late = 1000; late <= 900000; late += 21000) {
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, late, 0, 0, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(44100, 16);
        const mock_ev *e;
        int64_t at = 0;
        int n, i, job = -1, wrote = 0;
        EQ(out_set_volume(o, 30, 0, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        mock_allow(out_volume_att(30, 0), out_volume_att(30, 0));
        EQ(out_start(o, &p), 0);
        EQ(play(o, &at, 88200, 16), 0);
        if (late < 350000) EQ(mock_get_ear().broke, 0);
        /* later than the whole start: the repeats every 50 ms limit how long it can last */
        n = mock_events(&e);
        for (i = 0; i < n; i++) {
            if (e[i].type == EV_JOB_UNMUTE && job < 0) job = i;
            else if (job >= 0 && e[i].type == EV_ATT_R && !wrote) {
                wrote = 1;
                CHECK(e[i].us - e[job].us < 80000);
            }
        }
        CHECK(job >= 0 && wrote);
        out_free(o);
    }
}

/* ---- 5. underrun, rule 7 ---- */
static void test_underrun(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    output *o = make(&m);
    out_params p = pcm(44100, 24);
    int64_t at = 0;
    int i, a = out_volume_att(70, 1);
    now_in = "underrun";
    mock_allow(a, a);
    EQ(out_set_volume(o, 70, 1, 0), 0);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    for (i = 1; i <= 3; i++) {
        EQ(out_start(o, &p), 0);
        EQ(play(o, &at, 44100, 24), 0);
        mock_sleep(2000000);
        EQ(mock_running(), 0);
        EQ(play(o, &at, 100, 24), CORE_ERR_IO);
        EQ(out_get_state(o), OUT_CLOSED);
        EQ(out_underruns(o), i);
        EQ(play(o, &at, 100, 24), CORE_ERR_STATE);
        EQ(out_delay(o), 0);
        CHECK(mock_quiet());
    }
    EQ(mock_get_ear().broke, 0);
    EQ(mock_get_ear().stale, 0);
    check_order();
    check_ramps();
    out_free(o);
}

/* ---- 6. position ---- */
static void test_position(void)
{
    static const uint32_t rates[] = { 44100, 96000, 192000, 384000 };
    int k;
    now_in = "position";
    for (k = 0; k < 4; k++) {
        mock_cfg m = { MOCK_ES9218, MOCK_JOB_CACHED, 0, 0, 0, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(rates[k], 24);
        int64_t at = 0, last = -1, lead = -1, worst = 0, back = 0;
        int unheard = -1, i;
        EQ(out_set_volume(o, 20, 0, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        EQ(out_start(o, &p), 0);
        for (i = 0; i < 400; i++) {
            int64_t pos, truth;
            EQ(play(o, &at, 1024, 24), 0);
            mock_sleep(i % 3 * 500);
            pos = at - out_delay(o);
            truth = mock_play_pos();
            if (pos < last) back++;
            last = pos;
            if (pos > 0) {
                if (lead < 0) lead = truth - pos;          /* the leading silence */
                if (llabs(truth - lead - pos) > worst) worst = llabs(truth - lead - pos);
            }
        }
        EQ(back, 0);
        CHECK(worst <= (int)(rates[k] / 1000 * 2));        /* within 2 ms of the truth */
        EQ(out_halt(o, &unheard), 0);
        CHECK(llabs(at - unheard - (last)) <= (int)(rates[k] / 1000 * 2));
        EQ(out_halt(o, &unheard), 0);                      /* twice is fine */
        EQ(unheard, 0);
        out_free(o);
    }
}

/* ---- 7. what fits ---- */
static void test_rates(void)
{
    static const struct { core_port p; uint32_t in, out; } t[] = {
        { PORT_HEADPHONE, 8000, 48000 }, { PORT_HEADPHONE, 12000, 48000 }, { PORT_HEADPHONE, 16000, 48000 },
        { PORT_HEADPHONE, 24000, 48000 }, { PORT_HEADPHONE, 11025, 44100 }, { PORT_HEADPHONE, 22050, 44100 },
        { PORT_HEADPHONE, 64000, 96000 }, { PORT_HEADPHONE, 32000, 32000 }, { PORT_HEADPHONE, 384000, 384000 },
        { PORT_HEADPHONE, 705600, 352800 }, { PORT_HEADPHONE, 768000, 384000 }, { PORT_HEADPHONE, 37800, 48000 },
        { PORT_SPDIF, 352800, 176400 }, { PORT_SPDIF, 384000, 192000 }, { PORT_SPDIF, 192000, 192000 },
        { PORT_BLUETOOTH, 96000, 48000 }, { PORT_BLUETOOTH, 88200, 44100 }, { PORT_BLUETOOTH, 32000, 48000 },
    };
    mock_cfg m = { MOCK_ES9218, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
    output *o;
    size_t i;
    uint32_t r;
    int p;
    now_in = "rates";
    for (i = 0; i < sizeof t / sizeof *t; i++) EQ(out_pick_rate(t[i].p, t[i].in), t[i].out);
    for (p = 0; p < PORT_COUNT; p++)
        for (r = 0; r < 800000; r += 25) {
            uint32_t g = out_pick_rate((core_port)p, r);
            if (out_pick_rate((core_port)p, g) != g || g < 32000 || g > 384000) { CHECK(!"stable"); break; }
        }
    EQ(out_dsd_ok(PORT_HEADPHONE, OUT_DOP, 2822400), 1);
    EQ(out_dsd_ok(PORT_HEADPHONE, OUT_DOP, 5644800), 1);
    EQ(out_dsd_ok(PORT_HEADPHONE, OUT_DOP, 11289600), 0);
    EQ(out_dsd_ok(PORT_HEADPHONE, OUT_DSD_NATIVE, 2822400), 0);
    EQ(out_dsd_ok(PORT_SPDIF, OUT_DOP, 2822400), 1);
    EQ(out_dsd_ok(PORT_SPDIF, OUT_DOP, 5644800), 0);
    EQ(out_dsd_ok(PORT_BLUETOOTH, OUT_DOP, 2822400), 0);

    /* unsupported rates never reach the kernel */
    o = make(&m);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    for (r = 8000; r < 400000; r += 1000) {
        out_params q = pcm(r, 24);
        int ok = out_start(o, &q);
        EQ(ok, out_pick_rate(PORT_HEADPHONE, r) == r ? 0 : CORE_ERR_UNSUPP);
        EQ(out_halt(o, NULL), 0);
    }
    EQ(mock_misclocked(), 0);
    /* a USB DAC says what it can do */
    EQ(out_route(o, PORT_USB_DAC, NULL), 0);
    EQ(out_pick_rate(PORT_USB_DAC, 192000), 96000);
    EQ(out_pick_rate(PORT_USB_DAC, 176400), 88200);
    EQ(out_pick_rate(PORT_USB_DAC, 32000), 48000);
    EQ(out_dsd_ok(PORT_USB_DAC, OUT_DOP, 2822400), 0);
    out_free(o);
    m.usb = 0;
    o = make(&m);
    EQ(out_route(o, PORT_USB_DAC, NULL), CORE_ERR_NOENT);
    EQ(out_get_state(o), OUT_FAULT);
    EQ(out_get_port(o), PORT_OFF);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_get_state(o), OUT_CLOSED);
    out_free(o);
}

/* ---- 8. digital outputs ---- */
static void test_digital(void)
{
    static const core_port ports[] = { PORT_SPDIF, PORT_USB_DAC };
    int k;
    now_in = "digital";
    for (k = 0; k < 2; k++) {
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(44100, 24), dop = pcm(176400, 24);
        int64_t at = 0, n, i, jump = 0;
        const int32_t *h;
        int prev = 0;
        static int32_t b[4410 * 2];
        for (i = 0; i < 4410; i++) b[i * 2] = b[i * 2 + 1] = 0x7fffff00;
        EQ(out_set_volume(o, 60, 1, 0), 0);                /* 40 steps: -20 dB, a tenth */
        EQ(out_route(o, ports[k], NULL), 0);
        EQ(out_start(o, &p), 0);
        EQ(p.bits, 24);
        for (i = 0; i < 10; i++) EQ(out_write(o, b, 4410), 4410);
        CHECK(abs(mock_get_ear().peak - 3277) <= 2);
        EQ(out_set_volume(o, 100, 1, 0), 0);               /* up 20 dB: 50 ms or more */
        for (i = 0; i < 10; i++) EQ(out_write(o, b, 4410), 4410);
        EQ(out_finish(o), 0);
        n = mock_heard(&h);
        for (i = 0; i < n && h[i * 2] >> 8 < 838000; i++) { }    /* past the fade-in */
        for (i += 441; i < n; i++) {                       /* 10 ms apart: at most 4 dB louder */
            int v = h[i * 2] >> 8, w = h[(i - 441) * 2] >> 8;
            if (w > 100000 && (double)v / w > 1.60) jump++;
            if (v < 0) jump++;
            prev = v;
        }
        EQ(jump, 0);
        EQ(prev, 0);
        EQ(mock_get_ear().peak, 0x7fff);
        /* exact at full volume */
        EQ(out_start(o, &p), 0);
        n = mock_heard(&h);
        EQ(play(o, &at, 22050, 24), 0);
        EQ(out_finish(o), 0);
        {
            int64_t end = mock_heard(&h);
            int32_t s[2];
            int wrong = 0, found = 0;
            song(s, 21000, 1, 24);
            for (i = n; i < end; i++) if (h[i * 2] == s[0]) { found = 1; break; }
            CHECK(found);
            for (n = 0; found && n < 1000; n++) { song(s, 21000 + n, 1, 24); wrong += h[(i + n) * 2] != s[0] || h[(i + n) * 2 + 1] != s[1]; }
            EQ(wrong, 0);
        }
        /* volume 0 is really nothing */
        EQ(out_set_volume(o, 0, 1, 0), 0);
        EQ(out_start(o, &p), 0);
        n = mock_heard(&h);
        for (i = 0; i < 3; i++) EQ(out_write(o, b, 4410), 4410);
        EQ(out_finish(o), 0);
        { int64_t end = mock_heard(&h); int any = 0; for (i = n; i < end; i++) any |= h[i * 2] | h[i * 2 + 1]; EQ(any, 0); }
        /* DoP has no volume: full or not at all */
        if (k == 0) {
            dop.mode = OUT_DOP;
            EQ(out_set_volume(o, 50, 1, 0), 0);
            EQ(out_start(o, &dop), CORE_ERR_UNSAFE);
            EQ(out_get_state(o), OUT_CLOSED);
            EQ(out_set_volume(o, 100, 1, 0), 0);
            EQ(out_start(o, &dop), 0);
            EQ(out_set_volume(o, 99, 1, 0), CORE_ERR_UNSAFE);
            {
                int64_t before = mock_get_ear().frames;
                static int32_t d[2048];
                for (i = 0; i < 1024; i++) d[i * 2] = d[i * 2 + 1] = (int32_t)((i & 1 ? 0xfa000000u : 0x05000000u) | 0x12345600u >> 8 << 8);
                for (i = 0; i < 40; i++) EQ(out_write(o, d, 1024), 1024);
                EQ(out_finish(o), 0);
                EQ(mock_get_ear().frames, before);         /* only the idle pattern went out */
            }
        }
        EQ(mock_get_ear().broke, 0);
        out_free(o);
        EQ(mock_fds(), 0);
    }
}

/* ---- 9. DoP on the headphone jack, and native DSD in the sink ---- */
static void test_dsd(void)
{
    mock_cfg m = { MOCK_ES9218, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    output *o = make(&m);
    out_params p = pcm(176400, 24);
    const int32_t *h;
    int64_t n, i, first = -1, total = 0;
    int a = out_volume_att(40, 1), k, wrong = 0, bytes, j;
    static int32_t d[2048];
    const uint8_t *ring;
    void *st;
    now_in = "dsd";
    p.mode = OUT_DOP;
    mock_allow(a, a);
    EQ(out_set_volume(o, 40, 1, 0), 0);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_start(o, &p), 0);
    EQ(p.mode, OUT_DOP);
    for (i = 0; i < 1024; i++) { uint32_t v = (i & 1 ? 0xfa000000u : 0x05000000u) | 0x5a3c00u; d[i * 2] = d[i * 2 + 1] = (int32_t)v; }
    for (k = 0; k < 200; k++) { EQ(out_write(o, d, 1024), 1024); total += 1024; }
    EQ(out_finish(o), 0);
    n = mock_heard(&h);
    for (i = 0; i < n; i++) {
        uint32_t v = (uint32_t)h[i * 2];
        if ((v & 0x00ffff00u) == 0x5a3c00u && first < 0) first = i;
        if (v >> 24 != (i & 1 ? 0xfau : 0x05u)) wrong++;       /* the marker never misses a beat */
        if (first >= 0 && i < first + total && (v & 0x00ffff00u) != 0x5a3c00u) wrong++;
        if ((first < 0 || i >= first + total) && (v & 0x00ffff00u) != 0x696900u) wrong++;
    }
    CHECK(first > 0);
    EQ(wrong, 0);
    EQ(mock_get_ear().broke, 0);
    EQ(mock_get_ear().min_att, a);
    {   /* at 255 when the first sound comes, and it reached the target */
        const mock_ev *e;
        int ne = mock_events(&e), at255 = 0, seen = 0, last = -1;
        for (j = 0; j < ne; j++) {
            if (e[j].type == EV_ATT_L) { if (!seen) at255 = e[j].v == 255; else if (e[j].v < 255) last = e[j].v; }
            if (e[j].type == EV_SOUND) seen = 1;
        }
        CHECK(seen && at255);
        EQ(last, a);
    }
    check_ramps();
    check_order();
    p = pcm(88200, 24);
    p.mode = OUT_DSD_NATIVE;
    EQ(out_start(o, &p), CORE_ERR_UNSUPP);
    out_free(o);

    /* the sink itself can do it, for check D1 */
    mock_reset(&m);
    EQ(out_sink_alsa.open(&st, "0,1"), 0);
    EQ(out_sink_alsa.configure(st, &p), 0);
    memset(d, 0x69, sizeof d);
    for (k = 0; k < 12; k++) EQ(out_sink_alsa.write(st, d, 1024), 1024);
    k = out_sink_alsa.delay(st);
    CHECK(k > 0 && k <= 12288);
    EQ(mock_misclocked(), 0);
    ring = mock_ring(&bytes);
    for (j = 0, wrong = 0; j < bytes; j++) wrong += ring[j] != 0x69;
    EQ(wrong, 0);
    EQ(out_sink_alsa.drop(st), 0);
    out_sink_alsa.close(st);
    EQ(mock_fds(), 0);
}

/* The caller pauses after any frame and goes on with the one after the last that was heard: the two
 * markers must still take turns. */
static void test_dop_markers(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    output *o = make(&m);
    static int32_t d[3000 * 2];
    int64_t at = 0, before = 0, n, i;
    int k, twice = 0, gone = 0;
    const int32_t *h;
    now_in = "dop markers";
    EQ(out_set_volume(o, 100, 1, 0), 0);
    EQ(out_route(o, PORT_SPDIF, NULL), 0);
    for (k = 0; k < 12; k++) {
        out_params p = pcm(176400, 24);
        int unheard = 0, c, j;
        p.mode = OUT_DOP;
        EQ(out_start(o, &p), 0);
        for (j = 0; j < 150; j++) {
            c = 2001 + k * 13 + j % 7;
            for (i = 0; i < c; i++) d[i * 2] = d[i * 2 + 1] = (int32_t)(((at + i) & 1 ? 0xfa000000u : 0x05000000u) | 0x123400u);
            EQ(out_write(o, d, c), c);
            at += c;
            if (j % 5 == 4) at++;                          /* a gap in the source: as at a track of odd length */
        }
        EQ(out_halt(o, &unheard), 0);
        at -= unheard;
        n = mock_heard(&h);
        for (i = before + 1; i < n; i++) twice += (h[i * 2] ^ h[i * 2 - 2]) >= 0;
        for (i = before; i < n; i++) gone += (h[i * 2] & 0xffff00) == 0x123400;
        before = n;
    }
    EQ(twice, 0);
    CHECK(gone > 100000);
    out_free(o);
}

/* ---- the volume and a sink that blocks ---- */
static atomic_int S_in, S_stop;
static int sl_open(void **st, const char *t) { (void)t; *st = &S_in; return 0; }
static int sl_conf(void *st, out_params *p) { (void)st; (void)p; return 0; }
static int sl_write(void *st, const void *f, int n)
{
    struct timespec t = { 0, atomic_load(&S_stop) ? 0 : 400000000 };
    (void)st; (void)f;
    if (atomic_load(&S_in) >= 0) { atomic_fetch_add(&S_in, 1); nanosleep(&t, NULL); }
    return n;
}
static int sl_delay(void *st) { (void)st; return 0; }
static int sl_drop(void *st) { (void)st; return 0; }
static void sl_close(void *st) { (void)st; }
static const out_sink_ops slow_sink = { "slow", sl_open, sl_conf, sl_write, sl_delay, sl_drop, sl_drop, sl_close };

static void *slow_audio(void *arg)
{
    static int32_t b[64 * 2];
    while (!atomic_load(&S_stop)) if (out_write(arg, b, 64) < 0) break;
    return NULL;
}

/* The audio thread holds its lock all the time while it plays. No volume change may wait for that. */
static void test_volume_waits(void)
{
    static const core_port ports[] = { PORT_SPDIF, PORT_USB_DAC, PORT_BLUETOOTH, PORT_HEADPHONE };
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 1, 0, 0, 0, 0 };
    int k, i;
    now_in = "volume waits";
    for (k = 0; k < 4; k++) {
        out_config c;
        out_params p = pcm(44100, 24);
        pthread_t th;
        output *o;
        int64_t worst = 0;
        mock_reset(&m);
        memset(&c, 0, sizeof c);
        c.mixer = &out_mixer_null;
        c.test_sink = &slow_sink;
        o = out_new(&c);
        if (!o) abort();
        EQ(out_set_volume(o, 60, 1, 0), 0);
        EQ(out_route(o, ports[k], "00:11:22:33:44:55"), 0);
        atomic_store(&S_in, -1);                          /* quick while it starts */
        atomic_store(&S_stop, 0);
        EQ(out_start(o, &p), 0);
        atomic_store(&S_in, 0);
        pthread_create(&th, NULL, slow_audio, o);
        while (atomic_load(&S_in) < 1) mock_sleep(1000);
        for (i = 0; i < 5; i++) {
            int64_t t = out_kern_cur->now_us();
            EQ(out_set_volume(o, 50 - i * 10, 1, 0), 0);
            t = out_kern_cur->now_us() - t;
            if (t > worst) worst = t;
            mock_sleep(70000);
        }
        CHECK(worst < 100000);                            /* one write takes 400 ms */
        atomic_store(&S_stop, 1);
        pthread_join(th, NULL);
        out_free(o);
    }
}

/* What is queued on a digital port keeps the volume it was made with: it must be short. */
static void test_digital_queue(void)
{
    static const core_port ports[] = { PORT_SPDIF, PORT_USB_DAC };
    int k, i;
    now_in = "digital queue";
    for (k = 0; k < 2; k++) for (i = 0; i < OUT_NRATES; i++) {
        mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
        output *o = make(&m);
        out_params p = pcm(out_rates[i], 24);
        static int32_t b[1024 * 2];
        int64_t at, n;
        int j;
        const int32_t *h;
        for (j = 0; j < 2048; j++) b[j] = 0x40000000;
        p.period_frames = out_default_period(p.rate);     /* as the engine asks */
        p.periods = 4;
        EQ(out_set_volume(o, 100, 1, 0), 0);
        EQ(out_route(o, ports[k], NULL), 0);
        if (out_pick_rate(ports[k], p.rate) == p.rate) {
            EQ(out_start(o, &p), 0);
            CHECK((int64_t)p.period_frames * p.periods * 1000 / p.rate <= (p.rate == 32000 ? 256 : 190));
            for (at = 0; at < p.rate; at += 1024) EQ(out_write(o, b, 1024), 1024);
            at = mock_play_pos();
            EQ(out_set_volume(o, 10, 1, 0), 0);
            for (n = 0; n < p.rate; n += 1024) EQ(out_write(o, b, 1024), 1024);
            EQ(out_finish(o), 0);
            n = mock_heard(&h);
            while (n > 0 && h[n * 2 - 2] < 0x20000000) n--;
            CHECK((n - at) * 1000 / p.rate <= (p.rate == 32000 ? 260 : 195));
        }
        out_free(o);
    }
}

/* A USB DAC whose buffer holds two periods only: it has to start all the same. */
static void test_two_periods(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
    out_params p = pcm(96000, 24);
    static int32_t b[1024 * 2];
    void *st;
    int i, n = 0;
    now_in = "two periods";
    mock_reset(&m);
    p.period_frames = 8192;
    p.periods = 4;
    EQ(out_sink_alsa.open(&st, "2,0"), 0);
    EQ(out_sink_alsa.configure(st, &p), 0);
    EQ(p.periods, 2);
    for (i = 0; i < 400 && n < 96000; i++) { int r = out_sink_alsa.write(st, b, 1024); CHECK(r >= 0); n += r; }
    CHECK(n >= 96000);
    out_sink_alsa.close(st);
}

/* ---- 10. the wrong DAC, and refusals ---- */
static void test_refusals(void)
{
    static const core_port ports[] = { PORT_HEADPHONE, PORT_LINEOUT, PORT_BALANCED, PORT_SPDIF };
    mock_cfg m = { MOCK_CS43131, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
    output *o = make(&m);
    out_params p = pcm(44100, 16);
    out_config c;
    const mock_ev *e;
    int i, n, x = 7;
    void *st;
    now_in = "refusals";
    EQ(out_set_volume(o, 50, 0, 0), 0);
    for (i = 0; i < 4; i++) {
        EQ(out_route(o, ports[i], NULL), CORE_ERR_UNSAFE);
        EQ(out_start(o, &p), CORE_ERR_STATE);
    }
    n = mock_events(&e);
    EQ(n, 0);                                   /* not one register was touched */
    EQ(out_route(o, PORT_USB_DAC, NULL), 0);    /* does not need our DAC */
    EQ(out_start(o, &p), 0);
    EQ(out_start(o, &p), 0);
    out_free(o);

    m.dac = MOCK_ES9218;
    o = make(&m);
    EQ(out_start(o, &p), CORE_ERR_STATE);
    EQ(out_write(o, &x, 1), CORE_ERR_STATE);
    EQ(out_write(o, NULL, 1), CORE_ERR_ARG);
    EQ(out_finish(o), CORE_ERR_STATE);
    EQ(out_halt(o, &x), 0);
    EQ(x, 0);
    EQ(out_route(o, (core_port)99, NULL), CORE_ERR_ARG);
    EQ(out_route(o, PORT_BLUETOOTH, NULL), CORE_ERR_ARG);
    EQ(out_route(o, PORT_BLUETOOTH, "00:11:22:33:44:5G"), CORE_ERR_ARG);
    EQ(out_route(o, PORT_BLUETOOTH, "00:11:22:33:44:55\n}"), CORE_ERR_ARG);
    EQ(out_set_filter(o, 8), CORE_ERR_ARG);
    EQ(out_set_filter(o, -1), CORE_ERR_ARG);
    for (i = 0; i < 8; i++) { EQ(out_set_filter(o, (int)i), 0); EQ(mock_filter(), (int)i); }   /* all eight reach the driver */
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(mock_filter(), 7);                                                                     /* and last through a switch */
    p.bits = 32;
    EQ(out_start(o, &p), CORE_ERR_ARG);
    p = pcm(0, 16);
    EQ(out_start(o, &p), CORE_ERR_UNSUPP);
    EQ(out_start(NULL, &p), CORE_ERR_ARG);
    /* same parameters: nothing happens. Others: a new safe start */
    p = pcm(44100, 16);
    EQ(out_start(o, &p), 0);
    i = mock_calls();
    EQ(out_start(o, &p), 0);
    EQ(mock_calls(), i);
    p = pcm(48000, 16);
    EQ(out_start(o, &p), 0);
    CHECK(mock_calls() > i);
    check_order();
    out_free(o);

    EQ(out_sink_alsa.open(&st, NULL), CORE_ERR_ARG);
    EQ(out_sink_alsa.open(&st, "0"), CORE_ERR_ARG);
    EQ(out_sink_alsa.open(&st, "0,0,0"), CORE_ERR_ARG);
    EQ(out_sink_alsa.open(&st, "../x,0"), CORE_ERR_ARG);
    EQ(out_sink_alsa.open(&st, "123,0"), CORE_ERR_ARG);
    memset(&c, 0, sizeof c);
    c.settle_ms = OUT_SETTLE_NONE;
    CHECK(out_new(&c) == NULL);
    c.test_sink = &out_sink_alsa;
    CHECK(out_new(&c) == NULL);
    c.test_sink = &out_sink_null;
    c.mixer = &out_mixer_null;
    o = out_new(&c);
    CHECK(o != NULL);
    out_free(o);
}

/* ---- 11. WAV ---- */
static uint32_t rd(const uint8_t *b, int n) { uint32_t v = 0; while (n-- > 0) v = v << 8 | b[n]; return v; }

static uint8_t *slurp(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    *n = 0;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    rewind(f);
    b = malloc((size_t)*n + 1);
    if (!b || fread(b, 1, (size_t)*n, f) != (size_t)*n) abort();
    fclose(f);
    return b;
}

static void test_wav(void)
{
    char path[300], path2[310];
    out_config c;
    output *o;
    out_params p = pcm(44100, 16), q = pcm(96000, 24);
    int64_t at = 0;
    uint8_t *b;
    long n;
    int i, wrong = 0;
    now_in = "wav";
    mock_restore();
    snprintf(path, sizeof path, "%s/out_test.wav", dir);
    snprintf(path2, sizeof path2, "%s.2", path);
    memset(&c, 0, sizeof c);
    c.mixer = &out_mixer_null;
    c.test_sink = &out_sink_wav;
    c.test_target = path;
    c.settle_ms = OUT_SETTLE_NONE;
    o = out_new(&c);
    EQ(out_set_volume(o, 20, 0, 0), 0);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 10000, 16), 0);
    EQ(out_finish(o), 0);
    EQ(out_start(o, &p), 0);                      /* the same format goes on in the same file */
    EQ(play(o, &at, 777, 16), 0);
    EQ(out_finish(o), 0);
    at = 0;
    EQ(out_start(o, &q), 0);
    EQ(play(o, &at, 500, 24), 0);
    out_free(o);
    b = slurp(path, &n);
    CHECK(b != NULL);
    EQ(n, 44 + 10777 * 4);
    if (b && n == 44 + 10777 * 4) {
        CHECK(memcmp(b, "RIFF", 4) == 0 && memcmp(b + 8, "WAVEfmt ", 8) == 0 && memcmp(b + 36, "data", 4) == 0);
        EQ(rd(b + 4, 4), n - 8);
        EQ(rd(b + 24, 4), 44100);
        EQ(rd(b + 34, 2), 16);
        EQ(rd(b + 40, 4), 10777 * 4);
        for (i = 0; i < 10777; i++) {             /* exact from the very first sample */
            int32_t s[2];
            song(s, i, 1, 16);
            wrong += rd(b + 44 + i * 4, 2) != (uint32_t)s[0] >> 16 || rd(b + 46 + i * 4, 2) != (uint32_t)s[1] >> 16;
        }
        EQ(wrong, 0);
    }
    free(b);
    b = slurp(path2, &n);
    EQ(n, 44 + 500 * 6);
    if (b) EQ(rd(b + 34, 2), 24);
    free(b);
    unlink(path);
    unlink(path2);
    /* the normal start on a file: silence, then a fade */
    c.settle_ms = 20;
    o = out_new(&c);
    EQ(out_set_volume(o, 20, 0, 0), 0);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    at = 0;
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 4410, 16), 0);
    EQ(out_finish(o), 0);
    out_free(o);
    b = slurp(path, &n);
    CHECK(n > 44 + (8192 + 4410) * 4);
    for (i = 44, wrong = 0; b && i < 44 + 8192 * 4; i++) wrong += b[i] != 0;
    EQ(wrong, 0);
    free(b);
    unlink(path);
    c.test_target = "/no/such/place/x.wav";
    o = out_new(&c);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_start(o, &p), CORE_ERR_NOSPC);
    EQ(out_get_state(o), OUT_FAULT);
    out_free(o);
    EQ(out_round(INT32_MAX, 16), 32767);
    EQ(out_round(INT32_MIN, 16), -32768);
    EQ(out_round(INT32_MAX, 8), 0x7fffff);
}

/* ---- 12. Bluetooth through a stand-in for aplay ---- */
static void test_bt(void)
{
    char prog[300], conf[300], data[300], text[1200];
    FILE *f;
    output *o;
    out_params p = pcm(44100, 16);
    int64_t at = 0;
    uint8_t *b;
    long n;
    int k, r;
    now_in = "bluetooth";
    mock_restore();
    snprintf(prog, sizeof prog, "%s/fake_aplay.sh", dir);
    snprintf(conf, sizeof conf, "%s/bt.conf", dir);
    snprintf(data, sizeof data, "%s/bt.raw", dir);
    f = fopen(prog, "w");
    if (!f) abort();
    fprintf(f, "#!/bin/sh\necho \"$@\" > %s.args\necho \"$ALSA_CONFIG_PATH\" >> %s.args\nexec cat > %s\n", data, data, data);
    fclose(f);
    chmod(prog, 0755);
    out_bt_set_program(prog, conf);
    {
        mock_cfg m = { MOCK_ES9218, MOCK_JOB_LOUDEST, 0, 1, 0, 0, 0, 0 };
        o = make(&m);
    }
    EQ(out_set_volume(o, 100, 1, 0), 0);
    EQ(out_route(o, PORT_BLUETOOTH, "00:11:22:AA:bb:cc"), 0);
    EQ(out_start(o, &p), 0);
    EQ(p.bits, 16);
    EQ(play(o, &at, 22050, 16), 0);
    EQ(out_finish(o), 0);
    EQ(out_get_state(o), OUT_CLOSED);
    b = slurp(data, &n);
    CHECK(n > 22050 * 4);
    if (b) {
        int32_t s[2];
        long i;
        int found = 0;
        song(s, 22049, 1, 16);
        for (i = 0; i + 3 < n; i += 4) if (rd(b + i, 2) == (uint32_t)s[0] >> 16 && rd(b + i + 2, 2) == (uint32_t)s[1] >> 16) found = 1;
        CHECK(found);
    }
    free(b);
    snprintf(text, sizeof text, "%s.args", data);
    b = slurp(text, &n);
    if (b) { b[n] = 0; snprintf(text, sizeof text, "-q -D bt -t raw -f S16_LE -c 2 -r 44100\nALSA_CONFIG_PATH=%s\n", conf);
             memmove(strstr(text, "ALSA_CONFIG_PATH="), strstr(text, "ALSA_CONFIG_PATH=") + 17, strlen(strstr(text, "ALSA_CONFIG_PATH=") + 17) + 1);
             CHECK(strcmp((char *)b, text) == 0); }
    free(b);
    b = slurp(conf, &n);
    if (b) { b[n] = 0; CHECK(strstr((char *)b, " bdaddr 00:11:22:AA:bb:cc\n") != NULL); }
    free(b);
    /* halt in the middle, then go on */
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 8000, 16), 0);
    EQ(out_halt(o, &k), 0);
    CHECK(k > 0 && k <= 8000);
    /* the child dies: an error, not a dead player */
    f = fopen(prog, "w");
    if (!f) abort();
    fprintf(f, "#!/bin/sh\nexit 1\n");
    fclose(f);
    r = out_start(o, &p);
    for (k = 0; k < 20 && r >= 0; k++) r = play(o, &at, 4096, 16);
    EQ(r, CORE_ERR_NOENT);
    EQ(out_get_state(o), OUT_FAULT);
    EQ(out_route(o, PORT_BLUETOOTH, "00:11:22:AA:bb:cc"), 0);
    unlink(prog);
    EQ(out_start(o, &p), CORE_ERR_NOENT);
    EQ(out_get_state(o), OUT_FAULT);
    out_free(o);
    EQ(mock_fds(), 0);
    unlink(conf);
    unlink(data);
    snprintf(text, sizeof text, "%s.args", data);
    unlink(text);
    out_bt_set_program(NULL, NULL);
    CHECK(waitpid(-1, &k, WNOHANG) <= 0);          /* no child left behind */
}

/* ---- 13. the crash path ---- */
static int crash_pipe;
static int crash_ioctl(int fd, uint32_t req, void *arg)
{
    int32_t rec[3] = { fd, (int32_t)req, 0 };
    if (req == K_CTL_ELEM_WRITE) rec[2] = ((k_ctl_value *)arg)->value[0];
    return write(crash_pipe, rec, sizeof rec) == (ssize_t)sizeof rec ? 0 : -EIO;
}

static void test_emergency(void)
{
    static const int sigs[] = { SIGTERM, SIGSEGV, SIGABRT, SIGINT, SIGBUS, SIGXCPU, SIGSYS, SIGQUIT, SIGTRAP };
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    output *o = make(&m);
    out_params p = pcm(44100, 24);
    int64_t at = 0;
    const mock_ev *e;
    int n, i;
    now_in = "emergency";
    EQ(out_set_volume(o, 50, 0, 0), 0);
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 9000, 24), 0);
    out_emergency_quiet();
    EQ(mock_running(), 0);
    n = mock_events(&e);
    CHECK(n > 3 && e[n - 1].type == EV_STOP && e[n - 2].type == EV_ATT_R && e[n - 2].v == 255 &&
          e[n - 3].type == EV_ATT_L && e[n - 3].v == 255);
    CHECK(play(o, &at, 100, 24) < 0);
    out_free(o);
    out_emergency_quiet();                         /* nothing open: harmless */

    for (i = 0; i < (int)(sizeof sigs / sizeof *sigs); i++) {
        int fd[2], st;
        int32_t rec[3], got[8][3], k = 0;
        pid_t pid;
        if (pipe(fd) != 0) abort();
        fflush(stdout);
        pid = fork();
        if (pid == 0) {
            static out_kern spy;
            struct sigaction dfl;
            close(fd[0]);
            memset(&dfl, 0, sizeof dfl);
            dfl.sa_handler = SIG_DFL;              /* not the sanitizer's own handler */
            { struct rlimit none = { 0, 0 }; setrlimit(RLIMIT_CORE, &none); }
            sigaction(sigs[i], &dfl, NULL);
            o = make(&m);
            out_install_guard();
            out_set_volume(o, 50, 0, 0);
            out_route(o, PORT_HEADPHONE, NULL);
            out_start(o, &p);
            crash_pipe = fd[1];
            spy = *out_kern_cur;
            spy.ioctl = crash_ioctl;
            out_kern_cur = &spy;
            raise(sigs[i]);
            _exit(99);
        }
        close(fd[1]);
        while (k < 8 && read(fd[0], rec, sizeof rec) == (ssize_t)sizeof rec) memcpy(got[k++], rec, sizeof rec);
        close(fd[0]);
        waitpid(pid, &st, 0);
        CHECK(WIFSIGNALED(st) && WTERMSIG(st) == sigs[i]);
        EQ(k, 3);
        if (k == 3) CHECK(got[0][2] == 255 && got[1][2] == 255 && (uint32_t)got[2][1] == K_PCM_DROP);
    }
}

/* ---- the silent sink that runs at real speed; on the real clock ---- */
static void test_paced(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 1, 0, 0, 0, 0 };
    out_config c;
    output *o;
    out_params p = pcm(48000, 24);
    int64_t at = 0, t;
    now_in = "paced";
    mock_reset(&m);
    memset(&c, 0, sizeof c);
    c.mixer = &out_mixer_null;
    c.test_sink = &out_sink_paced;
    o = out_new(&c);
    if (!o) abort();
    EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
    EQ(out_set_volume(o, 50, 1, 0), 0);
    EQ(out_start(o, &p), 0);
    t = out_kern_cur->now_us();
    EQ(play(o, &at, 48000, 24), 0);
    t = out_kern_cur->now_us() - t;
    CHECK(t > 600000);                                 /* 1 s of sound, less the 16384 frames it holds */
    CHECK(out_delay(o) > 0 && out_delay(o) <= 16384);
    mock_sleep(600000);                                /* longer than it holds */
    EQ(play(o, &at, 100, 24), CORE_ERR_IO);
    EQ(out_get_state(o), OUT_CLOSED);
    EQ(out_underruns(o), 1);
    EQ(out_start(o, &p), 0);
    EQ(play(o, &at, 4800, 24), 0);
    EQ(out_finish(o), 0);
    EQ(mock_calls(), 0);                               /* never touches the sound hardware */
    out_free(o);
}

/* ---- a volume that cannot be written is a fault, not an underrun ---- */
static void test_dead_volume(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 0, 0, 0, 0, 0, 0 };
    int k;
    now_in = "dead volume";
    for (k = 0; k < 4; k++) {
        output *o = make(&m);
        out_params p = pcm(48000, 24);
        int64_t at = 0;
        int r, a = out_volume_att(50, 1);
        mock_allow(a, a);
        EQ(out_set_volume(o, 50, 1, 0), 0);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);
        if (k == 0) mock_fail_ctl(80000);                 /* while settling */
        r = out_start(o, &p);
        if (k > 0) {
            EQ(r, 0);
            EQ(play(o, &at, 4800, 24), 0);
            mock_fail_ctl(0);
            r = k == 1 ? play(o, &at, 48000, 24) : k == 2 ? out_set_volume(o, 40, 1, 0) : out_finish(o);
        }
        CHECK(r < 0);
        if (k < 2) CHECK(r != CORE_ERR_IO);
        EQ(out_get_state(o), OUT_FAULT);
        EQ(out_underruns(o), 0);
        EQ(mock_running(), 0);
        EQ(mock_get_ear().broke, 0);
        p = pcm(48000, 24);
        EQ(out_start(o, &p), CORE_ERR_STATE);
        mock_fail_ctl(-1);
        EQ(out_route(o, PORT_HEADPHONE, NULL), 0);        /* the way out */
        EQ(out_start(o, &p), 0);
        EQ(play(o, &at, 4800, 24), 0);
        EQ(mock_get_ear().broke, 0);
        out_free(o);
    }
}

/* ---- 14. threads and the real clock ---- */
static output *T_o;
static atomic_int T_stop, T_writes, T_cancels, T_odd;

static void *t_audio(void *arg)
{
    int64_t at = 0;
    (void)arg;
    while (!atomic_load(&T_stop)) {
        out_params p = pcm(48000, 24);
        int r = out_start(T_o, &p);
        while (r >= 0 && !atomic_load(&T_stop)) {
            r = play(T_o, &at, 1024, 24);
            if (r >= 0) { atomic_fetch_add(&T_writes, 1); if (out_delay(T_o) < 0) atomic_fetch_add(&T_odd, 1); }
        }
        if (r == CORE_ERR_CANCEL) atomic_fetch_add(&T_cancels, 1);
        else if (r < 0 && r != CORE_ERR_STATE && r != CORE_ERR_IO) { atomic_fetch_add(&T_odd, 1); printf("audio thread got %d\n", r); }
        if (r == CORE_ERR_STATE) { struct timespec t = { 0, 1000000 }; nanosleep(&t, NULL); }
    }
    return NULL;
}

static void *t_volume(void *arg)
{
    unsigned x = 1;
    (void)arg;
    while (!atomic_load(&T_stop)) {
        struct timespec t = { 0, 3000000 };
        x = x * 1103515245u + 12345u;
        out_set_volume(T_o, (int)(x >> 16) % 61, 1, 0);
        nanosleep(&t, NULL);
    }
    return NULL;
}

static void test_threads(void)
{
    mock_cfg m = { MOCK_ES9219, MOCK_JOB_LOUDEST, 2000, 1, 0, 0, 0, 0 };
    pthread_t a, v;
    int i, a60 = out_volume_att(60, 1);
    int64_t worst = 0;
    unsigned x = 7;
    now_in = "threads";
    T_o = make(&m);
    atomic_store(&T_stop, 0);
    mock_allow(a60, a60);
    EQ(out_route(T_o, PORT_HEADPHONE, NULL), 0);
    pthread_create(&a, NULL, t_audio, NULL);
    pthread_create(&v, NULL, t_volume, NULL);
    for (i = 0; i < 24; i++) {
        struct timespec t;
        int64_t t0, d;
        int un, r;
        x = x * 1103515245u + 12345u;
        t.tv_sec = i % 6 == 5;                     /* now and then long enough to play on a slow machine */
        t.tv_nsec = (long)((x >> 16) % 500) * 1000000;
        nanosleep(&t, NULL);
        t0 = out_kern_cur->now_us();
        if (i % 4 == 3) r = out_route(T_o, i % 8 == 3 ? PORT_BALANCED : PORT_HEADPHONE, NULL);
        else r = out_halt(T_o, &un);
        d = out_kern_cur->now_us() - t0;
        EQ(r, 0);
        if (i % 4 != 3 && d > worst) worst = d;
    }
    atomic_store(&T_stop, 1);
    pthread_join(a, NULL);
    pthread_join(v, NULL);
    EQ(atomic_load(&T_odd), 0);
    CHECK(atomic_load(&T_writes) > 0);
    CHECK(atomic_load(&T_cancels) > 0);
    EQ(mock_get_ear().broke, 0);
    check_ramps();
    check_order();
    out_free(T_o);
    EQ(mock_fds(), 0);
    printf("threads: %d writes, %d cancelled, slowest halt %.1f ms (host)\n", atomic_load(&T_writes),
           atomic_load(&T_cancels), (double)worst / 1000);
    CHECK(worst < 1900000);                        /* a deadlock guard, not a speed test */
}

/* ---- 15. random play, in virtual time ---- */
static int rnd(unsigned *x, int n)
{
    *x = *x * 1103515245u + 12345u;
    return (int)(*x >> 16) % n;
}

static void test_random(int rounds)
{
    unsigned x = 12345;
    int k;
#define RND(n) rnd(&x, n)
    now_in = "random";
    for (k = 0; k < rounds; k++) {
        mock_cfg m = { MOCK_ES9218, MOCK_JOB_LOUDEST, 0, 0, 1, 0, 0, 0 };
        output *o;
        int i, allow = 255, before = bad;
        int64_t at = 0;
        m.dac = (mock_dac)RND(2);
        m.job = (mock_job)RND(2);
        m.job_delay_us = 1 + RND(140000);
        m.fail_at = RND(3) ? 0 : 1 + RND(1500);
        m.fail_sticky = RND(4) == 0;
        m.fail_err = RND(2) ? EPIPE : EIO;
        o = make(&m);
        mock_allow(255, 255);
        for (i = 0; i < 30; i++) {
            out_params p = pcm(out_rates[RND(OUT_NRATES)], RND(2) ? 16 : 24);
            int v, un;
            switch (RND(9)) {
            case 0: (void)out_route(o, (core_port)RND(6), NULL);
                    if (out_get_port(o) == PORT_LINEOUT) { allow = 12; mock_allow(12, 12); }
                    else { allow = allow == 12 ? 0 : allow; mock_allow(allow, allow); }
                    break;
            case 1: case 2: (void)out_start(o, &p); break;
            case 3: v = RND(101); if (out_volume_att(v, 1) < allow) allow = out_volume_att(v, 1);
                    mock_allow(allow, allow);
                    (void)out_set_volume(o, v, 1, RND(21) - 10); break;
            case 4: (void)out_halt(o, &un); CHECK(un >= 0); break;
            case 5: (void)out_finish(o); break;
            case 6: mock_sleep(RND(600000)); break;
            default: (void)play(o, &at, 1 + RND(30000), 24); break;
            }
            CHECK(out_delay(o) >= 0);
            if (out_get_state(o) != OUT_RUNNING) CHECK(mock_running() == 0);
        }
        EQ(mock_get_ear().broke, 0);
        EQ(mock_get_ear().stale, 0);
        EQ(mock_misclocked(), 0);
        if (m.fail_at == 0 || m.fail_at > 6) check_order();   /* calls 1 to 6 open the mixer; without it only USB plays */
        check_ramps();
        out_free(o);
        EQ(mock_running(), 0);
        EQ(mock_fds(), 0);
        if (bad > before) printf("  round %d: dac %d job %d delay %d fail %d/%d\n", k, m.dac, m.job, m.job_delay_us, m.fail_at, m.fail_sticky);
        if (bad > 20) break;
    }
}

int main(int argc, char **argv)
{
    const char *only = argc > 2 ? argv[2] : "";      /* one test by name, as printed */
    if (argc > 1) snprintf(dir, sizeof dir, "%s", argv[1]);
    setvbuf(stdout, NULL, _IOLBF, 0);
#define RUN(name, t) do { int c0 = checks, b0 = bad; if (*only && strcmp(only, name) != 0) break; t; \
    printf("%-20s %7d checks, %d failed\n", name, checks - c0, bad - b0); } while (0)
    RUN("start", test_start_matrix());
    RUN("faults", test_fault_injection());
    RUN("volume", test_volume());
    RUN("latejob", test_late_job());
    RUN("deadvolume", test_dead_volume());
    RUN("underrun", test_underrun());
    RUN("position", test_position());
    RUN("rates", test_rates());
    RUN("digital", test_digital());
    RUN("dsd", test_dsd());
    RUN("dopmarkers", test_dop_markers());
    RUN("digitalqueue", test_digital_queue());
    RUN("volumewaits", test_volume_waits());
    RUN("twoperiods", test_two_periods());
    RUN("refusals", test_refusals());
    RUN("wav", test_wav());
    RUN("paced", test_paced());
    RUN("bluetooth", test_bt());
    RUN("emergency", test_emergency());
    RUN("random", test_random(400));
    RUN("threads", test_threads());
    printf("%s: %d checks, %d failed\n", bad ? "FAILED" : "PASSED", checks, bad);
    return bad ? 1 : 0;
}

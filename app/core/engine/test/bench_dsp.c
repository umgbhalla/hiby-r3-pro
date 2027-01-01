/* bench_dsp.c - what each step of the sound path costs. Prints ns per stereo frame, and the share of
 * one core at 44.1 kHz. Times belong to the machine it runs on: a Mac says nothing about the R3 Pro,
 * only the ratio between float and fixed point gives a hint. Run it on the device for check L3. */
#include "eng_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 2048
static int32_t in[2 * N], out[2 * 8 * N];
static float fx[2 * N];

static void say(const char *name, uint64_t us, double frames)
{
    double ns = (double)us * 1000 / frames;
    printf("%-34s %9.1f ns/frame  %6.2f %% at 44.1 kHz\n", name, ns, ns * 44100 / 1e7);
}

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 2000, i, k;
    static eng_dsp_state st;
    eng_dsp d;
    eng_dsp_plan p;
    uint64_t t;
    float c[5] = { 1.02f, -1.9f, 0.89f, -1.9f, 0.91f }, z[4] = { 0 };
    int32_t q[5], qz[8] = { 0 };
    static const uint32_t rs[3][2] = { { 22050, 44100 }, { 44100, 48000 }, { 96000, 48000 } };
    eng_self_flush_denormals();
    for (i = 0; i < 2 * N; i++) { in[i] = (int32_t)(5e8 * sin(i * 0.05)); fx[i] = (float)in[i]; }
    for (i = 0; i < 5; i++) q[i] = (int32_t)lrintf(c[i] * 268435456.0f);
    t = eng_now_us();
    for (k = 0; k < rounds * 4; k++) eng_biquad_float(fx, N, c, z);
    say("one EQ band, float", eng_now_us() - t, 4.0 * rounds * N);
    t = eng_now_us();
    for (k = 0; k < rounds * 4; k++) eng_biquad_q28(in, N, q, qz);
    say("one EQ band, fixed Q28", eng_now_us() - t, 4.0 * rounds * N);
    {
        float s[6] = { 0.998f, 0.002f, 4e-6f, 1, 0.7f, 0 };
        for (i = 0; i < 2 * N; i++) fx[i] = (float)(5e8 * sin(i * 0.05));
        memset(z, 0, sizeof z);
        t = eng_now_us();
        for (k = 0; k < rounds * 4; k++) eng_svf_float(fx, N, s, z);
        say("one low EQ band, float svf", eng_now_us() - t, 4.0 * rounds * N);
    }
    for (i = 0; i < 2 * N; i++) in[i] = (int32_t)(5e8 * sin(i * 0.05));
    for (k = 0; k < 3; k++) {
        memset(&d, 0, sizeof d);
        d.width = 100; d.eq_on = k > 0; d.tone_on = k > 1;
        for (i = 0; i < 10; i++) { d.eq[i] = 30; d.tone[i] = 50; }
        eng_dsp_make_plan(&p, &d);
        eng_dsp_reset(&st, &p, 44100, 0.5f);
        t = eng_now_us();
        for (i = 0; i < rounds; i++) eng_dsp_run(&st, in, out, N, 0.5f);
        say(k == 0 ? "ReplayGain only" : k == 1 ? "ReplayGain + EQ 10 bands" : "ReplayGain + EQ + 13 tone bands", eng_now_us() - t, (double)rounds * N);
    }
    for (k = 0; k < 3; k++) {
        char name[40];
        eng_rs *r = eng_rs_new(rs[k][0], rs[k][1]);
        double made = 0;
        if (!r) return 1;
        t = eng_now_us();
        for (i = 0; i < rounds / 4 + 1; i++) made += eng_rs_run(r, in, N, out, 8 * N);
        snprintf(name, sizeof name, "resample %u to %u, per out", (unsigned)rs[k][0], (unsigned)rs[k][1]);
        say(name, eng_now_us() - t, made);
        eng_rs_free(r);
    }
    {
        eng_st *s = eng_st_new(44100, 150);
        double made = 0;
        if (!s) return 1;
        t = eng_now_us();
        for (i = 0; i < rounds / 4 + 1; i++) made += eng_st_run(s, in, ENG_ST_IN, out, 8 * N);
        say("speed 150 %, per out", eng_now_us() - t, made);
        eng_st_free(s);
    }
    return 0;
}

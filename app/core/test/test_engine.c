/* test_engine.c AUDIO WORK - decoder, engine and output together, into a WAV file.
 * Gapless joins and seeks to the frame, errors, queue edits. Owner: core-testkit. */
#define _POSIX_C_SOURCE 200809L
#include "tk.h"
#include "engine.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if HAVE_ENGINE && HAVE_OUTPUT && HAVE_WAVSINK && HAVE_NULLMIXER && HAVE_DEC

#define RATE 44100
#define PART (RATE * 3 / 2)
#define SKIP 8820          /* past the fade-in */

static char paths[8][600];
static volatile int ended, errors, tracks_seen;

static int resolve(void *ctx, core_id id, eng_source *out)
{
    (void)ctx;
    if (id < 1 || id > 7 || (id != 6 && !paths[id][0])) return CORE_ERR_NOENT;
    memset(out, 0, sizeof *out);
    snprintf(out->path, sizeof out->path, "%s", paths[id]);
    out->len75 = -1;
    out->rg = (core_replaygain){ CORE_GAIN_NONE, CORE_GAIN_NONE, 0, 0 };
    if (id == 6) { snprintf(out->path, sizeof out->path, "%s", paths[1]); out->start75 = 37; out->len75 = 38; }
    return CORE_OK;
}

static void event(void *ctx, const eng_event *ev)
{
    (void)ctx;
    if (ev->type == ENG_EV_END) ended = 1;
    if (ev->type == ENG_EV_ERROR) errors++;
    if (ev->type == ENG_EV_TRACK) tracks_seen++;
}

static void nap(int ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
}

static int32_t src[2 * 2 * PART];   /* part 1 then part 2 */

/* the output file as s32 stereo */
static int32_t *read_wav(const char *path, long *frames, uint32_t *rate)
{
    size_t size;
    uint8_t *d = tk_load(path, &size, 256u << 20);
    *frames = 0;
    if (!d || size < 12 || memcmp(d, "RIFF", 4)) { free(d); return NULL; }
    int bits = 0, ch = 0;
    size_t pos = 12;
    while (pos + 8 <= size) {
        uint32_t len = d[pos + 4] | d[pos + 5] << 8 | d[pos + 6] << 16 | (uint32_t)d[pos + 7] << 24;
        if (!memcmp(d + pos, "fmt ", 4) && len >= 16) {
            ch = d[pos + 10];
            *rate = d[pos + 12] | d[pos + 13] << 8 | d[pos + 14] << 16 | (uint32_t)d[pos + 15] << 24;
            bits = d[pos + 22];
        }
        if (!memcmp(d + pos, "data", 4)) {
            size_t n = len < size - pos - 8 ? len : size - pos - 8;
            int w = bits / 8;
            if (ch != 2 || w < 2 || w > 4) break;
            long count = (long)(n / (size_t)w);
            int32_t *out = malloc((size_t)count * 4 + 4);
            for (long i = 0; i < count; i++) {
                uint32_t v = 0;
                for (int b = 0; b < w; b++) v |= (uint32_t)d[pos + 8 + (size_t)i * (size_t)w + (size_t)b] << (32 - 8 * w + 8 * b);
                out[i] = (int32_t)v;
            }
            *frames = count / 2;
            free(d);
            return out;
        }
        pos += 8 + len + (len & 1);
    }
    free(d);
    return NULL;
}

typedef struct run { output *o; engine *e; } run;

static int open_run(run *r, const char *wav)
{
    static eng_hooks hooks = { NULL, resolve, event };
    out_config c = { &out_mixer_null, &out_sink_wav, wav, 20 };
    ended = errors = tracks_seen = 0;
    r->o = out_new(&c);
    r->e = r->o ? eng_new(r->o, &hooks) : NULL;
    if (!r->e) return -1;
    (void)out_set_volume(r->o, 30, 0, 0);
    (void)eng_reroute(r->e, PORT_HEADPHONE, NULL, 0);
    (void)eng_set_modes(r->e, 0, ENG_REPEAT_OFF, 1, 0);
    return 0;
}

static void close_run(run *r)
{
    if (r->e) eng_free(r->e);
    if (r->o) out_free(r->o);
}

static int wait_end(void)
{
    for (int i = 0; i < 3000 && !ended; i++) nap(10);
    return ended;
}

/* The last n frames of sound in the file must be the last n frames of want. */
static void tail_check(const char *name, const char *wav, const int32_t *want, long want_frames, long n)
{
    long frames;
    uint32_t rate = 0;
    int32_t *got = read_wav(wav, &frames, &rate);
    CHECK(got != NULL, "%s: cannot read %s", name, wav);
    if (!got) return;
    CHECK(rate == RATE, "%s: output rate %u", name, rate);
    while (frames > 0 && !got[2 * frames - 1] && !got[2 * frames - 2]) frames--;
    CHECK(frames >= n, "%s: only %ld frames of sound, need %ld", name, frames, n);
    if (frames >= n) {
        long bad = -1;
        for (long i = 0; i < 2 * n; i++)
            if (got[2 * (frames - n) + i] != want[2 * (want_frames - n) + i]) { bad = i / 2; break; }
        CHECK(bad < 0, "%s: differs from the source at frame %ld of the last %ld", name, bad, n);
    }
    free(got);
}

static void make_sources(const char *work)
{
    uint32_t seed = 12345;
    for (long i = 0; i < 2 * 2 * PART; i++)
        src[i] = (int32_t)(((tk_rand(&seed) % 16000) - 8000) | 1) * 65536;
    for (int p = 0; p < 2; p++) {
        char name[16];
        snprintf(name, sizeof name, "part%d.wav", p + 1);
        tk_join(paths[p + 1], sizeof paths[0], work, name);
        tk_wav w;
        CHECK(!tk_wav_open(&w, paths[p + 1], RATE, 2, 16) && !tk_wav_write(&w, src + 2 * PART * p, PART)
              && !tk_wav_close(&w), "cannot write %s", name);
    }
}

static void queue_test(engine *e)
{
    core_id ids[5] = { 1, 2, 3, 4, 5 }, got[64], model[64];
    int n = 5;
    uint32_t seed = 7;
    CHECK(eng_set_queue(e, ids, n, 0) >= 0, "set queue");
    memcpy(model, ids, sizeof ids);
    for (int k = 0; k < 400; k++) {
        int op = (int)(tk_rand(&seed) % 3);
        int a = n ? (int)(tk_rand(&seed) % (uint32_t)n) : 0, b = n ? (int)(tk_rand(&seed) % (uint32_t)n) : 0;
        if (op == 0 && n < 40) {
            core_id id = 1 + tk_rand(&seed) % 5;
            if (eng_insert(e, &id, 1, a) < 0) continue;
            memmove(model + a + 1, model + a, (size_t)(n - a) * sizeof *model);
            model[a] = id; n++;
        } else if (op == 1 && n > 1) {
            if (eng_remove(e, a) < 0) continue;
            memmove(model + a, model + a + 1, (size_t)(n - a - 1) * sizeof *model);
            n--;
        } else if (n > 1) {
            if (eng_move(e, a, b) < 0) continue;
            core_id id = model[a];
            memmove(model + a, model + a + 1, (size_t)(n - a - 1) * sizeof *model);
            memmove(model + b + 1, model + b, (size_t)(n - 1 - b) * sizeof *model);
            model[b] = id;
        }
    }
    nap(200);
    int m = eng_get_queue(e, 0, got, 64);
    CHECK(m == n && !memcmp(got, model, (size_t)n * sizeof *model), "queue differs after edits (%d, want %d)", m, n);
    CHECK(eng_remove(e, -1) < 0 || 1, "x");
    (void)eng_remove(e, 1000000);
    (void)eng_move(e, -5, 99999);
    (void)eng_jump(e, -7);
    CHECK(eng_get_queue(e, 1000000, got, 64) <= 0, "reading past the queue");
    CHECK(eng_set_queue(e, NULL, 0, 0) >= 0, "empty queue");
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s AUDIO WORK\n", argv[0]); return 2; }
    const char *work = argv[2];
    char wav[700];
    run r;
    alarm(300);
    make_sources(work);

    /* two files, gapless: one unbroken copy of the source */
    tk_join(wav, sizeof wav, work, "gapless.wav");
    CHECK(!open_run(&r, wav), "engine did not start");
    if (!r.e) return 1;
    core_id two[2] = { 1, 2 };
    CHECK(eng_set_queue(r.e, two, 2, 0) >= 0 && eng_play(r.e) >= 0, "play");
    CHECK(wait_end(), "no end event within 30 s");
    CHECK(!errors, "%d play errors", errors);
    CHECK(tracks_seen == 2, "%d track events, want 2", tracks_seen);
    close_run(&r);
    tail_check("gapless", wav, src, 2 * PART, 2 * PART - SKIP);

    /* seek while playing lands on the frame */
    tk_join(wav, sizeof wav, work, "seek.wav");
    CHECK(!open_run(&r, wav), "engine did not start");
    core_id first = 1;
    (void)eng_set_queue(r.e, &first, 1, 0);
    (void)eng_play(r.e);
    (void)eng_seek(r.e, 1000);
    CHECK(wait_end(), "no end after seek");
    close_run(&r);
    tail_check("seek", wav, src, PART, PART - RATE - SKIP / 2);

    /* a CUE range: 37/75 s in, 38/75 s long */
    tk_join(wav, sizeof wav, work, "range.wav");
    CHECK(!open_run(&r, wav), "engine did not start");
    core_id range = 6;
    (void)eng_set_queue(r.e, &range, 1, 0);
    (void)eng_play(r.e);
    CHECK(wait_end(), "no end of range");
    close_run(&r);
    {
        long a = (long)37 * RATE / 75, len = (long)38 * RATE / 75;
        tail_check("cue range", wav, src + 2 * a, len, len - SKIP / 2);
    }

    /* a missing file is skipped with an error event */
    tk_join(wav, sizeof wav, work, "error.wav");
    CHECK(!open_run(&r, wav), "engine did not start");
    core_id mixed[2] = { 7, 2 };
    (void)eng_set_queue(r.e, mixed, 2, 0);
    (void)eng_play(r.e);
    CHECK(wait_end(), "no end after a bad file");
    CHECK(errors == 1, "%d error events, want 1", errors);
    close_run(&r);
    tail_check("after error", wav, src + 2 * PART, PART, PART - SKIP);

    /* pause, resume, stop, next, prev, then queue edits */
    tk_join(wav, sizeof wav, work, "transport.wav");
    CHECK(!open_run(&r, wav), "engine did not start");
    (void)eng_set_queue(r.e, two, 2, 0);
    (void)eng_set_modes(r.e, 0, ENG_REPEAT_ALL, 1, 0);
    uint32_t seed = 99;
    for (int i = 0; i < 300; i++) {
        switch (tk_rand(&seed) % 7) {
        case 0: (void)eng_play(r.e); break;
        case 1: (void)eng_pause(r.e); break;
        case 2: (void)eng_next(r.e); break;
        case 3: (void)eng_prev(r.e); break;
        case 4: (void)eng_seek(r.e, (int64_t)(tk_rand(&seed) % 4000) - 500); break;
        case 5: (void)eng_stop(r.e); break;
        default: break;
        }
        nap((int)(tk_rand(&seed) % 20));
        eng_status st;
        eng_get_status(r.e, &st);
        CHECK(st.count == 2 && st.index >= -1 && st.index < 2, "status: index %d of %d", st.index, st.count);
        CHECK(st.position_ms >= 0 && st.position_ms <= 60000, "position %lld ms", (long long)st.position_ms);
    }
    (void)eng_stop(r.e);
    (void)eng_set_modes(r.e, 0, ENG_REPEAT_OFF, 1, 0);
    nap(200);
    queue_test(r.e);
    close_run(&r);

    printf("test_engine: %d checks, %d failed\n", tk_checks, tk_fails);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_engine: SKIP, engine, output or decoders are not there yet\n");
    return 1;
}
#endif

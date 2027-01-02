/* test_e2e.c AUDIO WORK - the whole core from an empty data folder to a player that was killed and came back.
 * Sound goes into WAV files, which are then compared sample by sample with what ffmpeg made. Each stage is a
 * process of its own, because that is what a crash or a pulled battery looks like:
 *
 *   play    scan, open the album, volume, play 7 tracks in 4 formats and 3 rates    -> play.wav, .2, .3, .4
 *   seek    jump to the last track, seek while paused, play to the end              -> seek.wav
 *   die1    in real time and silent: volume, next, ... then SIGKILL while playing
 *   die2    starts silent, where it was; seek, pause, ... then SIGKILL while paused
 *   back    starts paused at that exact place, plays on                             -> back.wav
 *
 * Owner: core-testkit. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include "tk.h"
#include "player_api.h"

#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#if HAVE_PLAYER && HAVE_LIBRARY && HAVE_WAVSINK

#define TRACKS 7
#define SEEK_MS 1234
#define VOLUME 42
static const char *audio, *work;
static int seen[32];
static pl_event last[32];
static core_id played[32];
static int n_played;

static void pump(void)
{
    pl_event ev;
    while (pl_poll(&ev)) {
        if (ev.type <= 0 || ev.type >= 32) { CHECK(0, "event type %d", (int)ev.type); continue; }
        seen[ev.type]++;
        last[ev.type] = ev;
        if (ev.type == PL_EV_TRACK && n_played < 32) played[n_played++] = ev.id;
        if (ev.type == PL_EV_PLAY_ERROR) CHECK(0, "play error %d on %u", (int)ev.value, (unsigned)ev.id);
    }
}

static int wait_ev(pl_event_type t, int more_than, double s)
{
    double end = tk_now() + s;
    for (;;) {
        struct pollfd p = { pl_event_fd(), POLLIN, 0 };
        pump();
        if (seen[t] > more_than) return 1;
        if (tk_now() > end) return 0;
        poll(&p, 1, 50);
    }
}

static pl_status status(void) { pl_status s; pump(); pl_get_status(&s); return s; }

static int wait_state(eng_state want, double s)
{
    double end = tk_now() + s;
    while (status().play.state != want) {
        if (tk_now() > end) return 0;
        usleep(2000);
    }
    return 1;
}

static int wait_place(int index, int64_t ms, double s)
{
    double end = tk_now() + s;
    for (;;) {
        pl_status st = status();
        if (st.play.index == index && st.play.position_ms >= ms) return 1;
        if (tk_now() > end) return 0;
        usleep(2000);
    }
}

static int start(const char *wav)
{
    static char data[700], music[700], out[700];
    tk_join(data, sizeof data, work, "data");
    tk_join(music, sizeof music, audio, "e2e");
    if (wav[0] == '/') snprintf(out, sizeof out, "%s", wav);
    else tk_join(out, sizeof out, work, wav);
    pl_config c = { data, music, out, 0 };
    int r = pl_init(&c);
    CHECK(r == CORE_OK, "pl_init: %s", core_strerror(r));
    if (r < 0) return 0;
    pl_status s = status();
    CHECK(s.play.state == ENG_STOPPED || s.play.state == ENG_PAUSED, "state %d right after the start", (int)s.play.state);
    CHECK(wait_ev(PL_EV_LIBRARY, 0, 60) || seen[PL_EV_SCAN], "no scan");
    return 1;
}

/* The album's songs in order. Its list stays open. */
static uint32_t album(lib_row rows[TRACKS])
{
    lib_query q;
    lib_row r = { 0 };
    memset(&q, 0, sizeof q);
    q.kind = LIB_ALBUMS;
    snprintf(q.search, sizeof q.search, "mixed album");
    int k = seen[PL_EV_LIST];
    uint32_t h = pl_list_open(&q);
    CHECK(h && wait_ev(PL_EV_LIST, k, 10) && last[PL_EV_LIST].value == 1, "the album is not there once");
    CHECK(pl_list_rows(h, 0, 1, &r) == 1, "album row");
    pl_list_close(h);
    memset(&q, 0, sizeof q);
    q.kind = LIB_SONGS; q.parent_kind = LIB_ALBUMS; q.parent = r.id;
    k = seen[PL_EV_LIST];
    h = pl_list_open(&q);
    CHECK(h && wait_ev(PL_EV_LIST, k, 10) && last[PL_EV_LIST].value == TRACKS, "%d songs", (int)last[PL_EV_LIST].value);
    CHECK(pl_list_rows(h, 0, TRACKS, rows) == TRACKS, "song rows");
    for (int i = 0; i < TRACKS; i++) {
        char want[16];
        snprintf(want, sizeof want, "Part %d", i + 1);
        CHECK(!strcmp(rows[i].title, want), "row %d is %s", i, rows[i].title);
    }
    return h;
}

static int done(const char *stage)
{
    struct rusage u;
    long kb = 0;
    pl_shutdown();
    if (!getrusage(RUSAGE_SELF, &u)) kb = u.ru_maxrss;
#ifdef __APPLE__
    kb /= 1024;
#endif
    printf("  %-5s %d checks, %d failed, peak resident memory %ld KiB\n", stage, tk_checks, tk_fails, kb);
    return tk_fails != 0;
}

static int play_to_the_end(void)
{
    int k = seen[PL_EV_QUEUE_END];
    (void)pl_play();
    int ok = wait_ev(PL_EV_QUEUE_END, k, 60);
    CHECK(ok, "the queue never ended");
    return ok;
}

static int st_play(void)
{
    lib_row rows[TRACKS];
    if (!start("play.wav")) return 1;
    CHECK(status().volume <= 30, "volume %u at the first start", status().volume);
    lib_scan_status s;
    pl_scan_status(&s);
    printf("  scan: %u files, %u tracks, %u failed\n", (unsigned)s.files, (unsigned)s.tracks, (unsigned)s.failed);
    CHECK(s.tracks == TRACKS + 1 || s.tracks == 0, "%u tracks", (unsigned)s.tracks);
    uint32_t h = album(rows);
    CHECK(pl_set_volume(100) == pl_setting(CFG_VOLUME_MAX) && pl_set_volume(-4) == 0, "volume limits");
    CHECK(pl_set_volume(35) == 35, "volume");
    (void)pl_set_setting(CFG_FOLDER_SKIP, 0);
    CHECK(pl_play_list(h, 0, 0) == CORE_OK, "play");
    CHECK(wait_ev(PL_EV_TRACK, 0, 10), "nothing plays");
    CHECK(pl_set_volume(VOLUME) == VOLUME, "volume while playing");
    play_to_the_end();
    CHECK(n_played == TRACKS, "%d track events", n_played);
    for (int i = 0; i < n_played && i < TRACKS; i++) CHECK(played[i] == rows[i].id, "track %d out of order", i);
    CHECK(status().volume == VOLUME, "volume %u", status().volume);
    return done("play");
}

static int st_seek(void)
{
    lib_row rows[TRACKS];
    if (!start("seek.wav")) return 1;
    (void)album(rows);
    CHECK(status().play.count == TRACKS, "the queue of the last session is not there");
    /* paused before anything of the last track is heard, then moved: the WAV sink plays 3 s in no time */
    CHECK(pl_queue_jump(TRACKS - 1) == CORE_OK && pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 10), "no pause");
    CHECK(pl_seek(SEEK_MS) == CORE_OK && wait_place(TRACKS - 1, SEEK_MS, 10), "seek");
    CHECK(status().play.position_ms == SEEK_MS, "seek went to %lld", (long long)status().play.position_ms);
    play_to_the_end();
    return done("seek");
}

static void hang(void)   /* until the parent kills us */
{
    printf("  ready %d %d\n", tk_checks, tk_fails);
    fflush(stdout);
    for (;;) pause();
}

static int st_die1(void)
{
    lib_row rows[TRACKS];
    if (!start("/dev/null")) return 1;
    uint32_t h = album(rows);
    CHECK(pl_set_volume(20) == 20, "volume");
    CHECK(pl_play_list(h, 1, 0) == CORE_OK && wait_place(1, 200, 10), "no sound");
    CHECK(pl_set_volume(VOLUME) == VOLUME, "volume");
    CHECK(pl_next() == CORE_OK && wait_place(2, 100, 10), "next");
    CHECK(pl_next() == CORE_OK && wait_place(3, 300, 10), "next");
    usleep(2300 * 1000);            /* settings are written 2 s after a change */
    CHECK(status().play.state == ENG_PLAYING, "not playing any more");
    hang();
    return 1;
}

static int st_die2(void)
{
    lib_row rows[TRACKS];
    if (!start("/dev/null")) return 1;
    pl_status s = status();
    (void)album(rows);
    printf("  after the first kill: index %d of %d, %lld ms, volume %u\n", (int)s.play.index, (int)s.play.count, (long long)s.play.position_ms, s.volume);
    CHECK(s.play.count == TRACKS && (s.play.index == 3 || s.play.index == 4), "queue %d of %d", (int)s.play.index, (int)s.play.count);
    CHECK(s.play.id == rows[s.play.index].id, "another track");
    CHECK(s.volume == pl_setting(CFG_VOLUME_BOOT_MAX), "volume %u", s.volume);   /* it was 42; never loud at the start */
    CHECK(pl_queue_jump(TRACKS - 1) == CORE_OK && wait_place(TRACKS - 1, 50, 10), "jump");
    CHECK(pl_seek(900) == CORE_OK && wait_place(TRACKS - 1, 1000, 10), "seek while playing");
    CHECK(pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 5), "pause");
    usleep(300 * 1000);             /* the worker writes the place */
    s = status();
    printf("  paused at %lld ms\n", (long long)s.play.position_ms);
    hang();
    return 1;
}

static int st_back(long long ms)
{
    if (!start("back.wav")) return 1;
    pl_status s = status();
    printf("  after the second kill: index %d, %lld ms\n", (int)s.play.index, (long long)s.play.position_ms);
    CHECK(s.play.count == TRACKS && s.play.index == TRACKS - 1, "index %d", (int)s.play.index);
    CHECK(s.play.position_ms == ms, "back at %lld, left at %lld", (long long)s.play.position_ms, ms);
    usleep(200 * 1000);
    CHECK(status().play.state != ENG_PLAYING && status().play.position_ms == ms, "it started by itself");
    play_to_the_end();
    return done("back");
}

/* ---- the parent ---- */

/* Runs a stage. With kill_it: waits for "ready", then SIGKILL. Returns the number after "paused at", or 0. */
static long long stage(const char *self, const char *name, const char *arg, int kill_it)
{
    int fd[2], st = 0, ready = 0;
    long long ms = 0;
    char line[400];
    fflush(stdout);
    if (pipe(fd)) { CHECK(0, "pipe"); return 0; }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fd[1], 1);
        close(fd[0]); close(fd[1]);
        execl(self, self, audio, work, name, arg, (char *)NULL);
        _exit(127);
    }
    close(fd[1]);
    if (pid < 0) { close(fd[0]); CHECK(0, "fork"); return 0; }
    FILE *f = fdopen(fd[0], "r");
    while (f && fgets(line, sizeof line, f)) {
        int n = 0, bad = 0;
        (void)sscanf(line, " paused at %lld", &ms);
        if (sscanf(line, " ready %d %d", &n, &bad) == 2) {
            ready = 1;
            printf("  %-5s %d checks, %d failed, then killed\n", name, n, bad);
            CHECK(bad == 0, "stage %s", name);
            kill(pid, SIGKILL);
        } else fputs(line, stdout);
    }
    if (f) fclose(f);
    while (waitpid(pid, &st, 0) < 0) {}
    if (kill_it) CHECK(ready && WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "stage %s did not get there", name);
    else CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "stage %s: status %x", name, (unsigned)st);
    return ms;
}

typedef struct wave { uint8_t *all; int32_t *s; long frames; uint32_t rate; } wave;   /* s: as 32 bit stereo */

static wave wav_load(const char *name)
{
    char path[700];
    size_t n;
    wave w = { 0 };
    tk_join(path, sizeof path, work, name);
    uint8_t *p = w.all = tk_load(path, &n, 64u << 20);
    if (!p || n < 44) { CHECK(0, "no %s", name); return w; }
    int width = (p[34] | p[35] << 8) / 8;
    w.rate = p[24] | (uint32_t)p[25] << 8 | (uint32_t)p[26] << 16;
    CHECK(width == 2 || width == 3, "%s: %d bytes a sample", name, width);
    if (width != 2 && width != 3) return w;
    w.frames = (long)((n - 44) / (size_t)(2 * width));
    w.s = malloc((size_t)w.frames * 8 + 8);
    for (long i = 0; w.s && i < w.frames * 2; i++) {
        const uint8_t *q = p + 44 + i * width;
        uint32_t v = 0;
        for (int k = 0; k < width; k++) v |= (uint32_t)q[k] << (8 * (4 - width + k));
        w.s[i] = (int32_t)v;
    }
    return w;
}
static void wav_free(wave *w) { free(w->all); free(w->s); }

static int32_t *ref_load(const char *name, long *frames)
{
    char a[700], b[720];
    size_t n = 0;
    snprintf(b, sizeof b, "ref/e2e-%s.s32", name);
    tk_join(a, sizeof a, audio, b);
    int32_t *r = (int32_t *)(void *)tk_load(a, &n, 64u << 20);
    CHECK(r != NULL, "no %s", a);
    *frames = (long)(n / 8);
    return r;
}

/* Finds want[0..rn) in the file: silence, want, silence. Sound starts at the same place in both or not at all.
 * Returns the frame where it begins, or -1. */
static long find(const wave *w, const int32_t *want, long rn)
{
    long mid = rn / 2;
    for (long at = 0; w->s && at + rn <= w->frames; at++) {
        if (memcmp(w->s + 2 * (at + mid), want + 2 * mid, 256 * 8)) continue;
        for (long i = 0; i < w->frames; i++)
            if ((i < at || i >= at + rn) && (w->s[2 * i] || w->s[2 * i + 1])) return -1;
        printf("  %u Hz: %ld frames of silence, %ld of music, %ld of silence\n", (unsigned)w->rate, at, rn, w->frames - at - rn);
        return at;
    }
    return -1;
}

#define FADE(rate) ((long)(rate) / 20)     /* the output comes up over 50 ms at each start */

/* out[0..n) has to be want[0..n), except for the fade at the start. Returns how many frames differ. */
static long differ(const char *what, const int32_t *out, const int32_t *want, long n, long fade_in)
{
    long bad = 0, first = -1, lastbad = -1;
    for (long i = 0; i < n; i++)
        if (out[2 * i] != want[2 * i] || out[2 * i + 1] != want[2 * i + 1]) {
            if (first < 0) first = i;
            lastbad = i;
            if (i >= fade_in) bad++;
        }
    printf("  %-34s %7ld frames, %ld wrong%s", what, n, bad, first < 0 ? "\n" : "");
    if (first >= 0) printf(", faded within %ld..%ld\n", first, lastbad);
    CHECK(bad == 0, "%s: %ld of %ld frames are wrong, %ld..%ld", what, bad, n, first, lastbad);
    return bad;
}

static void check_play(void)
{
    static const char *file[] = { "play.wav", "play.wav.2", "play.wav.3" };
    static const char *ref[] = { "e44", "e48", "e96" };
    static const char *what[] = { "44.1 kHz, flac into flac", "48 kHz, wav into alac", "96 kHz, flac" };
    static const uint32_t rate[] = { 44100, 48000, 96000 };
    long rn, mn;
    for (int i = 0; i < 3; i++) {
        wave w = wav_load(file[i]);
        int32_t *r = ref_load(ref[i], &rn);
        CHECK(w.rate == rate[i], "%s: %u Hz", file[i], w.rate);
        long at = r ? find(&w, r, rn) : -1;
        CHECK(at >= 0, "%s: %ld frames, and not the %ld it should have between silence", file[i], w.frames, rn);
        if (at >= 0) differ(what[i], w.s + 2 * at, r, rn, FADE(w.rate));
        wav_free(&w); free(r);
    }
    wave w = wav_load("play.wav.4");
    int32_t *r = ref_load("e44b", &rn), *m = ref_load("mp3", &mn);
    int32_t *both = r && m ? malloc((size_t)(rn + mn) * 8) : NULL;
    long at = -1;
    if (both) {
        memcpy(both, m, (size_t)mn * 8);
        memcpy(both + 2 * mn, r, (size_t)rn * 8);
        at = find(&w, both, rn + mn);        /* the middle of the two is in the flac, so that is exact */
    }
    CHECK(w.rate == 44100 && at >= 0, "mp3 + flac: %ld frames, not the %ld it should have between silence", w.frames, rn + mn);
    if (at >= 0) {
        const int32_t *s = w.s + 2 * at;
        double sum = 0;
        for (long i = 4096; i < mn - 1024; i++) { double d = (s[2 * i] - (double)m[2 * i]) / 2147483648.0; sum += d * d; }
        CHECK(sum / (double)mn < 1e-4, "the mp3 is %g off", sum / (double)mn);
        differ("44.1 kHz, flac right after the mp3", s + 2 * mn, r, rn, 0);
    }
    wav_free(&w); free(r); free(m); free(both);
}

static void check_tail(const char *file, const char *what, long long ms)
{
    long rn, at = (long)(ms * 44100 / 1000);
    wave w = wav_load(file);
    int32_t *r = ref_load("e44b", &rn);
    long in = r ? find(&w, r + 2 * at, rn - at) : -1;
    CHECK(in >= 0, "%s: %ld frames, and not the %ld it should have between silence", file, w.frames, rn - at);
    if (in >= 0) differ(what, w.s + 2 * in, r + 2 * at, rn - at, FADE(w.rate));
    wav_free(&w); free(r);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s AUDIO WORK\n", argv[0]); return 2; }
    audio = argv[1]; work = argv[2];
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm(180);
    if (argc > 3) {
        const char *s = argv[3];
        return !strcmp(s, "play") ? st_play() : !strcmp(s, "seek") ? st_seek() : !strcmp(s, "die1") ? st_die1() :
               !strcmp(s, "die2") ? st_die2() : !strcmp(s, "back") && argc > 4 ? st_back(atoll(argv[4])) : 2;
    }
    char ms[24];
    (void)stage(argv[0], "play", "", 0);
    check_play();
    (void)stage(argv[0], "seek", "", 0);
    check_tail("seek.wav", "after the seek", SEEK_MS);
    (void)stage(argv[0], "die1", "", 1);
    long long at = stage(argv[0], "die2", "", 1);
    CHECK(at >= 1000, "no place: %lld", at);
    snprintf(ms, sizeof ms, "%lld", at);
    (void)stage(argv[0], "back", ms, 0);
    check_tail("back.wav", "after kill and resume", at);
    printf("test_e2e: %d checks, %d failed\n", tk_checks, tk_fails);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_e2e: SKIP, the player is not there yet\n");
    return 1;
}
#endif

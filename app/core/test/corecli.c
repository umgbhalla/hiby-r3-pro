/* corecli.c - the core from a shell. Owner: core-testkit.
 *   corecli info FILE                     format and length
 *   corecli tags FILE                     what the tag reader finds
 *   corecli decode FILE OUT.wav|null      decoder only, with timing
 *   corecli play OUT.wav|null FILE...     engine and output; CORECLI_EQ=1 turns EQ and sliders on
 *   corecli api OUT.wav FILE...           through player_api
 *   corecli scan DATADIR ROOT...          build the index
 *   corecli list DATADIR [KIND] [SEARCH]  KIND: songs albums artists albumartists genres
 *                                         composers formats folders playlists favorites recent added
 * On the device, null and WAV output never touch the DAC. There is no analog output here. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include "tk.h"
#if HAVE_ENGINE
#include "engine.h"
#endif
#if HAVE_LIBRARY
#include "library.h"
#endif
#if HAVE_PLAYER
#include "player_api.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

static int usage(void)
{
    fprintf(stderr, "usage: corecli info|tags FILE | decode FILE OUT.wav|null | play OUT.wav|null FILE... |\n"
                    "       api OUT.wav FILE... | scan DATADIR ROOT... | list DATADIR [KIND] [SEARCH]\n");
    return 2;
}

static int fail(const char *what, int err)
{
    fprintf(stderr, "corecli: %s: %s\n", what, core_strerror(err));
    return 1;
}

static void peak_rss(void)
{
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u)) return;
#ifdef __APPLE__
    long kb = u.ru_maxrss / 1024;
#else
    long kb = u.ru_maxrss;
#endif
    fprintf(stderr, "corecli: peak resident memory %ld KiB\n", kb);
}

#if HAVE_DEC
static int decode(const char *path, const char *out)
{
    dec_io io;
    decoder d;
    char ext[8];
    if (tk_file_io(&io, path)) return fail(path, CORE_ERR_NOENT);
    int r = dec_open(&d, &io, tk_ext(path, ext));
    if (r < 0) { tk_file_io_close(&io); return fail(path, r); }
    const core_format *f = &d.info.fmt;
    printf("decoder %s, %u Hz, %u channels, %u bits, %lld frames, %u bit/s\n", d.ops->name, f->rate, f->channels,
           f->bits, (long long)d.info.frames, d.info.bitrate);
    int rc = 0;
    if (out && f->channels >= 1 && f->channels <= 8) {
        static int32_t buf[4096 * 8];
        tk_wav w = { 0 };
        int to_wav = strcmp(out, "null") && f->sample == SAMPLE_S32;
        if (strcmp(out, "null") && !to_wav) fprintf(stderr, "corecli: DSD has no PCM here, use play\n");
        if (to_wav && tk_wav_open(&w, out, f->rate, f->channels, f->bits <= 16 ? 16 : 32)) rc = fail(out, CORE_ERR_IO);
        double t0 = tk_now();
        clock_t c0 = clock();
        long long total = 0;
        while (!rc && (r = dec_read(&d, buf, 4096)) > 0) {
            total += r;
            if (to_wav && tk_wav_write(&w, buf, r)) rc = fail(out, CORE_ERR_IO);
        }
        double wall = tk_now() - t0, cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
        if (r < 0) rc = fail(path, r);
        if (to_wav && tk_wav_close(&w)) rc = fail(out, CORE_ERR_IO);
        double audio = (double)total / core_frames_per_sec(f);
        printf("decoded %lld frames, %.2f s of sound in %.3f s (cpu %.3f s, %.0f x real time)\n",
               total, audio, wall, cpu, cpu > 0 ? audio / cpu : 0.0);
    }
    dec_close(&d);
    tk_file_io_close(&io);
    return rc;
}
#endif

#if HAVE_ENGINE && HAVE_OUTPUT && HAVE_WAVSINK && HAVE_NULLSINK && HAVE_NULLMIXER
static char **play_files;
static int play_count;
static volatile int play_done;

static int resolve(void *ctx, core_id id, eng_source *o)
{
    (void)ctx;
    if (id < 1 || id > (core_id)play_count) return CORE_ERR_NOENT;
    memset(o, 0, sizeof *o);
    if ((size_t)snprintf(o->path, sizeof o->path, "%s", play_files[id - 1]) >= sizeof o->path) return CORE_ERR_ARG;
    o->len75 = -1;
    o->rg = (core_replaygain){ CORE_GAIN_NONE, CORE_GAIN_NONE, 0, 0 };
    return 0;
}

static void on_event(void *ctx, const eng_event *ev)
{
    (void)ctx;
    if (ev->type == ENG_EV_TRACK) printf("playing %u\n", ev->id);
    if (ev->type == ENG_EV_ERROR) printf("error %u: %s\n", ev->id, core_strerror(ev->value));
    if (ev->type == ENG_EV_END) play_done = 1;
}

static int play(const char *out, char **files, int n)
{
    static const eng_hooks hooks = { NULL, resolve, on_event };
    int null = !strcmp(out, "null");
    out_config c = { &out_mixer_null, null ? &out_sink_null : &out_sink_wav, null ? NULL : out, 20 };
    output *o = out_new(&c);
    engine *e = o ? eng_new(o, &hooks) : NULL;
    if (!e) return fail("engine", CORE_ERR_NOMEM);
    play_files = files;
    play_count = n;
    core_id *ids = malloc(sizeof *ids * (size_t)n);
    if (!ids) return fail("queue", CORE_ERR_NOMEM);
    for (int i = 0; i < n; i++) ids[i] = (core_id)i + 1;
    (void)out_set_volume(o, 15, 0, 0);
    (void)eng_reroute(e, PORT_HEADPHONE, NULL, 0);
    if (getenv("CORECLI_EQ")) {   /* every band and slider on, for CPU measurements (check L3) */
        eng_dsp d = { 0 };
        d.eq_on = d.tone_on = 1;
        d.speed = d.width = 100;
        for (int i = 0; i < CFG_EQ_BANDS; i++) d.eq[i] = (int16_t)(i & 1 ? -30 : 30);
        for (int i = 0; i < CFG_TONE_BANDS; i++) d.tone[i] = (int16_t)(i & 1 ? -20 : 20);
        (void)eng_set_dsp(e, &d);
    }
    double t0 = tk_now();
    clock_t c0 = clock();
    int r = eng_set_queue(e, ids, n, 0);
    if (r >= 0) r = eng_play(e);
    eng_status st = { 0 };
    int64_t last = -1;
    int idle = 0;
    while (r >= 0 && !play_done && idle < 1000) {   /* 10 s without progress ends it */
        struct timespec t = { 0, 10000000 };
        nanosleep(&t, NULL);
        eng_get_status(e, &st);
        idle = st.position_ms == last ? idle + 1 : 0;
        last = st.position_ms;
    }
    eng_get_status(e, &st);
    printf("%s, underruns %u, out rate %u, %.3f s, cpu %.3f s%s\n", play_done ? "finished" : "stopped without end",
           st.underruns, st.out_rate, tk_now() - t0, (double)(clock() - c0) / CLOCKS_PER_SEC,
           st.dsp_bypassed ? ", EQ bypassed at this rate" : "");
    eng_free(e);
    out_free(o);
    free(ids);
    return r < 0 ? fail("play", r) : !play_done;
}
#endif

#if HAVE_PLAYER && HAVE_LIBRARY
static int api(const char *wav, char **files, int n)
{
    char dir[] = "/tmp/corecli-XXXXXX";
    if (!mkdtemp(dir)) return fail("temporary folder", CORE_ERR_IO);
    pl_config c = { dir, files[0], wav, 0 };
    (void)n;
    int r = pl_init(&c);
    if (r < 0) return fail("pl_init", r);
    (void)pl_scan(0);
    lib_query q = { 0 };
    uint32_t list = 0;
    int ready = 0, ended = 0, started = 0;
    for (int i = 0; i < 3000 && !ended; i++) {
        pl_event ev;
        while (pl_poll(&ev)) {
            printf("event %d id %u value %d %s\n", (int)ev.type, ev.id, ev.value, ev.text);
            if (ev.type == PL_EV_SCAN) {
                lib_scan_status s;
                pl_scan_status(&s);
                if (!s.running && !list) list = pl_list_open(&q);
            }
            if (ev.type == PL_EV_LIST && ev.id == list) ready = ev.value;
            if (ev.type == PL_EV_QUEUE_END) ended = 1;
        }
        if (ready > 0 && !started) { started = 1; (void)pl_play_list(list, 0, 0); }
        struct timespec t = { 0, 10000000 };
        nanosleep(&t, NULL);
    }
    pl_status st;
    pl_get_status(&st);
    printf("%d songs listed, volume %u, port %d, %s\n", ready, st.volume, (int)st.port, ended ? "played to the end" : "no end");
    if (list) pl_list_close(list);
    pl_shutdown();
    printf("data folder left in %s\n", dir);
    return !ended;
}
#endif

#if HAVE_LIBRARY
static void on_scan(void *ctx, const lib_scan_status *s)
{
    (void)ctx;
    if (!s->running) printf("files %u, tracks %u, failed %u\n", s->files, s->tracks, s->failed);
}

static int tags(const char *path)
{
    core_tags t;
    int r = lib_read_tags(path, &t);
    if (r < 0) return fail(path, r);
    printf("title        %s\nartist       %s\nalbum        %s\nalbum artist %s\ngenre        %s\ncomposer     %s\n",
           t.title, t.artist, t.album, t.album_artist, t.genre, t.composer);
    printf("year %u, track %u, disc %u\n", t.year, t.track_no, t.disc_no);
    if (t.rg.track_cdb != CORE_GAIN_NONE) printf("track gain %.2f dB\n", t.rg.track_cdb / 100.0);
    if (t.art_size) printf("picture %u bytes at %u\n", t.art_size, t.art_offset);
    return 0;
}

static int scan(const char *dir, char **roots, int n)
{
    lib_hooks h = { NULL, on_scan };
    library *l = lib_open(dir, &h);
    if (!l) return fail(dir, CORE_ERR_IO);
    double t0 = tk_now();
    int r = lib_scan(l, (const char *const *)roots, n, 0);
    printf("scan took %.3f s\n", tk_now() - t0);
    lib_close(l);
    return r < 0 ? fail("scan", r) : 0;
}

static int list(const char *dir, const char *kind, const char *search)
{
    static const char *const names[] = { "songs", "albums", "artists", "albumartists", "genres", "composers",
        "formats", "folders", "playlists", "favorites", "recent", "added", "radio" };
    lib_query q;
    memset(&q, 0, sizeof q);
    int k = 0;
    while (k < (int)LIB_KIND_COUNT && k < 13 && strcmp(names[k], kind)) k++;
    if (k >= (int)LIB_KIND_COUNT || k >= 13) return usage();
    q.kind = (lib_kind)k;
    snprintf(q.search, sizeof q.search, "%s", search);
    library *l = lib_open(dir, NULL);
    if (!l) return fail(dir, CORE_ERR_IO);
    lib_list *s = lib_query_run(l, &q);
    if (!s) { lib_close(l); return fail("list", CORE_ERR_NOMEM); }
    int n = lib_list_count(s);
    for (int i = 0; i < n; i++) {
        lib_row row;
        if (lib_list_rows(l, s, i, 1, &row) != 1) break;
        printf("%5d  %6u  %-40s %-30s %u\n", i, row.id, row.title, row.subtitle,
               row.count ? row.count : row.duration_ms / 1000);
    }
    printf("%d rows\n", n);
    lib_list_free(s);
    lib_close(l);
    return 0;
}
#endif

int main(int argc, char **argv)
{
    int rc = -1;
    if (argc < 3) return usage();
    const char *cmd = argv[1];
    (void)cmd;
#if HAVE_DEC
    if (!strcmp(cmd, "info")) rc = decode(argv[2], NULL);
    if (!strcmp(cmd, "decode") && argc >= 4) rc = decode(argv[2], argv[3]);
#endif
#if HAVE_ENGINE && HAVE_OUTPUT && HAVE_WAVSINK && HAVE_NULLSINK && HAVE_NULLMIXER
    if (!strcmp(cmd, "play") && argc >= 4) rc = play(argv[2], argv + 3, argc - 3);
#endif
#if HAVE_PLAYER && HAVE_LIBRARY
    if (!strcmp(cmd, "api") && argc >= 4) rc = api(argv[2], argv + 3, argc - 3);
#endif
#if HAVE_LIBRARY
    if (!strcmp(cmd, "tags")) rc = tags(argv[2]);
    if (!strcmp(cmd, "scan") && argc >= 4) rc = scan(argv[2], argv + 3, argc - 3);
    if (!strcmp(cmd, "list")) rc = list(argv[2], argc > 3 ? argv[3] : "songs", argc > 4 ? argv[4] : "");
#endif
    if (rc < 0) {
        fprintf(stderr, "corecli: unknown command, or that part of the core was not built\n");
        return usage();
    }
    peak_rss();
    return rc;
}

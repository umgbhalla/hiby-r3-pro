/* fuzz.c - mutation fuzzer for every parser. Owner: core-testkit.
 *   fuzz --list
 *   fuzz TARGET AUDIO WORK [iterations] [seed]
 * The input of the current round is written to WORK/crash.bin if the run dies or hangs.
 * The same target, iterations and seed repeat the same run. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "tk.h"
#include "hooks.h"
#if HAVE_MP4
#include "mp4.h"
#endif
#if HAVE_DSDISO || HAVE_DSDCONV
#include "dsd.h"
#endif
#if HAVE_LIBRARY
#include "library.h"
#endif
#if HAVE_SETTINGS
#include "settings.h"
#endif

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_INPUT (256 * 1024)
#define MAX_SEEDS 128

typedef struct seed { uint8_t *data; size_t size; char name[64], ext[8]; } seed;
static seed seeds[MAX_SEEDS];
static int n_seeds;

static uint8_t cur[MAX_INPUT];
static size_t cur_size;
static char crash_path[800], current_name[160];
static uint32_t rnd = 1;
static long opened, round_no;

static uint32_t roll(uint32_t n) { return n ? tk_rand(&rnd) % n : 0; }

static void dump(void)
{
    int fd = open(crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        if (write(fd, cur, cur_size) < 0) { }
        close(fd);
    }
    char msg[1200];
    int n = snprintf(msg, sizeof msg, "fuzz: round %ld, input %s saved as %s\n", round_no, current_name, crash_path);
    if (write(2, msg, (size_t)n) < 0) { }
}

static void on_alarm(int sig)
{
    (void)sig;
    dump();
    if (write(2, "fuzz: HANG\n", 11) < 0) { }
    _exit(3);
}

static void add_seed(const char *path, const char *name)
{
    if (n_seeds >= MAX_SEEDS) return;
    seed *s = &seeds[n_seeds];
    s->data = tk_load(path, &s->size, 4u << 20);
    if (!s->data) return;
    if (s->size > MAX_INPUT) s->size = MAX_INPUT;   /* the head holds the structure */
    snprintf(s->name, sizeof s->name, "%s", name);
    tk_ext(name, s->ext);
    n_seeds++;
}

static int by_name(const void *a, const void *b) { return strcmp(((const seed *)a)->name, ((const seed *)b)->name); }

/* every file in dir whose extension is in exts (space separated, with spaces at both ends) */
static void load_seeds(const char *dir, const char *exts)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        char ext[8], key[12], path[1024];
        tk_ext(e->d_name, ext);
        snprintf(key, sizeof key, " %s ", ext);
        if (e->d_name[0] == '.' || (exts && (!ext[0] || !strstr(exts, key)))) continue;
        tk_join(path, sizeof path, dir, e->d_name);
        add_seed(path, e->d_name);
    }
    closedir(d);
    qsort(seeds, (size_t)n_seeds, sizeof *seeds, by_name);
}

static const uint32_t interesting[] = { 0, 1, 2, 7, 8, 16, 127, 128, 255, 256, 4095, 4096, 65535, 65536,
    0x7fffffffu, 0x80000000u, 0xfffffff0u, 0xffffffffu, 0x01000000u, 0x00ffffffu };

static void mutate(const seed *s)
{
    size_t n = s->size;
    if (n) memcpy(cur, s->data, n);
    int ops = 1 + (int)roll(roll(3) ? 4 : 32);
    for (int k = 0; k < ops; k++) {
        /* most damage goes to the head, where the lengths are */
        size_t at = roll(2) ? roll((uint32_t)(n < 200 ? n : 200)) : roll((uint32_t)n);
        switch (roll(10)) {
        case 0: if (n) cur[at] ^= (uint8_t)(1u << roll(8)); break;
        case 1: if (n) cur[at] = (uint8_t)tk_rand(&rnd); break;
        case 2: case 3: {
            uint32_t v = interesting[roll(sizeof interesting / 4)] + (roll(4) ? 0 : roll(9) - 4);
            int w = 1 << roll(4);   /* 1, 2, 4, 8 bytes */
            int big = (int)roll(2);
            for (int i = 0; i < w && at + (size_t)i < n; i++) {
                int shift = 8 * (big ? w - 1 - i : i);
                cur[at + (size_t)i] = shift < 32 ? (uint8_t)(v >> shift) : 0;
            }
            break;
        }
        case 4: n = at; break;
        case 5: {   /* repeat a block */
            size_t len = 1 + roll(512);
            if (at + len <= n && n + len <= MAX_INPUT) {
                memmove(cur + at + len, cur + at, n - at);
                n += len;
            }
            break;
        }
        case 6: {   /* cut a block out */
            size_t len = 1 + roll(512);
            if (at + len <= n) { memmove(cur + at, cur + at + len, n - at - len); n -= len; }
            break;
        }
        case 7: {   /* splice in part of another seed */
            const seed *o = &seeds[roll((uint32_t)n_seeds)];
            size_t from = roll((uint32_t)o->size), len = 1 + roll(2048);
            if (len > o->size - from) len = o->size - from;
            if (at + len > MAX_INPUT) len = MAX_INPUT - at;
            if (len) memcpy(cur + at, o->data + from, len);
            if (at + len > n) n = at + len;
            break;
        }
        case 8: if (n) memset(cur + at, roll(2) ? 0xff : 0, 1 + roll((uint32_t)(n - at < 64 ? n - at : 64))); break;
        default: {  /* random text-like bytes, for the line parsers */
            static const char chars[] = "\n\r\t :.,;=[]\"/\\0123456789-+abcXYZ\xc3\xa4\xff#";
            for (size_t i = at; i < at + 1 + roll(32) && i < n; i++) cur[i] = (uint8_t)chars[roll(sizeof chars - 1)];
        }
        }
    }
    cur_size = n;
}

/* ---- targets ------------------------------------------------------------ */
#if HAVE_DEC
static void drive(const dec_ops *only, const char *ext)
{
    tk_mem m;
    dec_io io = tk_mem_io(&m, cur, cur_size);
    m.chunk = roll(3) ? 0 : 1 + roll(300);
    m.rnd = rnd;
    if (!roll(16)) m.fail_after = 1 + roll(40);
    if (!roll(8)) { io.seek = NULL; io.size = -1; }
    else if (!roll(16)) io.size = (int64_t)roll(1u << 30);   /* a size that lies */

    decoder d;
    memset(&d, 0, sizeof d);
    if (only) {
        if (only->open(&io, &d.state, &d.info) < 0) return;
        d.ops = only;
    } else if (dec_open(&d, &io, ext) < 0) {
        return;
    }
    opened++;
    int ch = d.info.fmt.channels;
    CHECK(ch >= 1 && ch <= 8 && d.info.fmt.rate > 0, "%s: ch %d rate %u", d.ops->name, ch, d.info.fmt.rate);
    if (ch >= 1 && ch <= 8) {
        size_t fs = (size_t)ch * (d.info.fmt.sample == SAMPLE_DSD8 ? 1 : 4);
        long total = 0;
        int empty = 0;
        for (int i = 0; i < 200 && total < 400000 && !empty; i++) {
            int want = 1 + (int)roll(roll(8) ? 4096 : 3);
            void *buf = malloc((size_t)want * fs);
            int n = dec_read(&d, buf, want);
            CHECK(n <= want, "%s: read gave %d of %d", d.ops->name, n, want);
            if (n <= 0) empty = 1; else total += n;
            free(buf);
            if (!roll(6)) {
                int64_t to = roll(4) ? (int64_t)roll(200000) : roll(2) ? INT64_MAX : (int64_t)d.info.frames - (int)roll(3);
                if (to < 0) to = 0;
                if (dec_seek(&d, to) >= 0) empty = 0;
            }
        }
    }
    dec_close(&d);
}

static void t_dec(const seed *s)
{
    mutate(s);
    /* mostly through dec_open; sometimes straight into one decoder, past its probe */
    const dec_ops *only = NULL;
    if (!roll(3)) {
        const dec_ops *const *tables[3] = { dec_lossless, dec_lossy, dec_dsd };
        const dec_ops *all[32];
        int n = 0;
        for (int t = 0; t < 3; t++)
            for (int i = 0; tables[t][i] && n < 32; i++) all[n++] = tables[t][i];
        if (n) only = all[roll((uint32_t)n)];
        if (only) {
            uint8_t head[4096];
            size_t h = cur_size < sizeof head ? cur_size : sizeof head;
            memcpy(head, cur, h);
            int score = only->probe(head, h, s->ext);
            CHECK(score >= 0 && score <= 100, "%s: probe %d", only->name, score);
        }
    }
    drive(only, roll(8) ? s->ext : "");
}
#endif

#if HAVE_MP4
static void t_mp4(const seed *s)
{
    mutate(s);
    tk_mem m;
    dec_io io = tk_mem_io(&m, cur, cur_size);
    m.chunk = roll(3) ? 0 : 1 + roll(100);
    mp4_file *f = NULL;
    mp4_info info;
    memset(&info, 0, sizeof info);
    if (mp4_open(&f, &io, &info) < 0) return;
    opened++;
    if (info.config_size && info.config_size <= MAX_INPUT) {
        volatile uint8_t sum = 0;
        for (size_t i = 0; i < info.config_size; i++) sum = (uint8_t)(sum + info.config[i]);
    }
    for (int i = 0; i < 100; i++) {
        size_t max = roll(4) ? 8192 : roll(8);
        uint8_t *buf = malloc(max ? max : 1);
        uint32_t at = roll(3) ? (uint32_t)i : roll(2) ? info.packets - roll(3) : tk_rand(&rnd);
        int n = mp4_read(f, at, buf, max);
        CHECK(n < 0 || (size_t)n <= max, "mp4_read gave %d of %zu", n, max);
        free(buf);
    }
    mp4_close(f);
}
#endif

#if HAVE_DSDISO
static void t_iso(const seed *s)
{
    mutate(s);
    /* a small image with the signature where an SACD keeps its table */
    static uint8_t img[600 * 2048];
    memset(img, 0, sizeof img);
    size_t at = 510 * 2048, n = cur_size < sizeof img - at ? cur_size : sizeof img - at;
    memcpy(img + at, cur, n);
    if (roll(8)) memcpy(img + at, "SACDMTOC", 8);
    if (n > 30 * 2048 && roll(2)) memcpy(img + 544 * 2048, cur + 2048, 2048);
    tk_mem m;
    dec_io io = tk_mem_io(&m, img, roll(4) ? sizeof img : roll(sizeof img));
    int max = (int)roll(8);
    dsd_iso_track *t = malloc(sizeof *t * (size_t)(max ? max : 1));
    char album[CORE_TEXT];
    int r = dsd_iso_tracks(&io, t, max, roll(2) ? album : NULL);
    if (r > 0) {
        opened++;
        for (int i = 0; i < r && i < max; i++)
            CHECK(memchr(t[i].title, 0, CORE_TEXT) && memchr(t[i].artist, 0, CORE_TEXT), "unterminated text");
    }
    free(t);
}
#endif

#if HAVE_DSDCONV
static void t_dsdconv(const seed *s)
{
    mutate(s);
    static const uint32_t in[] = { 2822400, 5644800, 11289600, 0, 1, 44100, 0xffffffffu };
    static const uint32_t out[] = { 44100, 88200, 176400, 0, 48000, 1 };
    dsd2pcm *c = dsd2pcm_new(in[roll(roll(4) ? 3 : 7)], out[roll(roll(4) ? 3 : 6)]);
    for (int i = 0; c && i < 20; i++) {
        int frames = (int)roll((uint32_t)(cur_size / 2 + 1));
        frames &= ~255;
        if (!roll(8)) frames += 1;   /* not a multiple: must be refused or ignored, not read past */
        if ((size_t)frames * 2 > cur_size) frames = (int)(cur_size / 2);
        uint8_t *a = malloc(frames ? (size_t)frames * 2 : 1);
        memcpy(a, cur, (size_t)frames * 2);
        int max = (int)roll(4096);
        int32_t *o = malloc(max ? (size_t)max * 8 : 1);
        int r = dsd2pcm_run(c, a, frames, o, max);
        CHECK(r <= max, "dsd2pcm_run wrote %d of %d", r, max);
        if (r > 0) opened++;
        free(o);
        free(a);
        if (!roll(6)) dsd2pcm_reset(c);
    }
    dsd2pcm_free(c);
    int frames = (int)roll((uint32_t)(cur_size / 2 + 1)) & ~1;
    uint8_t *a = malloc(frames ? (size_t)frames * 2 : 1);
    memcpy(a, cur, (size_t)frames * 2);
    int32_t *o = malloc(frames ? (size_t)frames * 4 : 1);
    unsigned phase = 0;
    CHECK(dsd_pack_dop(a, frames, o, &phase) == frames / 2, "dop frames");
    dsd_native_layout l = { (uint8_t)(roll(2) ? 4 : 2), (uint8_t)roll(2), (uint8_t)roll(2) };
    int whole = frames - frames % l.word_bytes;
    uint8_t *nat = malloc(whole ? (size_t)whole * 2 : 1);
    (void)dsd_pack_native(&l, a, whole, nat);
    free(nat);
    free(o);
    free(a);
}
#endif

#if HAVE_LIBRARY
static char work_dir[700];

static void put(const char *rel)
{
    char p[900];
    tk_join(p, sizeof p, work_dir, rel);
    CHECK(!tk_save(p, cur, cur_size), "cannot write %s", p);
}

static void t_tags(const seed *s)
{
    mutate(s);
    char rel[32], p[900];
    snprintf(rel, sizeof rel, "in.%s", s->ext);
    put(rel);
    tk_join(p, sizeof p, work_dir, rel);
    core_tags t;
    memset(&t, 0x5a, sizeof t);
    if (lib_read_tags(p, &t) >= 0) {
        opened++;
        CHECK(memchr(t.title, 0, CORE_TEXT) && memchr(t.artist, 0, CORE_TEXT) && memchr(t.album, 0, CORE_TEXT)
              && memchr(t.album_artist, 0, CORE_TEXT) && memchr(t.genre, 0, CORE_TEXT)
              && memchr(t.composer, 0, CORE_TEXT), "unterminated tag");
        CHECK((uint64_t)t.art_offset + t.art_size <= cur_size, "picture %u+%u outside the file of %zu",
              t.art_offset, t.art_size, cur_size);
    }
}

static void poke(library *l)
{
    lib_query q;
    memset(&q, 0, sizeof q);
    q.kind = (lib_kind)roll(LIB_KIND_COUNT);
    if (!roll(3)) snprintf(q.search, sizeof q.search, "%c%c", (char)('a' + roll(26)), (char)(roll(255) + 1));
    for (int pass = 0; pass < 3; pass++, q.kind = LIB_SONGS) {
        lib_list *ls = lib_query_run(l, &q);
        if (!ls) continue;
        lib_row r[8];
        int n = lib_list_rows(l, ls, 0, 8, r);
        (void)lib_list_letter(l, ls, 'A');
        for (int i = 0; i < n; i++) {
            lib_track t;
            CHECK(memchr(r[i].title, 0, CORE_TEXT) && memchr(r[i].subtitle, 0, CORE_TEXT), "unterminated row");
            if (r[i].art) {
                uint16_t *px = malloc(64 * 64 * 2);
                (void)lib_art(l, r[i].art, 64, px);
                free(px);
            }
            if (r[i].kind == LIB_SONGS && lib_get_track(l, r[i].id, &t) >= 0) {
                lib_lyric ly[32];
                char buf[256];
                int nl = lib_lyrics(l, r[i].id, ly, 32, buf, sizeof buf);
                for (int k = 0; k < nl; k++) CHECK(ly[k].text < sizeof buf && k < 32, "lyric outside the buffer");
            }
        }
        lib_list_free(ls);
    }
}

/* playlists, cue sheets, lyrics, cover pictures: a folder with one file damaged */
static void t_files(const seed *s)
{
    static uint8_t *song;
    static size_t song_size;
    mutate(s);
    char p[900], data[900], music[900];
    tk_join(music, sizeof music, work_dir, "music");
    tk_join(data, sizeof data, work_dir, "data");
    mkdir(music, 0755);
    if (!song)
        for (int i = 0; i < n_seeds; i++)
            if (!strcmp(seeds[i].name, "concert.flac")) { song = seeds[i].data; song_size = seeds[i].size; }
    tk_join(p, sizeof p, music, "concert.flac");
    if (round_no == 0 && song) CHECK(!tk_save(p, song, song_size), "seed song");
    static const char *const names[] = { "concert.cue", "list.m3u8", "concert.lrc", "cover.jpg", "cover.png", "cover.bmp" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) { tk_join(p, sizeof p, music, names[i]); unlink(p); }
    const char *as = !strcmp(s->ext, "cue") ? "concert.cue" : !strcmp(s->ext, "lrc") ? "concert.lrc"
                   : !strncmp(s->ext, "m3u", 3) ? "list.m3u8" : !strcmp(s->ext, "png") ? "cover.png"
                   : !strcmp(s->ext, "bmp") ? "cover.bmp" : !strcmp(s->ext, "jpg") ? "cover.jpg" : NULL;
    if (!as) return;
    tk_join(p, sizeof p, music, as);
    CHECK(!tk_save(p, cur, cur_size), "cannot write %s", p);
    tk_join(p, sizeof p, data, "library.bin");
    unlink(p);
    library *l = lib_open(data, NULL);
    if (!l) return;
    const char *roots[1] = { music };
    if (lib_scan(l, roots, 1, 1) >= 0) opened++;
    poke(l);
    lib_close(l);
}

/* our own index file, damaged */
static void t_index(const seed *s)
{
    mutate(s);
    char data[900], p[900];
    tk_join(data, sizeof data, work_dir, "idx");
    mkdir(data, 0755);
    tk_join(p, sizeof p, data, "library.bin");
    CHECK(!tk_save(p, cur, cur_size), "cannot write index");
    library *l = lib_open(data, NULL);
    if (!l) return;
    opened++;
    poke(l);
    lib_close(l);
}

static void make_index_seed(const char *audio)
{
    char data[900], music[900], p[900];
    tk_join(data, sizeof data, work_dir, "seed");
    tk_join(music, sizeof music, audio, "lib");
    library *l = lib_open(data, NULL);
    if (!l) return;
    const char *roots[1] = { music };
    (void)lib_scan(l, roots, 1, 1);
    lib_close(l);
    tk_join(p, sizeof p, data, "library.bin");
    add_seed(p, "library.bin");
}
#endif

#if HAVE_SETTINGS
static char cfg_dir[700];
static void t_settings(const seed *s)
{
    mutate(s);
    char p[900];
    tk_join(p, sizeof p, cfg_dir, "settings.txt");
    CHECK(!tk_save(p, cur, cur_size), "cannot write settings");
    if (cfg_init(cfg_dir) < 0) return;
    opened++;
    for (int i = 0; i < CFG_COUNT; i++) {
        const cfg_info *d = cfg_describe((cfg_id)i);
        int32_t v = cfg_get((cfg_id)i);
        CHECK(d && v >= d->min && v <= d->max, "setting %d is %d", i, v);
    }
    CHECK(cfg_get(CFG_VOLUME) <= cfg_get(CFG_VOLUME_BOOT_MAX), "volume above the boot cap");
    CHECK(cfg_get(CFG_LINEOUT) == 0, "line out on at start");
    (void)cfg_flush(1);
    cfg_close();
}
#endif

/* ---- main --------------------------------------------------------------- */
typedef struct target { const char *name; void (*run)(const seed *); const char *sub, *exts; int divide; } target;

static const target targets[] = {
#if HAVE_DEC
    { "decoders", t_dec, "a", " wav wave aif aiff flac oga ogg opus m4a aac mp1 mp2 mp3 wv ape wma dsf dff ", 1 },
#endif
#if HAVE_MP4
    { "mp4", t_mp4, "a", " m4a ", 1 },
#endif
#if HAVE_DSDISO
    { "sacd_iso", t_iso, "a", " flac ", 2 },
#endif
#if HAVE_DSDCONV
    { "dsd_convert", t_dsdconv, "a", " dsf dff ", 40 },
#endif
#if HAVE_LIBRARY
    { "tags", t_tags, "a", " wav aif aiff flac oga ogg opus m4a aac mp3 wv wma dsf dff ", 1 },
    { "playlists_cue_lyrics_art", t_files, "text", NULL, 4 },
    { "library_index", t_index, NULL, NULL, 2 },
#endif
#if HAVE_SETTINGS
    { "settings", t_settings, NULL, NULL, 4 },
#endif
    { NULL, NULL, NULL, NULL, 1 }
};

static void text_seeds(const char *audio)
{
    char p[1024];
    static const char *const from[] = { "lib/Live/Concert/concert.cue", "lib/mine.m3u8", "lib/Artist A/Album One/01 one.lrc",
                                        "lib/Artist A/Album One/cover.jpg", "lib/Live/Concert/concert.flac" };
    static const char *const as[] = { "a.cue", "a.m3u8", "a.lrc", "a.jpg", "concert.flac" };
    for (int i = 0; i < 5; i++) { tk_join(p, sizeof p, audio, from[i]); add_seed(p, as[i]); }
    tk_join(p, sizeof p, audio, "fuzzseed");
    load_seeds(p, " png bmp jpg cue m3u m3u8 lrc ");
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--list")) {
        for (const target *t = targets; t->name; t++) puts(t->name);
        return 0;
    }
    if (argc < 4) { fprintf(stderr, "usage: %s --list | TARGET AUDIO WORK [iterations] [seed]\n", argv[0]); return 2; }
    const target *t = targets;
    while (t->name && strcmp(t->name, argv[1])) t++;
    if (!t->name) { fprintf(stderr, "unknown target %s\n", argv[1]); return 2; }
    const char *audio = argv[2], *work = argv[3];
    long iterations = argc > 4 && argv[4][0] ? atol(argv[4]) : 2000;
    rnd = argc > 5 && argv[5][0] ? (uint32_t)atol(argv[5]) : 1;
    iterations = iterations / t->divide + 1;
    tk_join(crash_path, sizeof crash_path, work, "crash.bin");
#if HAVE_LIBRARY
    snprintf(work_dir, sizeof work_dir, "%s", work);
#endif
#if HAVE_SETTINGS
    snprintf(cfg_dir, sizeof cfg_dir, "%s", work);
#endif

    if (t->sub && !strcmp(t->sub, "text")) {
        text_seeds(audio);
    } else if (t->sub) {
        char dir[1024];
        tk_join(dir, sizeof dir, audio, t->sub);
        load_seeds(dir, t->exts);
    }
#if HAVE_LIBRARY
    if (!strcmp(t->name, "library_index")) make_index_seed(audio);
#endif
    if (!strcmp(t->name, "settings")) {
        static const char text[] = "volume=20\nvolume_max=70\nvolume_boot_max=30\ngain=1\nbalance=-3\neq_31=120\nx=y\n";
        seeds[0] = (seed){ malloc(sizeof text - 1), sizeof text - 1, "settings.txt", "txt" };
        memcpy(seeds[0].data, text, sizeof text - 1);
        n_seeds = 1;
    }
    if (!n_seeds) { fprintf(stderr, "fuzz %s: no seeds\n", t->name); return 2; }

    tk_mem_install(0);
#ifdef TK_ASAN
    __sanitizer_set_death_callback(dump);
#endif
    signal(SIGALRM, on_alarm);
    double start = tk_now();
    long leaks = 0;
    for (round_no = 0; round_no < iterations; round_no++) {
        const seed *s = &seeds[roll((uint32_t)n_seeds)];
        snprintf(current_name, sizeof current_name, "%s", s->name);
        alarm(20);
        /* decoders and mp4 must give back every block */
        int counted = !strcmp(t->name, "decoders") || !strcmp(t->name, "mp4");
        memset(&tk_mem_stats, 0, sizeof tk_mem_stats);
        tk_mem_armed = counted;
        uint32_t at_start = rnd;
        t->run(s);
        tk_mem_armed = 0;
        if (counted && tk_mem_stats.live_blocks > 0) {
            /* a library's one-time setup is not a leak: the same round must leak again */
            uint32_t after = rnd;
            rnd = at_start;
            memset(&tk_mem_stats, 0, sizeof tk_mem_stats);
            tk_mem_armed = 1;
            t->run(s);
            tk_mem_armed = 0;
            rnd = after;
        }
        if (counted && tk_mem_stats.live_blocks > 0 && leaks++ < 3) {
            dump();
            CHECK(0, "round %ld (%s): %ld blocks, %lld bytes not freed", round_no, s->name,
                  tk_mem_stats.live_blocks, tk_mem_stats.live);
        }
        if (tk_fails > 20) break;
    }
    alarm(0);
    printf("fuzz %s: %ld rounds, %d seeds, %ld accepted, seed %s, %.1f s, %d failures\n", t->name, round_no, n_seeds,
           opened, argc > 5 && argv[5][0] ? argv[5] : "1", tk_now() - start, tk_fails);
    return tk_fails != 0;
}

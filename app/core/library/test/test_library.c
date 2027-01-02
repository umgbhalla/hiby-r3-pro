/* test_library.c - host tests of core/library. Usage: test_library <dir made by gen_files.py> */
#include "lib_index.h"
#include "lib_extra.h"
#include "dsd.h"

#include <stdatomic.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* the SACD reader belongs to core/dsd; these tests have no images */
int dsd_iso_tracks(const dec_io *io, dsd_iso_track *out, int max, char album[CORE_TEXT])
{
    (void)io; (void)out; (void)max; (void)album;
    return CORE_ERR_UNSUPP;
}

extern atomic_long fail_alloc_in;      /* fail_alloc.c */

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_STR(a, b) do { checks++; if (strcmp((a), (b))) { failures++; printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static char data[CORE_PATH], music[CORE_PATH], db[CORE_PATH];

static const char *at(const char *base, const char *rel)
{
    static char p[4][CORE_PATH];
    static int i;
    i = (i + 1) & 3;
    snprintf(p[i], CORE_PATH, "%s/%s", base, rel);
    return p[i];
}

static lib_list *query(library *l, lib_kind kind, lib_kind pk, core_id parent, lib_sort sort, const char *search)
{
    lib_query q = { .kind = kind, .parent_kind = pk, .parent = parent, .sort = sort };
    snprintf(q.search, sizeof q.search, "%s", search);
    lib_list *s = lib_query_run(l, &q);
    CHECK(s != NULL);
    return s;
}

static bool find_row(library *l, const lib_list *s, const char *title, lib_row *r)
{
    for (int i = 0; i < lib_list_count(s); i++)
        if (lib_list_rows(l, s, i, 1, r) == 1 && !strcmp(r->title, title)) return true;
    return false;
}

static core_id find_song(library *l, const char *title)
{
    lib_list *s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    lib_row r;
    core_id id = find_row(l, s, title, &r) ? r.id : 0;
    lib_list_free(s);
    return id;
}

/* for songs that must be there */
static core_id song(library *l, const char *title)
{
    core_id id = find_song(l, title);
    if (!id) printf("  no song \"%s\"\n", title);
    return id;
}

static void test_text(void)
{
    char o[64];
    lib_convert(o, sizeof o, "\xd4\xc2\xc1\xc1", 4, ENC_AUTO, false);
    CHECK_STR(o, "月亮");
    lib_convert(o, sizeof o, "\xca\xe8\xed\xee", 4, ENC_AUTO, false);
    CHECK_STR(o, "Кино");
    lib_convert(o, sizeof o, "\xc7\xe2\xe5\xe7\xe4\xe0 \xef\xee \xe8\xec\xe5\xed\xe8", 15, ENC_AUTO, false);
    CHECK_STR(o, "Звезда по имени");
    lib_convert(o, sizeof o, "\xd6\xd0\xb9\xfa\xc8\xcb", 6, ENC_AUTO, false);
    CHECK_STR(o, "中国人");
    lib_convert(o, sizeof o, "Bj\xf6rk", 5, ENC_AUTO, false);
    CHECK_STR(o, "Björk");
    lib_convert(o, sizeof o, "\xff\xfe" "a\0b\0", 6, ENC_AUTO, false);
    CHECK_STR(o, "ab");
    lib_convert(o, 6, "月亮", 6, ENC_UTF8, false);   /* cut on a character */
    CHECK_STR(o, "月");
    CHECK(lib_natcmp("Track 2", "Track 10") < 0);
    CHECK(lib_natcmp("track 010", "Track 9") > 0);
    CHECK(lib_natcmp("Éclair", "Eclipse") < 0);
    /* full-width digits are digits: the order has to be total */
    static const char *const names[] = {"9", "10", "１5", "a１", "a2", "a02", "Ａ3", "", "x9y", "x１0"};
    const int nn = (int)(sizeof names / sizeof *names);
    for (int i = 0; i < nn; i++)
        for (int j = 0; j < nn; j++) {
            CHECK(lib_natcmp(names[i], names[j]) == -lib_natcmp(names[j], names[i]));
            for (int k = 0; k < nn; k++)
                if (lib_natcmp(names[i], names[j]) < 0 && lib_natcmp(names[j], names[k]) < 0) CHECK(lib_natcmp(names[i], names[k]) < 0);
        }
    CHECK(lib_natcmp("10", "１5") < 0);
    CHECK(lib_letter("Éclair") == 'E' && lib_letter("1999") == '#' && lib_letter("Кино") == '#');
}

/* Western titles without a mark that says which encoding they are in: title and artist, as in an ID3v1 tag. */
static void test_western(void)
{
    static const char *const s[] = {
        "Canção do Mar Dulce Pontes", "Coração Vagabundo Caetano Veloso", "Construção Chico Buarque", "La fiancée créée Noël",
        "Hääyö Värttinä", "Café Tacvba Julieta", "Fünf Größen Die Ärzte", "Für Elise Böhm", "São João João Gilberto",
        "Águas de Março Elis", "Ágætis byrjun Sigur Rós", "Señorita Niña", "Não Tom Zé", "Último Romântico Lulu", "Björk Jóga",
        "Déjà vu Beyoncé", "Motörhead Lemmy", "Ænima Tool", "Øl Røyksopp", "Ein Männlein Grün", "Blåbær Åge" };
    int wrong = 0;
    for (size_t i = 0; i < sizeof s / sizeof *s; i++) {
        char raw[128], o[128];
        size_t n = 0;
        for (const uint8_t *p = (const uint8_t *)s[i]; *p; p++) {       /* all of it is in Latin-1 */
            if (*p < 0x80) raw[n++] = (char)*p;
            else { raw[n++] = (char)((p[0] & 3) << 6 | (p[1] & 63)); p++; }
        }
        lib_convert(o, sizeof o, raw, n, ENC_AUTO, false);
        if (strcmp(o, s[i])) { wrong++; printf("  \"%s\" read as \"%s\"\n", s[i], o); }
    }
    CHECK(wrong == 0);
}

/* What the files of gen_files.py under Lengths are long. */
static void test_lengths(void)
{
    static const struct { const char *name; uint32_t ms, off; } f[] = {
        {"vbr.mp3", 52245, 7800}, {"cut.wav", 2000, 1}, {"chapters.m4a", 10000, 1} };
    for (int i = 0; i < 3; i++) {
        lib_meta m;
        char rel[64];
        snprintf(rel, sizeof rel, "Lengths/%s", f[i].name);
        CHECK(lib_meta_read(at(music, rel), &m, 0) == CORE_OK);
        uint32_t d = m.duration_ms > f[i].ms ? m.duration_ms - f[i].ms : f[i].ms - m.duration_ms;
        if (d > f[i].off) printf("  %s: %u ms, not %u\n", rel, m.duration_ms, f[i].ms);
        CHECK(d <= f[i].off);
        lib_meta_free(&m);
    }
}

static void test_tags(void)
{
    static const struct { const char *dir, *title, *artist, *album; } leg[] = {
        {"GBK", "月亮代表我的心", "邓丽君", "经典歌曲"},
        {"SJIS", "さくらのうた", "テスト楽団", "春の歌"},
        {"CP1251", "Группа крови", "Кино", "Звезда по имени Солнце"},
        {"Latin", "Für Élise", "Björk", "Señor Café"} };
    for (int i = 0; i < 4; i++) {
        core_tags t;
        char rel[64];
        snprintf(rel, sizeof rel, "Legacy/%s/song.mp3", leg[i].dir);
        CHECK(lib_read_tags(at(music, rel), &t) == CORE_OK);
        CHECK_STR(t.title, leg[i].title);
        CHECK_STR(t.artist, leg[i].artist);
        CHECK_STR(t.album, leg[i].album);
        snprintf(rel, sizeof rel, "Legacy/%s/v1only.mp3", leg[i].dir);
        CHECK(lib_read_tags(at(music, rel), &t) == CORE_OK);
        CHECK_STR(t.artist, leg[i].artist);
        CHECK(t.track_no == 7);
        CHECK_STR(t.genre, "Rock");
    }
    core_tags t;
    CHECK(lib_read_tags(at(music, "Tagged/v23.mp3"), &t) == CORE_OK);
    CHECK_STR(t.title, "Twenty Three é");
    CHECK_STR(t.genre, "Rock");
    CHECK(t.track_no == 3 && t.disc_no == 1 && t.year == 2001);
    CHECK(t.rg.track_cdb == -650 && t.rg.album_cdb == CORE_GAIN_NONE && t.rg.track_peak == 2048);
    CHECK(t.art_size > 0 && t.art_offset > 0);
    CHECK(lib_read_tags(at(music, "Tagged/v24.mp3"), &t) == CORE_OK);
    CHECK_STR(t.title, "Twenty Four");
    CHECK(t.track_no == 4 && t.year == 2004 && t.art_size > 0);
    CHECK(lib_read_tags(at(music, "Formats/monkey.ape"), &t) == CORE_OK);
    CHECK_STR(t.title, "Monkey");
    CHECK(t.track_no == 2 && t.art_size > 0);
    CHECK(lib_read_tags(at(music, "Formats/one.dsf"), &t) == CORE_OK);
    CHECK_STR(t.title, "DSF Title");
    CHECK(lib_read_tags(at(music, "Formats/two.dff"), &t) == CORE_OK);
    CHECK_STR(t.title, "DFF song");
    CHECK_STR(t.artist, "DFFman");
    CHECK(lib_read_tags(at(music, "Formats/info.wav"), &t) == CORE_OK);
    CHECK_STR(t.title, "Riff Song");
    CHECK_STR(t.artist, "Кино");
    CHECK(lib_read_tags(at(music, "Junk/empty.mp3"), &t) < 0 || !t.title[0]);
    CHECK(lib_read_tags(at(music, "no such file"), &t) == CORE_ERR_NOENT);

    static const char *real[] = {"a.flac", "b.ogg", "c.opus", "d.m4a", "e.m4a", "f.mp3", "g.aiff", "h.wv"};
    static const core_codec codec[] = {CODEC_FLAC, CODEC_VORBIS, CODEC_OPUS, CODEC_AAC, CODEC_ALAC, CODEC_MP3, CODEC_PCM, CODEC_WAVPACK};
    for (int i = 0; i < 8; i++) {
        char rel[64], title[64];
        snprintf(rel, sizeof rel, "Real/%s", real[i]);
        if (access(at(music, rel), F_OK)) { printf("  skipped: no %s\n", rel); continue; }
        lib_meta m;
        CHECK(lib_meta_read(at(music, rel), &m, 0) == CORE_OK);
        snprintf(title, sizeof title, "Real %s", real[i]);
        if (i != 6) { CHECK_STR(m.tags.title, title); CHECK_STR(m.tags.artist, "FFmpeg"); }
        CHECK(m.codec == codec[i]);
        checks++;
        if (m.duration_ms < 2900 || m.duration_ms > 3150 || m.fmt.rate != 48000 || m.fmt.channels != 2) {
            failures++;
            printf("FAIL %s: %u ms, %u Hz, %u ch\n", rel, m.duration_ms, m.fmt.rate, m.fmt.channels);
        }
        if (i == 0 || i == 3 || i == 5) CHECK(m.art_kind == ART_RAW);
        lib_meta_free(&m);
    }
}

/* red on the left, blue on the right */
static bool red_blue(const uint16_t *p, int px)
{
    uint16_t l = p[px / 2 * px + px / 8], r = p[px / 2 * px + px - 1 - px / 8];
    return (l >> 11) > 26 && (l & 31) < 6 && (r & 31) > 26 && (r >> 11) < 6;
}

static void test_images(void)
{
    static const char *names[] = {"pic.png", "pic.bmp", "base.jpg", "prog.jpg", "progbig.jpg", "gray.jpg", "j444.jpg", "j422.jpg", "big444.jpg", "big420.jpg"};
    uint16_t *out = malloc(360 * 360 * 2);
    for (int i = 0; i < 10; i++) {
        size_t n = 0;
        uint8_t *d = lib_slurp(at(data, names[i]), LIB_ART_MAX_BYTES, &n);
        if (!d) { printf("  skipped: no %s\n", names[i]); continue; }
        for (int k = 0; k < 4; k++) {
            static const int px[] = {56, 240, 360, 64};
            int err = lib_image(d, n, px[k], out);
            checks++;
            if (err != CORE_OK) { failures++; printf("FAIL %s at %d: %s\n", names[i], px[k], core_strerror(err)); }
            else if (i != 5) { checks++; if (!red_blue(out, px[k])) { failures++; printf("FAIL %s at %d: colours\n", names[i], px[k]); } }
        }
        /* cut short at many places: an error or a picture, never a crash */
        for (size_t cut = 0; cut < n; cut += n / 97 + 1) {
            uint8_t *c = malloc(cut ? cut : 1);
            memcpy(c, d, cut);
            (void)lib_image(c, cut, 56, out);
            free(c);
        }
        free(d);
    }
    free(out);
}

/* A picture too big for the memory way, read piece by piece: the same picture comes out. */
static void t_big_picture(const char *dir)
{
    char path[CORE_PATH], big[CORE_PATH];
    size_t n = 0;
    snprintf(path, sizeof path, "%s/base.jpg", dir);
    snprintf(big, sizeof big, "%s/big9.tmp", dir);
    uint8_t *d = lib_slurp(path, LIB_ART_MAX_BYTES, &n);
    if (!d) { printf("  skipped: no base.jpg\n"); return; }
    uint16_t *a = malloc(240 * 240 * 2), *b = malloc(240 * 240 * 2);
    static uint8_t pad[4 + 60000] = {0xFF, 0xEF, 60002 >> 8, 60002 & 255};
    FILE *o = fopen(big, "wb");
    CHECK(a && b && o);
    if (a && b && o) {
        long total = 7 + (long)n + 160 * (long)sizeof pad;
        fwrite("before!", 1, 7, o);
        fwrite(d, 1, 2, o);
        for (int i = 0; i < 160; i++) fwrite(pad, 1, sizeof pad, o);
        fwrite(d + 2, 1, n - 2, o);
        fclose(o);
        CHECK(total > (long)LIB_ART_MAX_BYTES);
        lib_file f;
        CHECK(lib_image(d, n, 240, a) == CORE_OK);
        CHECK(lib_fopen(&f, big) == CORE_OK);
        CHECK(lib_image_file(&f, 7, (size_t)total - 7, 240, b) == CORE_OK);
        CHECK(!memcmp(a, b, 240 * 240 * 2));
        CHECK(lib_image_file(&f, 0, (size_t)total, 240, b) != CORE_OK);          /* no picture there */
        CHECK(lib_image_file(&f, 7, 9000000, 240, b) != CORE_OK);                /* cut off */
        lib_fclose(&f);
    }
    unlink(big);
    free(a);
    free(b);
    free(d);
}

/* the UI thread reads rows while a scan runs */
typedef struct scan_job { library *l; const char *root; int err; } scan_job;
static void *scan_thread(void *arg)
{
    scan_job *j = arg;
    const char *roots[] = { j->root };
    for (int i = 0; i < 5; i++) j->err |= lib_scan(j->l, roots, 1, 1);
    return NULL;
}

static void test_threads(void)
{
    library *l = lib_open(db, NULL);
    const char *roots[] = { music };
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);
    scan_job j = { l, music, 0 };
    pthread_t th;
    CHECK(pthread_create(&th, NULL, scan_thread, &j) == 0);
    lib_list *s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    for (int i = 0; i < 400; i++) {
        lib_row r[4];
        lib_track t;
        CHECK(lib_list_rows(l, s, i % lib_list_count(s), 4, r) > 0);
        CHECK(lib_get_track(l, r[0].id, &t) == CORE_OK);
        if (i % 50 == 0) CHECK(lib_set_favorite(l, r[0].id, i % 100 == 0) == CORE_OK);
        if (i % 97 == 0) (void)lib_add_file(l, at(music, "Deep/1/2/3/4/5/6/7/8/9/10/eleven.wav"));
    }
    lib_list_free(s);
    pthread_join(th, NULL);
    CHECK(j.err == CORE_OK);
    lib_close(l);
}

typedef struct seen { int calls, last_running; uint32_t tracks, failed; } seen_t;
static void on_scan(void *ctx, const lib_scan_status *s)
{
    seen_t *v = ctx;
    v->calls++;
    v->last_running = s->running;
    v->tracks = s->tracks;
    v->failed = s->failed;
}

static void test_library(void)
{
    seen_t sv = {0};
    lib_hooks h = { &sv, on_scan };
    library *l = lib_open(db, &h);
    CHECK(l != NULL);
    const char *roots[] = { music };
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(sv.calls > 0 && !sv.last_running && sv.tracks > 25);
    printf("  scanned %u tracks, %u failed\n", sv.tracks, sv.failed);

    lib_list *s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    int total = lib_list_count(s);
    CHECK(total == (int)sv.tracks);
    lib_row r, prev = {0};
    for (int i = 0; i < total; i++) {
        CHECK(lib_list_rows(l, s, i, 1, &r) == 1);
        CHECK(strcmp(r.title, "eleven"));
        CHECK(!strstr(r.title, "hidden"));
        if (i && prev.letter == '#' && r.letter != '#') CHECK(!"# rows must come last");
        if (i && prev.letter == r.letter) CHECK(lib_natcmp(prev.title, r.title) <= 0);
        prev = r;
    }
    int m = lib_list_letter(l, s, 'M');
    CHECK(m > 0 && lib_list_rows(l, s, m, 1, &r) == 1 && r.letter == 'M');
    CHECK(lib_list_letter(l, s, 'Q') == -1);
    lib_list_free(s);
    CHECK(song(l, "ten.wav") != 0);                   /* depth 10 is the last */

    /* CUE: three tracks, not the whole file */
    CHECK(find_song(l, "CDImage.wav") == 0);
    core_id c2 = song(l, "第二首歌");
    lib_track t;
    CHECK(lib_get_track(l, c2, &t) == CORE_OK);
    CHECK(t.start75 == 750 && t.len75 == 20 * 75 + 37 - 750 && t.tags.track_no == 2 && t.tags.year == 1994);
    CHECK_STR(t.tags.album, "忘情水");
    CHECK_STR(t.tags.artist, "刘德华");
    CHECK(strstr(t.path, "CDImage.wav") != NULL);
    CHECK(lib_get_track(l, song(l, "第三首歌"), &t) == CORE_OK && t.len75 == -1 && t.duration_ms == 30000 - (20 * 75 + 37) * 1000 / 75);

    /* albums, artists, genres, drill down */
    s = query(l, LIB_ALBUMS, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(find_row(l, s, "Art Album", &r) && r.count == 2 && r.art != 0);
    CHECK_STR(r.subtitle, "The Testers");
    core_id art_album = r.id;
    lib_list_free(s);
    s = query(l, LIB_SONGS, LIB_ALBUMS, art_album, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2);
    CHECK(lib_list_rows(l, s, 0, 1, &r) == 1 && r.track_no == 3);
    CHECK(lib_list_rows(l, s, 1, 1, &r) == 1 && r.track_no == 4);
    lib_list_free(s);
    s = query(l, LIB_ARTISTS, LIB_SONGS, 0, LIB_BY_NAME, "testers");
    CHECK(lib_list_count(s) == 1 && lib_list_rows(l, s, 0, 1, &r) == 1);
    lib_list *a = query(l, LIB_ALBUMS, LIB_ARTISTS, r.id, LIB_BY_NAME, "");
    CHECK(lib_list_count(a) == 1);
    lib_list_free(a);
    lib_list_free(s);
    for (lib_kind k = LIB_ALBUM_ARTISTS; k <= LIB_FORMATS; k++) {
        s = query(l, k, LIB_SONGS, 0, LIB_BY_NAME, "");
        CHECK(lib_list_count(s) > 1);
        int sum = 0;
        for (int i = 0; i < lib_list_count(s); i++) { CHECK(lib_list_rows(l, s, i, 1, &r) == 1); sum += r.count; }
        CHECK(sum == total);
        lib_list_free(s);
    }

    /* folders */
    s = query(l, LIB_FOLDERS, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 1 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.count == total);
    core_id root = r.id;
    lib_list_free(s);
    s = query(l, LIB_FOLDERS, LIB_FOLDERS, root, LIB_BY_NAME, "");
    CHECK(find_row(l, s, "Natural", &r) && r.kind == LIB_FOLDERS && r.count == 3);
    core_id nat = r.id;
    lib_list_free(s);
    s = query(l, LIB_FOLDERS, LIB_FOLDERS, nat, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 3);
    static const char *order[] = {"Track 1.wav", "Track 2.wav", "Track 10.wav"};
    for (int i = 0; i < 3; i++) { CHECK(lib_list_rows(l, s, i, 1, &r) == 1); CHECK_STR(r.title, order[i]); CHECK(r.kind == LIB_SONGS); }
    lib_list_free(s);

    /* search: inside words, no case, no accents, several words */
    s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "ELISE bjork");
    CHECK(lib_list_count(s) == 2);
    lib_list_free(s);
    s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "групп");
    CHECK(lib_list_count(s) == 2);
    lib_list_free(s);

    /* art */
    uint16_t *px = malloc(240 * 240 * 2);
    static const char *with_art[] = {"Twenty Three é", "Twenty Four", "Unsynced", "Monkey", "Ogg Picture", "第一首歌"};
    for (int i = 0; i < 6; i++) {
        CHECK(lib_get_track(l, song(l, with_art[i]), &t) == CORE_OK && t.art != 0);
        int err = lib_art(l, t.art, 240, px);
        checks++;
        if (err != CORE_OK) { failures++; printf("FAIL art of %s: %s\n", with_art[i], core_strerror(err)); }
        CHECK(lib_art(l, t.art, 56, px) == CORE_OK);
    }
    free(px);

    /* lyrics */
    lib_lyric ly[16];
    char text[256];
    CHECK(lib_lyrics(l, song(l, "Twenty Three é"), ly, 16, text, sizeof text) == 2);
    CHECK(ly[0].ms == 1000);
    CHECK_STR(text + ly[0].text, "first");
    CHECK(lib_lyrics(l, song(l, "Track 2.wav"), ly, 16, text, sizeof text) == 3);
    CHECK(ly[0].ms == 9500 && ly[1].ms == 15000 && ly[2].ms == 19500);
    CHECK(lib_lyrics(l, song(l, "Track 1.wav"), ly, 16, text, sizeof text) == 0);

    CHECK(lib_get_track(l, song(l, "Track 2.wav"), &t) == CORE_OK && t.has_lyrics);
    CHECK(lib_get_track(l, song(l, "Track 1.wav"), &t) == CORE_OK && !t.has_lyrics);

    /* favourites, plays, recent */
    core_id fav = song(l, "Für Élise"), t1 = song(l, "Track 1.wav"), t10 = song(l, "Track 10.wav");
    CHECK(lib_set_favorite(l, fav, 1) == CORE_OK);
    CHECK(lib_set_favorite(l, c2, 1) == CORE_OK);
    CHECK(lib_set_favorite(l, 999999, 1) == CORE_ERR_NOENT);
    CHECK(lib_mark_played(l, t1) == CORE_OK && lib_mark_played(l, t10) == CORE_OK && lib_mark_played(l, t1) == CORE_OK);
    s = query(l, LIB_FAVORITES, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2);
    lib_list_free(s);
    s = query(l, LIB_RECENT_PLAYED, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.id == t1);
    lib_list_free(s);

    core_id most[4];
    CHECK(lib_most_played(l, most, 4) == 2 && most[0] == t1 && most[1] == t10);

    /* playlists */
    s = query(l, LIB_PLAYLISTS, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(find_row(l, s, "list", &r) && r.count == 2);
    core_id card = r.id;
    lib_list_free(s);
    s = query(l, LIB_SONGS, LIB_PLAYLISTS, card, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.id == t10);
    lib_list_free(s);
    CHECK(lib_playlist_delete(l, card) == CORE_ERR_UNSUPP);
    core_id pl = lib_playlist_new(l, "Mine");
    CHECK(pl != 0);
    core_id three[] = {t1, t10, c2};
    CHECK(lib_playlist_add(l, pl, three, 3) == CORE_OK);
    CHECK(lib_playlist_move(l, pl, 2, 0) == CORE_OK);
    CHECK(lib_playlist_remove(l, pl, 1) == CORE_OK);
    CHECK(lib_playlist_remove(l, pl, 5) == CORE_ERR_ARG);
    CHECK(lib_playlist_rename(l, pl, "Renamed") == CORE_OK);
    CHECK(lib_playlist_export(l, pl, at(music, "out.m3u8")) == CORE_OK);
    size_t n = 0;
    char *ex = (char *)lib_slurp(at(music, "out.m3u8"), 4096, &n);
    CHECK(ex && strstr(ex, "\nNatural/Track 10.wav\n"));
    free(ex);
    unlink(at(music, "out.m3u8"));

    /* rescan: ids stay, unchanged files are not read again; reopen keeps everything */
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(song(l, "Für Élise") == fav && song(l, "第二首歌") == c2);
    lib_close(l);
    l = lib_open(db, NULL);
    CHECK(l != NULL);
    CHECK(song(l, "Für Élise") == fav && song(l, "第二首歌") == c2);
    s = query(l, LIB_SONGS, LIB_PLAYLISTS, pl, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.id == c2 && r.favorite);
    lib_list_free(s);

    /* a new, a changed and a deleted file; lib_add_file */
    char cmd[CORE_PATH * 3];
    snprintf(cmd, sizeof cmd, "cp '%s/Natural/Track 1.wav' '%s/Natural/Track 3.wav' && rm '%s/Natural/Track 10.wav'", music, music, music);
    CHECK(system(cmd) == 0);
    core_id added = lib_add_file(l, at(music, "Natural/Track 3.wav"));
    CHECK(added != 0 && lib_add_file(l, at(music, "Natural/Track 3.wav")) == added);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(find_song(l, "Track 10.wav") == 0);
    CHECK(song(l, "Track 3.wav") == added);
    s = query(l, LIB_RECENT_ADDED, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_rows(l, s, 0, 1, &r) == 1 && r.id == added);
    lib_list_free(s);

    /* the card is gone: the tracks stay, marked missing */
    char away[CORE_PATH + 8];
    snprintf(away, sizeof away, "%s.away", music);
    CHECK(rename(music, away) == 0);
    CHECK(mkdir(music, 0755) == 0);               /* the empty mount point */
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    s = query(l, LIB_FAVORITES, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.missing);
    lib_list_free(s);
    CHECK(rmdir(music) == 0 && rename(away, music) == 0);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(song(l, "Für Élise") == fav);

    /* a cancel just before the scan begins counts once; an armed scan does not know it */
    lib_scan_cancel(l);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_ERR_CANCEL);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    lib_scan_cancel(l);
    lib_scan_arm(l);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(song(l, "Für Élise") == fav);

    /* cancel from the hook keeps what was there */
    s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    int before = lib_list_count(s);
    lib_list_free(s);
    lib_close(l);

    /* damaged files on flash: a bad index or user file is "no file", never a crash */
    static const char *ours[] = {"library.bin", "userdata.bin"};
    for (int f = 0; f < 2; f++) {
        size_t len = 0;
        uint8_t *orig = lib_slurp(at(db, ours[f]), 10u << 20, &len);
        CHECK(orig != NULL);
        if (!orig) continue;
        for (int i = 0; i < 300; i++) {
            uint8_t *c = malloc(len + 1);
            memcpy(c, orig, len);
            size_t cl = len;
            if (i & 1) cl = (size_t)(i * 2654435761u) % len;
            else c[(size_t)(i * 2654435761u) % len] ^= (uint8_t)(1 + i % 255);
            CHECK(lib_write_atomic(at(db, ours[f]), c, cl) == CORE_OK);
            free(c);
            library *x = lib_open(db, NULL);
            CHECK(x != NULL);
            lib_list *q = query(x, f ? LIB_FAVORITES : LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
            CHECK(lib_list_count(q) == 0);
            lib_list_free(q);
            lib_close(x);
        }
        CHECK(lib_write_atomic(at(db, ours[f]), orig, len) == CORE_OK);
        free(orig);
    }
    /* the same with a correct checksum: only the reference checks stand in the way */
    {
        size_t len = 0;
        uint8_t *orig = lib_slurp(at(db, "library.bin"), 10u << 20, &len);
        CHECK(orig != NULL && len > 40);
        int accepted = 0;
        for (uint32_t i = 0; orig && i < 1500; i++) {
            uint8_t *c = malloc(len);
            memcpy(c, orig, len);
            uint32_t r = i * 2654435761u + 12345u, v = i % 3 ? 0xFFFFFFF0u : i % 7;
            size_t w = i % 5 ? 40 + r % (len - 44) : 8 + 4 * (r % 7);
            memcpy(c + w, &v, 4);
            memset(c + 36, 0, 4);
            uint32_t crc = lib_crc32(0, c, len);
            memcpy(c + 36, &crc, 4);
            CHECK(lib_write_atomic(at(db, "library.bin"), c, len) == CORE_OK);
            free(c);
            library *x = lib_open(db, NULL);
            CHECK(x != NULL);
            for (lib_kind k = LIB_SONGS; k < LIB_KIND_COUNT; k++) {
                lib_list *q = query(x, k, LIB_SONGS, 0, LIB_BY_NAME, i & 1 ? "a" : "");
                lib_row row;
                for (int j = 0; j < lib_list_count(q); j++) (void)lib_list_rows(x, q, j, 1, &row);
                if (k == LIB_SONGS && lib_list_count(q)) accepted++;
                lib_list_free(q);
            }
            lib_close(x);
        }
        printf("  %d of 1500 altered indexes with a good checksum passed the checks and were browsed\n", accepted);
        if (orig) CHECK(lib_write_atomic(at(db, "library.bin"), orig, len) == CORE_OK);
        free(orig);
    }
    /* a lost index costs nothing that belongs to the listener */
    unlink(at(db, "library.bin"));
    l = lib_open(db, NULL);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == before);
    lib_list_free(s);
    s = query(l, LIB_FAVORITES, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 2);
    lib_list_free(s);
    CHECK(lib_playlist_delete(l, pl) == CORE_OK);
    CHECK(lib_playlist_new(l, "next") > pl);
    FILE *fp = fopen(at(db, "radio.m3u8"), "w");
    fputs("#EXTM3U\n#EXTINF:-1,A Station\nhttp://example.invalid/stream\n", fp);
    fclose(fp);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    s = query(l, LIB_RADIO, LIB_SONGS, 0, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 1 && lib_list_rows(l, s, 0, 1, &r) == 1);
    CHECK_STR(r.title, "A Station");
    CHECK(lib_get_track(l, r.id, &t) == CORE_OK);
    CHECK_STR(t.path, "http://example.invalid/stream");
    lib_list_free(s);
    lib_close(l);
}

/* ---- a library of its own, for what goes wrong ---- */
static char own[CORE_PATH], own_db[CORE_PATH];

static int count(library *l, lib_kind k)
{
    lib_list *s = query(l, k, LIB_SONGS, 0, LIB_BY_NAME, "");
    int n = lib_list_count(s);
    lib_list_free(s);
    return n;
}

static void test_ids(void)
{
    const char *roots[] = { music };
    library *l = lib_open(own_db, NULL);
    lib_row r;
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);

    /* two artists whose names have the same hash are two artists */
    static const char *const who[] = {"Omar Jackson", "Tina Thornby"};
    core_id id[2] = {0, 0};
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 2; i++) {
            lib_list *s = query(l, LIB_ARTISTS, LIB_SONGS, 0, LIB_BY_NAME, "");
            CHECK(find_row(l, s, who[i], &r) && r.count == 1);
            lib_list_free(s);
            if (pass) CHECK(r.id == id[i]);                  /* and the ids are the same after a start */
            id[i] = r.id;
            s = query(l, LIB_SONGS, LIB_ARTISTS, r.id, LIB_BY_NAME, "");
            CHECK(lib_list_count(s) == 1);
            lib_list_free(s);
        }
        CHECK(id[0] != id[1]);
        lib_close(l);
        l = lib_open(own_db, NULL);
    }

    /* two tracks of a CUE sheet that begin at the same place keep two ids, whatever is scanned again */
    core_id b = song(l, "Same B"), c = song(l, "Same C");
    CHECK(b && c && b != c);
    for (int i = 0; i < 2; i++) {
        CHECK(lib_scan(l, roots, 1, 1) == CORE_OK);
        CHECK(song(l, "Same B") == b && song(l, "Same C") == c);
    }

    /* a playlist line that starts with # is a comment to every player, ours too */
    core_id pl = lib_playlist_new(l, "odd"), t[2] = { song(l, "#1 hit.wav"), song(l, " lead.wav") };
    CHECK(pl && t[0] && t[1] && lib_playlist_add(l, pl, t, 2) == CORE_OK);
    CHECK(lib_playlist_export(l, pl, at(music, "Hash/odd.m3u8")) == CORE_OK);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    lib_list *s = query(l, LIB_PLAYLISTS, LIB_SONGS, 0, LIB_BY_NAME, "odd");
    CHECK(lib_list_count(s) == 2);                           /* ours, and the one on the card */
    for (int i = 0; i < lib_list_count(s); i++) CHECK(lib_list_rows(l, s, i, 1, &r) == 1 && r.count == 2);
    lib_list_free(s);
    unlink(at(music, "Hash/odd.m3u8"));
    CHECK(lib_playlist_delete(l, pl) == CORE_OK);
    lib_close(l);
}

static int thumbs_all(lib_thumbs *t, library *l) { int n = 0; while (lib_thumbs_step(t, l) && n < 10000) n++; return n; }

static void test_thumbs(void)
{
    char dir[CORE_PATH], file[CORE_PATH + 16];
    static uint16_t a[64 * 64], b[64 * 64], wrong[64 * 64];
    const char *roots[] = { music };
    snprintf(dir, sizeof dir, "%s/thumbs_db", data);
    snprintf(file, sizeof file, "%s/thumbs.bin", dir);
    library *l = lib_open(dir, NULL);
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);
    lib_thumbs *t = lib_thumbs_open(dir);
    lib_track k;
    CHECK(t && lib_get_track(l, song(l, "Monkey"), &k) == CORE_OK && k.art);
    CHECK(lib_thumbs_get(t, k.art, a) == CORE_ERR_NOENT);
    int want = lib_thumbs_sync(t, l, 0);
    CHECK(want > 3 && lib_thumbs_get(t, k.art, a) == CORE_ERR_NOENT);
    thumbs_all(t, l);
    CHECK(lib_art(l, k.art, 64, b) == CORE_OK && lib_thumbs_get(t, k.art, a) == CORE_OK && !memcmp(a, b, sizeof a));
    CHECK(lib_thumbs_get(t, 0xfffffff0u, a) == CORE_ERR_NOENT);
    lib_thumbs_close(t);

    /* there after a start, and right for every cover */
    t = lib_thumbs_open(dir);
    int left = t ? lib_thumbs_sync(t, l, 0) : -1;
    CHECK(left >= 0 && left < want);                         /* only the covers that cannot be read */
    lib_list *s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "");
    int same = 0;
    for (int i = 0; i < lib_list_count(s); i++) {
        lib_row r;
        if (lib_list_rows(l, s, i, 1, &r) != 1 || !r.art || lib_art(l, r.art, 64, b) != CORE_OK) continue;
        CHECK(lib_thumbs_get(t, r.art, a) == CORE_OK && !memcmp(a, b, sizeof a));
        same++;
    }
    CHECK(same >= want - left);
    lib_list_free(s);

    /* everything again on request: a picture that is no longer right goes */
    lib_thumbs_sync(t, l, 1);
    CHECK(lib_thumbs_get(t, k.art, a) == CORE_ERR_NOENT);
    CHECK(lib_thumbs_put(t, k.art, wrong) == CORE_OK && lib_thumbs_get(t, k.art, a) == CORE_OK && !memcmp(a, wrong, sizeof a));
    thumbs_all(t, l);
    lib_thumbs_sync(t, l, 1);
    thumbs_all(t, l);
    CHECK(lib_thumbs_get(t, k.art, a) == CORE_OK && lib_art(l, k.art, 64, b) == CORE_OK && !memcmp(a, b, sizeof a));

    /* an empty library knows no cover */
    CHECK(lib_reset(l, LIB_RESET_INDEX) == CORE_OK && lib_thumbs_sync(t, l, 0) == 0 && lib_thumbs_get(t, k.art, a) == CORE_ERR_NOENT);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK && lib_thumbs_sync(t, l, 0) == left);   /* new ids, same pictures */
    lib_thumbs_close(t);

    /* a file cut short, and one of nonsense */
    CHECK(truncate(file, 3 * 8192 + 100) == 0 && (t = lib_thumbs_open(dir)) && lib_thumbs_sync(t, l, 0) == want - 2);
    lib_thumbs_close(t);
    FILE *f = fopen(file, "wb");
    for (int i = 0; f && i < 20000; i++) fputc(i * 7 & 255, f);
    if (f) fclose(f);
    CHECK((t = lib_thumbs_open(dir)) && lib_thumbs_sync(t, l, 0) == want);
    lib_thumbs_close(t);
    lib_close(l);
}

static void test_trouble(void)
{
    char cmd[CORE_PATH * 3];
    const char *roots[] = { own };
    snprintf(cmd, sizeof cmd, "rm -rf '%s' '%s'; mkdir -p '%s'; cp -R '%s/Tagged' '%s/Cue' '%s/Natural' '%s'", own, own_db, own, music, music, music, own);
    CHECK(system(cmd) == 0);
    library *l = lib_open(own_db, NULL);
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);
    int all = count(l, LIB_SONGS);
    core_id a = song(l, "Twenty Four"), b = song(l, "第二首歌");
    CHECK(all > 8 && a && b);

    /* files that are there but cannot be read for once: nothing is forgotten */
    if (geteuid()) {
        CHECK(chmod(at(own, "Tagged/v24.mp3"), 0) == 0 && chmod(at(own, "Cue/Album/CDImage.wav"), 0) == 0);
        CHECK(lib_scan(l, roots, 1, 1) == CORE_OK);
        CHECK(count(l, LIB_SONGS) == all && song(l, "Twenty Four") == a && song(l, "第二首歌") == b);
        chmod(at(own, "Tagged/v24.mp3"), 0644);
        chmod(at(own, "Cue/Album/CDImage.wav"), 0644);
        CHECK(lib_scan(l, roots, 1, 1) == CORE_OK);
        CHECK(count(l, LIB_SONGS) == all && song(l, "Twenty Four") == a && song(l, "第二首歌") == b);
    }

    /* each allocation of a scan fails once. The library in memory and the one on flash stay whole. */
    int failed = 0, lost = 0;
    size_t n0 = 0;
    for (long k = 1; k < 4000; k++) {
        uint8_t *before = lib_slurp(at(own_db, "library.bin"), 1u << 24, &n0);
        atomic_store(&fail_alloc_in, k);
        int err = lib_scan(l, roots, 1, 1);
        bool over = atomic_load(&fail_alloc_in) > 0;
        atomic_store(&fail_alloc_in, 0);
        if (over) { free(before); CHECK(err == CORE_OK); break; }        /* there are not that many */
        failed += err == CORE_ERR_NOMEM;
        size_t n1 = 0;
        uint8_t *after = lib_slurp(at(own_db, "library.bin"), 1u << 24, &n1);
        bool good = count(l, LIB_SONGS) == all && song(l, "Twenty Four") == a && song(l, "第二首歌") == b;
        if (err == CORE_ERR_NOMEM) good = good && before && after && n0 == n1 && !memcmp(before, after, n0);
        if (!good) { lost++; if (lost < 4) printf("  allocation %ld: scan said %s, %d songs of %d\n", k, core_strerror(err), count(l, LIB_SONGS), all); }
        free(before);
        free(after);
        if (!good) break;                                    /* from here on the ids are others */
    }
    printf("  %d scans ran out of memory\n", failed);
    CHECK(failed > 20 && lost == 0);

    /* and each one of adding a single file */
    snprintf(cmd, sizeof cmd, "cp '%s/Natural/Track 1.wav' '%s/Natural/Track 7.wav'", own, own);
    CHECK(system(cmd) == 0);
    for (long k = 1; k < 200; k++) {
        atomic_store(&fail_alloc_in, k);
        core_id n = lib_add_file(l, at(own, "Natural/Track 7.wav"));
        bool over = atomic_load(&fail_alloc_in) > 0;
        atomic_store(&fail_alloc_in, 0);
        CHECK(song(l, "Twenty Four") == a);
        CHECK(n || count(l, LIB_SONGS) == all);
        if (n || over) break;
    }
    lib_close(l);

    /* one folder with more files than most cards have in all. Links: they take no room. */
    CHECK(mkdir(at(own, "Flat"), 0755) == 0);
    for (int i = 0; i < 7000; i++) {
        char p[CORE_PATH];
        snprintf(p, sizeof p, "%s/Flat/s%04d.wav", own, i);
        if (link(at(own, "Natural/Track 1.wav"), p)) { CHECK(!"link"); break; }
    }
    l = lib_open(own_db, NULL);
    int err = lib_scan(l, roots, 1, 0);
    CHECK(err == CORE_OK && count(l, LIB_SONGS) == all + 1 + 7000);
    if (err) printf("  7000 songs in a folder: %s, %d songs\n", core_strerror(err), count(l, LIB_SONGS));
    lib_close(l);
    snprintf(cmd, sizeof cmd, "rm -rf '%s' '%s'", own, own_db);
    CHECK(system(cmd) == 0);
}

/* Albums by their artist, and the letters that go with it. Then the resets, on the same small library. */
static void check_albums(library *l, lib_sort sort, const char *const *want, int n)
{
    lib_list *s = query(l, LIB_ALBUMS, LIB_SONGS, 0, sort, "");
    lib_row r;
    CHECK(lib_list_count(s) == n);
    for (int i = 0; i < n; i++) { CHECK(lib_list_rows(l, s, i, 1, &r) == 1); CHECK_STR(r.title, want[i]); }
    lib_list_free(s);
}

static int there(const char *path) { return access(path, F_OK) == 0; }

/* An artist whose name is written in several ways is one artist, as in the list of artists. */
static void test_spelled(void)
{
    static const char *const by_name[] = {"Alpha", "Mike", "Zulu", "Later", "Early", "Late"};
    static const char *const by_year[] = {"Zulu", "Alpha", "Mike", "Later", "Early", "Late"};
    char dir[CORE_PATH], db2[CORE_PATH];
    snprintf(dir, sizeof dir, "%s", at(data, "spelled"));
    snprintf(db2, sizeof db2, "%s", at(data, "spelled_db"));
    const char *roots[] = { dir };
    library *l = lib_open(db2, NULL);
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);
    CHECK(count(l, LIB_ARTISTS) == 3);
    check_albums(l, LIB_BY_ARTIST, by_name, 6);
    check_albums(l, LIB_BY_ARTIST_YEAR, by_year, 6);
    lib_close(l);
    CHECK(lib_foldcmp("Motörhead 7", "MOTORHEAD 7") == 0 && lib_natcmp("Motörhead 7", "MOTORHEAD 7") != 0);
    CHECK(lib_foldcmp("Unit 07", "unit 7") < 0 && lib_foldcmp("unit 7", "Unit 07") > 0 && lib_foldcmp("Unit 07 b", "Unit 7 a") > 0);
}

static void test_by_artist(void)
{
    static const char *const by_name[] = {"One", "Alpha", "Mid", "Zoo", "Mix", "New", "Ska", "Ночь", "Lost"};
    static const char *const by_year[] = {"One", "Zoo", "Alpha", "Mid", "Mix", "New", "Ska", "Ночь", "Lost"};
    static const char *const plain[] = {"Alpha", "Lost", "Mid", "Mix", "New", "One", "Ska", "Zoo", "Ночь"};
    static const char first[] = "ABBBVV###";
    char dir[CORE_PATH], db2[CORE_PATH];
    snprintf(dir, sizeof dir, "%s", at(data, "sorted"));
    snprintf(db2, sizeof db2, "%s", at(data, "sorted_db"));
    const char *roots[] = { dir };
    library *l = lib_open(db2, NULL);
    lib_row r;
    CHECK(l && lib_scan(l, roots, 1, 0) == CORE_OK);
    check_albums(l, LIB_BY_ARTIST, by_name, 9);
    check_albums(l, LIB_BY_ARTIST_YEAR, by_year, 9);          /* Mix: 1990, the older of its two songs */
    check_albums(l, LIB_BY_NAME, plain, 9);
    check_albums(l, (lib_sort)99, plain, 9);
    for (lib_sort o = LIB_BY_ARTIST; o <= LIB_BY_ARTIST_YEAR; o++) {
        lib_list *s = query(l, LIB_ALBUMS, LIB_SONGS, 0, o, "");
        for (int i = 0; i < 9; i++) CHECK(lib_list_rows(l, s, i, 1, &r) == 1 && r.letter == (uint8_t)first[i]);
        CHECK(lib_list_letter(l, s, 'A') == 0 && lib_list_letter(l, s, 'B') == 1 && lib_list_letter(l, s, 'V') == 4);
        CHECK(lib_list_letter(l, s, '#') == 6 && lib_list_letter(l, s, 'M') == -1 && lib_list_letter(l, s, 'Z') == -1);
        CHECK(lib_list_letter(l, s, 0) == -1 && lib_list_letter(l, s, 'b') == -1);
        lib_list_free(s);
        s = query(l, LIB_ALBUMS, LIB_SONGS, 0, o, "mi");       /* Mid and Mix: the letters are those of the rows in the list */
        CHECK(lib_list_count(s) == 2 && lib_list_letter(l, s, 'B') == 0 && lib_list_letter(l, s, 'V') == 1 && lib_list_letter(l, s, 'A') == -1);
        lib_list_free(s);
        s = query(l, LIB_SONGS, LIB_SONGS, 0, o, "");           /* not for songs: by name then */
        CHECK(lib_list_count(s) == 10 && lib_list_rows(l, s, 0, 1, &r) == 1 && lib_list_letter(l, s, 'S') == 0);
        CHECK_STR(r.title, "S0");
        lib_list_free(s);
        s = query(l, LIB_ALBUMS, LIB_SONGS, 0, o, "no such thing");
        CHECK(lib_list_count(s) == 0 && lib_list_letter(l, s, 'A') == -1 && lib_list_letter(l, s, '#') == -1);
        lib_list_free(s);
    }

    /* ---- resets ---- */
    FILE *fp = fopen(at(db2, "radio.m3u8"), "w");
    CHECK(fp && fputs("#EXTM3U\n#EXTINF:-1,A Station\nhttp://example.invalid/stream\n", fp) >= 0 && fclose(fp) == 0);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK);
    core_id s1 = song(l, "S1"), high = 0, pl = lib_playlist_new(l, "Mine"), id;
    char file[CORE_PATH];
    for (int i = 0; i < 10; i++) { snprintf(file, sizeof file, "S%d", i); id = song(l, file); if (id > high) high = id; }
    CHECK(pl && lib_playlist_add(l, pl, &s1, 1) == CORE_OK && lib_set_favorite(l, s1, 1) == CORE_OK && lib_mark_played(l, s1) == CORE_OK);
    snprintf(file, sizeof file, "%s/playlists/pl%u.m3u8", db2, (unsigned)pl);
    CHECK(there(file) && count(l, LIB_PLAYLISTS) == 2);
    CHECK(lib_reset(l, 0) == CORE_ERR_ARG && lib_reset(l, 8) == CORE_ERR_ARG && lib_reset(NULL, 1) == CORE_ERR_ARG);

    atomic_store(&l->scanning, 1);                            /* as during a scan */
    CHECK(lib_reset(l, LIB_RESET_ALL) == CORE_ERR_BUSY && count(l, LIB_SONGS) == 10 && there(file));
    atomic_store(&l->scanning, 0);

    lib_list *old = query(l, LIB_ALBUMS, LIB_SONGS, 0, LIB_BY_ARTIST, "");
    lib_list *was = query(l, LIB_FOLDERS, LIB_SONGS, 0, LIB_BY_NAME, "");
    for (int i = 1; i < 8; i++) {                             /* out of memory: an error, and all is as before */
        atomic_store(&fail_alloc_in, i);
        int err = lib_reset(l, LIB_RESET_INDEX);
        atomic_store(&fail_alloc_in, 0);
        if (err == CORE_OK) break;
        CHECK(err == CORE_ERR_NOMEM && count(l, LIB_SONGS) == 10);
    }
    CHECK(lib_reset(l, LIB_RESET_INDEX) == CORE_OK);
    CHECK(count(l, LIB_SONGS) == 0 && count(l, LIB_ALBUMS) == 0 && count(l, LIB_RADIO) == 1);
    for (int i = 0; i < 9; i++) CHECK(lib_list_rows(l, old, i, 1, &r) == 1);      /* a list on the screen: no crash */
    CHECK(lib_list_rows(l, was, 0, 1, &r) == 1);
    lib_list_free(old);
    lib_list_free(was);
    lib_close(l);
    l = lib_open(db2, NULL);                                  /* also after a start */
    CHECK(l && count(l, LIB_SONGS) == 0);
    CHECK(lib_scan(l, roots, 1, 0) == CORE_OK && count(l, LIB_SONGS) == 10);
    id = song(l, "S1");
    CHECK(id > high);                                         /* an old id never means another song */
    lib_list *s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "S1");
    CHECK(lib_list_rows(l, s, 0, 1, &r) == 1 && r.favorite);   /* favourites and playlists stay */
    lib_list_free(s);
    s = query(l, LIB_SONGS, LIB_PLAYLISTS, pl, LIB_BY_NAME, "");
    CHECK(lib_list_count(s) == 1 && lib_list_rows(l, s, 0, 1, &r) == 1 && r.id == id);
    lib_list_free(s);

    CHECK(lib_reset(l, LIB_RESET_PLAYS) == CORE_OK && there(file) && count(l, LIB_SONGS) == 10);
    CHECK(lib_reset(l, LIB_RESET_PLAYS) == CORE_OK);          /* nothing there: fine too */
    s = query(l, LIB_SONGS, LIB_SONGS, 0, LIB_BY_NAME, "S1");
    CHECK(lib_list_rows(l, s, 0, 1, &r) == 1 && !r.favorite);
    lib_list_free(s);
    CHECK(lib_reset(l, LIB_RESET_PLAYLISTS) == CORE_OK && !there(file) && count(l, LIB_PLAYLISTS) == 1);   /* the card's stays */
    CHECK(lib_playlist_new(l, "Next") > pl);
    CHECK(lib_reset(l, LIB_RESET_ALL) == CORE_OK && count(l, LIB_SONGS) == 0);
    lib_close(l);
    l = lib_open(db2, NULL);
    CHECK(l && count(l, LIB_PLAYLISTS) == 0 && count(l, LIB_RADIO) == 1);
    for (int i = 0; i < 10; i++) { snprintf(file, sizeof file, "%s/%02d.mp3", dir, i); CHECK(there(file)); }
    CHECK(there(at(dir, "card.m3u8")) && there(at(db2, "radio.m3u8")));
    lib_close(l);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    snprintf(data, sizeof data, "%s", argv[1]);
    snprintf(music, sizeof music, "%s/music", data);
    snprintf(db, sizeof db, "%s/db", data);
    snprintf(own, sizeof own, "%s/own", data);
    snprintf(own_db, sizeof own_db, "%s/own_db", data);
    test_text();
    test_western();
    test_lengths();
    test_ids();
    test_thumbs();
    test_by_artist();
    test_spelled();
    test_trouble();
    test_tags();
    test_images();
    t_big_picture(data);
    test_library();
    test_threads();
    printf("test_library: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}

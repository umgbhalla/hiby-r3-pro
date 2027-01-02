/* bench_library.c - size and speed with many tracks. Usage: bench_library <dir> [tracks]
 * Makes tiny tagged FLAC headers: this measures the index, not the reading of real files. */
#include "lib_index.h"
#include "dsd.h"

#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

int dsd_iso_tracks(const dec_io *io, dsd_iso_track *out, int max, char album[CORE_TEXT])
{
    (void)io; (void)out; (void)max; (void)album;
    return CORE_ERR_UNSUPP;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static void put32le(lib_buf *b, uint32_t v)
{
    uint8_t p[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    lib_buf_add(b, p, 4);
}

static void make(const char *root, int n)
{
    (void)mkdir(root, 0755);
    for (int i = 0; i < n; i++) {
        int album = i / 12, artist = album / 4;
        char path[CORE_PATH], c[5][96];
        if (i % 12 == 0) {
            snprintf(path, sizeof path, "%s/Artist %03d", root, artist);
            (void)mkdir(path, 0755);
            snprintf(path, sizeof path, "%s/Artist %03d/Album %04d", root, artist, album);
            (void)mkdir(path, 0755);
        }
        snprintf(path, sizeof path, "%s/Artist %03d/Album %04d/%02d - Song number %05d.flac", root, artist, album, i % 12 + 1, i);
        snprintf(c[0], 96, "TITLE=A Song With a Usual Title %05d", i * 7919 % n);
        snprintf(c[1], 96, "ARTIST=The Artist Number %03d", artist);
        snprintf(c[2], 96, "ALBUM=Collected Recordings %04d", album);
        snprintf(c[3], 96, "TRACKNUMBER=%d", i % 12 + 1);
        snprintf(c[4], 96, "GENRE=Genre %d", artist % 20);
        lib_buf vc = {0}, f = {0};
        put32le(&vc, 0);
        put32le(&vc, 5);
        for (int k = 0; k < 5; k++) { put32le(&vc, (uint32_t)strlen(c[k])); lib_buf_str(&vc, c[k]); }
        static const uint8_t info[42] = {'f','L','a','C', 0,0,0,34, 16,0,16,0, 0,0,0,0,0,0,
                                         0x0A,0xC4,0x42,0xF0, 0x00,0xA1,0x22,0x00};
        lib_buf_add(&f, info, sizeof info);
        uint8_t h[4] = {0x84, (uint8_t)(vc.len >> 16), (uint8_t)(vc.len >> 8), (uint8_t)vc.len};
        lib_buf_add(&f, h, 4);
        lib_buf_add(&f, vc.p, vc.len);
        FILE *o = fopen(path, "wb");
        if (o) { fwrite(f.p, 1, f.len, o); fclose(o); }
        free(vc.p);
        free(f.p);
    }
}

static void timed(library *l, const char *what, lib_kind k, lib_sort sort, const char *search)
{
    lib_query q = { .kind = k, .sort = sort };
    snprintf(q.search, sizeof q.search, "%s", search);
    double t = now();
    lib_list *s = lib_query_run(l, &q);
    double q_ms = now() - t;
    lib_row rows[8];
    t = now();
    if (s) (void)lib_list_rows(l, s, 0, 8, rows);
    printf("  %-22s %6d rows  %7.1f ms, 8 rows %.2f ms\n", what, lib_list_count(s), q_ms, now() - t);
    lib_list_free(s);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    int n = argc > 2 ? atoi(argv[2]) : 20000;
    char root[CORE_PATH], db[CORE_PATH];
    (void)mkdir(argv[1], 0755);
    snprintf(root, sizeof root, "%s/tracks%d", argv[1], n);
    snprintf(db, sizeof db, "%s/db", argv[1]);
    struct stat st;
    if (stat(root, &st)) make(root, n);
    char bin[CORE_PATH + 32];
    snprintf(bin, sizeof bin, "%s/library.bin", db);
    (void)remove(bin);
    library *l = lib_open(db, NULL);
    if (!l) return 1;
    const char *roots[] = { root };
    double t = now();
    int err = lib_scan(l, roots, 1, 0);
    printf("bench %d tracks\n  first scan %.0f ms (%s)\n", n, now() - t, core_strerror(err));
    t = now();
    err = lib_scan(l, roots, 1, 0);
    printf("  rescan     %.0f ms (%s)\n", now() - t, core_strerror(err));
    const lib_index *x = l->ix;
    size_t ram = (size_t)x->n * (sizeof *x->t + sizeof *x->by_id + sizeof *x->by_path) + (size_t)x->nd * sizeof *x->d + x->slen;
    printf("  tracks %u, folders %u, record %zu B, strings %u B\n", x->n, x->nd, sizeof *x->t, x->slen);
    printf("  index in RAM %zu KiB (%zu B a track)\n", ram / 1024, x->n ? ram / x->n : 0);
    if (!stat(bin, &st)) printf("  library.bin %lld KiB\n", (long long)st.st_size / 1024);
    lib_close(l);
    t = now();
    l = lib_open(db, NULL);
    printf("  open (load) %.0f ms\n", now() - t);
    if (!l) return 1;
    timed(l, "songs", LIB_SONGS, LIB_BY_NAME, "");
    timed(l, "albums", LIB_ALBUMS, LIB_BY_NAME, "");
    timed(l, "albums by artist, year", LIB_ALBUMS, LIB_BY_ARTIST_YEAR, "");
    timed(l, "artists", LIB_ARTISTS, LIB_BY_NAME, "");
    timed(l, "folders (top)", LIB_FOLDERS, LIB_BY_NAME, "");
    timed(l, "recently added", LIB_RECENT_ADDED, LIB_BY_NAME, "");
    timed(l, "search \"title 001\"", LIB_SONGS, LIB_BY_NAME, "title 001");
    lib_close(l);
    return 0;
}

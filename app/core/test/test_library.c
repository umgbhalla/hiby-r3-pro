/* test_library.c AUDIO WORK - scan, lists, search, tags, art, lyrics, playlists, settings.
 * Owner: core-testkit. */
#include "tk.h"
#include "library.h"
#include "settings.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if HAVE_LIBRARY && HAVE_DEC

static library *lib;

static int rows(lib_kind kind, lib_kind pk, core_id parent, const char *search, lib_row *out, int max)
{
    lib_query q;
    memset(&q, 0, sizeof q);
    q.kind = kind; q.parent_kind = pk; q.parent = parent;
    snprintf(q.search, sizeof q.search, "%s", search);
    lib_list *l = lib_query_run(lib, &q);
    if (!l) return -1;
    int n = lib_list_count(l);
    int got = lib_list_rows(lib, l, 0, max, out);
    CHECK(got == (n < max ? n : max), "list kind %d: count %d, rows %d", (int)kind, n, got);
    lib_list_free(l);
    return n;
}

static const lib_row *find(const lib_row *r, int n, const char *title)
{
    for (int i = 0; i < n && i < 100; i++)
        if (!strcmp(r[i].title, title)) return &r[i];
    return NULL;
}

static void run(const char *music, const char *dir)
{
    static lib_row r[100];
    lib = lib_open(dir, NULL);
    CHECK(lib != NULL, "lib_open");
    if (!lib) return;
    const char *roots[1] = { music };
    CHECK(lib_scan(lib, roots, 1, 0) >= 0, "scan");

    int n = rows(LIB_SONGS, LIB_SONGS, 0, "", r, 100);
    CHECK(n == 13, "%d songs, want 13 (6 tagged, 4 mixed, 3 from the cue sheet)", n);
    for (int i = 0; i < n && i < 100; i++) {
        CHECK(memchr(r[i].title, 0, sizeof r[i].title) && r[i].title[0], "row %d has no title", i);
        CHECK(r[i].letter == '#' || (r[i].letter >= 'A' && r[i].letter <= 'Z'), "letter %d", r[i].letter);
        CHECK(!r[i].missing, "%s is marked missing", r[i].title);
    }
    const lib_row *first = find(r, n, "First Song");
    CHECK(first != NULL, "First Song not found");
    CHECK(find(r, n, "日本語の曲") != NULL, "UTF-8 title lost");
    CHECK(find(r, n, "Opening") && find(r, n, "Middle") && find(r, n, "Closing"), "cue tracks missing");
    core_id first_id = first ? first->id : 0;

    static lib_row a[100], s[100];
    int na = rows(LIB_ALBUMS, LIB_SONGS, 0, "", a, 100);
    const lib_row *one = find(a, na, "Album One");
    CHECK(one && one->count == 3, "Album One: %d songs", one ? one->count : -1);
    if (one) {
        int ns = rows(LIB_SONGS, LIB_ALBUMS, one->id, "", s, 100);
        CHECK(ns == 3 && !strcmp(s[0].title, "First Song") && !strcmp(s[2].title, "Third Blue Song"),
              "album is not in track order (%d songs)", ns);
    }
    na = rows(LIB_ARTISTS, LIB_SONGS, 0, "", a, 100);
    CHECK(find(a, na, "Björk") != NULL, "artist Björk not found");
    CHECK(rows(LIB_GENRES, LIB_SONGS, 0, "", a, 100) >= 2, "genres");
    CHECK(rows(LIB_FORMATS, LIB_SONGS, 0, "", a, 100) >= 3, "formats");
    CHECK(rows(LIB_FOLDERS, LIB_SONGS, 0, "", a, 100) >= 1, "folders");

    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "blue", s, 100) == 1, "search blue");
    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "BLU", s, 100) == 1, "search BLU: case");
    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "uber", s, 100) >= 2, "search uber: accents");
    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "zzzzqqq", s, 100) == 0, "search for nothing");
    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "%s%n[*", s, 100) == 0, "search with odd characters");

    lib_track t;
    CHECK(lib_get_track(lib, first_id, &t) >= 0, "get track");
    CHECK(!strcmp(t.tags.artist, "Artist A") && !strcmp(t.tags.album, "Album One") && t.tags.track_no == 1
          && t.tags.year == 2001 && !strcmp(t.tags.genre, "Rock") && !strcmp(t.tags.composer, "Composer C"),
          "tags: '%s' '%s' %d %d '%s' '%s'", t.tags.artist, t.tags.album, t.tags.track_no, t.tags.year, t.tags.genre, t.tags.composer);
    CHECK(t.tags.rg.track_cdb == -650, "replaygain %d", t.tags.rg.track_cdb);
    CHECK(t.tags.rg.track_peak >= 2040 && t.tags.rg.track_peak <= 2056, "peak %u", t.tags.rg.track_peak);
    CHECK(t.duration_ms >= 990 && t.duration_ms <= 1010, "duration %u", t.duration_ms);
    CHECK(t.fmt.rate == 44100 && t.fmt.channels == 2 && t.codec == CODEC_FLAC, "format");
    CHECK(t.has_lyrics, "lyrics flag");
    CHECK(lib_get_track(lib, 0xfffffffu, &t) < 0, "unknown id accepted");

    static lib_lyric ly[16];
    char buf[512];
    int nl = lib_lyrics(lib, first_id, ly, 16, buf, sizeof buf);
    CHECK(nl == 3 && ly[0].ms == 0 && ly[1].ms == 500 && ly[2].ms == 900 && !strcmp(buf + ly[1].text, "second line"),
          "lyrics: %d lines", nl);
    char tiny[4];
    (void)lib_lyrics(lib, first_id, ly, 1, tiny, sizeof tiny);

    uint16_t *px = malloc(64 * 64 * 2);
    if (first) {
        CHECK(first->art != 0, "no cover from cover.jpg");
        CHECK(lib_art(lib, first->art, 64, px) >= 0, "decode cover.jpg");
        CHECK(px[64 * 32 + 32] >> 11 > 25 && (px[64 * 32 + 32] & 31) < 5, "cover is not red: %04x", px[64 * 32 + 32]);
    }
    n = rows(LIB_SONGS, LIB_SONGS, 0, "With Picture", s, 100);
    CHECK(n == 2, "pictures: %d", n);
    for (int i = 0; i < n && i < 2; i++) {
        CHECK(s[i].art != 0 && lib_art(lib, s[i].art, 64, px) >= 0, "embedded picture of %s", s[i].title);
        CHECK((px[64 * 32 + 32] & 31) > 25 && px[64 * 32 + 32] >> 11 < 5, "embedded picture is not blue: %04x", px[64 * 32 + 32]);
    }
    CHECK(lib_art(lib, 0, 64, px) < 0, "art 0");
    free(px);

    /* favourites and playlists */
    CHECK(lib_set_favorite(lib, first_id, 1) >= 0, "favorite");
    CHECK(rows(LIB_FAVORITES, LIB_SONGS, 0, "", s, 100) == 1, "favorites list");
    CHECK(lib_mark_played(lib, first_id) >= 0 && rows(LIB_RECENT_PLAYED, LIB_SONGS, 0, "", s, 100) == 1, "recently played");
    int np = rows(LIB_PLAYLISTS, LIB_SONGS, 0, "", a, 100);
    const lib_row *mine = find(a, np, "mine") ? find(a, np, "mine") : find(a, np, "mine.m3u8");
    CHECK(mine != NULL, "mine.m3u8 not imported (%d playlists)", np);
    if (mine) {
        int ns = rows(LIB_SONGS, LIB_PLAYLISTS, mine->id, "", s, 100);
        int present = 0;
        for (int i = 0; i < ns && i < 100; i++) present += !s[i].missing;
        CHECK(present == 2, "playlist has %d playable songs of %d, want 2", present, ns);
    }
    core_id pl = lib_playlist_new(lib, "../../evil/name");
    CHECK(pl != 0, "playlist with an odd name");
    if (pl) {
        core_id ids[2] = { first_id, first_id };
        CHECK(lib_playlist_add(lib, pl, ids, 2) >= 0, "add");
        CHECK(lib_playlist_move(lib, pl, 0, 1) >= 0 && lib_playlist_move(lib, pl, -1, 99) < 0, "move");
        CHECK(lib_playlist_remove(lib, pl, 99) < 0 && lib_playlist_remove(lib, pl, 0) >= 0, "remove");
        char out[700];
        tk_join(out, sizeof out, dir, "export.m3u8");
        size_t len = 0;
        uint8_t *text = NULL;
        CHECK(lib_playlist_export(lib, pl, out) >= 0 && (text = tk_load(out, &len, 1 << 20)) && len > 5, "export");
        free(text);
    }
    CHECK(access("/tmp/evil", F_OK) != 0, "playlist name escaped the data folder");

    /* a rescan keeps ids; a new start loads what was saved */
    CHECK(lib_scan(lib, roots, 1, 1) >= 0, "forced rescan");
    CHECK(lib_get_track(lib, first_id, &t) >= 0 && !strcmp(t.tags.title, "First Song") && t.favorite,
          "id or favourite changed by a rescan");
    lib_close(lib);
    lib = lib_open(dir, NULL);
    CHECK(lib != NULL, "reopen");
    if (!lib) return;
    CHECK(rows(LIB_SONGS, LIB_SONGS, 0, "", s, 100) == 13, "songs after reopen");
    CHECK(rows(LIB_FAVORITES, LIB_SONGS, 0, "", s, 100) == 1, "favorites after reopen");
    lib_close(lib);
}

#if HAVE_SETTINGS
static void settings(const char *dir)
{
    char path[700];
    tk_join(path, sizeof path, dir, "settings.txt");
    const char *text = "volume=100\nvolume_max=90\nvolume_boot_max=25\nlineout=1\ngain=99\nfade_ms=-5\n"
                       "speed=abc\nunknown_key=keep me\n=\n====\nvolume_max\n";
    CHECK(!tk_save(path, text, strlen(text)), "write settings");
    CHECK(cfg_init(dir) == CORE_OK, "cfg_init");
    CHECK(cfg_get(CFG_VOLUME) == 25, "volume at start %d, want the boot cap 25", cfg_get(CFG_VOLUME));
    CHECK(cfg_get(CFG_LINEOUT) == 0, "line out survived a restart");
    CHECK(cfg_get(CFG_GAIN) == 1 && cfg_get(CFG_FADE_MS) == 0, "clamping: %d %d", cfg_get(CFG_GAIN), cfg_get(CFG_FADE_MS));
    CHECK(cfg_set(CFG_VOLUME_MAX, 1000) == 100 && cfg_set(CFG_VOLUME_MAX, -1) == 0, "cfg_set clamps");
    CHECK(cfg_describe((cfg_id)CFG_COUNT) == NULL && cfg_describe((cfg_id)-1) == NULL, "bad id");
    CHECK(cfg_flush(1) >= 0, "flush");
    cfg_close();
    size_t n = 0;
    uint8_t *saved = tk_load(path, &n, 1 << 20);
    char *z = calloc(1, n + 1);
    if (saved) memcpy(z, saved, n);
    CHECK(strstr(z, "unknown_key=keep me") != NULL, "an unknown line was dropped");
    free(z);
    free(saved);
    unlink(path);
    CHECK(cfg_init(dir) == CORE_OK && cfg_get(CFG_VOLUME) == 15 && cfg_get(CFG_VOLUME_MAX) == 70 && cfg_get(CFG_GAIN) == 0,
          "defaults without a file");
    cfg_close();
}
#endif

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s AUDIO WORK\n", argv[0]); return 2; }
    char music[700], dir[700];
    tk_join(music, sizeof music, argv[1], "lib");
    tk_join(dir, sizeof dir, argv[2], "data");
    alarm(300);
    run(music, dir);
#if HAVE_SETTINGS
    settings(argv[2]);
#else
    printf("   SKIP settings: cfg_init is not there yet\n");
    tk_fails++;
#endif
    printf("test_library: %d checks, %d failed\n", tk_checks, tk_fails);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_library: SKIP, library or decoders are not there yet\n");
    return 1;
}
#endif

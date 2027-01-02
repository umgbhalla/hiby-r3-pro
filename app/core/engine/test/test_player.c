/* test_player.c - the whole player on the host, with every real part and the WAV sink: scan, lists, play
 * an album, move on to the next one, lyrics and art, playlists, settings, save and resume.
 *   test_player <music dir> <work dir>
 * No services run in this mode (player.c), so jacks, Bluetooth, cards and the sleep fade are not covered. */
#include "player_api.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int seen[32];
static pl_event last[32];

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

static void pump(void)
{
    pl_event ev;
    while (pl_poll(&ev)) {
        seen[ev.type]++;
        last[ev.type] = ev;
        if (ev.type == PL_EV_NOTICE || ev.type == PL_EV_PLAY_ERROR) printf("  event %d id %u value %d %s\n", (int)ev.type, (unsigned)ev.id, (int)ev.value, ev.text);
    }
}

/* Waits for one more event of this type than n. */
static int wait_ev(pl_event_type t, int n, double s)
{
    double end = now() + s;
    for (;;) {
        struct pollfd p = { pl_event_fd(), POLLIN, 0 };
        pump();
        if (seen[t] > n) return 1;
        if (now() > end) return 0;
        poll(&p, 1, 50);
    }
}

static int wait_state(eng_state want, double s)
{
    double end = now() + s;
    pl_status st;
    do { pump(); pl_get_status(&st); if (st.play.state == want) return 1; usleep(2000); } while (now() < end);
    return 0;
}

static uint32_t open_list(lib_kind kind, lib_kind pk, core_id parent, const char *search, int *n)
{
    lib_query q;
    uint32_t h;
    int k = seen[PL_EV_LIST];
    memset(&q, 0, sizeof q);
    q.kind = kind; q.parent_kind = pk; q.parent = parent;
    snprintf(q.search, sizeof q.search, "%s", search);
    h = pl_list_open(&q);
    CHECK(h != 0);
    CHECK(wait_ev(PL_EV_LIST, k, 10));
    CHECK(last[PL_EV_LIST].id == h);
    *n = last[PL_EV_LIST].value;
    return h;
}

static void start(const char *music, const char *work, const char *wav)
{
    static char data[512], out[512];
    pl_config c;
    int k = seen[PL_EV_LIBRARY];
    snprintf(data, sizeof data, "%s/data/core", work);
    snprintf(out, sizeof out, "%s/%s", work, wav);
    memset(&c, 0, sizeof c);
    c.data_dir = data; c.music_dir = music; c.wav_out = out;
    CHECK(pl_init(&c) == CORE_OK);
    CHECK(pl_init(&c) == CORE_ERR_STATE);
    CHECK(wait_ev(PL_EV_LIBRARY, k, 60));
}

static void t_bad_calls(void)
{
    lib_query q;
    lib_row row;
    memset(&q, 0, sizeof q);
    q.kind = (lib_kind)99;
    CHECK(pl_list_open(&q) == 0 && pl_list_open(NULL) == 0);
    CHECK(pl_list_rows(12345, 0, 1, &row) == 0 && pl_list_letter(12345, 'A') == -1);
    pl_list_close(12345); pl_list_close(0);
    CHECK(pl_play_list(12345, 0, 0) == CORE_ERR_ARG);
    CHECK(pl_play_item((lib_kind)99, 1, 0) == CORE_ERR_ARG);
    CHECK(pl_enqueue(LIB_SONGS, 1, (pl_where)7) == CORE_ERR_ARG);
    CHECK(pl_seek(-5) == CORE_ERR_ARG && pl_queue_jump(99999) == CORE_ERR_ARG);
    CHECK(pl_screen(0) == CORE_OK && pl_screen(1) == CORE_OK);
    CHECK(pl_art(0, 64) == NULL && pl_art(1, 63) == NULL && pl_art(1, 313) == NULL);
    CHECK(pl_set_setting((cfg_id)9999, 1) == CORE_ERR_STATE && pl_setting((cfg_id)-1) == 0);
    CHECK(pl_eq_preset_name(10) == NULL && pl_eq_preset_name(-1) == NULL && pl_eq_preset_name(9) != NULL);
    CHECK(pl_power_off() == CORE_ERR_STATE);   /* nothing that touches a machine in this mode */
}

static void t_settings(void)
{
    int16_t b[CFG_EQ_BANDS], c[CFG_EQ_BANDS];
    int k = seen[PL_EV_SETTING];
    CHECK(pl_set_volume(100) == 70 && pl_set_volume(-3) == 0 && pl_set_volume(40) == 40);
    CHECK(pl_set_setting(CFG_VOLUME, 99) == 70);
    CHECK(pl_set_setting(CFG_VOLUME_MAX, 25) == 25 && pl_setting(CFG_VOLUME) == 25);
    CHECK(pl_set_setting(CFG_VOLUME_MAX, 70) == 70 && pl_setting(CFG_VOLUME) == 25);
    CHECK(pl_set_setting(CFG_EQ_PRESET, 3) == 3 && pl_eq_preset_bands(3, b) == CORE_OK);
    CHECK(pl_set_setting(CFG_EQ_B4, 55) == 55 && pl_setting(CFG_EQ_PRESET) == 0);
    CHECK(wait_ev(PL_EV_SETTING, k, 2));
    b[4] = 55;
    CHECK(pl_eq_preset_bands(0, c) == CORE_OK && !memcmp(b, c, sizeof b));
    CHECK(pl_settings_reset() == CORE_OK && pl_setting(CFG_VOLUME) == 15 && pl_setting(CFG_EQ_B4) == 0);
}

static void eq_file(const char *music, const char *name, const char *text)
{
    char p[700];
    FILE *f;
    snprintf(p, sizeof p, "%s/EQ/%s", music, name);
    if (!text) { unlink(p); return; }
    f = fopen(p, "wb");
    CHECK(f != NULL);
    if (f) { fputs(text, f); fclose(f); }
}

static int eq_look(pl_eq_file f[PL_EQ_FILES])      /* a rescan looks at the folder again */
{
    int k = seen[PL_EV_SETTING], l = seen[PL_EV_LIBRARY];
    CHECK(pl_scan(0) == CORE_OK && wait_ev(PL_EV_SETTING, k, 10) && last[PL_EV_SETTING].value == CFG_HEADPHONE_EQ);
    CHECK(wait_ev(PL_EV_LIBRARY, l, 60));
    return pl_eq_files(f, PL_EQ_FILES);
}

static void t_eq_files(const char *music)
{
    static const char good[] = "Preamp: -6.0 dB\r\nFilter 1: ON PK Fc 1000 Hz Gain 6.0 dB Q 1.00\r\n";
    pl_eq_file f[PL_EQ_FILES];
    char p[700], name[40];
    int i, k;
    int32_t id;
    snprintf(p, sizeof p, "%s/EQ", music);
    CHECK(eq_look(f) == 0);                         /* no folder */
    mkdir(p, 0755);
    eq_file(music, "Some Phones ParametricEQ.txt", good);
    eq_file(music, "broken.TXT", "Filter 1: ON PK Fc 1000 Hz Gain 60 dB Q 1\n");
    eq_file(music, "._Some Phones ParametricEQ.txt", "x");
    eq_file(music, "readme.md", "x");
    CHECK(eq_look(f) == 2 && !strcmp(f[0].name, "broken") && !f[0].ok && !strcmp(f[1].name, "Some Phones") && f[1].ok);
    id = f[1].id;
    k = seen[PL_EV_SETTING];
    CHECK(pl_set_setting(CFG_HEADPHONE_EQ, id) == id && wait_ev(PL_EV_SETTING, k, 5));
    CHECK(seen[PL_EV_NOTICE] == 0 || last[PL_EV_NOTICE].value != CORE_ERR_CORRUPT);
    k = seen[PL_EV_NOTICE];                         /* the same name, damaged now: off, and it says so */
    eq_file(music, "Some Phones ParametricEQ.txt", "Preamp: -6");
    CHECK(eq_look(f) == 2 && !f[1].ok && wait_ev(PL_EV_NOTICE, k, 5));
    k = seen[PL_EV_NOTICE];                         /* but only once */
    CHECK(eq_look(f) == 2 && !f[1].ok && (seen[PL_EV_NOTICE] == k || last[PL_EV_NOTICE].value != CORE_ERR_CORRUPT));
    eq_file(music, "Some Phones ParametricEQ.txt", NULL);
    CHECK(eq_look(f) == 1 && pl_setting(CFG_HEADPHONE_EQ) == id);   /* gone: the choice is kept for when it is back */
    for (i = 0; i < 20; i++) { snprintf(name, sizeof name, "%02d.txt", 19 - i); eq_file(music, name, good); }
    CHECK(eq_look(f) == PL_EQ_FILES && !strcmp(f[0].name, "00") && !strcmp(f[13].name, "13"));
    id = f[13].id;                                  /* the chosen one stays in the list when others push it out */
    k = seen[PL_EV_SETTING];
    CHECK(pl_set_setting(CFG_HEADPHONE_EQ, id) == id && wait_ev(PL_EV_SETTING, k, 5));
    eq_file(music, "000.txt", good);
    CHECK(eq_look(f) == PL_EQ_FILES && !strcmp(f[1].name, "000") && !strcmp(f[12].name, "11") && f[13].id == id && f[13].ok);
    eq_file(music, "000.txt", NULL);
    for (i = 0; i < 20; i++) { snprintf(name, sizeof name, "%02d.txt", i); eq_file(music, name, NULL); }
    eq_file(music, "broken.TXT", NULL); eq_file(music, "readme.md", NULL); eq_file(music, "._Some Phones ParametricEQ.txt", NULL);
    CHECK(rmdir(p) == 0);
    CHECK(pl_set_setting(CFG_HEADPHONE_EQ, 0) == 0 && eq_look(f) == 0);
}

static int wait_perfect(int want)
{
    pl_status st;
    int i;
    for (i = 0; i < 1000; i++) { pump(); pl_get_status(&st); if (st.play.bit_perfect == want) return 1; usleep(2000); }
    return 0;
}

/* With a song in the engine: each of the three reaches it. */
static void t_eq_heard(const char *music, int songs)
{
    pl_eq_file f[PL_EQ_FILES];
    char p[700];
    pl_status st;
    int i;
    for (i = 0; i < songs; i++) {                    /* one that needs no conversion */
        int k = seen[PL_EV_TRACK];
        if (pl_queue_jump(i) < 0 || !wait_ev(PL_EV_TRACK, k, 5)) continue;
        pl_pause();
        wait_state(ENG_PAUSED, 5);
        pl_get_status(&st);
        if (st.play.bit_perfect) break;
    }
    CHECK(i < songs);
    CHECK(pl_set_setting(CFG_CROSSFEED, 2) == 2 && wait_perfect(0) && pl_set_setting(CFG_CROSSFEED, 0) == 0 && wait_perfect(1));
    snprintf(p, sizeof p, "%s/EQ", music);
    mkdir(p, 0755);
    eq_file(music, "a.txt", "Filter 1: ON PK Fc 1000 Hz Gain -6.0 dB Q 1.00\n");
    CHECK(eq_look(f) == 1 && pl_set_setting(CFG_HEADPHONE_EQ, f[0].id) == f[0].id && wait_perfect(0));
    eq_file(music, "a.txt", NULL);
    CHECK(rmdir(p) == 0 && eq_look(f) == 1 && f[0].ok && !strcmp(f[0].name, "a") && wait_perfect(0));   /* the card is out: the curve stays, and its name */
    CHECK(pl_set_setting(CFG_HEADPHONE_EQ, 0) == 0 && wait_perfect(1) && eq_look(f) == 0);
}

static long file_size(const char *work, const char *name)
{
    char p[512];
    FILE *f;
    long n;
    snprintf(p, sizeof p, "%s/%s", work, name);
    f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); n = ftell(f); fclose(f);
    return n;
}

/* Puts a file of the data folder aside, and back. */
static void keep_file(const char *work, const char *name, int back)
{
    char a[600], b[600], t[8192];
    FILE *f, *g;
    size_t n;
    snprintf(a, sizeof a, "%s/data/core/%s", work, name);
    snprintf(b, sizeof b, "%s/%s.kept", work, name);
    f = fopen(back ? b : a, "rb");
    g = fopen(back ? a : b, "wb");
    CHECK(f && g);
    while (f && g && (n = fread(t, 1, sizeof t, f)) > 0) fwrite(t, 1, n, g);
    if (f) fclose(f);
    if (g) fclose(g);
}

int main(int argc, char **argv)
{
    lib_row row, rows[200];
    lib_track t;
    pl_status st;
    uint32_t h, albums;
    int n, na, i, k, got = 0;
    core_id song = 0, second;
    int64_t place;
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    start(argv[1], argv[2], "a.wav");
    t_bad_calls();
    t_settings();
    t_eq_files(argv[1]);

    h = open_list(LIB_SONGS, LIB_SONGS, 0, "", &n);
    printf("  %d songs\n", n);
    CHECK(n > 2);
    CHECK(pl_list_rows(h, 0, 200, rows) == (n < 200 ? n : 200));
    for (i = 0; i < n && i < 200; i++) {   /* every cover, while the lists work */
        if (rows[i].art) {
            k = seen[PL_EV_ART]; if (!pl_art(rows[i].art, 120)) wait_ev(PL_EV_ART, k, 5);
            k = seen[PL_EV_ART]; if (!pl_art(rows[i].art, 312)) wait_ev(PL_EV_ART, k, 5);
            CHECK(!pl_art(rows[i].art, 120) == !pl_art(rows[i].art, 312));
            if (pl_art(rows[i].art, 120)) got++;
        }
        CHECK(pl_get_track(rows[i].id, &t) == CORE_OK && t.path[0] == '/');
    }
    printf("  %d of them with a cover that decodes\n", got);

    k = seen[PL_EV_TRACK];
    CHECK(pl_play_list(h, 1, 0) == CORE_OK);
    CHECK(wait_ev(PL_EV_TRACK, k, 10));
    CHECK(last[PL_EV_TRACK].id == rows[1].id);
    pl_get_status(&st);
    CHECK(st.play.count == n);
    k = pl_queue_rows(0, 200, rows + 0);
    CHECK(k == (n < 200 ? n : 200));
    pl_list_close(h);
    CHECK(pl_list_rows(h, 0, 1, &row) == 0);

    /* queue edits */
    CHECK(pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 5));
    t_eq_heard(argv[1], n);
    k = seen[PL_EV_QUEUE];
    CHECK(pl_enqueue(LIB_SONGS, rows[0].id, PL_NEXT) == CORE_OK && wait_ev(PL_EV_QUEUE, k, 5));
    pl_get_status(&st);
    CHECK(st.play.count == n + 1);
    CHECK(pl_queue_rows(st.play.index + 1, 1, &row) == 1 && row.id == rows[0].id);
    CHECK(pl_queue_clear() == CORE_OK && wait_state(ENG_STOPPED, 5));
    CHECK(pl_play() == CORE_ERR_NOENT);

    /* albums, and on into the next one */
    albums = open_list(LIB_ALBUMS, LIB_ALBUMS, 0, "", &na);
    printf("  %d albums\n", na);
    for (i = 0; i < na; i++) { CHECK(pl_list_rows(albums, i, 1, &row) == 1); CHECK(row.kind == LIB_ALBUMS); }
    if (na > 1) {
        core_id a0, a1;
        pl_list_rows(albums, 0, 1, &row); a0 = row.id;
        pl_list_rows(albums, 1, 1, &row); a1 = row.id;
        k = seen[PL_EV_QUEUE_END];
        CHECK(pl_play_list(albums, 0, 0) == CORE_OK);
        CHECK(wait_ev(PL_EV_QUEUE_END, k, 60));
        k = seen[PL_EV_TRACK];
        for (i = 0; i < 400 && !(pl_get_track(last[PL_EV_TRACK].id, &t) == CORE_OK && t.album_id == a1); i++) { usleep(10000); pump(); }
        CHECK(a0 != a1 && t.album_id == a1);
    }
    pl_list_close(albums);

    /* playlist: new, add, play, lyrics of a song, favourite */
    k = seen[PL_EV_LIBRARY];
    CHECK(pl_playlist_new("Test one") == CORE_OK && wait_ev(PL_EV_LIBRARY, k, 5));
    song = last[PL_EV_LIBRARY].id;
    CHECK(song != 0);
    for (i = 0; i < 2; i++) { k = seen[PL_EV_LIBRARY]; CHECK(pl_playlist_add(song, LIB_SONGS, rows[i].id) == CORE_OK && wait_ev(PL_EV_LIBRARY, k, 5)); }
    h = open_list(LIB_SONGS, LIB_PLAYLISTS, song, "", &i);
    CHECK(i == 2);
    pl_list_close(h);
    k = seen[PL_EV_LIBRARY];
    CHECK(pl_set_favorite(rows[1].id, 1) == CORE_OK && wait_ev(PL_EV_LIBRARY, k, 5));
    CHECK(pl_get_track(rows[1].id, &t) == CORE_OK && t.favorite);
    k = seen[PL_EV_LYRICS];
    CHECK(pl_lyrics_load(rows[0].id) == CORE_OK && wait_ev(PL_EV_LYRICS, k, 5));

    /* save and come back: second song of the playlist, paused in the middle */
    CHECK(pl_set_repeat(ENG_REPEAT_ALL) == CORE_OK);
    CHECK(pl_play_item(LIB_PLAYLISTS, song, 0) == CORE_OK);
    CHECK(wait_state(ENG_PLAYING, 10) || wait_state(ENG_LOADING, 1));
    CHECK(pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 5));
    CHECK(pl_queue_jump(1) == CORE_OK && pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 5));
    CHECK(pl_seek(200) == CORE_OK);
    usleep(200000);
    pl_get_status(&st);
    second = st.play.id;
    place = st.play.position_ms;
    printf("  paused at index %d, %lld ms\n", (int)st.play.index, (long long)place);
    CHECK(st.play.index == 1 && second == rows[1].id);
    pl_shutdown();
    CHECK(pl_play() == CORE_ERR_STATE && pl_poll(&last[0]) == 0);
    CHECK(file_size(argv[2], "a.wav") > 100000);

    start(argv[1], argv[2], "b.wav");
    pl_get_status(&st);
    printf("  back at index %d, %lld ms\n", (int)st.play.index, (long long)st.play.position_ms);
    CHECK(st.play.state != ENG_PLAYING && st.play.count == 2 && st.play.index == 1 && st.play.id == second);
    CHECK(llabs(st.play.position_ms - place) <= 1);
    k = seen[PL_EV_TRACK];
    CHECK(pl_play() == CORE_OK && wait_ev(PL_EV_TRACK, k, 10));
    pl_shutdown();

    /* The power goes after the new queue is written and before the new place is: the new queue comes back whole. */
    keep_file(argv[2], "resume.txt", 0);
    start(argv[1], argv[2], "d.wav");
    k = seen[PL_EV_LIST];
    h = open_list(LIB_SONGS, LIB_SONGS, 0, "", &n);
    CHECK(pl_play_list(h, 1, 0) == CORE_OK);
    CHECK(wait_state(ENG_PLAYING, 10));
    CHECK(pl_pause() == CORE_OK && wait_state(ENG_PAUSED, 5));
    pl_list_close(h);
    pl_shutdown();
    keep_file(argv[2], "resume.txt", 1);
    start(argv[1], argv[2], "e.wav");
    pl_get_status(&st);
    printf("  after a loss of power between the two files: %d songs, at %d\n", (int)st.play.count, (int)st.play.index);
    CHECK(st.play.count == n && st.play.index == 1 && st.play.id == rows[1].id);
    pl_shutdown();

    start(argv[1], argv[2], "c.wav");
    {   /* a UI that does not poll for a while: the answers to its open lists must not be lost */
        lib_query q;
        uint32_t two[2];
        int answers = 0;
        pl_event ev;
        memset(&q, 0, sizeof q);
        pump();
        for (i = 0; i < 2; i++) two[i] = pl_list_open(&q);
        for (i = 0; i < 300; i++) { pl_play_item(LIB_ALBUMS, 0xfffffff0u, 0); usleep(500); }
        usleep(100000);
        for (n = 0; pl_poll(&ev); n++) if (ev.type == PL_EV_LIST && (ev.id == two[0] || ev.id == two[1])) answers++;
        printf("  %d events waited, %d list answers among them\n", n, answers);
        CHECK(n == 64 && answers == 2);
        for (i = 0; i < 2; i++) pl_list_close(two[i]);
    }

    /* hurry: everything in flight at once, then the end */
    for (i = 0; i < 40; i++) {
        lib_query q;
        memset(&q, 0, sizeof q);
        q.kind = (lib_kind)(i % LIB_KIND_COUNT);
        h = pl_list_open(&q);
        if (h && i % 3) pl_play_list(h, i, i & 1);
        pl_list_close(h);
        pl_art(rows[i % 20].art, 360);
        pl_next(); pl_scan(i % 5 == 0); pl_set_volume(i * 2);
        pl_lyrics_load(rows[i % 20].id);
        if (i % 7 == 0) pump();
        usleep(3000);
    }
    pl_shutdown();
    printf("test_player: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

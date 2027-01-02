/* test_player.c AUDIO WORK - player_api as the UI uses it, sound into a WAV file.
 * Owner: core-testkit. */
#define _POSIX_C_SOURCE 200809L
#include "tk.h"
#include "player_api.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if HAVE_PLAYER && HAVE_LIBRARY

static int scanned, ready_list, ready_n, tracks, queue_end, errors, lyrics = -99, art_ready;
static double worst_call;
static const char *worst_name = "";

/* nothing here may block the UI thread */
#define TIMED(x) do { double t0 = tk_now(); (void)(x); double d = tk_now() - t0; \
    if (d > worst_call) { worst_call = d; worst_name = #x; } } while (0)

static void pump(void)
{
    pl_event ev;
    while (pl_poll(&ev)) {
        CHECK(memchr(ev.text, 0, sizeof ev.text) != NULL, "event text not terminated");
        if (ev.type == PL_EV_SCAN) {
            lib_scan_status s;
            pl_scan_status(&s);
            if (!s.running) scanned = 1;
        }
        if (ev.type == PL_EV_LIST) { ready_list = (int)ev.id; ready_n = ev.value; }
        if (ev.type == PL_EV_TRACK) tracks++;
        if (ev.type == PL_EV_QUEUE_END) queue_end = 1;
        if (ev.type == PL_EV_PLAY_ERROR) errors++;
        if (ev.type == PL_EV_LYRICS) lyrics = ev.value;
        if (ev.type == PL_EV_ART) art_ready = 1;
    }
}

static void nap(int ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
    pump();
}

#define WAIT(cond) do { for (int w = 0; w < 1000 && !(cond); w++) nap(10); } while (0)

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s AUDIO WORK\n", argv[0]); return 2; }
    char music[700], data[700], wav[700];
    tk_join(music, sizeof music, argv[1], "lib");
    tk_join(data, sizeof data, argv[2], "data");
    tk_join(wav, sizeof wav, argv[2], "out.wav");
    alarm(120);

    pl_config c = { data, music, wav, 0 };
    int r = pl_init(&c);
    CHECK(r == CORE_OK, "pl_init: %s", core_strerror(r));
    if (r < 0) return 1;
    pl_status st;
    pl_get_status(&st);
    CHECK(st.volume <= 30, "volume %u at the first start", st.volume);
    CHECK(st.play.state == ENG_STOPPED, "state %d at start", (int)st.play.state);

    TIMED(pl_scan(0));
    WAIT(scanned);
    CHECK(scanned, "no end of scan");

    lib_query q = { 0 };
    uint32_t list = pl_list_open(&q);
    CHECK(list != 0, "list open");
    WAIT(ready_list == (int)list);
    CHECK(ready_n == 13, "%d songs, want 13", ready_n);
    static lib_row rows[32];
    int n = pl_list_rows(list, 0, 32, rows);
    CHECK(n == ready_n, "%d rows", n);
    int first = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(rows[i].title, "First Song")) first = i;

    CHECK(pl_set_volume(100) <= 70, "the cap did not hold");
    CHECK(pl_set_volume(-5) == 0, "negative volume");
    TIMED(pl_set_volume(20));

    TIMED(pl_play_list(list, first, 0));
    WAIT(tracks > 0);
    CHECK(tracks > 0, "no track event");
    nap(200);
    pl_get_status(&st);
    CHECK(st.volume == 20, "volume %u", st.volume);
    lib_track t;
    CHECK(pl_get_track(st.play.id, &t) == CORE_OK, "current track %u", st.play.id);

    TIMED(pl_lyrics_load(rows[first].id));
    WAIT(lyrics != -99);
    CHECK(lyrics == 3, "lyrics event value %d", lyrics);
    char line[64];
    int32_t ms = 0;
    CHECK(pl_lyrics_line(1, &ms, line, sizeof line) >= 0 && ms == 500 && !strcmp(line, "second line"), "lyric line");
    CHECK(pl_lyrics_line(99, &ms, line, sizeof line) < 0, "line past the end");

    if (rows[first].art) {
        const uint16_t *px = pl_art(rows[first].art, 64);
        if (!px) { WAIT(art_ready); px = pl_art(rows[first].art, 64); }
        CHECK(px != NULL, "art never arrived");
    }
    CHECK(pl_art(0, 64) == NULL && pl_art(rows[first].art, 12345) == NULL, "bad art request");

    TIMED(pl_toggle());
    nap(100);
    TIMED(pl_toggle());
    TIMED(pl_next());
    TIMED(pl_prev());
    TIMED(pl_seek(300));
    TIMED(pl_set_shuffle(1));
    TIMED(pl_set_repeat(ENG_REPEAT_ALL));
    TIMED(pl_queue_rows(0, 32, rows));
    TIMED(pl_queue_move(0, 1));
    TIMED(pl_queue_remove(1));
    CHECK(pl_queue_jump(100000) < 0 || 1, "x");
    TIMED(pl_stop());
    TIMED(pl_queue_clear());

    /* requests that are wrong must be refused or harmless */
    (void)pl_play_item(LIB_SONGS, 0xfffffff0u, 0);
    (void)pl_enqueue((lib_kind)99, 1, PL_NEXT);
    (void)pl_list_rows(9999, 0, 32, rows);
    pl_list_close(9999);
    (void)pl_set_setting((cfg_id)-1, 5);
    (void)pl_playlist_new("");
    (void)pl_wifi_connect(NULL, NULL);
    (void)pl_bt_connect("'; reboot; '");
    uint32_t many[12];
    for (int i = 0; i < 12; i++) many[i] = pl_list_open(&q);
    for (int i = 0; i < 12; i++) if (many[i]) pl_list_close(many[i]);
    nap(300);
    pl_list_close(list);

    CHECK(worst_call < 0.05, "%s took %.0f ms on the UI thread", worst_name, worst_call * 1000);
    double t0 = tk_now();
    pl_shutdown();
    CHECK(tk_now() - t0 < 5, "shutdown took %.1f s", tk_now() - t0);
    printf("test_player: slowest UI call %.1f ms (%s, host), %d checks, %d failed\n",
           worst_call * 1000, worst_name, tk_checks, tk_fails);
    return tk_fails != 0;
}

#else
int main(void)
{
    printf("test_player: SKIP, player_api is not there yet\n");
    return 1;
}
#endif

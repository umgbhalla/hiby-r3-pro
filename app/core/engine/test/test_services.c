/* test_services.c - player.c with a services part that this file plays. The sound goes to the silent sink that
 * keeps real time. What is checked: when the services ask for the sound device and the card, the player lets go
 * of both before it says so, opens nothing until it is told, and then works again.
 *   test_services <music dir> <work dir>
 * player.c is compiled with -Dout_new=t_out_new -Dout_install_guard=t_guard. */
#include "player_int.h"
#include "player_api.h"
#include "services.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static svc_hooks hk;
static svc_status stat_now;
static atomic_int released, bad_release, ejected, powered;

/* ---- the output, without a device: a mixer that remembers ---- */
static atomic_int reg_att, reg_port;
static int m_open(void **s) { *s = &reg_att; return CORE_OK; }
static int m_att(void *s, int l, int r) { (void)s; atomic_store(&reg_att, l < r ? l : r); return CORE_OK; }
static int m_port(void *s, core_port p) { (void)s; atomic_store(&reg_port, (int)p); return CORE_OK; }
static int m_filter(void *s, int c) { (void)s; (void)c; return CORE_OK; }
static void m_close(void *s) { (void)s; }
static const out_mixer_ops mixer = { m_open, m_att, m_port, m_filter, m_close };
output *t_out_new(const out_config *c);
void t_guard(void);
#undef out_new
output *out_new(const out_config *c);
output *t_out_new(const out_config *c)
{
    out_config o = *c;
    o.mixer = &mixer;
    o.test_sink = &out_sink_paced;
    return out_new(&o);
}
void t_guard(void) {}

/* ---- the services ---- */
static int busy(void)      /* does the player still hold the sound device or the card? */
{
    eng_status s;
    int scan;
    eng_get_status(pl_G.eng, &s);
    pthread_mutex_lock(&pl_G.lk); scan = pl_G.scanning; pthread_mutex_unlock(&pl_G.lk);
    return s.state == ENG_PLAYING || s.state == ENG_LOADING || scan;
}
int  svc_start(const svc_hooks *h) { hk = *h; stat_now.jacks = JACK_HEADSET; stat_now.battery = 50; return CORE_OK; }
void svc_stop(void) {}
void svc_get_status(svc_status *o) { *o = stat_now; }
int  svc_audio_released(int n) { if (busy()) bad_release++; released = n; return CORE_OK; }
int  svc_card_eject(int c) { (void)c; if (busy()) bad_release++; ejected++; return CORE_OK; }
int  svc_power_off(void) { powered++; return CORE_OK; }
int  svc_reboot(void) { return CORE_OK; }
int  svc_start_updater(void) { return CORE_OK; }
int  svc_activity(void) { return CORE_OK; }
int  svc_sleep_timer(int m) { (void)m; return CORE_OK; }
int  svc_suspend(void) { return CORE_OK; }
int  svc_set_clock(int64_t t) { (void)t; return CORE_OK; }
int  svc_led(int on) { (void)on; return CORE_OK; }
int  svc_usb_set_mode(svc_usb_mode m) { (void)m; return CORE_OK; }
int  svc_airplay(int on) { (void)on; return CORE_OK; }
int  svc_dlna(int on) { (void)on; return CORE_OK; }
static atomic_int live_opens, live_stop;
int  svc_live_open(svc_live k, decoder *d)      /* a phone's media server that says nothing for three seconds */
{
    (void)d;
    live_opens++;
    for (int i = 0; k == LIVE_DLNA && i < 300 && !live_stop; i++) usleep(10000);
    return CORE_ERR_TIMEOUT;
}
int  svc_http_open(const char *u, dec_io *o) { (void)u; (void)o; return CORE_ERR_UNSUPP; }
void svc_http_close(dec_io *io) { (void)io; }
void svc_http_cancel(dec_io *io) { (void)io; }
int  svc_bt_enable(int on) { (void)on; return CORE_OK; }
int  svc_bt_scan(int on) { (void)on; return CORE_OK; }
int  svc_bt_devices(svc_bt_device *o, int m) { (void)o; (void)m; return 0; }
int  svc_bt_pair(const char *a) { (void)a; return CORE_OK; }
int  svc_bt_connect(const char *a) { (void)a; return CORE_OK; }
int  svc_bt_disconnect(const char *a) { (void)a; return CORE_OK; }
int  svc_bt_forget(const char *a) { (void)a; return CORE_OK; }
int  svc_bt_set_codec(svc_bt_codec c) { (void)c; return CORE_OK; }
int  svc_bt_now_playing(const core_tags *t, int64_t d, int64_t p, int on) { (void)t; (void)d; (void)p; (void)on; return CORE_OK; }
int  svc_wifi_enable(int on) { (void)on; return CORE_OK; }
int  svc_wifi_scan(void) { return CORE_OK; }
int  svc_wifi_networks(svc_wifi_net *o, int m) { (void)o; (void)m; return 0; }
int  svc_wifi_connect(const char *s, const char *p) { (void)s; (void)p; return CORE_OK; }
int  svc_wifi_forget(const char *s) { (void)s; return CORE_OK; }

static void tell(svc_event_type t, int v)
{
    svc_event e;
    memset(&e, 0, sizeof e);
    e.type = t;
    e.value = v;
    hk.event(hk.ctx, &e);
}

static void jack(int bit, int on)               /* what svc_jack_set does */
{
    cfg_set(CFG_LINEOUT, 0);
    stat_now.jacks = (uint8_t)(on ? stat_now.jacks | bit : stat_now.jacks & ~bit);
    tell(SVC_EV_JACK, stat_now.jacks);
}

/* ---- the UI ---- */
static int seen[32];
static pl_event notice;
static void pump(void) { pl_event ev; while (pl_poll(&ev)) if (ev.type < 32) { seen[ev.type]++; if (ev.type == PL_EV_NOTICE) notice = ev; } }
static int playing(void) { pl_status s; pl_get_status(&s); return s.play.state == ENG_PLAYING; }
#define WAIT(cond) do { for (int w_ = 0; w_ < 2000 && !(cond); w_++) { pump(); usleep(2000); } CHECK(cond); } while (0)

int main(int argc, char **argv)
{
    char data[512];
    pl_config c;
    lib_query q;
    lib_row row;
    uint32_t h;
    int i, k, n;
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(data, sizeof data, "%s/data", argv[2]);
    memset(&c, 0, sizeof c);
    c.data_dir = data; c.music_dir = argv[1];
    CHECK(pl_init(&c) == CORE_OK);
    WAIT(seen[PL_EV_LIBRARY] > 0);
    memset(&q, 0, sizeof q);
    q.kind = LIB_ALBUMS;
    snprintf(q.search, sizeof q.search, "concert");       /* 6 s long */
    h = pl_list_open(&q);
    WAIT(seen[PL_EV_LIST] > 0);
    CHECK(pl_list_rows(h, 0, 1, &row) == 1);
    CHECK(pl_set_repeat(ENG_REPEAT_ALL) == CORE_OK);
    CHECK(pl_play_list(h, 0, 0) == CORE_OK);
    WAIT(playing());

    /* asked for the device while it plays */
    tell(SVC_EV_RELEASE_AUDIO, 7);
    CHECK(pl_play() == CORE_ERR_BUSY && pl_next() == CORE_ERR_BUSY && pl_seek(100) == CORE_ERR_BUSY && pl_queue_jump(0) == CORE_ERR_BUSY);
    WAIT(released == 7);
    (void)pl_play_list(h, 0, 0);                          /* goes through the worker */
    (void)pl_play_item(LIB_ALBUMS, row.id, 0);
    pl_set_volume(20);
    for (i = 0; i < 100; i++) { pump(); if (busy()) break; usleep(3000); }
    CHECK(i == 100);
    k = seen[PL_EV_LIBRARY];
    CHECK(pl_scan(1) == CORE_OK);
    usleep(100000); pump();
    CHECK(!busy() && seen[PL_EV_LIBRARY] == k);
    tell(SVC_EV_RESUMED, 0);
    WAIT(seen[PL_EV_LIBRARY] > k);                        /* the scan that was kept waiting */
    CHECK(!playing());                                    /* sound never comes back by itself */
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());

    /* the same at every moment of a scan, and with somebody pressing keys */
    for (n = 100; n < 160; n++) {
        pl_scan(1);
        if (n & 1) pl_scan(1);
        pl_play();
        usleep((unsigned)(n * 7919 % 9000));
        tell(SVC_EV_RELEASE_AUDIO, n);
        pl_toggle(); pl_next(); pl_scan(1);
        WAIT(released == n);
        CHECK(!busy());
        pl_play();
        tell(SVC_EV_RESUMED, 0);
    }
    CHECK(bad_release == 0);
    WAIT(!busy() || playing());
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());

    /* the plug is pulled */
    stat_now.jacks = 0;
    tell(SVC_EV_JACK, 0);
    WAIT(!playing());
    stat_now.jacks = JACK_HEADSET;
    tell(SVC_EV_JACK, JACK_HEADSET);
    usleep(200000);
    CHECK(!playing());

    /* Line out is full level for an amplifier. Chosen with nothing in the socket, it would wait for the next plug,
     * and that may be headphones: it is refused, and a plug that comes in starts as headphones. */
    {
        pl_status s;
        int quiet;
        pl_set_volume(10);
        jack(JACK_HEADSET, 0);
        usleep(200000);
        k = seen[PL_EV_NOTICE];
        CHECK(pl_set_setting(CFG_LINEOUT, 1) == 0);
        (void)pl_output(PORT_LINEOUT);
        WAIT(seen[PL_EV_NOTICE] > k);
        CHECK(cfg_get(CFG_LINEOUT) == 0);
        CHECK(pl_play() == CORE_OK);
        WAIT(playing());
        jack(JACK_HEADSET, 1);
        usleep(600000); pump();
        pl_get_status(&s);
        quiet = out_volume_att(10, cfg_get(CFG_GAIN));
        CHECK(s.port == PORT_HEADPHONE && reg_port == PORT_HEADPHONE && reg_att >= quiet);
        /* with the cable in it is there, until the plug moves */
        CHECK(pl_set_setting(CFG_LINEOUT, 1) == 1);
        WAIT(reg_port == PORT_LINEOUT);
        pl_get_status(&s);
        CHECK(s.port == PORT_LINEOUT && s.volume_fixed);
        jack(JACK_HEADSET, 0);
        jack(JACK_HEADSET, 1);
        WAIT(reg_port == PORT_HEADPHONE);
        CHECK(cfg_get(CFG_LINEOUT) == 0);
        CHECK(pl_play() == CORE_OK);
        WAIT(playing());
        usleep(600000);
        CHECK(reg_port == PORT_HEADPHONE && reg_att >= quiet);
    }

    /* a media server that hangs: the volume still goes down, and pause still works */
    tell(SVC_EV_LIVE, LIVE_DLNA);
    WAIT(live_opens == 1);
    k = out_volume_att(5, cfg_get(CFG_GAIN));
    pl_set_volume(5);
    for (i = 0; i < 50 && reg_att < k; i++) usleep(10000);
    CHECK(i < 50);
    CHECK(pl_pause() == CORE_OK);
    for (i = 0; i < 50 && playing(); i++) usleep(10000);
    CHECK(i < 50);
    tell(SVC_EV_LIVE, LIVE_NONE);
    usleep(50000);
    live_stop = 1;

    /* export without a card: a folder of that name is there, but in the player's own small memory */
    {
        char keep[sizeof pl_G.music];
        memcpy(keep, pl_G.music, sizeof keep);
        k = seen[PL_EV_LIBRARY];
        CHECK(pl_playlist_new("Out") == CORE_OK);
        WAIT(seen[PL_EV_LIBRARY] > k);
        memset(&q, 0, sizeof q);
        q.kind = LIB_PLAYLISTS;
        k = seen[PL_EV_LIST];
        uint32_t p = pl_list_open(&q);
        WAIT(seen[PL_EV_LIST] > k);
        CHECK(pl_list_rows(p, 0, 1, &row) == 1);
        pl_list_close(p);
        pl_G.music[0] = 0;
        CHECK(pl_playlist_export(row.id) == CORE_OK);
        WAIT(notice.type == PL_EV_NOTICE && notice.id == row.id);
        CHECK(notice.value == CORE_ERR_NOENT);
        memcpy(pl_G.music, keep, sizeof keep);
    }

    /* eject in the middle of a scan */
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    pl_scan(1);
    CHECK(pl_card_eject(0) == CORE_OK);
    WAIT(ejected == 1);
    CHECK(bad_release == 0);

    /* power off, and a UI that does not look for a while: the event must still be there */
    (void)pl_play();
    tell(SVC_EV_POWER_OFF, 1);
    for (i = 0; i < 200; i++) { pl_event_out(PL_EV_NOTICE, 0, i, "noise"); pl_event_out(PL_EV_PLAY_ERROR, 1, i, NULL); }
    usleep(300000);
    WAIT(seen[PL_EV_POWER_OFF] == 1);
    WAIT(released == 0);
    CHECK(bad_release == 0);
    WAIT(!playing());
    pl_list_close(h);
    pl_shutdown();
    printf("test_services: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

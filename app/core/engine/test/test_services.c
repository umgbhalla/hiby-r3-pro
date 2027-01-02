/* test_services.c - player.c with a services part that this file plays. The sound goes to the silent sink that
 * keeps real time. What is checked: when the services ask for the sound device and the card, the player lets go
 * of both before it says so, opens nothing until it is told, and then works again.
 *   test_services <music dir> <work dir>
 * player.c is compiled with -Dout_new=t_out_new -Dout_install_guard=t_guard. */
#include "player_int.h"
#include "player_api.h"
#include "services.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static svc_hooks hk;
static svc_status stat_now;
static atomic_int released, bad_release, ejected, powered;

/* ---- the output, without a device: a mixer that remembers ---- */
static atomic_int reg_att, reg_port;
/* and a judge of the order stop, switch, volume, play. The sink tells whether it runs and what is in the samples. */
static atomic_int running, switches, bad_switch, bad_start, too_loud, heard, heard_line, port_fails, sink_fails;
static int m_open(void **s) { *s = &reg_att; return CORE_OK; }
static int m_att(void *s, int l, int r) { (void)s; atomic_store(&reg_att, l < r ? l : r); return CORE_OK; }
static int m_port(void *s, core_port p)
{
    (void)s;
    switches++;
    if (running || reg_att != OUT_ATT_QUIET) bad_switch++;
    if (port_fails == (int)p) return CORE_ERR_IO;
    atomic_store(&reg_port, (int)p);
    atomic_store(&reg_att, 0);          /* as bad as the chip can be: after a switch it is at its loudest */
    return CORE_OK;
}
static int m_filter(void *s, int c) { (void)s; (void)c; return CORE_OK; }
static void m_close(void *s) { (void)s; }
static const out_mixer_ops mixer = { m_open, m_att, m_port, m_filter, m_close };

static int w_open(void **s, const char *t) { return out_sink_paced.open(s, t); }
static int w_configure(void *s, out_params *p) { return sink_fails == reg_port ? CORE_ERR_IO : out_sink_paced.configure(s, p); }
static int w_write(void *s, const void *f, int n)
{
    const int32_t *v = f;
    int r, i, att = out_volume_att(cfg_get(CFG_VOLUME), cfg_get(CFG_GAIN)), reg = reg_att, port = reg_port;
    int digital = port == PORT_SPDIF || port == PORT_USB_DAC || port == PORT_BLUETOOTH;
    double top = digital ? 2147483648.0 * pow(10.0, -att / 40.0) * 1.05 + 65536.0 : 0;
    if (!running && reg != OUT_ATT_QUIET) bad_start++;
    running = 1;
    r = out_sink_paced.write(s, f, n);
    for (i = 0; i < 2 * r; i++) {
        if (!v[i]) continue;
        heard++;
        heard_line += port == PORT_LINEOUT;
        if (digital ? reg != OUT_ATT_QUIET || fabs((double)v[i]) > top : port != PORT_LINEOUT && reg < att) { too_loud++; break; }
    }
    if (r < 0) running = 0;
    return r;
}
static int w_delay(void *s) { return out_sink_paced.delay(s); }
static int w_drop(void *s) { int r = out_sink_paced.drop(s); running = 0; return r; }
static int w_drain(void *s) { int r = out_sink_paced.drain(s); running = 0; return r; }
static void w_close(void *s) { running = 0; out_sink_paced.close(s); }
static const out_sink_ops sink = { "judge", w_open, w_configure, w_write, w_delay, w_drop, w_drain, w_close };
output *t_out_new(const out_config *c);
void t_guard(void);
#undef out_new
output *out_new(const out_config *c);
output *t_out_new(const out_config *c)
{
    out_config o = *c;
    o.mixer = &mixer;
    o.test_sink = &sink;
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
static atomic_int live_opens, live_stop, live_good;
static int  lv_read(void *s, void *to, int n)
{
    int32_t *o = to;
    (void)s;
    if (n > 441) n = 441;
    for (int i = 0; i < n * 2; i++) o[i] = i & 32 ? 0x10000000 : -0x10000000;
    usleep(5000);
    return n;
}
static int  lv_seek(void *s, int64_t f) { (void)s; (void)f; return CORE_ERR_UNSUPP; }
static void lv_close(void *s) { (void)s; }
static const dec_ops lv_ops = { "live", NULL, NULL, lv_read, lv_seek, lv_close };
/* A phone's media server that says nothing for three seconds. live_good: 0.3 s, and then there is music. */
int  svc_live_open(svc_live k, decoder *d)
{
    live_opens++;
    for (int i = 0; k == LIVE_DLNA && i < (live_good ? 30 : 300) && !live_stop; i++) usleep(10000);
    if (!live_good) return CORE_ERR_TIMEOUT;
    memset(d, 0, sizeof *d);
    d->ops = &lv_ops;
    d->info.fmt.rate = 44100; d->info.fmt.channels = 2; d->info.fmt.bits = 16; d->info.fmt.sample = SAMPLE_S32;
    d->info.frames = -1;
    return CORE_OK;
}
void svc_live_get(svc_live k, svc_live_info *o) { (void)k; memset(o, 0, sizeof *o); }
int  svc_live_seek(svc_live k, int64_t ms) { (void)k; (void)ms; return CORE_ERR_STATE; }
int  svc_live_pause(svc_live k, int on) { (void)k; (void)on; return CORE_ERR_STATE; }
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
static atomic_int forgot_all;
int  svc_wifi_forget_all(void) { forgot_all++; return CORE_OK; }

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
static pl_event notice, named;                   /* the last one, and the last that names something */
static pl_event outs[16];                        /* the last answers to pl_output */
static int outs_n;
static void pump(void)
{
    pl_event ev;
    while (pl_poll(&ev)) {
        if (ev.type >= 32) continue;
        seen[ev.type]++;
        if (ev.type == PL_EV_NOTICE) { notice = ev; if (ev.id) named = ev; }
        if (ev.type == PL_EV_OUTPUT) outs[outs_n++ & 15] = ev;
    }
}
static int playing(void) { pl_status s; pl_get_status(&s); return s.play.state == ENG_PLAYING; }
#define WAIT(cond) do { for (int w_ = 0; w_ < 2000 && !(cond); w_++) { pump(); usleep(2000); } CHECK(cond); } while (0)

static pl_output_status out_now(void) { pl_output_status s; pl_get_output(&s); return s; }
static core_port port_now(void) { pl_status s; pl_get_status(&s); return s.port; }

/* Asks for a port and waits for the answer: "working" first, then one more, and the status says the same. */
static void choose(core_port p, int want)
{
    int n;
    pump();
    n = outs_n;
    CHECK(pl_output(p) == CORE_OK);
    CHECK(out_now().wanted == p && out_now().state != PL_OUT_IDLE);
    WAIT(out_now().state != PL_OUT_WORKING);
    WAIT(outs_n >= n + 2);
    CHECK(outs_n == n + 2);
    CHECK(outs[n & 15].id == (uint32_t)p && outs[n & 15].value == PL_OUT_WORKING);
    CHECK(outs[(n + 1) & 15].id == (uint32_t)p && outs[(n + 1) & 15].value == (want ? want : PL_OUT_DONE));
    CHECK(out_now().state == (want ? PL_OUT_FAILED : PL_OUT_DONE) && out_now().error == want);
    CHECK(out_now().port == port_now());
}

/* What was asked for before the line out was chosen does not begin to play there, whenever it gets ready.
 * list: songs. Music plays on headphones when this begins and when it ends. */
static void test_line(uint32_t list)
{
    eng_status s;
    int i, k;
    for (i = 0; i < 12; i++) {                            /* a song tapped just before, with the worker at every speed */
        heard_line = 0;
        CHECK(pl_play_list(list, 0, 0) == CORE_OK);
        if (i & 3) usleep((unsigned)(i * 700));
        choose(PORT_LINEOUT, 0);
        for (k = 0; k < 60; k++) { pump(); usleep(5000); }
        CHECK(heard_line == 0 && !playing() && port_now() == PORT_LINEOUT);
        CHECK(pl_play() == CORE_OK);                      /* a hand on play */
        WAIT(playing() && heard_line > 0);
        if (i == 5) {                                     /* a song chosen after it plays too */
            CHECK(pl_pause() == CORE_OK);
            WAIT(!playing());
            CHECK(pl_play_list(list, 0, 0) == CORE_OK);
            WAIT(playing());
        }
        choose(PORT_HEADPHONE, 0);
        CHECK(pl_play() == CORE_OK);
        WAIT(playing());
    }
    /* a phone whose server is slow: loaded, silent, and it plays after play */
    live_good = 1;
    heard_line = 0;
    k = live_opens;
    tell(SVC_EV_LIVE, LIVE_DLNA);
    WAIT(live_opens > k);
    choose(PORT_LINEOUT, 0);
    for (k = 0; k < 2000; k++) { pump(); eng_get_status(pl_G.eng, &s); if (s.live == LIVE_DLNA) break; usleep(2000); }
    CHECK(s.live == LIVE_DLNA);
    for (k = 0; k < 100; k++) { pump(); usleep(5000); }
    CHECK(heard_line == 0 && !playing());
    CHECK(pl_play() == CORE_OK);
    WAIT(playing() && heard_line > 0);
    /* a song tapped while the phone plays, and line out right after: silent, and play begins the song */
    choose(PORT_HEADPHONE, 0);
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    heard_line = 0;
    CHECK(pl_play_list(list, 0, 0) == CORE_OK);
    choose(PORT_LINEOUT, 0);
    for (k = 0; k < 60; k++) { pump(); usleep(5000); }
    eng_get_status(pl_G.eng, &s);
    CHECK(heard_line == 0 && !playing() && s.live == LIVE_NONE);
    CHECK(pl_play() == CORE_OK);
    WAIT(playing() && heard_line > 0);
    eng_get_status(pl_G.eng, &s);
    CHECK(s.live == LIVE_NONE && s.count > 0);
    /* one that is announced while line out is in use plays: somebody has just asked for it */
    CHECK(pl_pause() == CORE_OK);
    WAIT(!playing());
    tell(SVC_EV_LIVE, LIVE_DLNA);
    WAIT(playing());
    choose(PORT_HEADPHONE, 0);
    live_good = 0;
    CHECK(pl_stop() == CORE_OK);                          /* ends the source */
    eng_sync(pl_G.eng, 2500);
    CHECK(pl_play_list(list, 0, 0) == CORE_OK);
    WAIT(playing());
}

/* DoP cannot be made quieter, so a volume key sends the route once more. It may not undo a move that is on its way.
 * list: one DSD song, and it plays on headphones. */
static void test_dop(uint32_t list)
{
    int i, dop = 0, astray = 0, loud = too_loud, gain = cfg_get(CFG_GAIN);
    pl_status s;
    jack(JACK_SPDIF, 1);
    pl_set_setting(CFG_DSD_MODE, 1);
    pl_set_setting(CFG_GAIN, 1);
    pl_set_setting(CFG_VOLUME_MAX, 100);
    CHECK(pl_play_list(list, 0, 0) == CORE_OK);
    for (i = 0; i < 30; i++) {
        pl_set_volume(100);
        choose(PORT_SPDIF, 0);
        CHECK(pl_play() == CORE_OK);
        WAIT(playing());
        pl_get_status(&s);
        dop += s.play.out == OUT_DOP;
        CHECK(pl_output(PORT_HEADPHONE) == CORE_OK);
        if (i % 3) usleep((unsigned)(i * 137));
        pl_set_volume(60);
        WAIT(out_now().state == PL_OUT_DONE);
        for (int k = 0; k < 20; k++) { pump(); usleep(5000); }
        astray += port_now() != PORT_HEADPHONE || reg_port != PORT_HEADPHONE;
    }
    CHECK(dop == 30 && astray == 0);
    pl_set_setting(CFG_DSD_MODE, 0);
    pl_set_setting(CFG_GAIN, gain);
    pl_set_volume(10);
    usleep(300000);
    too_loud = loud;                                      /* that judge looks at the volume of now only, and it jumps here */
    jack(JACK_SPDIF, 0);
    printf("line out and DoP: done\n");
}

/* Music plays on headphones at volume 10 when this begins and when it ends. */
static void test_outputs(void)
{
    static const core_port tour[] = { PORT_BALANCED, PORT_SPDIF, PORT_HEADPHONE, PORT_SPDIF, PORT_BALANCED, PORT_HEADPHONE };
    unsigned i;
    int n, k;
    jack(JACK_BALANCED, 1);
    jack(JACK_SPDIF, 1);
    WAIT(port_now() == PORT_BALANCED && reg_port == PORT_BALANCED);      /* by itself: told at once, done a little later */
    WAIT(playing());
    CHECK(out_now().port == PORT_BALANCED);
    for (i = 0; i < sizeof tour / sizeof *tour; i++) {
        choose(tour[i], 0);
        CHECK(port_now() == tour[i] && reg_port == (int)tour[i] && playing());
        n = heard;
        WAIT(heard > n);
        if (tour[i] != PORT_SPDIF) WAIT(reg_att == out_volume_att(10, cfg_get(CFG_GAIN)));
        else CHECK(reg_att == OUT_ATT_QUIET);
    }
    /* there already: done, and the music is not cut */
    n = switches;
    choose(PORT_HEADPHONE, 0);
    CHECK(switches == n && playing());
    /* not plugged in: refused, nothing changes */
    k = seen[PL_EV_PORT];
    choose(PORT_USB_DAC, CORE_ERR_NOENT);
    choose(PORT_BLUETOOTH, CORE_ERR_NOENT);
    CHECK(switches == n && playing() && port_now() == PORT_HEADPHONE && seen[PL_EV_PORT] == k);
    /* line out is full level: it waits for a hand on play */
    choose(PORT_LINEOUT, 0);
    CHECK(port_now() == PORT_LINEOUT && cfg_get(CFG_LINEOUT) == 1 && !playing());
    choose(PORT_HEADPHONE, 0);
    CHECK(port_now() == PORT_HEADPHONE && cfg_get(CFG_LINEOUT) == 0 && !playing());
    /* while paused: moved, and it stays paused */
    choose(PORT_BALANCED, 0);
    choose(PORT_HEADPHONE, 0);
    CHECK(!playing() && reg_port == PORT_HEADPHONE);
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    /* three taps in one breath: one answer, for the last */
    pump();
    n = outs_n;
    CHECK(pl_output(PORT_BALANCED) == CORE_OK && pl_output(PORT_SPDIF) == CORE_OK && pl_output(PORT_BALANCED) == CORE_OK);
    WAIT(out_now().state == PL_OUT_DONE);
    WAIT(outs_n >= n + 4);
    usleep(300000); pump();
    CHECK(outs_n == n + 4 && outs[(n + 3) & 15].id == PORT_BALANCED && outs[(n + 3) & 15].value == PL_OUT_DONE);
    CHECK(port_now() == PORT_BALANCED && reg_port == PORT_BALANCED && playing());
    choose(PORT_HEADPHONE, 0);
    /* the switch itself fails, then the stream behind it: back where it was, and silent until somebody presses play */
    port_fails = PORT_BALANCED;
    choose(PORT_BALANCED, CORE_ERR_IO);
    port_fails = -1;
    WAIT(reg_port == PORT_HEADPHONE && reg_att == OUT_ATT_QUIET);
    CHECK(port_now() == PORT_HEADPHONE && !playing());
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    sink_fails = PORT_SPDIF;
    choose(PORT_SPDIF, CORE_ERR_IO);
    sink_fails = -1;
    CHECK(port_now() == PORT_HEADPHONE && !playing());
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    CHECK(reg_port == PORT_HEADPHONE);
    /* the plug goes while it works */
    CHECK(pl_output(PORT_BALANCED) == CORE_OK);
    jack(JACK_BALANCED, 0);
    WAIT(out_now().state != PL_OUT_WORKING);
    WAIT(port_now() != PORT_BALANCED);
    jack(JACK_BALANCED, 1);
    /* USB has the device */
    n = released;
    tell(SVC_EV_RELEASE_AUDIO, n + 1);
    CHECK(pl_output(PORT_HEADPHONE) == CORE_ERR_BUSY);
    WAIT(released == n + 1);
    tell(SVC_EV_RESUMED, 0);
    /* anything, in any order */
    srand(7);
    for (i = 0; i < 120; i++) {
        int a = rand() % 10;
        if (a < 5) (void)pl_output((core_port[]){ PORT_OFF, PORT_HEADPHONE, PORT_BALANCED, PORT_SPDIF, PORT_LINEOUT }[a]);
        else if (a == 5) (void)pl_toggle();
        else if (a == 6) jack(JACK_BALANCED, rand() & 1);
        else if (a == 7) jack(JACK_SPDIF, rand() & 1);
        else if (a == 8) port_fails = rand() & 1 ? PORT_BALANCED : -1;
        else (void)pl_play();
        pump();
        usleep((unsigned)(rand() % (i & 8 ? 300000 : 20000)));
    }
    port_fails = -1;
    WAIT(out_now().state != PL_OUT_WORKING);
    jack(JACK_BALANCED, 0);
    jack(JACK_SPDIF, 0);
    choose(PORT_OFF, 0);
    WAIT(port_now() == PORT_HEADPHONE);
    CHECK(pl_play() == CORE_OK);
    WAIT(playing() && reg_port == PORT_HEADPHONE);
    printf("outputs: %d switches, %d samples; wrong order %d, started loud %d, too loud %d\n", switches, heard, bad_switch, bad_start, too_loud);
    CHECK(bad_switch == 0 && bad_start == 0 && too_loud == 0 && switches > 20 && heard > 1000);
}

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
    port_fails = sink_fails = -1;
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
    WAIT(pl_G.lent == 0);                                 /* the order for the port is out: a play comes after it */

    /* "resumed" that found the message queue full: nothing plays before it is done, and it is done all the same */
    tell(SVC_EV_RELEASE_AUDIO, 777);
    WAIT(released == 777);
    k = seen[PL_EV_LIBRARY];
    CHECK(pl_scan(1) == CORE_OK);                         /* has to wait */
    pthread_mutex_lock(&pl_G.lk);
    pl_G.lent = 2;
    pthread_mutex_unlock(&pl_G.lk);
    pl_todo(DO_RESUMED);
    WAIT(pl_G.lent == 0 && seen[PL_EV_LIBRARY] > k);
    WAIT(!busy() || playing());
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());

    /* may the device sleep? Only in the dark, in silence, without a scan, also one that waits for its turn */
    CHECK(hk.busy(hk.ctx) == 1);
    CHECK(pl_screen(0) == CORE_OK);
    CHECK(hk.busy(hk.ctx) == 1);                          /* music in the dark */
    CHECK(pl_pause() == CORE_OK);
    WAIT(!hk.busy(hk.ctx));
    CHECK(pl_screen(1) == CORE_OK && hk.busy(hk.ctx) == 1);
    CHECK(pl_screen(0) == CORE_OK && hk.busy(hk.ctx) == 0);
    tell(SVC_EV_RELEASE_AUDIO, 200);
    WAIT(released == 200);
    CHECK(hk.busy(hk.ctx) == 0);                          /* the last look comes now */
    CHECK(pl_scan(1) == CORE_OK && hk.busy(hk.ctx) == 1);
    n = switches;
    tell(SVC_EV_RESUMED, 0);
    WAIT(switches > n);                                   /* the port is written again: that starts the audio clock */
    CHECK(reg_att == OUT_ATT_QUIET && !playing());
    WAIT(!hk.busy(hk.ctx));                               /* the scan that waited has run */
    CHECK(pl_screen(1) == CORE_OK);
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    CHECK(bad_switch == 0 && bad_start == 0);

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
        WAIT(out_now().state == PL_OUT_FAILED && out_now().error == CORE_ERR_STATE);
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

    test_outputs();
    test_line(h);
    {
        uint32_t d;
        memset(&q, 0, sizeof q);
        q.kind = LIB_SONGS;
        snprintf(q.search, sizeof q.search, "dsd tone");
        k = seen[PL_EV_LIST];
        d = pl_list_open(&q);
        WAIT(seen[PL_EV_LIST] > k);
        CHECK(pl_list_rows(d, 0, 1, &row) == 1);
        test_dop(d);
        pl_list_close(d);
        CHECK(pl_play_list(h, 0, 0) == CORE_OK);
        WAIT(playing());
    }

    /* a media server that hangs: the volume still goes down, and pause still works */
    n = live_opens;
    tell(SVC_EV_LIVE, LIVE_DLNA);
    WAIT(live_opens == n + 1);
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
        WAIT(named.id == row.id);
        CHECK(named.value == CORE_ERR_NOENT);
        memcpy(pl_G.music, keep, sizeof keep);
    }

    /* eject in the middle of a scan */
    CHECK(pl_play() == CORE_OK);
    WAIT(playing());
    pl_scan(1);
    CHECK(pl_card_eject(0) == CORE_OK);
    WAIT(ejected == 1);
    CHECK(bad_release == 0);

    /* resets: networks are the services' work. The library is empty for a moment, then a scan finds it all again */
    CHECK(pl_reset_networks() == CORE_OK && forgot_all == 1);
    CHECK(pl_reset_library(0) == CORE_ERR_ARG && pl_reset_library(LIB_RESET_ALL + 1) == CORE_ERR_ARG);
    WAIT(!busy() || playing());
    tell(SVC_EV_RESUMED, 0);
    for (n = 0; n < 3; n++) {                              /* also in the middle of a scan */
        core_id before = row.id;
        pl_list_close(h);
        if (n) pl_scan(1);
        usleep((unsigned)n * 3000);
        notice.value = 1;
        k = seen[PL_EV_LIBRARY];
        CHECK(pl_reset_library(n == 1 ? LIB_RESET_INDEX : LIB_RESET_ALL) == CORE_OK);
        WAIT(notice.value == CORE_OK && !strcmp(notice.text, "Library reset"));
        WAIT(seen[PL_EV_LIBRARY] >= k + 2 && !busy());
        { pl_status s; pl_get_status(&s); CHECK(s.play.count == 0 && !playing()); }
        memset(&q, 0, sizeof q);
        q.kind = LIB_SONGS;
        k = seen[PL_EV_LIST];
        h = pl_list_open(&q);
        WAIT(seen[PL_EV_LIST] > k);
        CHECK(pl_list_rows(h, 0, 1, &row) == 1 && row.id != before);
        CHECK(cfg_get(CFG_VOLUME) == 5);                    /* settings stay */
        CHECK(pl_play_list(h, 0, 0) == CORE_OK);
        WAIT(playing());
    }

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

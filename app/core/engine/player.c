/* player.c - player_api.h: joins engine, output, library, settings and services.
 *
 * Who calls what:
 *   UI thread       every pl_ function. Copies data, or posts to one of the others
 *   control thread  everything that may block and concerns sound: ports, volume, live sources, power
 *   worker thread   everything that may block and concerns files (player_work.c)
 *   live helper     waits for the server of a DLNA track, and only lives as long as that
 * Engine and services report through hooks on their own threads. A hook only takes pl_G.lk, and
 * nobody holds pl_G.lk while calling into another part. The exceptions only post or set a
 * flag and never call back: engine transport (pl_start), lib_scan_cancel and lib_scan_arm.
 *
 * Another output (pl_output), and who keeps the order. 0 is the loudest volume of the chip, so the two ports
 * never meet with sound on:
 *   control thread  choose the port, post the route
 *   engine          park the audio thread; out_halt: volume 255, stream stopped
 *   out_route       255, switch the port, 255, work out the volume for the new port
 *   engine          ENG_EV_ROUTED, then the audio thread starts again
 *   out_start       255, silence, wait, up to the volume in steps, fade the music in
 *   control thread  the engine plays (or stayed paused): done. An error on the way: failed, old port again */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "player_int.h"
#include "../output/out_extra.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

pl_state pl_G;
#define G pl_G

#define KEY_STEP     2        /* volume, for a key on a headset or a remote */
#define FADE_STEPS   50       /* sleep timer: 10 s from the volume in use to silence */
#define FADE_STEP_MS 200
#define OUTPUT_MS    4500     /* a new output has this long to play. A failed start is tried again after 1 s */
#define ALIVE_MS     30000    /* while playing, tell the services so: they switch off when idle */

static void lock(void)   { pthread_mutex_lock(&G.lk); }
static void unlock(void) { pthread_mutex_unlock(&G.lk); }

/* ======== events for the UI ======== */

/* Says "look again": one of these in the queue is as good as ten. */
static int is_hint(pl_event_type t)
{
    return t == PL_EV_QUEUE || t == PL_EV_SCAN || t == PL_EV_SERVICES || t == PL_EV_BT_LIST || t == PL_EV_WIFI_LIST || t == PL_EV_POWER_OFF;
}

static void ev_drop(int i)
{
    memmove(&G.ev[i], &G.ev[i + 1], (size_t)(G.ev_n - i - 1) * sizeof G.ev[0]);
    G.ev_n--;
}

static pl_list *find_list(uint32_t h)
{
    pl_list *s = &G.list[h % PL_LISTS];
    return h && s->handle == h && !s->closed ? s : NULL;
}

/* 0: nobody says this again. An open list answers once, and power goes once. There are at most
 * PL_LISTS + 1 of them, so a full queue always has others. */
static int can_drop(const pl_event *e)
{
    return e->type != PL_EV_POWER_OFF && (e->type != PL_EV_LIST || !find_list(e->id));
}

/* Full: an answer for a closed list goes, else the oldest event of the same type, else the oldest. */
static void ev_room(pl_event_type t)
{
    int i, pass;
    if (G.ev_n < PL_EVENTS) return;
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < G.ev_n; i++)
            if (can_drop(&G.ev[i]) && (pass == 2 || G.ev[i].type == (pass ? t : PL_EV_LIST))) { ev_drop(i); return; }
    ev_drop(0);
}

static void ev_put(pl_event_type t, uint32_t id, int32_t value, const char *text)    /* lk held */
{
    pl_event *e;
    int i;
    if (is_hint(t))
        for (i = 0; i < G.ev_n; i++) if (G.ev[i].type == t) return;
    ev_room(t);
    e = &G.ev[G.ev_n++];
    memset(e, 0, sizeof *e);
    e->type = t;
    e->id = id;
    e->value = value;
    if (text) snprintf(e->text, sizeof e->text, "%s", text);
    if (!G.fd_full && G.fd[1] >= 0 && write(G.fd[1], "", 1) == 1) G.fd_full = 1;
}

void pl_event_out(pl_event_type t, uint32_t id, int32_t value, const char *text)
{
    lock();
    ev_put(t, id, value, text);
    unlock();
}

int pl_poll(pl_event *ev)
{
    int have;
    char c;
    if (!ev || !G.up) return 0;
    lock();
    G.polls++;
    have = G.ev_n > 0;
    if (have) { *ev = G.ev[0]; ev_drop(0); }
    if (!G.ev_n && G.fd_full && read(G.fd[0], &c, 1) == 1) G.fd_full = 0;
    unlock();
    return have;
}

int pl_event_fd(void) { return G.up ? G.fd[0] : -1; }

/* ======== posting work ======== */

int pl_job_add(const pl_job *j)
{
    int i, r = CORE_OK;
    lock();
    if (j->type == JOB_SAVE || j->type == JOB_EQ_READ)    /* they look up the newest state when they run: one is enough */
        for (i = 0; i < G.job_n; i++)
            if (G.job[(G.job_at + i) % PL_JOBS].type == j->type) { unlock(); return CORE_OK; }
    if (G.job_n == PL_JOBS) r = CORE_ERR_BUSY;
    else {
        pl_job *n = &G.job[(G.job_at + G.job_n++) % PL_JOBS];
        *n = *j;
        n->asked = ++G.asked;
    }
    unlock();
    if (r >= 0) eng_sig_post(&G.s_work);
    return r;
}

static int job(pl_job_type t, core_id id, core_id id2, int a, int b, const char *text)
{
    pl_job j;
    if (!G.up) return CORE_ERR_STATE;
    memset(&j, 0, sizeof j);
    j.type = t; j.id = id; j.id2 = id2; j.a = a; j.b = b;
    if (text) snprintf(j.text, sizeof j.text, "%s", text);
    return pl_job_add(&j);
}

static void eq_files_read(void) { job(JOB_EQ_READ, 0, 0, 0, 0, NULL); }

void pl_todo(uint32_t what)
{
    lock();
    G.todo |= what;
    unlock();
    eng_sig_post(&G.s_ctl);
}

/* lk held. The next free message, empty, or NULL. */
static pl_msg *msg_room(void)
{
    pl_msg *m;
    if (G.msg_n == PL_MSGS) return NULL;
    m = &G.msg[(G.msg_at + G.msg_n++) % PL_MSGS];
    memset(m, 0, sizeof *m);
    return m;
}

static int msg(pl_msg_type t, int a, const svc_event *ev)
{
    pl_msg *m;
    lock();
    m = msg_room();
    if (!m) { unlock(); return CORE_ERR_BUSY; }
    m->type = t;
    m->a = a;
    m->no = ++G.asked;
    if (ev) m->ev = *ev;
    unlock();
    eng_sig_post(&G.s_ctl);
    return CORE_OK;
}

/* ======== settings to engine ======== */

void pl_modes(void)
{
    eng_set_modes(G.eng, cfg_get(CFG_SHUFFLE), (eng_repeat)cfg_get(CFG_REPEAT), cfg_get(CFG_GAPLESS), cfg_get(CFG_FADE_MS));
}

void pl_apply_dsp(void)
{
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;   /* or an older picture of the settings could arrive last */
    eng_dsp d;
    int i, p, range;
    pthread_mutex_lock(&one);
    p = cfg_get(CFG_EQ_PRESET);
    range = cfg_get(CFG_TONE_RANGE);
    memset(&d, 0, sizeof d);
    d.eq_on = cfg_get(CFG_EQ_ON) != 0;
    d.tone_on = cfg_get(CFG_TONE_ON) != 0;
    for (i = 0; i < CFG_EQ_BANDS; i++) d.eq[i] = p > 0 && p < 10 ? eng_eq_presets[p][i] : (int16_t)cfg_get((cfg_id)(CFG_EQ_B0 + i));
    for (i = 0; i < CFG_TONE_BANDS; i++) {
        int v = cfg_get((cfg_id)(CFG_TONE_0 + i));
        d.tone[i] = (int16_t)(v > range ? range : v < -range ? -range : v);
    }
    d.replaygain = (uint8_t)cfg_get(CFG_REPLAYGAIN);
    d.speed = (uint16_t)cfg_get(CFG_SPEED);
    d.width = (uint16_t)cfg_get(CFG_WIDTH);
    d.crossfeed = (uint8_t)cfg_get(CFG_CROSSFEED);
    d.dsd_gain = (uint8_t)cfg_get(CFG_DSD_GAIN);
    lock(); if (cfg_get(CFG_HEADPHONE_EQ)) d.peq = G.peq; unlock();   /* the old one until the new one is loaded */
    eng_set_dsp(G.eng, &d);
    pthread_mutex_unlock(&one);
}

/* The one place that decides how loud it may be. */
static int allowed_volume(void)
{
    int v = cfg_get(CFG_VOLUME), max = cfg_get(CFG_VOLUME_MAX);
    return v > max ? max : v < 0 ? 0 : v;
}

/* A band is moved while a preset is chosen: the preset becomes the user's own curve. */
static void leave_preset(void)
{
    int i, p = cfg_get(CFG_EQ_PRESET);
    if (p <= 0 || p > 9) return;
    for (i = 0; i < CFG_EQ_BANDS; i++) cfg_set((cfg_id)(CFG_EQ_B0 + i), eng_eq_presets[p][i]);
    cfg_set(CFG_EQ_PRESET, 0);
    pl_event_out(PL_EV_SETTING, 0, CFG_EQ_PRESET, NULL);
}

static void apply_setting(cfg_id id, int32_t v)
{
    if (id == CFG_HEADPHONE_EQ && v) { eq_files_read(); return; }
    if ((id >= CFG_EQ_ON && id <= CFG_HEADPHONE_EQ) || id == CFG_REPLAYGAIN || id == CFG_SPEED) { pl_apply_dsp(); return; }
    switch (id) {
    case CFG_VOLUME: case CFG_GAIN: case CFG_BALANCE: pl_todo(DO_VOLUME); break;
    case CFG_VOLUME_MAX:
        if (cfg_get(CFG_VOLUME) > v) { cfg_set(CFG_VOLUME, v); pl_event_out(PL_EV_VOLUME, 0, v, NULL); }
        pl_todo(DO_VOLUME);
        break;
    case CFG_LINEOUT: pl_todo(DO_ROUTE); break;
    case CFG_FILTER: pl_todo(DO_FILTER); break;
    case CFG_SHUFFLE: case CFG_REPEAT: case CFG_GAPLESS: case CFG_FADE_MS: pl_modes(); break;
    case CFG_DSD_MODE: eng_set_dsd_mode(G.eng, (out_mode)v); break;
    default: break;
    }
    if (G.no_svc) return;
    switch (id) {
    case CFG_BT_ON: svc_bt_enable(v); break;
    case CFG_BT_CODEC: svc_bt_set_codec((svc_bt_codec)v); break;
    case CFG_WIFI_ON: svc_wifi_enable(v); break;
    case CFG_AIRPLAY_ON: svc_airplay(v); break;
    case CFG_DLNA_ON: svc_dlna(v); break;
    case CFG_LED: svc_led(v); break;
    default: break;
    }
}

/* ======== hooks ======== */

static int on_resolve(void *ctx, core_id id, eng_source *out)
{
    lib_track t;
    int r;
    (void)ctx;
    r = lib_get_track(G.lib, id, &t);
    if (r < 0) return r;
    memcpy(out->path, t.path, sizeof out->path);
    out->start75 = t.start75;
    out->len75 = t.len75;
    out->rg = t.tags.rg;
    return CORE_OK;
}

static void on_engine(void *ctx, const eng_event *e)
{
    (void)ctx;
    switch (e->type) {
    case ENG_EV_STATE: pl_event_out(PL_EV_STATE, 0, e->value, NULL); pl_todo(DO_STATE); break;
    case ENG_EV_TRACK:
        lock(); G.played = 1; unlock();
        atomic_store(&G.ahead, 1);
        pl_event_out(PL_EV_TRACK, e->id, 0, NULL);
        job(JOB_PLAYED, e->id, 0, 0, 0, NULL);
        pl_todo(DO_TRACK | DO_SAVE);
        break;
    case ENG_EV_QUEUE: pl_event_out(PL_EV_QUEUE, 0, 0, NULL); break;
    case ENG_EV_END:
        pl_event_out(PL_EV_QUEUE_END, 0, 0, NULL);
        job(JOB_NEXT_SET, 0, 0, 0, 0, NULL);
        break;
    case ENG_EV_ROUTED:
        lock();
        if (G.out_sent && G.out_sent == e->id) { G.out_back = 1; G.out_rc = e->value; }
        unlock();
        pl_todo(DO_OUTPUT);
        break;
    case ENG_EV_ERROR:
        if (!e->id) { lock(); if (G.out_back) G.out_err = e->value; unlock(); pl_todo(DO_OUTPUT); }
        if (e->id) pl_event_out(PL_EV_PLAY_ERROR, e->id, e->value, NULL);
        else pl_event_out(PL_EV_NOTICE, 0, e->value, e->value == CORE_ERR_UNSAFE ? "No sound: output refused for safety" : "No sound: the output failed");
        break;
    default: break;
    }
}

static void on_scan(void *ctx, const lib_scan_status *s)
{
    (void)ctx;
    lock(); G.scan = *s; unlock();
    pl_event_out(PL_EV_SCAN, 0, 0, NULL);
}

static uint8_t port_jacks(core_port p)
{
    switch (p) {
    case PORT_HEADPHONE: case PORT_LINEOUT: return JACK_HEADSET | JACK_LINEOUT;
    case PORT_BALANCED: return JACK_BALANCED;
    case PORT_SPDIF: return JACK_SPDIF;
    case PORT_USB_DAC: return JACK_USB_DAC;
    default: return 0;
    }
}

/* The plug of the port in use went from in to out. */
static int plug_lost(core_port p, uint8_t before, uint8_t now)
{
    return (before & port_jacks(p)) && !(now & port_jacks(p));
}

static void on_service(void *ctx, const svc_event *ev)
{
    int quiet = 0;
    (void)ctx;
    if (ev->type == SVC_EV_JACK) {  /* quiet first, think later: 50 ms is the limit */
        lock(); quiet = plug_lost(G.port, G.jacks, (uint8_t)ev->value); unlock();
    } else if (ev->type == SVC_EV_STATUS) {
        svc_status s;
        svc_get_status(&s);
        lock(); quiet = G.port == PORT_BLUETOOTH && s.bt != LINK_CONNECTED; unlock();
        pl_event_out(PL_EV_SERVICES, 0, 0, NULL);
        if (quiet && cfg_get(CFG_UNPLUG_PAUSE)) eng_pause(G.eng);
        pl_todo(DO_ROUTE);
        return;
    }
    if ((quiet && cfg_get(CFG_UNPLUG_PAUSE)) || ev->type == SVC_EV_POWER_OFF) eng_pause(G.eng);
    if (ev->type == SVC_EV_RELEASE_AUDIO || ev->type == SVC_EV_RESUMED) {
        lock(); G.lent = ev->type == SVC_EV_RELEASE_AUDIO ? 1 : 2; unlock();
    }
    if (ev->type == SVC_EV_BT_LIST) { pl_event_out(PL_EV_BT_LIST, 0, 0, NULL); return; }
    if (ev->type == SVC_EV_WIFI_LIST) { pl_event_out(PL_EV_WIFI_LIST, 0, 0, NULL); return; }
    if (ev->type == SVC_EV_ERROR) { pl_event_out(PL_EV_NOTICE, 0, ev->value, ev->text); return; }
    if (msg(MSG_SVC, 0, ev) < 0) {                   /* cannot happen in practice; then rather silent */
        eng_pause(G.eng);
        if (ev->type == SVC_EV_RESUMED) pl_todo(DO_RESUMED);    /* lent stays: no sound before the port is written again */
    }
}

/* ======== control thread ======== */

typedef struct ctl {
    int      fade;        /* steps left of the sleep timer's fade, 0: none */
    int      live;        /* what the UI was told */
    svc_live want;        /* the last source that asked to be heard */
    uint32_t want_asked;  /* when: pl_state.asked */
    int      again;       /* it did so once more while the helper was still busy */
    svc_live held;        /* a source that came while the audio device was not ours */
    uint32_t held_asked;
    int      playing;
    uint64_t alive_at;
    uint32_t out_no;      /* the pl_output that is being carried out, 0: none */
    core_port out_to, out_back;   /* the port it chose; G.forced from before it */
    int      out_auto;    /* PORT_OFF was asked for: any port will do */
    int      out_again;   /* it had landed on another port and was sent once more */
    int      out_wait;    /* moved, and the sound is about to come. At out_until it counts as done without */
    uint64_t out_until;
} ctl;

static int is_playing(void)
{
    eng_status s;
    eng_get_status(G.eng, &s);
    return s.state == ENG_PLAYING || s.state == ENG_LOADING;
}

/* The services ask before they let the device sleep, and once more when everything is released. So "lent" does
 * not count, and a scan that was asked for meanwhile does. Not before pl_init is through: G.dark is 0 until then. */
static int on_busy(void *ctx)
{
    eng_status s;
    int b;
    (void)ctx;
    lock();
    b = !G.dark || G.scanning || G.scan_held || G.live_busy || G.out_st.state == PL_OUT_WORKING;
    unlock();
    if (b) return 1;
    eng_get_status(G.eng, &s);
    return s.state == ENG_PLAYING || s.state == ENG_LOADING || s.live != LIVE_NONE;
}

static void ctl_volume(const ctl *c)
{
    int v = allowed_volume(), r;
    if (c->fade) v = v * c->fade / FADE_STEPS;
    r = out_set_volume(G.out, v, cfg_get(CFG_GAIN), cfg_get(CFG_BALANCE));
    if (r == CORE_ERR_UNSAFE && is_playing())    /* DoP cannot be made quieter: let the engine choose PCM */
        eng_reroute_no(G.eng, G.port, G.bt[0] ? G.bt : NULL, 1, c->out_no);    /* not out_get_port: a move may be on its way */
}

static core_port choose_port(uint8_t jacks, int bt, core_port forced)
{
    core_port phones = cfg_get(CFG_LINEOUT) ? PORT_LINEOUT : PORT_HEADPHONE;
    if (forced == PORT_BLUETOOTH && bt) return forced;
    if (forced == PORT_LINEOUT || forced == PORT_HEADPHONE) return phones;
    if (forced != PORT_OFF && (jacks & port_jacks(forced))) return forced;
    if (bt) return PORT_BLUETOOTH;
    if (jacks & JACK_USB_DAC) return PORT_USB_DAC;
    if (jacks & JACK_BALANCED) return PORT_BALANCED;
    if (jacks & (JACK_HEADSET | JACK_LINEOUT)) return phones;
    if (jacks & JACK_SPDIF) return PORT_SPDIF;
    return phones;      /* nothing seems plugged in: harmless, and right if the switch lies */
}

/* Line out has full level from the first sample. Only for a plug that is in, so that somebody has looked at
 * what hangs on it. Without one the next plug, perhaps headphones, would get it. */
static int lineout_ok(void)
{
    svc_status s;
    if (G.no_svc) return 1;
    memset(&s, 0, sizeof s);
    svc_get_status(&s);
    return (s.jacks & port_jacks(PORT_LINEOUT)) != 0;
}

/* Chooses the port and moves there. Sound goes on by itself only when a better port came, never
 * when the one in use was lost, and never into the fixed line level.
 * 1: on its way, 0: nothing to do, or CORE_ERR_*. */
static int ctl_route(int again)
{
    uint32_t no;
    svc_status s;
    core_port old, want;
    uint8_t before;
    int bt, lost, resume, same_bt, r;
    memset(&s, 0, sizeof s);
    if (!G.no_svc) svc_get_status(&s);
    bt = s.bt == LINK_CONNECTED && s.bt_addr[0];
    lock();
    old = G.port;
    before = G.jacks;
    /* also when it was chosen in the moment the plug moved */
    if (!G.no_svc && (!(s.jacks & port_jacks(PORT_LINEOUT)) || (s.jacks & ~before & port_jacks(PORT_LINEOUT)))) cfg_set(CFG_LINEOUT, 0);
    lost = plug_lost(old, before, s.jacks) || (old == PORT_BLUETOOTH && !bt);
    if (lost && old == G.forced) G.forced = PORT_OFF;
    want = choose_port(s.jacks, bt, G.forced);
    same_bt = want != PORT_BLUETOOTH || !strcmp(G.bt, s.bt_addr);
    G.jacks = s.jacks;
    G.port = want;
    if (want == PORT_LINEOUT && old != PORT_LINEOUT) G.line_at = ++G.asked;    /* what was asked for until now stays silent there */
    no = G.out_sent;
    if (!no) G.port_told = want;
    if (want == PORT_BLUETOOTH) snprintf(G.bt, sizeof G.bt, "%s", s.bt_addr);
    else G.bt[0] = 0;
    unlock();
    if (want == old && same_bt && !lost && !again) return 0;
    /* only whether it may go on: the engine knows if it was playing, also when a play is still in its queue */
    resume = !(lost && cfg_get(CFG_UNPLUG_PAUSE)) && !(want == PORT_LINEOUT && old != PORT_LINEOUT);
    r = eng_reroute_no(G.eng, want, G.bt[0] ? G.bt : NULL, resume, no);
    if (want != old && !no) pl_event_out(PL_EV_PORT, 0, (int32_t)want, NULL);
    if (old == PORT_LINEOUT && want != old && !cfg_get(CFG_LINEOUT)) pl_event_out(PL_EV_SETTING, 0, CFG_LINEOUT, NULL);
    return r < 0 ? r : 1;
}

/* ---- the answer to pl_output ---- */

static void out_answer(uint32_t no, int err, const char *text)
{
    core_port want = PORT_OFF;
    int mine;
    lock();
    mine = no == G.out_no;      /* not when the user has chosen again since */
    if (mine) {
        want = G.out_st.wanted;
        G.out_st.state = err < 0 ? PL_OUT_FAILED : PL_OUT_DONE;
        G.out_st.error = err < 0 ? err : CORE_OK;
    }
    unlock();
    if (mine) pl_event_out(PL_EV_OUTPUT, (uint32_t)want, err < 0 ? err : PL_OUT_DONE, text);
}

static void out_end(ctl *c, int err, const char *text)
{
    uint32_t no = c->out_no;
    core_port port;
    int moved;
    c->out_no = 0;
    lock();
    G.out_sent = 0;
    port = G.port;
    moved = port != G.port_told;
    G.port_told = port;
    unlock();
    if (moved) pl_event_out(PL_EV_PORT, 0, (int32_t)port, NULL);
    out_answer(no, err, text);
}

/* The device would not. Back to the output from before. The engine has paused, and it stays so. The line out is
 * not taken again: it is chosen by hand each time. */
static void out_undo(ctl *c)
{
    svc_status s;
    int lent;
    memset(&s, 0, sizeof s);
    if (!G.no_svc) svc_get_status(&s);
    cfg_set(CFG_LINEOUT, 0);
    lock();
    G.forced = c->out_back;
    G.out_sent = 0;
    lent = G.lent;
    unlock();
    /* lent: SVC_EV_RESUMED does it. The same port again: there is nowhere to go back to */
    if (!lent && choose_port(s.jacks, s.bt == LINK_CONNECTED && s.bt_addr[0], c->out_back) != c->out_to) ctl_route(1);
}

/* Sends the engine to the port of the pl_output under way. */
static void ctl_output_go(ctl *c, int again)
{
    int r;
    lock();
    G.out_back = G.out_rc = G.out_err = 0;
    unlock();
    c->out_wait = 0;
    c->out_until = eng_now_us() + OUTPUT_MS * 1000u;
    r = ctl_route(again);
    if (r > 0) return;
    lock();
    G.out_back = 1; G.out_rc = r;       /* it is there already, or the engine did not take it */
    unlock();
}

/* Looks whether the pl_output under way has come to its end. */
static void ctl_output_look(ctl *c)
{
    eng_status s;
    int back, rc, err, other, fault, astray;
    if (!c->out_no) return;
    lock();
    back = G.out_back; rc = G.out_rc; err = G.out_err;
    other = !c->out_auto && G.port != c->out_to;
    if (other && G.forced == c->out_to) G.forced = c->out_back;
    unlock();
    if (other) { out_end(c, CORE_ERR_NOENT, "It was unplugged"); return; }   /* ctl_route has gone on to the next best */
    if (!back) return;
    eng_get_status(G.eng, &s);
    fault = out_get_state(G.out) == OUT_FAULT;       /* its error event is on the way, or a new try */
    if (rc >= 0 && (s.state == ENG_LOADING || (fault && !err)) && eng_now_us() < c->out_until) { c->out_wait = 1; return; }
    astray = rc >= 0 && !fault && out_get_port(G.out) != G.port;    /* "done" is only for where the sound really is */
    if (astray && !c->out_again) {
        c->out_again = 1;
        ctl_output_go(c, 1);
        return;
    }
    if (rc < 0 || fault || astray || (err < 0 && s.state != ENG_PLAYING)) {
        out_undo(c);
        out_end(c, rc < 0 ? rc : err < 0 ? err : CORE_ERR_IO, "This output did not work");
        return;
    }
    out_end(c, CORE_OK, NULL);
}

/* What pl_output asked for. */
static void ctl_output(ctl *c, const pl_msg *m)
{
    core_port want = (core_port)m->a;
    svc_status s;
    const char *why = NULL;
    int lent, old, busy = c->out_no != 0;
    lock(); old = m->no != G.out_no; lent = G.lent; unlock();
    if (old) return;            /* chosen again since: only the last one counts */
    if (lent) { out_answer(m->no, CORE_ERR_BUSY, "Not while the card or USB is busy"); return; }
    memset(&s, 0, sizeof s);
    if (!G.no_svc) svc_get_status(&s);
    if (want == PORT_LINEOUT) {
        if (!lineout_ok()) why = "Plug in the line cable first";
    } else if (want == PORT_BLUETOOTH) {
        if (s.bt != LINK_CONNECTED || !s.bt_addr[0]) why = "Nothing is connected over Bluetooth";
    } else if (want != PORT_OFF && want != PORT_HEADPHONE && !(s.jacks & port_jacks(want))) {
        why = "Nothing is plugged in there";
    }
    if (why) {
        int r = want == PORT_LINEOUT ? CORE_ERR_STATE : CORE_ERR_NOENT;
        pl_event_out(PL_EV_NOTICE, 0, r, why);
        out_answer(m->no, r, why);
        return;
    }
    lock();
    if (!busy) c->out_back = G.forced;
    G.forced = want;
    G.out_sent = m->no;
    unlock();
    c->out_no = m->no;
    c->out_again = 0;
    if (want == PORT_LINEOUT || want == PORT_HEADPHONE) cfg_set(CFG_LINEOUT, want == PORT_LINEOUT);
    /* once more to the same port when it has failed, or when the one before is still on its way */
    ctl_output_go(c, busy || out_get_state(G.out) == OUT_FAULT);
    lock();
    c->out_auto = want == PORT_OFF;
    c->out_to = c->out_auto ? G.port : want;
    unlock();
}

static void ctl_now_playing(void)
{
    eng_status s;
    lib_track t;
    if (G.no_svc || G.port != PORT_BLUETOOTH) return;
    eng_get_status(G.eng, &s);
    if (!s.id || lib_get_track(G.lib, s.id, &t) < 0) return;
    svc_bt_now_playing(&t.tags, s.duration_ms, s.position_ms, s.state == ENG_PLAYING);
}

static void ctl_state(ctl *c)
{
    eng_status s;
    int was = c->playing;
    eng_get_status(G.eng, &s);
    c->playing = s.state == ENG_PLAYING || s.state == ENG_LOADING;
    if (was && !c->playing) job(JOB_SAVE, 0, 0, 0, 0, NULL);
    if (c->playing && !was) c->alive_at = 0;
    if (s.live != c->live) {
        c->live = s.live;
        pl_event_out(PL_EV_LIVE, 0, s.live, NULL);
    }
    ctl_now_playing();
}

/* Everything off the card and quiet, place saved. < 0: something still holds on. */
static int ctl_let_go(void)
{
    int i, busy = 1, r = eng_release(G.eng);
    for (i = 0; i < 40; i++) {       /* 2 s. A scan ends after the file it is at */
        lock(); G.scan_again = 0; busy = G.scanning; unlock();
        if (!busy) break;
        lib_scan_cancel(G.lib);
        usleep(50000);
    }
    if (r >= 0) r = eng_sync(G.eng, 2500);
    job(JOB_SAVE, 0, 0, 0, 0, NULL);
    return r < 0 ? r : busy ? CORE_ERR_BUSY : CORE_OK;
}

static void ctl_fade_end(ctl *c, int off)
{
    c->fade = 0;
    if (off) {
        eng_pause(G.eng);
        eng_sync(G.eng, 2500);    /* silent before the volume goes back to what it was */
        ctl_let_go();
        ctl_volume(c);
        if (!G.no_svc) svc_power_off();
    } else {
        if (!G.no_svc) svc_sleep_timer(0);   /* or the services switch off anyway after a minute */
        ctl_volume(c);
    }
}

static void ctl_fade_step(ctl *c)
{
    if (!c->fade) return;
    if (c->fade == 1 || !is_playing()) { ctl_fade_end(c, 1); return; }
    c->fade--;
    ctl_volume(c);
}

static void ctl_key(svc_key k)
{
    int v;
    switch (k) {
    case SVC_KEY_PLAY: pl_toggle(); break;
    case SVC_KEY_NEXT: pl_next(); break;
    case SVC_KEY_PREV: pl_prev(); break;
    case SVC_KEY_VOL_UP: case SVC_KEY_VOL_DOWN:
        v = pl_set_volume(cfg_get(CFG_VOLUME) + (k == SVC_KEY_VOL_UP ? KEY_STEP : -KEY_STEP));
        pl_event_out(PL_EV_VOLUME, 0, v, NULL);
        break;
    default: break;
    }
}

/* lk held. Was it asked for before the line out was chosen? That has full level, so it may not begin to play there. */
static int too_late(uint32_t asked) { return G.port == PORT_LINEOUT && (int32_t)(asked - G.line_at) < 0; }

static void live_play(svc_live kind, const decoder *d, int r, uint32_t asked)
{
    int late;
    lock(); late = too_late(asked); unlock();      /* only this thread moves the port */
    if (r >= 0) r = late ? eng_load_live(G.eng, kind, d) : eng_play_live(G.eng, kind, d);
    if (r < 0 && r != CORE_ERR_CANCEL) pl_event_out(PL_EV_NOTICE, 0, r, "Could not play the outside source");
}

static void *live_main(void *arg)
{
    (void)arg;
    memset(&G.live_dec, 0, sizeof G.live_dec);
    G.live_rc = svc_live_open(LIVE_DLNA, &G.live_dec);
    pl_todo(DO_LIVE);
    return NULL;
}

static void ctl_live(ctl *c, svc_live kind, uint32_t asked)
{
    int lent;
    lock(); lent = G.lent; unlock();
    c->held = lent ? kind : LIVE_NONE;
    c->held_asked = asked;
    if (lent || kind == LIVE_NONE) return;    /* the engine sees the end of the stream itself */
    c->want = kind;
    c->want_asked = asked;
    if (kind != LIVE_DLNA) {                  /* sound is there already: nothing to wait for */
        decoder d;
        int r;
        memset(&d, 0, sizeof d);
        r = svc_live_open(kind, &d);
        live_play(kind, &d, r, asked);
        return;
    }
    /* A server may take many seconds, and volume, keys and plugs must work meanwhile. */
    if (G.live_busy) { c->again = 1; return; }
    c->again = 0;
    G.live_busy = eng_thread(&G.t_live, 192 * 1024, live_main, NULL) >= 0;
    if (!G.live_busy) live_play(kind, NULL, CORE_ERR_NOMEM, asked);
}

/* The helper is done. */
static void ctl_live_open(ctl *c)
{
    decoder d;
    int lent;
    if (!G.live_busy) return;
    pthread_join(G.t_live, NULL);
    G.live_busy = 0;
    d = G.live_dec;
    lock(); lent = G.lent; unlock();
    if (c->again || lent || c->want != LIVE_DLNA) {       /* a newer one came, or nothing may be open now */
        if (G.live_rc >= 0) dec_close(&d);
        if (c->want == LIVE_DLNA) ctl_live(c, LIVE_DLNA, c->want_asked);
        return;
    }
    live_play(LIVE_DLNA, &d, G.live_rc, c->want_asked);
}

static void ctl_cards(uint8_t now)
{
    uint8_t before;
    lock(); before = G.cards; G.cards = now; unlock();
    if (before & ~now) {
        eng_status s;
        lib_track t;
        eng_get_status(G.eng, &s);
        if (s.id && lib_get_track(G.lib, s.id, &t) >= 0 &&
            (((before & ~now & 1) && !strncmp(t.path, "/mnt/sd_0/", 10)) || ((before & ~now & 2) && !strncmp(t.path, "/mnt/udisk_0/", 13))))
            eng_release(G.eng);
        pl_event_out(PL_EV_NOTICE, 0, 0, "Card removed");
    }
    if (now != before) eq_files_read();
    if (now != before && cfg_get(CFG_SCAN_AUTO)) pl_scan_start(0);   /* a removal too: it marks the songs as missing */
}

static void ctl_service(ctl *c, const svc_event *ev, uint32_t asked)
{
    switch (ev->type) {
    case SVC_EV_JACK: ctl_route(0); pl_event_out(PL_EV_SERVICES, 0, 0, NULL); break;
    case SVC_EV_CARD: ctl_cards((uint8_t)ev->value); pl_event_out(PL_EV_SERVICES, 0, 0, NULL); break;
    case SVC_EV_KEY: ctl_key((svc_key)ev->value); break;
    case SVC_EV_LIVE: ctl_live(c, (svc_live)ev->value, asked); break;
    case SVC_EV_RELEASE_AUDIO:
        if (ctl_let_go() >= 0) svc_audio_released(ev->value);   /* else no answer: the services call it off */
        break;
    case SVC_EV_RESUMED: {
        int scan;
        ctl_route(1);       /* also after a sleep with the same port: writing it starts the audio clock */
        lock(); if (G.lent == 2) G.lent = 0; unlock();    /* 1: asked for again already */
        if (c->held != LIVE_NONE) ctl_live(c, c->held, c->held_asked);
        lock(); scan = G.scan_held; G.scan_held = 0; unlock();
        if (scan) pl_scan_start(0);
        eq_files_read();
        break;
    }
    case SVC_EV_SLEEP_DUE: pl_event_out(PL_EV_SLEEP_DUE, 0, 0, NULL); c->fade = FADE_STEPS; break;
    case SVC_EV_POWER_OFF:
        pl_event_out(PL_EV_POWER_OFF, 0, ev->value, NULL);
        if (ctl_let_go() >= 0) svc_audio_released(0);        /* quiet: no need to wait the whole 5 s */
        break;
    default: break;
    }
}

static void ctl_message(ctl *c, const pl_msg *m)
{
    switch (m->type) {
    case MSG_SVC: ctl_service(c, &m->ev, m->no); return;
    case MSG_OUTPUT: ctl_output(c, m); return;
    default: break;
    }
    ctl_let_go();
    if (G.no_svc) return;
    switch (m->type) {
    case MSG_EJECT: svc_card_eject(m->a); break;
    case MSG_USB_MODE: svc_usb_set_mode((svc_usb_mode)m->a); break;
    case MSG_POWER_OFF: svc_power_off(); break;
    case MSG_REBOOT: svc_reboot(); break;
    case MSG_UPDATER: svc_start_updater(); break;
    default: break;
    }
}

static int ctl_wait_ms(const ctl *c)
{
    uint64_t now;
    uint64_t at = c->playing ? c->alive_at : UINT64_MAX;
    if (c->fade) return FADE_STEP_MS;
    if (c->out_no && c->out_wait && c->out_until < at) at = c->out_until;
    if (at == UINT64_MAX) return -1;
    now = eng_now_us();
    return now >= at ? 0 : (int)((at - now) / 1000u) + 1;
}

static void *control(void *arg)
{
    ctl c;
    (void)arg;
    memset(&c, 0, sizeof c);
    eng_self_nice(-5);
    while (!atomic_load(&G.quit)) {
        pl_msg m;
        uint32_t todo;
        int have;
        lock();
        have = G.msg_n > 0;
        todo = have ? G.todo & ~(uint32_t)DO_RESUMED : G.todo;    /* that one is younger than every message that waits */
        G.todo &= ~todo;
        if ((todo & DO_RESUMED) && G.lent != 2) todo &= ~(uint32_t)DO_RESUMED;    /* asked for again already */
        if (have) { m = G.msg[G.msg_at]; G.msg_at = (G.msg_at + 1) % PL_MSGS; G.msg_n--; }
        unlock();
        if ((todo & DO_UNFADE) && c.fade) { ctl_fade_end(&c, 0); todo &= ~(uint32_t)DO_VOLUME; }
        if (todo & DO_RESUMED) { const svc_event back = { .type = SVC_EV_RESUMED }; ctl_service(&c, &back, 0); }
        if (todo & DO_ROUTE) ctl_route(0);
        if (todo & DO_LIVE) ctl_live_open(&c);
        if (todo & DO_VOLUME) ctl_volume(&c);
        if (todo & DO_FILTER) out_set_filter(G.out, cfg_get(CFG_FILTER));
        if (todo & DO_STATE) ctl_state(&c);
        if (todo & DO_TRACK) ctl_now_playing();
        if (todo & DO_SAVE) job(JOB_SAVE, 0, 0, 0, 0, NULL);
        if (have) { ctl_message(&c, &m); ctl_output_look(&c); continue; }
        ctl_output_look(&c);
        if (c.playing && eng_now_us() >= c.alive_at) {
            if (!G.no_svc) svc_activity();
            c.alive_at = eng_now_us() + ALIVE_MS * 1000u;
        }
        if (!eng_sig_wait(&G.s_ctl, ctl_wait_ms(&c))) ctl_fade_step(&c);
    }
    return NULL;
}

/* ======== life ======== */

static int make_dirs(const char *path)
{
    char p[256];
    size_t i, n = strlen(path);
    if (!n || n >= sizeof p) return CORE_ERR_ARG;
    memcpy(p, path, n + 1);
    for (i = 1; i <= n; i++) {
        if (p[i] != '/' && p[i]) continue;
        p[i] = 0;
        if (mkdir(p, 0755) && errno != EEXIST) return CORE_ERR_IO;
        if (i < n) p[i] = '/';
    }
    return CORE_OK;
}

static void free_all(void)
{
    int i;
    for (i = 0; i < PL_LISTS; i++) lib_list_free(G.list[i].l);
    for (i = 0; i < PL_ARTS; i++) free(G.art[i].pix);
    free(G.lyr);
    if (G.eng) eng_free(G.eng);
    if (G.out) out_free(G.out);
    lib_thumbs_close(G.thumbs);
    if (G.lib) lib_close(G.lib);
    for (i = 0; i < 2; i++) if (G.fd[i] >= 0) close(G.fd[i]);
    eng_sig_free(&G.s_ctl);
    eng_sig_free(&G.s_work);
    pthread_mutex_destroy(&G.lk);
    memset(&G, 0, sizeof G);
}

static int open_output(const pl_config *c)
{
    out_config oc;
    memset(&oc, 0, sizeof oc);
    if (G.wav) {
        oc.mixer = &out_mixer_null;
        oc.test_sink = strcmp(c->wav_out, "/dev/null") ? &out_sink_wav : &out_sink_paced;
        oc.test_target = c->wav_out;
    }
    G.out = out_new(&oc);
    if (!G.out) return CORE_ERR_NOMEM;
    /* before any port or stream: quiet settings first */
    out_set_volume(G.out, allowed_volume(), cfg_get(CFG_GAIN), cfg_get(CFG_BALANCE));
    out_set_filter(G.out, cfg_get(CFG_FILTER));
    return CORE_OK;
}

int pl_init(const pl_config *c)
{
    const char *dir = c && c->data_dir ? c->data_dir : "/data/hibyui/core";
    eng_hooks eh = { NULL, on_resolve, on_engine };
    lib_hooks lh = { NULL, on_scan };
    svc_hooks sh = { NULL, on_service, on_busy };
    svc_status s;
    int r, ok_dir;
    if (G.up) return CORE_ERR_STATE;
    if (strlen(dir) >= sizeof G.dir || (c && c->music_dir && strlen(c->music_dir) >= sizeof G.music)) return CORE_ERR_ARG;
    memset(&G, 0, sizeof G);
    G.fd[0] = G.fd[1] = -1;
    pthread_mutex_init(&G.lk, NULL);
    eng_sig_init(&G.s_ctl);
    eng_sig_init(&G.s_work);
    snprintf(G.dir, sizeof G.dir, "%s", dir);
    if (c && c->music_dir) snprintf(G.music, sizeof G.music, "%s", c->music_dir);
    G.wav = c && c->wav_out;
    G.no_svc = G.wav && !c->services;
    ok_dir = make_dirs(G.dir) >= 0;
    if (pipe(G.fd) == 0) {
        fcntl(G.fd[0], F_SETFL, O_NONBLOCK); fcntl(G.fd[1], F_SETFL, O_NONBLOCK);
        fcntl(G.fd[0], F_SETFD, FD_CLOEXEC); fcntl(G.fd[1], F_SETFD, FD_CLOEXEC);
    }
    cfg_init(G.dir);
    if (!G.wav) out_install_guard();
    r = open_output(c);
    if (r >= 0 && !(G.lib = lib_open(G.dir, &lh))) r = CORE_ERR_NOMEM;
    if (r >= 0 && !(G.eng = eng_new(G.out, &eh))) r = CORE_ERR_NOMEM;
    if (r < 0) { free_all(); cfg_close(); return r; }
    G.thumbs = lib_thumbs_open(G.dir);
    atomic_store(&G.thumbs_due, 1);
    eng_set_url_opener(G.eng, svc_http_open, svc_http_close, svc_http_cancel);
    pl_modes();
    pl_apply_dsp();
    eng_set_dsd_mode(G.eng, (out_mode)cfg_get(CFG_DSD_MODE));
    if (eng_thread(&G.t_work, 256 * 1024, pl_worker, NULL) < 0) { free_all(); cfg_close(); return CORE_ERR_NOMEM; }
    if (eng_thread(&G.t_ctl, 128 * 1024, control, NULL) < 0) {
        atomic_store(&G.quit, 1);
        eng_sig_post(&G.s_work);
        pthread_join(G.t_work, NULL);
        free_all();
        cfg_close();
        return CORE_ERR_NOMEM;
    }
    G.up = 1;
    pl_store_load();
    if (!ok_dir) pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_IO, "Settings cannot be saved");
    memset(&s, 0, sizeof s);
    if (!G.no_svc) {
        if (svc_start(&sh) < 0) pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_IO, "Bluetooth, Wi-Fi and battery are off");
        svc_get_status(&s);
    }
    lock(); G.cards |= s.cards; unlock();
    pl_todo(DO_ROUTE);
    eq_files_read();
    if (cfg_get(CFG_SCAN_AUTO)) pl_scan_start(0);
    return CORE_OK;
}

void pl_shutdown(void)
{
    if (!G.up) return;
    eng_pause(G.eng);
    eng_sync(G.eng, 2500);
    if (!G.no_svc) svc_stop();           /* no hook runs after this */
    atomic_store(&G.quit, 1);
    eng_sig_post(&G.s_ctl);
    eng_sig_post(&G.s_work);
    pthread_join(G.t_ctl, NULL);
    if (G.live_busy) {                /* svc_stop made it give up */
        pthread_join(G.t_live, NULL);
        if (G.live_rc >= 0) dec_close(&G.live_dec);
    }
    lib_scan_cancel(G.lib);
    pthread_join(G.t_work, NULL);
    pl_scan_end();
    pl_store_save();
    G.up = 0;
    free_all();
    cfg_close();
}

/* ======== now playing and transport ======== */

static int is_digital(core_port p) { return p == PORT_SPDIF || p == PORT_USB_DAC || p == PORT_BLUETOOTH; }

void pl_get_status(pl_status *o)
{
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->play.index = -1;
    o->play.duration_ms = -1;
    if (!G.up) return;
    eng_get_status(G.eng, &o->play);
    lock(); o->port = G.port_told; unlock();
    o->volume = (uint8_t)allowed_volume();
    o->volume_fixed = o->port == PORT_LINEOUT;
    /* these three carry the volume in the samples */
    if (is_digital(o->port) && (o->volume < 100 || !cfg_get(CFG_GAIN) || cfg_get(CFG_BALANCE))) o->play.bit_perfect = 0;
    if (o->port == PORT_BLUETOOTH) o->play.bit_perfect = 0;
}

void pl_get_live_info(pl_live_info *o)
{
    eng_status s;
    svc_live_info l;
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->position_ms = o->duration_ms = -1;
    if (!G.up) return;
    eng_get_status(G.eng, &s);
    if (s.live == LIVE_NONE) return;
    svc_live_get((svc_live)s.live, &l);
    o->kind = (svc_live)s.live;
    o->playing = s.state == ENG_PLAYING && !l.paused;
    /* a phone that paused AirPlay sends nothing: then our key could not bring the sound back */
    o->can_pause = s.live == LIVE_DLNA || s.state == ENG_PAUSED || !l.paused;
    o->can_seek = l.can_seek;
    memcpy(o->title, l.title, sizeof o->title);
    memcpy(o->artist, l.artist, sizeof o->artist);
    memcpy(o->format, l.format, sizeof o->format);
    o->position_ms = l.position_ms;
    o->duration_ms = l.duration_ms;
}

int pl_get_track(core_id id, lib_track *out) { return G.up && out ? lib_get_track(G.lib, id, out) : CORE_ERR_STATE; }

/* For everything that may open the output or a file: not while the services have them. */
int pl_start(int (*fn)(engine *))
{
    int r;
    lock();
    r = G.lent ? CORE_ERR_BUSY : fn(G.eng);
    unlock();
    return r;
}

int pl_start_asked(uint32_t asked)
{
    int r;
    lock();     /* ctl_route takes line_at under it and then pauses: a play that is posted here before that is paused too */
    /* eng_stop: an outside source, if one is open, makes room for the song that eng_play then begins */
    r = G.lent ? CORE_ERR_BUSY : too_late(asked) ? eng_stop(G.eng) : eng_play(G.eng);
    unlock();
    return r;
}

static int go(int (*fn)(engine *))
{
    if (!G.up) return CORE_ERR_STATE;
    pl_activity();
    return fn == eng_pause || fn == eng_stop ? fn(G.eng) : pl_start(fn);
}

/* A DLNA track pauses inside its decoder, so that the remote can go on with it. */
int pl_play(void)
{
    eng_status s;
    if (!G.up) return CORE_ERR_STATE;
    eng_get_status(G.eng, &s);
    if (s.live == LIVE_DLNA && svc_live_pause(LIVE_DLNA, 0) >= 0 && s.state == ENG_PLAYING) { pl_activity(); return CORE_OK; }
    return s.count || s.live ? go(eng_play) : CORE_ERR_NOENT;
}
int pl_pause(void)
{
    eng_status s;
    if (!G.up) return CORE_ERR_STATE;
    eng_get_status(G.eng, &s);
    if (s.live == LIVE_DLNA && s.state == ENG_PLAYING && svc_live_pause(LIVE_DLNA, 1) >= 0) { pl_activity(); return CORE_OK; }
    return go(eng_pause);
}
int pl_toggle(void)
{
    pl_live_info l;
    if (!G.up) return CORE_ERR_STATE;
    pl_get_live_info(&l);
    return (l.kind == LIVE_DLNA ? l.playing : is_playing()) ? pl_pause() : pl_play();
}
int pl_stop(void) { return go(eng_stop); }
int pl_next(void) { return go(eng_next); }
int pl_prev(void) { return go(eng_prev); }
int pl_seek(int64_t ms)
{
    eng_status s;
    int r;
    if (!G.up) return CORE_ERR_STATE;
    if (ms < 0) return CORE_ERR_ARG;
    eng_get_status(G.eng, &s);
    if (s.live == LIVE_DLNA) return svc_live_seek(LIVE_DLNA, ms);
    lock();
    r = G.lent ? CORE_ERR_BUSY : eng_seek(G.eng, ms);
    unlock();
    return r;
}

int pl_set_volume(int percent)
{
    int max;
    if (!G.up) return CORE_ERR_STATE;
    max = cfg_get(CFG_VOLUME_MAX);
    cfg_set(CFG_VOLUME, percent < 0 ? 0 : percent > max ? max : percent);
    pl_activity();
    pl_todo(DO_VOLUME);
    return allowed_volume();
}

int pl_set_shuffle(int on) { return pl_set_setting(CFG_SHUFFLE, on != 0) < 0 ? CORE_ERR_STATE : CORE_OK; }
int pl_set_repeat(eng_repeat r)
{
    if ((unsigned)r > ENG_REPEAT_ONE) return CORE_ERR_ARG;
    return pl_set_setting(CFG_REPEAT, (int32_t)r) < 0 ? CORE_ERR_STATE : CORE_OK;
}

/* ======== queue ======== */

/* A job on an open list. The reference keeps the list alive until the job is done. */
static int list_job(pl_job_type t, uint32_t h, int a, int b)
{
    pl_job j;
    int r;
    if (!G.up) return CORE_ERR_STATE;
    memset(&j, 0, sizeof j);
    j.type = t; j.a = a; j.b = b;
    lock();
    j.list = find_list(h);
    if (j.list) j.list->refs++;
    unlock();
    if (!j.list) return CORE_ERR_ARG;
    r = pl_job_add(&j);
    if (r < 0) pl_list_unref(j.list);
    return r;
}

int pl_play_list(uint32_t list, int row, int shuffle) { return list_job(JOB_PLAY_LIST, list, row, shuffle != 0); }

static int kind_ok(lib_kind k) { return (unsigned)k < LIB_KIND_COUNT; }

int pl_play_item(lib_kind kind, core_id id, int shuffle)
{
    return !kind_ok(kind) ? CORE_ERR_ARG : job(JOB_PLAY_ITEM, id, 0, (int)kind, shuffle != 0, NULL);
}

int pl_enqueue(lib_kind kind, core_id id, pl_where where)
{
    return !kind_ok(kind) || (where != PL_LAST && where != PL_NEXT) ? CORE_ERR_ARG : job(JOB_ENQUEUE, id, 0, (int)kind, (int)where, NULL);
}

int pl_queue_rows(int first, int n, lib_row *out)
{
    core_id ids[32];
    lib_track t;
    int got = 0, i, k;
    if (!G.up) return CORE_ERR_STATE;
    if (first < 0 || n < 0 || !out) return CORE_ERR_ARG;
    while (got < n) {
        k = eng_get_queue(G.eng, first + got, ids, n - got < 32 ? n - got : 32);
        if (k <= 0) break;
        for (i = 0; i < k; i++) {
            lib_row *r = &out[got + i];
            memset(r, 0, sizeof *r);
            r->id = ids[i];
            r->kind = LIB_SONGS;
            r->letter = '#';
            if (lib_get_track(G.lib, ids[i], &t) < 0) { r->missing = 1; continue; }
            r->art = t.art;
            r->duration_ms = t.duration_ms;
            r->track_no = t.tags.track_no;
            r->favorite = t.favorite;
            memcpy(r->title, t.tags.title, sizeof r->title);
            memcpy(r->subtitle, t.tags.artist, sizeof r->subtitle);
        }
        got += k;
    }
    return got;
}

int pl_queue_jump(int index)
{
    int r;
    if (!G.up) return CORE_ERR_STATE;
    lock();
    r = G.lent ? CORE_ERR_BUSY : eng_jump(G.eng, index);
    unlock();
    return r < 0 ? r : pl_play();
}
int pl_queue_move(int from, int to) { return G.up ? eng_move(G.eng, from, to) : CORE_ERR_STATE; }
int pl_queue_remove(int index) { return G.up ? eng_remove(G.eng, index) : CORE_ERR_STATE; }
int pl_queue_clear(void) { return G.up ? eng_set_queue(G.eng, NULL, 0, 0) : CORE_ERR_STATE; }

/* ======== lists ======== */

uint32_t pl_list_open(const lib_query *q)
{
    pl_list *s = NULL;
    uint32_t h = 0;
    int i;
    if (!G.up || !q || !kind_ok(q->kind) || (q->parent && !kind_ok(q->parent_kind))) return 0;
    lock();
    for (i = 0; i < PL_LISTS && !s; i++) if (!G.list[i].handle) s = &G.list[i];
    if (s) {
        memset(s, 0, sizeof *s);
        G.list_gen = (G.list_gen + 1) & 0xffffffu;
        if (!G.list_gen) G.list_gen = 1;
        s->handle = h = G.list_gen * PL_LISTS + (uint32_t)(s - G.list);
        s->refs = 1;
        s->q = *q;
        s->q.search[sizeof s->q.search - 1] = 0;
    }
    unlock();
    if (h && list_job(JOB_QUERY, h, 0, 0) < 0) { pl_list_close(h); return 0; }
    return h;
}

/* Only this thread closes lists, so what it finds stays valid until it returns. */
static lib_list *ready_list(uint32_t h)
{
    pl_list *s;
    lib_list *l;
    if (!G.up) return NULL;
    lock();
    s = find_list(h);
    l = s && s->ready ? s->l : NULL;
    unlock();
    return l;
}

int pl_list_rows(uint32_t h, int first, int n, lib_row *out)
{
    lib_list *l = ready_list(h);
    if (first < 0 || n < 0 || !out) return CORE_ERR_ARG;
    return l ? lib_list_rows(G.lib, l, first, n, out) : 0;
}

int pl_list_letter(uint32_t h, uint8_t letter)
{
    lib_list *l = ready_list(h);
    return l ? lib_list_letter(G.lib, l, letter) : -1;
}

void pl_list_close(uint32_t h)
{
    pl_list *s;
    if (!G.up) return;
    lock();
    s = find_list(h);
    if (s) {
        int i;
        s->closed = 1;
        for (i = G.ev_n; i-- > 0;) if (G.ev[i].type == PL_EV_LIST && G.ev[i].id == h) ev_drop(i);
    }
    unlock();
    if (s) pl_list_unref(s);
}

/* ======== pictures and lyrics ======== */

/* A free slot, or the one that was not asked for the longest. Never one that is being loaded or
 * may be on the screen. */
static pl_art_slot *art_slot(void)
{
    pl_art_slot *old = NULL;
    int i;
    for (i = 0; i < PL_ARTS; i++) {
        pl_art_slot *a = &G.art[i];
        if (a->state == ART_FREE) return a;
        if (a->state == ART_LOADING || a->used == G.polls) continue;
        if (!old || (int32_t)(a->used - old->used) < 0) old = a;
    }
    if (!old) return NULL;
    if (old->state == ART_READY) { free(old->pix); G.art_bytes -= (size_t)old->px * (size_t)old->px * 2; }
    memset(old, 0, sizeof *old);
    return old;
}

const uint16_t *pl_art(core_id art, int px)
{
    const uint16_t *p = NULL;
    pl_art_slot *a = NULL;
    int i, ask = 0;
    if (!G.up || !art || (px != 64 && px != 120 && px != 240 && px != 312 && px != 360)) return NULL;
    lock();
    for (i = 0; i < PL_ARTS && !a; i++) if (G.art[i].state != ART_FREE && G.art[i].art == art && G.art[i].px == px) a = &G.art[i];
    if (!a && px == 64 && G.thumbs) {       /* there at once, if it was made before */
        uint16_t *pix;
        unlock();
        pix = malloc(64 * 64 * 2);
        if (pix && lib_thumbs_get(G.thumbs, art, pix) < 0) { free(pix); pix = NULL; }
        lock();
        if (pix) {
            pl_art_trim(64 * 64 * 2);
            if ((a = art_slot())) {
                a->art = art;
                a->px = 64;
                a->state = ART_READY;
                a->pix = pix;
                G.art_bytes += 64 * 64 * 2;
            } else {
                free(pix);
            }
        }
    }
    if (!a && (a = art_slot())) {
        a->art = art;
        a->px = (int16_t)px;
        a->state = ART_WANTED;
        ask = 1;
    }
    if (a) {
        a->used = G.polls;
        if (a->state == ART_WANTED) a->order = ++G.art_order;
        if (a->state == ART_READY) p = a->pix;
    }
    unlock();
    if (ask) eng_sig_post(&G.s_work);
    return p;
}

int pl_lyrics_load(core_id track) { return track ? job(JOB_LYRICS, track, 0, 0, 0, NULL) : CORE_ERR_ARG; }

int pl_lyrics_line(int i, int32_t *ms, char *text, size_t size)
{
    int r = CORE_ERR_NOENT;
    if (!G.up) return CORE_ERR_STATE;
    if (i < 0 || !text || !size) return CORE_ERR_ARG;
    lock();
    if (G.lyr && i < G.lyr->n && G.lyr->line[i].text < sizeof G.lyr->text) {
        if (ms) *ms = G.lyr->line[i].ms;
        snprintf(text, size, "%s", G.lyr->text + G.lyr->line[i].text);
        r = CORE_OK;
    }
    unlock();
    return r;
}

/* ======== library changes ======== */

int pl_scan(int force)
{
    if (!G.up) return CORE_ERR_STATE;
    eq_files_read();
    pl_scan_start(force != 0);
    return CORE_OK;
}
int pl_scan_cancel(void)
{
    if (!G.up) return CORE_ERR_STATE;
    lock();
    G.scan_again = G.scan_held = 0;       /* also the one that would follow */
    if (G.scanning) lib_scan_cancel(G.lib);
    unlock();
    return CORE_OK;
}
void pl_scan_status(lib_scan_status *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!G.up) return;
    lock(); *out = G.scan; unlock();
}
int pl_set_favorite(core_id track, int on) { return job(JOB_FAVORITE, track, 0, on != 0, 0, NULL); }
int pl_playlist_new(const char *name) { return name && name[0] ? job(JOB_PL_NEW, 0, 0, 0, 0, name) : CORE_ERR_ARG; }
int pl_playlist_rename(core_id p, const char *name) { return name && name[0] ? job(JOB_PL_RENAME, p, 0, 0, 0, name) : CORE_ERR_ARG; }
int pl_playlist_delete(core_id p) { return job(JOB_PL_DELETE, p, 0, 0, 0, NULL); }
int pl_playlist_add(core_id p, lib_kind kind, core_id id) { return kind_ok(kind) ? job(JOB_PL_ADD, p, id, (int)kind, 0, NULL) : CORE_ERR_ARG; }
int pl_playlist_remove(core_id p, int index) { return job(JOB_PL_REMOVE, p, 0, index, 0, NULL); }
int pl_playlist_move(core_id p, int from, int to) { return job(JOB_PL_MOVE, p, 0, from, to, NULL); }
int pl_playlist_export(core_id p) { return job(JOB_PL_EXPORT, p, 0, 0, 0, NULL); }
int pl_reset_library(int what) { return what > 0 && !(what & ~LIB_RESET_ALL) ? job(JOB_RESET, 0, 0, what, 0, NULL) : CORE_ERR_ARG; }

/* ======== settings ======== */

int32_t pl_setting(cfg_id id) { return (unsigned)id < CFG_COUNT ? cfg_get(id) : 0; }

int32_t pl_set_setting(cfg_id id, int32_t value)
{
    int32_t v, before;
    if (!G.up || (unsigned)id >= CFG_COUNT) return CORE_ERR_STATE;
    if (id == CFG_VOLUME) return pl_set_volume(value);
    if (id >= CFG_EQ_B0 && id <= CFG_EQ_B9) leave_preset();
    if (id == CFG_LINEOUT && value && !lineout_ok()) value = 0;
    before = cfg_get(id);
    v = cfg_set(id, value);
    if (v != before) apply_setting(id, v);
    return v;
}

int pl_setting_describe(cfg_id id, pl_setting_info *out)
{
    const cfg_info *i = (unsigned)id < CFG_COUNT ? cfg_describe(id) : NULL;
    if (!i || !out) return CORE_ERR_ARG;
    out->name = i->name; out->def = i->def; out->min = i->min; out->max = i->max;
    return CORE_OK;
}

int pl_settings_reset(void)
{
    int32_t old[CFG_COUNT];
    int i;
    if (!G.up) return CORE_ERR_STATE;
    for (i = 0; i < CFG_COUNT; i++) old[i] = cfg_get((cfg_id)i);
    cfg_reset();
    for (i = 0; i < CFG_COUNT; i++) if (cfg_get((cfg_id)i) != old[i]) apply_setting((cfg_id)i, cfg_get((cfg_id)i));
    pl_event_out(PL_EV_VOLUME, 0, allowed_volume(), NULL);
    return CORE_OK;
}

const char *pl_eq_preset_name(int p) { return p >= 0 && p < 10 ? eng_eq_preset_names[p] : NULL; }
int pl_eq_preset_bands(int p, int16_t out[CFG_EQ_BANDS])
{
    int i;
    if (p < 0 || p > 9 || !out) return CORE_ERR_ARG;
    for (i = 0; i < CFG_EQ_BANDS; i++) out[i] = p ? eng_eq_presets[p][i] : (int16_t)cfg_get((cfg_id)(CFG_EQ_B0 + i));
    return CORE_OK;
}

/* ======== system ======== */

#define SVC(call) (G.up && !G.no_svc ? (call) : CORE_ERR_STATE)

void pl_get_services(svc_status *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->battery = -1;
    out->sleep_left_s = -1;
    if (G.up && !G.no_svc) svc_get_status(out);
}

int pl_activity(void)
{
    if (!G.up) return CORE_ERR_STATE;
    pl_todo(DO_UNFADE);
    return G.no_svc ? CORE_OK : svc_activity();
}

int pl_screen(int on)
{
    if (!G.up) return CORE_ERR_STATE;
    eng_set_screen(G.eng, on != 0);
    lock(); G.dark = !on; unlock();
    if (on && !G.no_svc) svc_activity();    /* also when it was lit only for a moment */
    return CORE_OK;
}

int pl_output(core_port port)
{
    pl_msg *m = NULL;
    if ((unsigned)port >= PORT_COUNT) return CORE_ERR_ARG;
    if (!G.up) return CORE_ERR_STATE;
    lock();
    if (!G.lent && (m = msg_room()) != NULL) {
        if (!++G.out_no) G.out_no = 1;
        m->type = MSG_OUTPUT;
        m->a = (int)port;
        m->no = G.out_no;
        G.out_st.state = PL_OUT_WORKING;
        G.out_st.wanted = port;
        G.out_st.error = CORE_OK;
        ev_put(PL_EV_OUTPUT, (uint32_t)port, PL_OUT_WORKING, NULL);
    }
    unlock();
    if (!m) return CORE_ERR_BUSY;
    eng_sig_post(&G.s_ctl);
    return CORE_OK;
}

void pl_get_output(pl_output_status *o)
{
    if (!o) return;
    memset(o, 0, sizeof *o);
    if (!G.up) return;
    lock();
    *o = G.out_st;
    o->port = G.port_told;
    unlock();
}

/* These follow a setting, so that they are on again after the next start. The services write it. */
int pl_bt_enable(int on) { return SVC(svc_bt_enable(on)); }
int pl_bt_scan(int on) { return SVC(svc_bt_scan(on)); }
int pl_bt_devices(svc_bt_device *out, int max) { return SVC(svc_bt_devices(out, max)); }
int pl_bt_pair(const char *addr) { return SVC(svc_bt_pair(addr)); }
int pl_bt_connect(const char *addr) { return SVC(svc_bt_connect(addr)); }
int pl_bt_disconnect(const char *addr) { return SVC(svc_bt_disconnect(addr)); }
int pl_bt_forget(const char *addr) { return SVC(svc_bt_forget(addr)); }
int pl_wifi_enable(int on) { return SVC(svc_wifi_enable(on)); }
int pl_wifi_scan(void) { return SVC(svc_wifi_scan()); }
int pl_wifi_networks(svc_wifi_net *out, int max) { return SVC(svc_wifi_networks(out, max)); }
int pl_wifi_connect(const char *ssid, const char *password) { return SVC(svc_wifi_connect(ssid, password)); }
int pl_wifi_forget(const char *ssid) { return SVC(svc_wifi_forget(ssid)); }
int pl_reset_networks(void) { return SVC(svc_wifi_forget_all()); }

int pl_usb_mode(svc_usb_mode mode) { return (unsigned)mode > USB_CHARGE ? CORE_ERR_ARG : SVC(msg(MSG_USB_MODE, (int)mode, NULL)); }
int pl_card_eject(int card) { return SVC(msg(MSG_EJECT, card, NULL)); }
int pl_sleep_timer(int minutes) { return minutes < 0 ? CORE_ERR_ARG : SVC(svc_sleep_timer(minutes)); }
int pl_power_off(void) { return SVC(msg(MSG_POWER_OFF, 0, NULL)); }
int pl_reboot(void) { return SVC(msg(MSG_REBOOT, 0, NULL)); }
int pl_start_updater(void) { return SVC(msg(MSG_UPDATER, 0, NULL)); }
int pl_set_clock(int64_t t) { return SVC(svc_set_clock(t)); }

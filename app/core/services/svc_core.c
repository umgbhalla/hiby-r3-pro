/* svc_core.c - the heart of core/services: commands in, jobs out, events and status.
 * The threads and sockets are in svc_loop.c, so tests can drive this file step by step. */
#include "svc_int.h"

#include <stdio.h>
#include <string.h>

svc_core svc_G = { .mu = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER };

/* ---- events and status -------------------------------------------------- */
void svc_event_out(svc_core *S, svc_event_type t, int32_t value, const char *text)
{
    svc_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = t;
    ev.value = value;
    if (text) svc_copy(ev.text, sizeof ev.text, text);
    if (S->hooks.event) S->hooks.event(S->hooks.ctx, &ev);
}

void svc_error(svc_core *S, int code, const char *text)
{
    if (!S->dropping) svc_event_out(S, SVC_EV_ERROR, code, text);
}

void svc_publish(svc_core *S)
{
    S->st.sleep_left_s = -1;                       /* worked out when somebody asks */
    S->st.bt_scanning = S->bt_scanning || S->bt_scan_want;
    S->st.wifi_scanning = S->wifi_scan_due || S->wifi_scan_want;
    pthread_mutex_lock(&S->mu);
    /* st starts from zeroed memory and is only ever changed field by field */
    int diff = memcmp(&S->pub, &S->st, sizeof S->st) != 0 || (S->pub_sleep != 0) != (S->sleep_due != 0);
    memcpy(&S->pub, &S->st, sizeof S->st);         /* with the padding, for the next memcmp */
    S->pub_sleep = S->sleep_due;
    pthread_mutex_unlock(&S->mu);
    if (diff) svc_event_out(S, SVC_EV_STATUS, 0, NULL);
}

void svc_get_status(svc_status *out)
{
    svc_core *S = &svc_G;
    if (!out) return;
    pthread_mutex_lock(&S->mu);
    if (S->running) {
        *out = S->pub;
        if (S->pub_sleep) {
            int64_t left = S->pub_sleep - S->os->now(S->os->ctx);
            out->sleep_left_s = left > 0 ? (int32_t)((left + 999) / 1000) : 0;
        }
    } else {
        memset(out, 0, sizeof *out);
        out->battery = -1;
        out->usb_mode = USB_CHARGE;
        out->sleep_left_s = -1;
    }
    pthread_mutex_unlock(&S->mu);
}

/* ---- jobs --------------------------------------------------------------- */
int svc_job_add(svc_core *S, const svc_job *j)
{
    if (S->job_count == SVC_JOBS || S->dropping) return CORE_ERR_BUSY;
    S->jobs[(S->job_head + S->job_count) % SVC_JOBS] = *j;
    S->job_count++;
    return CORE_OK;
}

/* Each of them may have set a "busy" mark that only its done() takes back. */
void svc_jobs_drop(svc_core *S)
{
    S->dropping = 1;
    for (int i = S->job_running; i < S->job_count; i++) {
        svc_job *q = &S->jobs[(S->job_head + i) % SVC_JOBS], j = *q;
        svc_wipe(q, sizeof *q);
        j.rc = CORE_ERR_CANCEL;
        if (j.done) j.done(S, &j);
        svc_wipe(j.s2, sizeof j.s2);
    }
    S->job_count = S->job_running;
    S->dropping = 0;
}

svc_job *svc_job_next(svc_core *S)
{
    if (!S->job_count || S->job_running) return NULL;
    S->job_running = 1;
    return &S->jobs[S->job_head];
}

void svc_job_finish(svc_core *S)
{
    svc_job j = S->jobs[S->job_head];
    svc_wipe(&S->jobs[S->job_head], sizeof j);     /* it may hold a password */
    S->job_head = (S->job_head + 1) % SVC_JOBS;
    S->job_count--;
    S->job_running = 0;
    if (j.done) j.done(S, &j);
    svc_wipe(j.s2, sizeof j.s2);
}

int svc_ask_sys(svc_core *S, svc_job *j, const char *msg)
{
    char reply[64] = "";
    (void)j;
    if (!S->have_sys) return CORE_ERR_STATE;       /* the stock player is running */
    int rc = S->os->ask(S->os->ctx, SOCK_SYS, msg, reply, sizeof reply, 3000);
    if (rc < 0) return rc;
    return svc_starts(reply, "OK") ? CORE_OK : svc_starts(reply, "Unknown") ? CORE_ERR_UNSUPP : CORE_ERR_IO;
}

/* ---- commands ----------------------------------------------------------- */
int svc_post(const svc_cmd *c)
{
    svc_core *S = &svc_G;
    int rc = CORE_OK;
    pthread_mutex_lock(&S->mu);
    if (!S->running) rc = CORE_ERR_STATE;
    else if (S->cmd_count == SVC_CMDS) rc = CORE_ERR_BUSY;
    else S->cmds[(S->cmd_head + S->cmd_count++) % SVC_CMDS] = *c;
    pthread_mutex_unlock(&S->mu);
    if (!rc) svc_kick();
    return rc;
}

static int post(int kind, int a, int64_t l, const char *s1)
{
    svc_cmd c;
    memset(&c, 0, sizeof c);
    c.kind = kind;
    c.a = a;
    c.l = l;
    if (s1) svc_copy(c.s1, sizeof c.s1, s1);
    return svc_post(&c);
}

static void run_cmd(svc_core *S, const svc_cmd *c)
{
    if (S->off_mode && c->kind != CMD_RELEASED) return;      /* going down: nothing new */
    switch (c->kind) {
    case CMD_BT_ENABLE: case CMD_BT_SCAN: case CMD_BT_PAIR: case CMD_BT_CONNECT:
    case CMD_BT_DISCONNECT: case CMD_BT_FORGET: case CMD_BT_CODEC:
        svc_bt_cmd(S, c);
        break;
    case CMD_WIFI_ENABLE: case CMD_WIFI_SCAN: case CMD_WIFI_CONNECT: case CMD_WIFI_FORGET:
    case CMD_WIFI_FORGET_ALL:
    case CMD_AIRPLAY: case CMD_DLNA:
        svc_wifi_cmd(S, c);
        break;
    case CMD_USB_MODE: svc_usb_cmd(S, c); break;
    case CMD_EJECT:    svc_card_cmd(S, c); break;
    default:           svc_power_cmd(S, c); break;
    }
}

void svc_wake_at(svc_core *S, int64_t t)
{
    if (t && t < S->wake) S->wake = t;
}

static void flush_work(svc_core *S, svc_job *j) { (void)S; j->rc = cfg_flush(0); }
static void flush_done(svc_core *S, svc_job *j)
{
    if (j->rc) svc_error(S, j->rc, "settings could not be saved");
}

static int flush_queued(const svc_core *S)
{
    for (int i = 0; i < S->job_count; i++)
        if (S->jobs[(S->job_head + i) % SVC_JOBS].work == flush_work) return 1;
    return 0;
}

void svc_step(svc_core *S)
{
    S->now = S->os->now(S->os->ctx);
    for (int i = 0; i < SVC_CMDS; i++) {
        svc_cmd c;
        pthread_mutex_lock(&S->mu);
        int have = S->cmd_count > 0;
        if (have) {
            c = S->cmds[S->cmd_head];
            svc_wipe(&S->cmds[S->cmd_head], sizeof c);
            S->cmd_head = (S->cmd_head + 1) % SVC_CMDS;
            S->cmd_count--;
        }
        pthread_mutex_unlock(&S->mu);
        if (!have) break;
        run_cmd(S, &c);
        svc_wipe(&c, sizeof c);
    }
    S->wake = S->now + 10000;                      /* never faster than this without a reason */
    if (!S->off_mode) {
        svc_jack_tick(S);
        svc_card_tick(S);
        svc_usb_tick(S);
        svc_bt_tick(S);
        svc_wifi_tick(S);
        svc_live_tick(S);
        int w = svc_cfg_wait();
        if (w == 0 && !flush_queued(S)) {
            svc_job j = { .work = flush_work, .done = flush_done };
            svc_job_add(S, &j);
        } else if (w > 0) {
            svc_wake_at(S, S->now + w);
        }
    }
    svc_power_tick(S);
    svc_publish(S);
}

void svc_core_init(svc_core *S, const svc_os *os, const svc_hooks *hooks, int have_sys)
{
    /* everything before mu is ours alone; the lock itself stays as it is */
    memset(S, 0, offsetof(svc_core, mu));
    S->os = os;
    S->have_sys = have_sys;
    S->now = os->now(os->ctx);
    S->st.battery = -1;
    S->st.usb_mode = USB_CHARGE;
    pthread_mutex_lock(&S->mu);
    S->quit = S->cmd_head = S->cmd_count = S->pub_bt_n = S->pub_net_n = S->np_new = S->worker_done = S->uac_lent = 0;
    S->to_worker = NULL;
    S->uac = S->air_fd = -1;
    S->uac_told = S->air_told = 0;
    S->live_open = S->live_pending = S->live_closed = 0;
    memset(&S->dl, 0, sizeof S->dl);
    S->dl.seek = -1;
    memset(S->tag, 0, sizeof S->tag);
    S->air_tag_at = 0;
    S->live_fmt[0] = 0;
    S->live_quiet = 0;
    memset(&S->pub, 0, sizeof S->pub);
    S->pub_sleep = 0;
    atomic_store(&S->activity, 0);
    pthread_mutex_unlock(&S->mu);
    svc_power_init(S);
    svc_jack_read(S);
    svc_usb_init(S);
    svc_card_init(S);
    svc_bt_init(S);
    svc_wifi_init(S);
    if (hooks) S->hooks = *hooks;                  /* from here on: what was found at start is no event */
    pthread_mutex_lock(&S->mu);
    S->st.sleep_left_s = -1;
    memcpy(&S->pub, &S->st, sizeof S->st);
    S->running = 1;
    pthread_mutex_unlock(&S->mu);
}

/* ---- outside text ------------------------------------------------------- */
typedef struct uevent { const char *action, *subsystem, *name, *state, *usb_state, *dev; } uevent;

static const char *value_of(const char *line, const char *key)
{
    size_t k = strlen(key);
    return !strncmp(line, key, k) && line[k] == '=' ? line + k + 1 : NULL;
}

void svc_on_uevent(svc_core *S, const char *buf, size_t n)
{
    uevent u = { "", "", "", "", "", "" };
    const char *v, *end = buf + n;
    if (!n || buf[n - 1] != 0) return;             /* the kernel always ends each line with NUL */
    for (const char *p = buf; p < end; p += strlen(p) + 1) {
        if ((v = value_of(p, "ACTION"))) u.action = v;
        else if ((v = value_of(p, "SUBSYSTEM"))) u.subsystem = v;
        else if ((v = value_of(p, "SWITCH_NAME"))) u.name = v;
        else if ((v = value_of(p, "SWITCH_STATE"))) u.state = v;
        else if ((v = value_of(p, "USB_STATE"))) u.usb_state = v;
        else if ((v = value_of(p, "DEVNAME"))) u.dev = v;
    }
    S->now = S->os->now(S->os->ctx);
    if (!strcmp(u.subsystem, "switch")) {
        static const struct { const char *name; int bit; } sw[] = {
            { "headset", JACK_HEADSET }, { "lineout", JACK_LINEOUT }, { "balance", JACK_BALANCED }, { "spdif", JACK_SPDIF }
        };
        for (size_t i = 0; i < sizeof sw / sizeof *sw; i++)
            if (!strcmp(u.name, sw[i].name)) {
                svc_jack_set(S, sw[i].bit, svc_num(u.state, 0) != 0);   /* at once: silence depends on it */
                svc_publish(S);
            }
    } else if (!strcmp(u.subsystem, "power_supply")) {
        svc_power_uevent(S);
    } else if (!strcmp(u.subsystem, "block")) {
        if (!strcmp(u.action, "remove")) svc_card_pulled(S, u.dev);
        svc_card_check(S, strcmp(u.action, "add") ? 0 : 1000);     /* until mdev has made the nodes */
    } else if (!strcmp(u.subsystem, "sound")) {
        S->snd_check = S->now + 300;
    } else if (!strcmp(u.subsystem, "android_usb") && *u.usb_state) {
        svc_usb_state(S, u.usb_state);
    }
}

void svc_on_sys(svc_core *S, const char *text)
{
    S->now = S->os->now(S->os->ctx);
    if (svc_starts(text, "BT:")) svc_bt_sys(S, text);
    else if (svc_starts(text, "WIFI:")) svc_wifi_sys(S, text);
    else if (svc_starts(text, "MOUNT:")) svc_card_sys(S, text);
}

void svc_on_key(svc_core *S, int from, int code, int value)
{
    svc_key k;
    if (value != 1) return;                        /* press only: no repeat, no release */
    if (from == KEYS_HEADSET && !cfg_get(CFG_HEADSET_KEYS)) return;
    switch (code) {
    case 164: case 207: case 200: case 201: case 119: k = SVC_KEY_PLAY; break;  /* play/pause, play, CD play, CD pause, pause */
    case 163: k = SVC_KEY_NEXT; break;
    case 165: k = SVC_KEY_PREV; break;
    case 115: k = SVC_KEY_VOL_UP; break;
    case 114: k = SVC_KEY_VOL_DOWN; break;
    default: return;
    }
    atomic_store(&S->activity, 1);
    svc_event_out(S, SVC_EV_KEY, (int32_t)k, NULL);
}

/* ---- public calls ------------------------------------------------------- */
static int printable(const char *s)
{
    for (; *s; s++) if (*s < 32 || *s > 126) return 0;
    return 1;
}

int svc_bt_enable(int on) { return post(CMD_BT_ENABLE, on != 0, 0, NULL); }
int svc_bt_scan(int on)   { return post(CMD_BT_SCAN, on != 0, 0, NULL); }

static int bt_post(int kind, const char *addr)
{
    char m[18];
    if (!svc_is_mac(addr)) return CORE_ERR_ARG;
    svc_find_mac(addr, m);
    return post(kind, 0, 0, m);
}
int svc_bt_pair(const char *addr)       { return bt_post(CMD_BT_PAIR, addr); }
int svc_bt_connect(const char *addr)    { return bt_post(CMD_BT_CONNECT, addr); }
int svc_bt_disconnect(const char *addr) { return bt_post(CMD_BT_DISCONNECT, addr); }
int svc_bt_forget(const char *addr)     { return bt_post(CMD_BT_FORGET, addr); }

int svc_bt_set_codec(svc_bt_codec codec)
{
    if ((unsigned)codec > BT_UAT) return CORE_ERR_ARG;
    return post(CMD_BT_CODEC, (int)codec, 0, NULL);
}

int svc_bt_devices(svc_bt_device *out, int max)
{
    svc_core *S = &svc_G;
    if (!out || max < 0) return CORE_ERR_ARG;
    pthread_mutex_lock(&S->mu);
    int n = S->running ? S->pub_bt_n : 0;
    if (n > max) n = max;
    memcpy(out, S->pub_bt, (size_t)n * sizeof *out);
    pthread_mutex_unlock(&S->mu);
    return n;
}

int svc_bt_now_playing(const core_tags *tags, int64_t dur, int64_t pos, int playing)
{
    svc_core *S = &svc_G;
    if (!tags || pos < 0) return CORE_ERR_ARG;
    pthread_mutex_lock(&S->mu);
    int rc = S->running ? CORE_OK : CORE_ERR_STATE;
    if (!rc) {
        int same = !strcmp(tags->title, S->np_tags.title) && !strcmp(tags->artist, S->np_tags.artist) &&
                   !strcmp(tags->album, S->np_tags.album) && dur == S->np_dur && S->np_state;
        S->np_new = same && S->np_new != 1 ? 2 : 1;
        S->np_tags = *tags;
        S->np_dur = dur;
        S->np_pos = pos;
        S->np_state = playing ? 1 : 2;
    }
    pthread_mutex_unlock(&S->mu);
    if (!rc) svc_kick();
    return rc;
}

int svc_wifi_enable(int on) { return post(CMD_WIFI_ENABLE, on != 0, 0, NULL); }
int svc_wifi_scan(void)     { return post(CMD_WIFI_SCAN, 0, 0, NULL); }

int svc_wifi_networks(svc_wifi_net *out, int max)
{
    svc_core *S = &svc_G;
    if (!out || max < 0) return CORE_ERR_ARG;
    pthread_mutex_lock(&S->mu);
    int n = S->running ? S->pub_net_n : 0;
    if (n > max) n = max;
    memcpy(out, S->pub_net, (size_t)n * sizeof *out);
    pthread_mutex_unlock(&S->mu);
    return n;
}

int svc_wifi_connect(const char *ssid, const char *password)
{
    svc_cmd c;
    memset(&c, 0, sizeof c);
    if (!ssid || !*ssid || strlen(ssid) > 32) return CORE_ERR_ARG;
    if (password) {
        size_t n = strlen(password);
        uint8_t k[32];
        int raw = n == 64 && !svc_unhex(k, 32, password);
        svc_wipe(k, sizeof k);
        if (!raw && (n < 8 || n > 63 || !printable(password))) return CORE_ERR_ARG;
        memcpy(c.s2, password, n + 1);
        c.a = 1;
    }
    c.kind = CMD_WIFI_CONNECT;
    memcpy(c.s1, ssid, strlen(ssid) + 1);
    int rc = svc_post(&c);
    svc_wipe(&c, sizeof c);
    return rc;
}

int svc_wifi_forget(const char *ssid)
{
    svc_cmd c;
    memset(&c, 0, sizeof c);
    if (!ssid || !*ssid || strlen(ssid) > 32) return CORE_ERR_ARG;
    c.kind = CMD_WIFI_FORGET;
    memcpy(c.s1, ssid, strlen(ssid) + 1);
    return svc_post(&c);
}

int svc_wifi_forget_all(void) { return post(CMD_WIFI_FORGET_ALL, 0, 0, NULL); }

int svc_airplay(int on) { return post(CMD_AIRPLAY, on != 0, 0, NULL); }
int svc_dlna(int on)    { return post(CMD_DLNA, on != 0, 0, NULL); }

/* Gates are files, so they are checked here and the caller hears "no" at once. */
static int gate(const char *path)
{
    svc_core *S = &svc_G;
    pthread_mutex_lock(&S->mu);
    const svc_os *os = S->running ? S->os : NULL;
    pthread_mutex_unlock(&S->mu);
    return !os ? CORE_ERR_STATE : os->exists(os->ctx, path) == 1 ? CORE_OK : CORE_ERR_UNSUPP;
}

int svc_usb_set_mode(svc_usb_mode mode)
{
    if ((unsigned)mode > USB_CHARGE) return CORE_ERR_ARG;
    int rc = SVC_DEV && mode != USB_CHARGE ? gate(GATE_USB) : CORE_OK;
    return rc ? rc : post(CMD_USB_MODE, (int)mode, 0, NULL);
}

int svc_audio_released(int n) { return post(CMD_RELEASED, n, 0, NULL); }
int svc_card_eject(int card) { return card < 0 || card > 1 ? CORE_ERR_ARG : post(CMD_EJECT, card, 0, NULL); }

int svc_sleep_timer(int minutes)
{
    const cfg_info *i = cfg_describe(CFG_SLEEP_MIN);
    return minutes < 0 || minutes > i->max ? CORE_ERR_ARG : post(CMD_SLEEP, minutes, 0, NULL);
}

int svc_activity(void)
{
    atomic_store(&svc_G.activity, 1);              /* seen at the next step: no wakeup for a touch */
    return CORE_OK;
}

int svc_suspend(void)
{
    int rc = gate(GATE_SUSPEND);
    return rc ? rc : post(CMD_SUSPEND, 0, 0, NULL);
}

int svc_power_off(void)     { return post(CMD_OFF, OFF_POWER, 0, NULL); }
int svc_reboot(void)        { return post(CMD_OFF, OFF_REBOOT, 0, NULL); }

int svc_start_updater(void)
{
    int rc = gate(GATE_RECOVERY);
    return rc ? rc : post(CMD_OFF, OFF_RECOVERY, 0, NULL);
}

int svc_set_clock(int64_t t)
{
    /* 2020-01-01 .. 2037-12-31: the kernel has 32-bit time */
    return t < 1577836800 || t > 2145916799 ? CORE_ERR_ARG : post(CMD_CLOCK, 0, t, NULL);
}

int svc_led(int on) { return post(CMD_LED, on != 0, 0, NULL); }

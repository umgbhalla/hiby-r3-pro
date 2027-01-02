/* svc_bt.c - Bluetooth output and its remote keys' owner, through the stock sys_server.
 *
 * A request gets "OK" at once and its result later on the other socket, as
 * "BT:<what>:OK" or "BT:<what>:FAIL". bt-monitor also reports links by itself ("BT:CHANGE"). */
#include "svc_int.h"

#include <stdio.h>
#include <string.h>

#define ON_MS       30000
#define LINK_MS     30000
#define SCAN_MS     12000     /* one search of the chip takes 10.24 s; bt-adapter writes its list only at the end */
#define AUDIO_CONF  "/etc/bluetooth/audio.conf"

/* ---- list --------------------------------------------------------------- */
static void list_publish(svc_core *S)
{
    pthread_mutex_lock(&S->mu);
    memcpy(S->pub_bt, S->bt_dev, sizeof S->pub_bt);
    S->pub_bt_n = S->bt_count;
    pthread_mutex_unlock(&S->mu);
    svc_event_out(S, SVC_EV_BT_LIST, S->bt_count, NULL);
}

static svc_bt_device *find(svc_core *S, const char *addr)
{
    for (int i = 0; i < S->bt_count; i++)
        if (!strcmp(S->bt_dev[i].addr, addr)) return &S->bt_dev[i];
    return NULL;
}

/* a: 1 the full list of known devices, 0 what a scan found */
static void list_work(svc_core *S, svc_job *j)
{
    const char *f = j->a ? BT_LIST_FILE : BT_SCAN_FILE;
    int n = S->os->read(S->os->ctx, f, S->text, sizeof S->text);
    j->rc = n < 0 ? n : svc_bt_list_parse(S->text, (size_t)n, S->res.bt, SVC_BT_MAX);
}

static void list_done(svc_core *S, svc_job *j)
{
    if (j->rc < 0 || S->st.bt == LINK_OFF) return;
    if (j->a)                                      /* forgotten ones stay only as scan results */
        for (int i = 0; i < S->bt_count; i++) S->bt_dev[i].paired = 0;
    for (int i = 0; i < j->rc; i++) {
        svc_bt_device *r = &S->res.bt[i], *d = find(S, r->addr);
        int known = j->a || r->paired;
        if (!d) {
            if (S->bt_count < SVC_BT_MAX) d = &S->bt_dev[S->bt_count++];
            else {                                 /* full: a known device pushes out a stranger */
                for (int k = 0; known && k < SVC_BT_MAX && !d; k++)
                    if (!S->bt_dev[k].paired && !S->bt_dev[k].connected) d = &S->bt_dev[k];
                if (!d) continue;
            }
            *d = *r;
            d->connected = 0;
        } else {
            if (strcmp(r->name, r->addr)) memcpy(d->name, r->name, sizeof d->name);
            d->audio = r->audio;
        }
        if (known) d->paired = 1;
        /* Only an audio link counts as connected, and for the one we use. */
        if (!strcmp(d->addr, S->st.bt_addr)) { d->connected = 1; memcpy(S->st.bt_name, d->name, sizeof S->st.bt_name); }
    }
    list_publish(S);
}

static void list_read(svc_core *S, int known)
{
    svc_job j = { .work = list_work, .done = list_done, .a = known };
    svc_job_add(S, &j);
}

/* ---- requests ----------------------------------------------------------- */
static void ask_work(svc_core *S, svc_job *j)
{
    if (j->b) S->os->remove(S->os->ctx, BT_SCAN_FILE);    /* or we would show the last scan again */
    j->rc = svc_ask_sys(S, j, j->s1);
}

static void op_end(svc_core *S, int code, const char *text)
{
    int op = S->bt_op;
    S->bt_op = BTOP_NONE;
    S->bt_until = S->bt_retry = 0;
    if (op == BTOP_ON) { S->st.bt = code ? LINK_FAILED : LINK_IDLE; if (code) S->bt_scan_want = 0; }
    else if (S->st.bt == LINK_CONNECTING) S->st.bt = S->st.bt_addr[0] ? LINK_CONNECTED : LINK_IDLE;
    if (code) svc_error(S, code, text);
}

static void op_asked(svc_core *S, svc_job *j)
{
    if (j->rc && j->a == S->bt_op) op_end(S, j->rc, "Bluetooth did not answer");
}

static void quiet_done(svc_core *S, svc_job *j) { (void)S; (void)j; }

static int ask(svc_core *S, const char *what, const char *addr, int op)
{
    svc_job j = { .work = ask_work, .done = op ? op_asked : quiet_done, .a = op };
    snprintf(j.s1, sizeof j.s1, "BT:%s%s%s", what, addr ? ":" : "", addr ? addr : "");
    j.b = !strcmp(what, "SCAN");
    return svc_job_add(S, &j);
}

static void op_start(svc_core *S, int op, const char *what, const char *addr, int ms)
{
    S->bt_op = op;
    S->bt_until = S->now + ms;
    if (addr) svc_copy(S->bt_target, sizeof S->bt_target, addr);
    if (ask(S, what, addr, op)) op_end(S, CORE_ERR_BUSY, "busy, try again");
}

static void scan_start(svc_core *S)
{
    S->bt_scan_want = 0;
    if (S->bt_scanning) return;
    if (ask(S, "SCAN", NULL, 0)) { svc_error(S, CORE_ERR_BUSY, "busy, try again"); return; }
    S->bt_scanning = 1;
    S->bt_scan_end = S->now + SCAN_MS;
    S->bt_scan_read = S->now + 3000;
}

static void scan_stop(svc_core *S)
{
    S->bt_scan_want = 0;
    if (!S->bt_scanning) return;
    S->bt_scanning = 0;
    S->bt_scan_end = S->bt_scan_read = 0;
    ask(S, "CANCEL_SCAN", NULL, 0);
    list_read(S, 0);
}

static void linked(svc_core *S, const char *addr)
{
    svc_bt_device *d = find(S, addr);
    int was = S->st.bt == LINK_CONNECTED && !strcmp(S->st.bt_addr, addr);
    for (int i = 0; i < S->bt_count; i++) S->bt_dev[i].connected = 0;
    svc_copy(S->st.bt_addr, sizeof S->st.bt_addr, addr);
    svc_copy(S->st.bt_name, sizeof S->st.bt_name, d ? d->name : addr);
    if (d) d->connected = d->paired = 1;
    S->st.bt = LINK_CONNECTED;
    if (!was) {
        pthread_mutex_lock(&S->mu);
        if (S->np_state) S->np_new = 1;            /* a new display wants the whole title */
        pthread_mutex_unlock(&S->mu);
    }
    list_publish(S);
}

static void unlinked(svc_core *S)
{
    for (int i = 0; i < S->bt_count; i++) S->bt_dev[i].connected = 0;
    S->st.bt_addr[0] = S->st.bt_name[0] = S->st.bt_codec[0] = 0;
    memset(S->st.bt_addr, 0, sizeof S->st.bt_addr);
    if (S->st.bt == LINK_CONNECTED) S->st.bt = LINK_IDLE;
    list_publish(S);
}

/* ---- codec -------------------------------------------------------------- */
/* UAT is HiBy's own. aptX is not offered: svc_bt_codec has no place for it. */
static const char *const codec_name[] = { "LDAC_ABR", "SBC", "AAC", "LDAC_SQ", "UAT_600" };

static void codec_work(svc_core *S, svc_job *j)
{
    const char *name = codec_name[j->a];
    const char *const argv[] = { "/bin/sh", "/usr/bin/bt_codec", name, NULL };    /* a stock script */
    int n = S->os->read(S->os->ctx, AUDIO_CONF, S->text, sizeof S->text);
    if (n > 0) {
        /* As delivered there is no such line. Then "automatic" is what the stock daemon does by itself. */
        if (j->a == BT_AUTO && !strstr(S->text, "DefaultCodec=")) return;
        /* This file is on the flash: leave it alone when it already says so. */
        for (const char *p = S->text; (p = strstr(p, "DefaultCodec")) != NULL; p++) {
            const char *v = p + 12, *e;
            v += strspn(v, " \t=\"");
            e = v + strcspn(v, " \t\r\n\"");
            if ((p == S->text || p[-1] == '\n') && (size_t)(e - v) == strlen(name) && !memcmp(v, name, (size_t)(e - v))) return;
        }
    }
    if (S->os->run(S->os->ctx, argv, 5000) != 0) j->rc = CORE_ERR_IO;
}

static void codec_done(svc_core *S, svc_job *j)
{
    if (j->rc) svc_error(S, j->rc, "the Bluetooth codec was not changed");
}

static void codec_apply(svc_core *S)
{
    svc_job j = { .work = codec_work, .done = codec_done, .a = (int)cfg_get(CFG_BT_CODEC) };
    svc_job_add(S, &j);
}

/* ---- what the headset shows --------------------------------------------- */
typedef struct np_line { const char *key, *value; } np_line;

static void play_work(svc_core *S, svc_job *j)
{
    core_tags t;
    int64_t dur, pos;
    int state;
    char line[CORE_TEXT + 32], v[CORE_TEXT];
    const svc_os *os = S->os;
    pthread_mutex_lock(&S->mu);
    t = S->np_tags;
    dur = S->np_dur;
    pos = S->np_pos;
    state = S->np_state;
    pthread_mutex_unlock(&S->mu);
#define SEND(...) do { \
        snprintf(line, sizeof line, __VA_ARGS__); \
        j->rc = os->ask(os->ctx, SOCK_MEDIA, line, NULL, 0, 1000); \
        if (j->rc < 0) return; \
    } while (0)
    if (j->a == 1) {
        const np_line l[] = { { "Title", t.title }, { "Artist", t.artist }, { "Album", t.album }, { "Genre", t.genre } };
        SEND("TrackChanged Start");
        for (int i = 0; i < 4; i++) {
            svc_clean(v, sizeof v, l[i].value);
            SEND("TrackChanged %s=%s", l[i].key, v);
        }
        if (dur > 0 && dur < INT32_MAX) SEND("TrackChanged Duration=%d", (int)dur);
        SEND("TrackChanged End");
    }
    SEND("PropertyChanged Status=%s", state == 1 ? "playing" : "paused");
    SEND("PropertyChanged Position=%d", (int)(pos < INT32_MAX ? pos : INT32_MAX));
#undef SEND
}

void svc_bt_play(svc_core *S)
{
    if (S->st.bt != LINK_CONNECTED) return;
    pthread_mutex_lock(&S->mu);
    int what = S->np_new;
    S->np_new = 0;
    pthread_mutex_unlock(&S->mu);
    if (!what) return;
    svc_job j = { .work = play_work, .a = what };
    if (svc_job_add(S, &j)) {
        pthread_mutex_lock(&S->mu);
        if (!S->np_new) S->np_new = what;
        pthread_mutex_unlock(&S->mu);
    }
}

/* ---- commands ----------------------------------------------------------- */
static void bt_on(svc_core *S)
{
    if (S->st.bt != LINK_OFF && S->st.bt != LINK_FAILED) return;
    S->st.bt = LINK_STARTING;
    codec_apply(S);                                /* before bluetoothd reads the file */
    op_start(S, BTOP_ON, "ON", NULL, ON_MS);
}

static void bt_off(svc_core *S)
{
    if (S->st.bt == LINK_OFF) return;
    S->bt_scanning = S->bt_scan_want = 0;
    S->bt_scan_end = S->bt_scan_read = 0;
    S->bt_op = BTOP_NONE;
    S->bt_until = S->bt_retry = 0;
    S->bt_count = 0;
    unlinked(S);
    S->st.bt = LINK_OFF;
    ask(S, "OFF", NULL, 0);
}

void svc_bt_cmd(svc_core *S, const svc_cmd *c)
{
    if (c->kind == CMD_BT_ENABLE) {
        cfg_set(CFG_BT_ON, c->a);
        if (c->a) bt_on(S); else bt_off(S);
        return;
    }
    if (c->kind == CMD_BT_CODEC) {
        cfg_set(CFG_BT_CODEC, c->a);
        codec_apply(S);
        return;
    }
    if (c->kind == CMD_BT_SCAN && !c->a) { scan_stop(S); return; }
    if (c->kind == CMD_BT_SCAN && S->st.bt == LINK_STARTING) { S->bt_scan_want = 1; return; }
    if (S->st.bt < LINK_IDLE || S->st.bt == LINK_FAILED) { svc_error(S, CORE_ERR_STATE, "Bluetooth is off"); return; }
    if (S->bt_op) { svc_error(S, CORE_ERR_BUSY, "Bluetooth is busy"); return; }
    switch (c->kind) {
    case CMD_BT_SCAN:
        scan_start(S);
        break;
    case CMD_BT_PAIR: case CMD_BT_CONNECT: {
        svc_bt_device *d = find(S, c->s1);
        scan_stop(S);                              /* a scan and a new link disturb each other */
        if (S->st.bt == LINK_CONNECTED && !strcmp(S->st.bt_addr, c->s1)) break;
        S->st.bt = LINK_CONNECTING;
        if (c->kind == CMD_BT_PAIR && !(d && d->paired)) op_start(S, BTOP_PAIR, "PAIR", c->s1, LINK_MS);
        else op_start(S, BTOP_CONNECT, "CONNECT", c->s1, LINK_MS);
        break;
    }
    case CMD_BT_DISCONNECT: op_start(S, BTOP_DISCONNECT, "DISCONNECT", c->s1, LINK_MS); break;
    case CMD_BT_FORGET:     op_start(S, BTOP_FORGET, "UNPAIR", c->s1, LINK_MS); break;
    default: break;
    }
}

/* ---- results ------------------------------------------------------------ */
static void op_result(svc_core *S, int ok)
{
    char addr[18];
    memcpy(addr, S->bt_target, sizeof addr);
    switch (S->bt_op) {
    case BTOP_ON:
        op_end(S, ok ? CORE_OK : CORE_ERR_IO, "Bluetooth did not start");
        if (ok) ask(S, "LIST", NULL, 0);
        if (ok && S->bt_scan_want) scan_start(S);
        break;
    case BTOP_PAIR: {
        svc_bt_device *d = find(S, addr);
        if (!ok) { op_end(S, CORE_ERR_IO, "pairing failed"); break; }
        if (d) d->paired = 1;
        op_start(S, BTOP_CONNECT, "CONNECT", addr, LINK_MS);
        ask(S, "LIST", NULL, 0);
        break;
    }
    case BTOP_CONNECT:
        if (ok) linked(S, addr);
        op_end(S, ok ? CORE_OK : CORE_ERR_IO, "the device did not connect");
        break;
    case BTOP_DISCONNECT:
        op_end(S, ok ? CORE_OK : CORE_ERR_IO, "the device did not disconnect");
        if (ok && !strcmp(S->st.bt_addr, addr)) unlinked(S);
        break;
    case BTOP_FORGET:
        op_end(S, ok ? CORE_OK : CORE_ERR_IO, "the device was not removed");
        if (ok) {
            if (!strcmp(S->st.bt_addr, addr)) unlinked(S);
            for (int i = 0; i < S->bt_count; i++)
                if (!strcmp(S->bt_dev[i].addr, addr)) {
                    S->bt_dev[i] = S->bt_dev[--S->bt_count];
                    break;
                }
            list_publish(S);
        }
        break;
    default: break;
    }
}

static void change(svc_core *S, const char *t)
{
    char m[18];
    int have = svc_find_mac(t, m);
    if (!strstr(t, "AudioSink")) return;           /* HID and AudioSource links are not our output */
    if (strstr(t, "disconnected")) {
        if (S->st.bt_addr[0] && (!have || !strcmp(m, S->st.bt_addr))) unlinked(S);
    } else if (strstr(t, "connected")) {
        const char *addr = have ? m : S->bt_op == BTOP_CONNECT ? S->bt_target : NULL;
        if (!addr) return;
        char a[18];
        memcpy(a, addr, sizeof a);
        linked(S, a);
        if (S->bt_op == BTOP_CONNECT && !strcmp(S->bt_target, a)) op_end(S, CORE_OK, NULL);
    }
}

void svc_bt_sys(svc_core *S, const char *t)
{
    static const struct { const char *what; int op; } ops[] = {
        { "BT:ON:", BTOP_ON }, { "BT:PAIR:", BTOP_PAIR }, { "BT:CONNECT:", BTOP_CONNECT },
        { "BT:DISCONNECT:", BTOP_DISCONNECT }, { "BT:UNPAIR:", BTOP_FORGET }
    };
    int ok = strstr(t, ":OK") != NULL, fail = strstr(t, ":FAIL") != NULL;
    if (S->st.bt == LINK_OFF) return;              /* late news from before we switched it off */
    if (svc_starts(t, "BT:CHANGE ")) { change(S, t); return; }
    if (svc_starts(t, "BT:CODEC ")) {
        const char *p = strstr(t, "Playback ");
        if (p && S->st.bt_addr[0]) {
            memset(S->st.bt_codec, 0, sizeof S->st.bt_codec);
            svc_clean(S->st.bt_codec, sizeof S->st.bt_codec, p + 9);
            S->st.bt_codec[strcspn(S->st.bt_codec, " ")] = 0;
        }
        return;
    }
    if (svc_starts(t, "BT:ON:WAITINIT")) {         /* the chip is still loading */
        if (S->bt_op == BTOP_ON) S->bt_retry = S->now + 2000;
        return;
    }
    if (svc_starts(t, "BT:SCAN:")) {
        if (ok) list_read(S, 0);
        else if (fail && S->bt_scanning) { S->bt_scanning = 0; S->bt_scan_end = S->bt_scan_read = 0; svc_error(S, CORE_ERR_IO, "the search failed"); }
        return;
    }
    if (svc_starts(t, "BT:LIST:")) { if (ok) list_read(S, 1); return; }
    for (size_t i = 0; i < sizeof ops / sizeof *ops; i++)
        if (svc_starts(t, ops[i].what) && S->bt_op == ops[i].op && (ok || fail)) {
            char m[18];
            if (svc_find_mac(t, m) && ops[i].op != BTOP_ON && strcmp(m, S->bt_target)) return;   /* another one */
            op_result(S, ok);
            return;
        }
}

void svc_bt_init(svc_core *S)
{
    if (cfg_get(CFG_BT_ON) && S->have_sys) bt_on(S);
}

void svc_bt_tick(svc_core *S)
{
    if (S->bt_retry && S->now >= S->bt_retry) { S->bt_retry = 0; ask(S, "ON", NULL, BTOP_ON); }
    if (S->bt_until && S->now >= S->bt_until) {
        int had = S->bt_op;
        op_end(S, CORE_ERR_TIMEOUT, "Bluetooth did not answer");
        if (had == BTOP_CONNECT) ask(S, "DISCONNECT", S->bt_target, 0);    /* or it may connect later, unasked */
    }
    if (S->bt_scanning) {
        if (S->now >= S->bt_scan_end) scan_stop(S);
        else if (S->now >= S->bt_scan_read) { S->bt_scan_read = S->now + 3000; list_read(S, 0); }
    }
    svc_bt_play(S);
    svc_wake_at(S, S->bt_retry);
    svc_wake_at(S, S->bt_until);
    svc_wake_at(S, S->bt_scan_end);
    svc_wake_at(S, S->bt_scan_read);
}

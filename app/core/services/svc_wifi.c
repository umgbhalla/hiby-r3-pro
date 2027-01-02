/* svc_wifi.c - Wi-Fi: sys_server starts and stops the radio, wpa_supplicant does the rest.
 *
 * A password never goes to a shell, a log or a file as text: we send the derived key as hex.
 * A new network is saved only after it worked. */
#include "svc_int.h"

#include <stdio.h>
#include <string.h>

#define ON_MS    30000
#define JOIN_MS  25000

static int wpa(svc_core *S, const char *cmd) { return S->os->wpa(S->os->ctx, cmd, S->text, sizeof S->text); }

static int wpa_ok(svc_core *S, const char *cmd)
{
    int rc = wpa(S, cmd);
    return rc < 0 ? rc : svc_starts(S->text, "OK") ? CORE_OK : CORE_ERR_IO;
}

/* ---- lists -------------------------------------------------------------- */
/* Splits one tab-separated line in place. Returns the number of fields; the last keeps its tabs. */
static int fields(char *line, char *f[], int max)
{
    int n = 0;
    while (n < max) {
        f[n++] = line;
        char *t = n < max ? strchr(line, '\t') : NULL;
        if (!t) break;
        *t = 0;
        line = t + 1;
    }
    return n;
}

static char *next_line(char **p)
{
    char *s = *p;
    if (!*s) return NULL;
    size_t n = strcspn(s, "\n");
    *p = s + n + (s[n] != 0);
    s[n] = 0;
    return s;
}

/* Runs visit on every saved network: id, its SSID, its flags. */
static int each_saved(svc_core *S, void (*visit)(svc_core *, int, const char *, const char *, void *), void *arg)
{
    char *p = S->text, *l, *f[4];
    int rc = wpa(S, "LIST_NETWORKS");
    if (rc < 0) return rc;
    next_line(&p);
    while ((l = next_line(&p))) {
        char ssid[33];
        int n = fields(l, f, 4);
        long id = svc_num(f[0], -1);
        if (n < 2 || id < 0 || id > 10000 || svc_ssid_decode(f[1], strlen(f[1]), ssid) <= 0) continue;
        visit(S, (int)id, ssid, n == 4 ? f[3] : "", arg);
    }
    return CORE_OK;
}

static svc_wifi_net *net_find(svc_result *r, int n, const char *ssid)
{
    for (int i = 0; i < n; i++) if (!strcmp(r->net[i].ssid, ssid)) return &r->net[i];
    return NULL;
}

static void mark_saved(svc_core *S, int id, const char *ssid, const char *flags, void *arg)
{
    int *n = arg;
    svc_wifi_net *w = net_find(&S->res, *n, ssid);
    (void)id;
    if (!w) {
        if (*n == SVC_NET_MAX) return;
        w = &S->res.net[(*n)++];
        memset(w, 0, sizeof *w);
        svc_copy(w->ssid, sizeof w->ssid, ssid);
    }
    w->saved = 1;
    if (strstr(flags, "[CURRENT]")) w->connected = 1;
}

static void list_work(svc_core *S, svc_job *j)
{
    char *p = S->text, *l, *f[5];
    int n = 0;
    j->rc = wpa(S, "SCAN_RESULTS");
    if (j->rc < 0) return;
    next_line(&p);
    while ((l = next_line(&p))) {
        char ssid[33];
        if (fields(l, f, 5) != 5 || svc_ssid_decode(f[4], strlen(f[4]), ssid) <= 0) continue;
        long rssi = svc_num(f[2], -100);
        if (rssi > 0) rssi = rssi > 100 ? -50 : rssi / 2 - 100;   /* some drivers give percent */
        if (rssi < -127) rssi = -127;
        svc_wifi_net *w = net_find(&S->res, n, ssid);
        if (w) { if (rssi > w->rssi) w->rssi = (int8_t)rssi; continue; }   /* one name, many stations */
        if (n == SVC_NET_MAX) {                    /* keep the strongest */
            for (int i = 0; i < n; i++) if (!w || S->res.net[i].rssi < w->rssi) w = &S->res.net[i];
            if (w->rssi >= rssi) continue;
        } else {
            w = &S->res.net[n++];
        }
        memset(w, 0, sizeof *w);
        svc_copy(w->ssid, sizeof w->ssid, ssid);
        w->rssi = (int8_t)rssi;
        w->secured = strstr(f[3], "WPA") || strstr(f[3], "WEP");
    }
    each_saved(S, mark_saved, &n);
    j->rc = n;
}

static void list_done(svc_core *S, svc_job *j)
{
    if (j->rc < 0 || S->st.wifi == LINK_OFF) return;
    memcpy(S->wifi_net, S->res.net, sizeof S->wifi_net);
    S->wifi_count = j->rc;
    for (int i = 1; i < S->wifi_count; i++) {      /* strongest first */
        svc_wifi_net t = S->wifi_net[i];
        int k = i;
        /* saved but out of reach has no level: to the end */
        while (k > 0 && (t.rssi ? t.rssi : -128) > (S->wifi_net[k - 1].rssi ? S->wifi_net[k - 1].rssi : -128)) {
            S->wifi_net[k] = S->wifi_net[k - 1];
            k--;
        }
        S->wifi_net[k] = t;
    }
    pthread_mutex_lock(&S->mu);
    memcpy(S->pub_net, S->wifi_net, sizeof S->pub_net);
    S->pub_net_n = S->wifi_count;
    pthread_mutex_unlock(&S->mu);
    svc_event_out(S, SVC_EV_WIFI_LIST, S->wifi_count, NULL);
}

static void list_read(svc_core *S)
{
    svc_job j = { .work = list_work, .done = list_done };
    svc_job_add(S, &j);
}

/* ---- state -------------------------------------------------------------- */
static void poll_soon(svc_core *S, int ms)
{
    int64_t t = S->now + ms;
    if (!S->wifi_poll || t < S->wifi_poll) S->wifi_poll = t;
}

static void receivers(svc_core *S);

static void poll_work(svc_core *S, svc_job *j)
{
    char v[136];
    memset(&S->res.wifi, 0, sizeof S->res.wifi);
    j->rc = wpa(S, "STATUS");
    if (j->rc < 0) return;
    S->res.wifi.completed = svc_line_value(S->text, "wpa_state", v, sizeof v) && !strcmp(v, "COMPLETED");
    if (!S->res.wifi.completed) return;
    S->res.wifi.id = svc_line_value(S->text, "id", v, sizeof v) ? (int)svc_num(v, -1) : -1;
    if (svc_line_value(S->text, "ssid", v, sizeof v) && svc_ssid_decode(v, strlen(v), S->res.wifi.ssid) < 0) S->res.wifi.ssid[0] = 0;
    if (svc_line_value(S->text, "ip_address", v, sizeof v) && strlen(v) < sizeof S->res.wifi.ip && strspn(v, "0123456789.") == strlen(v))
        svc_copy(S->res.wifi.ip, sizeof S->res.wifi.ip, v);
    if (wpa(S, "SIGNAL_POLL") > 0 && svc_line_value(S->text, "RSSI", v, sizeof v)) {
        long r = svc_num(v, 0);
        S->res.wifi.rssi = r < 0 && r > -128 ? (int)r : 0;
    }
}

static void dhcp_work(svc_core *S, svc_job *j)
{
    /* as the stock script does it: -b goes on in the background when nobody answers */
    static const char *const argv[] = { "/sbin/udhcpc", "-i", "wlan0", "-b", "-q", NULL };
    (void)j;
    S->os->run(S->os->ctx, argv, 15000);
}

static void dhcp_done(svc_core *S, svc_job *j) { (void)j; S->wifi_dhcp = 0; if (S->st.wifi != LINK_OFF) poll_soon(S, 500); }

static void put(char *dst, size_t cap, const char *src)
{
    if (!strcmp(dst, src)) return;
    memset(dst, 0, cap);
    svc_copy(dst, cap, src);
}

static void find_id(svc_core *S, int id, const char *ssid, const char *flags, void *arg)
{
    svc_job *j = arg;
    (void)S; (void)flags;
    if (!strcmp(ssid, j->s1) && id != j->b) j->a = id;
}

/* After a join. b: the network's id, a: 1 it worked, l: 1 we added it */
static void after_work(svc_core *S, svc_job *j)
{
    char c[40];
    int worked = j->a, id = j->b;
    if (j->l && !worked) { snprintf(c, sizeof c, "REMOVE_NETWORK %d", id); wpa_ok(S, c); }
    if (j->l && worked)
        for (int i = 0; i < 8; i++) {              /* older entries with the same name */
            j->a = -1;
            if (each_saved(S, find_id, j) || j->a < 0) break;
            snprintf(c, sizeof c, "REMOVE_NETWORK %d", j->a);
            if (wpa_ok(S, c)) break;
        }
    wpa_ok(S, "ENABLE_NETWORK all");               /* SELECT_NETWORK turned the others off */
    if (j->l && worked && wpa_ok(S, "SAVE_CONFIG")) j->rc = CORE_ERR_IO;
    if (!worked) wpa_ok(S, "RECONNECT");
}

static void after_done(svc_core *S, svc_job *j)
{
    if (j->rc) svc_error(S, j->rc, "the network was not saved");
    if (S->st.wifi != LINK_OFF) list_read(S);
}

static void join_end(svc_core *S, int code, const char *text)
{
    svc_job j = { .work = after_work, .done = after_done, .a = !code, .b = S->wifi_join - 1, .l = S->wifi_is_new };
    memcpy(j.s1, S->wifi_target, sizeof S->wifi_target);
    if (S->wifi_join > 0) svc_job_add(S, &j);
    S->wifi_join = S->wifi_wrong = 0;
    S->wifi_until = 0;
    if (code) {
        if (S->st.wifi == LINK_CONNECTING) S->st.wifi = LINK_IDLE;
        svc_error(S, code, text);
        poll_soon(S, 3000);                        /* an older network may take over again */
    }
}

static void poll_done(svc_core *S, svc_job *j)
{
    S->wifi_polling = 0;
    if (S->st.wifi == LINK_OFF || S->st.wifi == LINK_STARTING) return;
    if (j->rc == CORE_ERR_CANCEL) { poll_soon(S, 1000); return; }     /* never asked: nothing learned */
    int was = S->st.wifi == LINK_CONNECTED;
    int up = j->rc >= 0 && S->res.wifi.completed;
    /* While joining, the old link may still be up, even under the same name: compare the id. */
    int ours = !S->wifi_join || (S->wifi_join > 0 && S->res.wifi.id == S->wifi_join - 1);
    if (up && ours) {
        put(S->st.wifi_ssid, sizeof S->st.wifi_ssid, S->res.wifi.ssid);
        put(S->st.wifi_ip, sizeof S->st.wifi_ip, S->res.wifi.ip);
        S->st.wifi_rssi = (int8_t)S->res.wifi.rssi;
        if (S->res.wifi.ip[0]) {
            S->st.wifi = LINK_CONNECTED;
            S->wifi_ip_wait = 0;
            if (S->wifi_join > 0) join_end(S, CORE_OK, NULL);
            if (!was) receivers(S);
        } else {
            S->st.wifi = LINK_CONNECTING;
            if (!S->wifi_ip_wait) S->wifi_ip_wait = S->now + 3000;      /* the stock one may be at it */
            else if (S->now >= S->wifi_ip_wait && !S->wifi_dhcp) {
                svc_job d = { .work = dhcp_work, .done = dhcp_done };
                S->wifi_dhcp = svc_job_add(S, &d) == CORE_OK;
                S->wifi_ip_wait = S->now + 30000;
            }
        }
    } else {
        put(S->st.wifi_ssid, sizeof S->st.wifi_ssid, "");
        put(S->st.wifi_ip, sizeof S->st.wifi_ip, "");
        S->st.wifi_rssi = 0;
        S->wifi_ip_wait = 0;
        if (!S->wifi_join) S->st.wifi = LINK_IDLE;
    }
    /* Events tell us about changes. This is for the signal level, and for a missed event. */
    poll_soon(S, S->st.wifi == LINK_CONNECTING ? 1000 : 30000);
}

/* ---- forget every network ---- */
static void clear_work(svc_core *S, svc_job *j)
{
    j->rc = wpa_ok(S, "REMOVE_NETWORK all");
    if (!j->rc) j->rc = wpa_ok(S, "SAVE_CONFIG");
    else if (j->rc == CORE_ERR_NOENT) j->rc = S->os->remove(S->os->ctx, WPA_CONF);   /* it does not run, so the file is ours */
}

static void clear_done(svc_core *S, svc_job *j)
{
    svc_error(S, j->rc, j->rc ? "the networks were not removed" : "Wi-Fi networks removed");
    if (S->st.wifi == LINK_OFF || S->st.wifi == LINK_FAILED) return;
    poll_soon(S, 500);
    list_read(S);
}

static void clear_all(svc_core *S)
{
    svc_job j = { .work = clear_work, .done = clear_done };
    S->wifi_clear_want = 0;
    if (S->wifi_join) {                            /* what is being joined goes too */
        S->wifi_join = S->wifi_is_new = S->wifi_wrong = 0;
        S->wifi_until = 0;
        S->st.wifi = LINK_IDLE;
    }
    if (svc_job_add(S, &j)) svc_error(S, CORE_ERR_BUSY, "busy, try again");
}

static void wifi_up(svc_core *S)
{
    S->st.wifi = LINK_IDLE;
    S->wifi_until = 0;
    S->wpa_events = 1;
    if (S->wifi_clear_want) clear_all(S);
    poll_soon(S, 0);
    list_read(S);
    if (S->wifi_scan_want) {
        svc_cmd c = { .kind = CMD_WIFI_SCAN };
        S->wifi_scan_want = 0;
        svc_wifi_cmd(S, &c);
    }
}

static void failed(svc_core *S, int code, const char *text)
{
    S->st.wifi = LINK_FAILED;
    S->wifi_until = 0;
    S->wifi_scan_want = 0;
    svc_error(S, code, text);
    if (S->wifi_clear_want) clear_all(S);
}

static void on_work(svc_core *S, svc_job *j)
{
    /* Already up, from before our process started? Then do not start a second one. */
    if (wpa(S, "PING") > 0 && svc_starts(S->text, "PONG")) { j->a = 1; return; }
    j->rc = svc_ask_sys(S, j, "WIFI:ON:wlan0");
}

static void on_done(svc_core *S, svc_job *j)
{
    if (S->st.wifi != LINK_STARTING) return;
    if (j->rc) failed(S, j->rc, "Wi-Fi did not start");
    else if (j->a) wifi_up(S);
}

static void off_work(svc_core *S, svc_job *j) { j->rc = svc_ask_sys(S, j, "WIFI:OFF:wlan0"); }

/* ---- receivers ---------------------------------------------------------- */
static void recv_work(svc_core *S, svc_job *j)
{
    /* shairport connects to us once and never again: one that is older than we are plays into nothing */
    if (j->b) {
        svc_ask_sys(S, j, "SHAIRPORT:TURN_OFF");
        S->os->pause(S->os->ctx, 2000);            /* the answer comes before the kill, which would take the new one too */
    }
    j->rc = svc_ask_sys(S, j, j->s1);
}

static void recv_done(svc_core *S, svc_job *j)
{
    if (!j->rc) {
        /* We may be new while dmrd is not, and it would wait for the end of a song nobody plays. */
        if (!j->a) { pthread_mutex_lock(&S->mu); if (!S->dl.active && !S->dl.asked) S->dl.say = 2; pthread_mutex_unlock(&S->mu); }
        return;
    }
    if (j->a) S->st.airplay = 0; else S->st.dlna = 0;
    svc_error(S, j->rc, j->a ? "AirPlay did not start" : "DLNA did not start");
}

static void recv_set(svc_core *S, int air, int on)
{
    uint8_t *st = air ? &S->st.airplay : &S->st.dlna;
    if (*st == on) return;
    svc_job j = { .work = recv_work, .done = on ? recv_done : NULL, .a = air };
    /* sys_server puts the name into a shell command: it stays a fixed word without spaces */
    svc_copy(j.s1, sizeof j.s1, air ? (on ? "SHAIRPORT:TURN_ON:R3PRO" : "SHAIRPORT:TURN_OFF")
                                    : (on ? "DLNA:TURN_ON:R3PRO" : "DLNA:TURN_OFF"));
    j.b = air && on && !S->air_fresh;
    if (svc_job_add(S, &j) != CORE_OK) return;
    *st = (uint8_t)on;
    if (air && on) S->air_fresh = 1;
}

static void receivers(svc_core *S)
{
    int up = S->st.wifi == LINK_CONNECTED;
    if (up || S->st.wifi == LINK_OFF) {
        recv_set(S, 1, up && cfg_get(CFG_AIRPLAY_ON));
        recv_set(S, 0, up && cfg_get(CFG_DLNA_ON));
    }
}

/* ---- commands ----------------------------------------------------------- */
static void wifi_on(svc_core *S)
{
    if (S->st.wifi != LINK_OFF && S->st.wifi != LINK_FAILED) return;
    svc_job j = { .work = on_work, .done = on_done };
    S->st.wifi = LINK_STARTING;
    S->wifi_until = S->now + ON_MS;
    if (svc_job_add(S, &j)) failed(S, CORE_ERR_BUSY, "busy, try again");
}

static void wifi_off(svc_core *S)
{
    if (S->st.wifi == LINK_OFF) return;
    svc_job j = { .work = off_work };
    S->st.wifi = LINK_OFF;
    receivers(S);
    S->wpa_events = 0;
    S->wifi_join = S->wifi_is_new = S->wifi_wrong = S->wifi_count = S->wifi_scan_want = 0;
    S->wifi_until = S->wifi_poll = S->wifi_scan_due = S->wifi_ip_wait = 0;
    put(S->st.wifi_ssid, sizeof S->st.wifi_ssid, "");
    put(S->st.wifi_ip, sizeof S->st.wifi_ip, "");
    S->st.wifi_rssi = 0;
    pthread_mutex_lock(&S->mu);
    S->pub_net_n = 0;
    pthread_mutex_unlock(&S->mu);
    svc_event_out(S, SVC_EV_WIFI_LIST, 0, NULL);
    svc_job_add(S, &j);
    if (S->wifi_clear_want) clear_all(S);
}

/* s1: ssid, s2: password, a: has a password. Gives b: the id, l: 1 added */
static void join_work(svc_core *S, svc_job *j)
{
    char c[200], hex[65];
    int secret = j->a, id;
    j->a = j->b = -1;
    j->rc = each_saved(S, find_id, j);
    if (j->rc) goto out;
    id = j->a;
    if (secret || id < 0) {
        if (wpa(S, "ADD_NETWORK") <= 0 || (id = (int)svc_num(S->text, -1)) < 0) { j->rc = CORE_ERR_IO; goto out; }
        j->l = 1;
        svc_hex(hex, j->s1, strlen(j->s1));
        snprintf(c, sizeof c, "SET_NETWORK %d ssid %s", id, hex);
        j->rc = wpa_ok(S, c);
        snprintf(c, sizeof c, "SET_NETWORK %d scan_ssid 1", id);     /* finds hidden ones too */
        if (!j->rc) j->rc = wpa_ok(S, c);
        if (!j->rc && secret) {
            uint8_t key[32];
            if (strlen(j->s2) == 64) svc_copy(hex, sizeof hex, j->s2);
            else { svc_wpa_psk(j->s2, j->s1, strlen(j->s1), key); svc_hex(hex, key, 32); }
            snprintf(c, sizeof c, "SET_NETWORK %d psk %s", id, hex);
            j->rc = wpa_ok(S, c);
            svc_wipe(key, sizeof key);
            svc_wipe(hex, sizeof hex);
            svc_wipe(c, sizeof c);
        } else if (!j->rc) {
            snprintf(c, sizeof c, "SET_NETWORK %d key_mgmt NONE", id);
            j->rc = wpa_ok(S, c);
        }
    }
    if (!j->rc) { snprintf(c, sizeof c, "SELECT_NETWORK %d", id); j->rc = wpa_ok(S, c); }
    if (j->rc && j->l) { snprintf(c, sizeof c, "REMOVE_NETWORK %d", id); wpa_ok(S, c); wpa_ok(S, "ENABLE_NETWORK all"); }
    j->b = id;
out:
    svc_wipe(j->s2, sizeof j->s2);
}

static void join_done(svc_core *S, svc_job *j)
{
    if (S->wifi_join != -1) return;                /* switched off meanwhile */
    if (j->rc) {
        S->wifi_join = 0;
        S->wifi_until = 0;
        S->st.wifi = LINK_IDLE;
        svc_error(S, j->rc, "could not join the network");
        poll_soon(S, 1000);
        return;
    }
    S->wifi_join = j->b + 1;
    S->wifi_is_new = (int)j->l;
    S->wifi_until = S->os->now(S->os->ctx) + JOIN_MS;
    if (S->wifi_wrong) { join_end(S, CORE_ERR_ARG, "wrong Wi-Fi password"); return; }
    poll_soon(S, 1000);
}

static void forget_work(svc_core *S, svc_job *j)
{
    char c[40];
    int any = 0;
    for (int i = 0; i < 8; i++) {
        j->a = j->b = -1;
        j->rc = each_saved(S, find_id, j);
        if (j->rc || j->a < 0) break;
        snprintf(c, sizeof c, "REMOVE_NETWORK %d", j->a);
        j->rc = wpa_ok(S, c);
        if (j->rc) break;
        any = 1;
    }
    if (any && !j->rc) j->rc = wpa_ok(S, "SAVE_CONFIG");
}

static void forget_done(svc_core *S, svc_job *j)
{
    if (j->rc) svc_error(S, j->rc, "the network was not removed");
    if (S->st.wifi == LINK_OFF) return;
    poll_soon(S, 500);
    list_read(S);
}

static void scan_work(svc_core *S, svc_job *j)
{
    j->rc = wpa(S, "SCAN");
    if (j->rc > 0) j->rc = svc_starts(S->text, "OK") || svc_starts(S->text, "FAIL-BUSY") ? CORE_OK : CORE_ERR_IO;
}

static void scan_done(svc_core *S, svc_job *j)
{
    if (!j->rc || S->st.wifi == LINK_OFF) return;
    S->wifi_scan_due = 0;
    svc_error(S, j->rc, "the search failed");
}

void svc_wifi_cmd(svc_core *S, const svc_cmd *c)
{
    svc_job j = { 0 };
    if (c->kind == CMD_WIFI_ENABLE) {
        cfg_set(CFG_WIFI_ON, c->a);
        if (c->a) wifi_on(S); else wifi_off(S);
        return;
    }
    if (c->kind == CMD_AIRPLAY || c->kind == CMD_DLNA) {
        cfg_set(c->kind == CMD_AIRPLAY ? CFG_AIRPLAY_ON : CFG_DLNA_ON, c->a);
        if (S->st.wifi == LINK_CONNECTED) receivers(S);
        else if (c->a) svc_error(S, CORE_ERR_STATE, "starts when Wi-Fi is connected");
        return;
    }
    if (c->kind == CMD_WIFI_FORGET_ALL) {          /* while it starts, the script may be reading the file */
        if (S->st.wifi == LINK_STARTING) S->wifi_clear_want = 1;
        else clear_all(S);
        return;
    }
    if (c->kind == CMD_WIFI_SCAN && S->st.wifi == LINK_STARTING) { S->wifi_scan_want = 1; return; }
    if (S->st.wifi < LINK_IDLE || S->st.wifi == LINK_FAILED) { svc_error(S, CORE_ERR_STATE, "Wi-Fi is off"); return; }
    memcpy(j.s1, c->s1, sizeof c->s1);
    switch (c->kind) {
    case CMD_WIFI_SCAN:
        if (S->wifi_scan_due) return;
        j.work = scan_work;
        j.done = scan_done;
        S->wifi_scan_due = S->now + 6000;          /* read the list then, if no event came */
        break;
    case CMD_WIFI_CONNECT:
        if (S->wifi_join) { svc_error(S, CORE_ERR_BUSY, "Wi-Fi is busy"); return; }
        memcpy(j.s2, c->s2, sizeof c->s2);
        j.a = c->a;
        j.work = join_work;
        j.done = join_done;
        S->wifi_join = -1;                         /* waiting for the id */
        S->wifi_wrong = 0;
        S->wifi_ip_wait = 0;
        svc_copy(S->wifi_target, sizeof S->wifi_target, c->s1);
        S->st.wifi = LINK_CONNECTING;
        break;
    case CMD_WIFI_FORGET:
        j.work = forget_work;
        j.done = forget_done;
        break;
    default: return;
    }
    if (svc_job_add(S, &j)) {
        if (c->kind == CMD_WIFI_CONNECT) { S->wifi_join = 0; S->st.wifi = LINK_IDLE; }
        S->wifi_scan_due = 0;
        svc_error(S, CORE_ERR_BUSY, "busy, try again");
    }
    svc_wipe(j.s2, sizeof j.s2);
}

/* ---- news --------------------------------------------------------------- */
void svc_wifi_sys(svc_core *S, const char *t)
{
    if (S->st.wifi != LINK_STARTING || !svc_starts(t, "WIFI:ON")) return;
    if (strstr(t, ":OK")) wifi_up(S);
    else if (strstr(t, ":FAIL")) failed(S, CORE_ERR_IO, "Wi-Fi did not start");
}

void svc_on_wpa(svc_core *S, const char *t)
{
    S->now = S->os->now(S->os->ctx);
    if (S->st.wifi < LINK_IDLE || S->st.wifi == LINK_FAILED) return;
    if (*t == '<') { const char *e = strchr(t, '>'); if (e) t = e + 1; }     /* priority */
    if (svc_starts(t, "CTRL-EVENT-SCAN-RESULTS")) {
        if (S->wifi_scan_due) { S->wifi_scan_due = 0; list_read(S); }
    } else if (svc_starts(t, "CTRL-EVENT-SSID-TEMP-DISABLED")) {
        if (strstr(t, "WRONG_KEY") && S->wifi_join) {
            if (S->wifi_join > 0) join_end(S, CORE_ERR_ARG, "wrong Wi-Fi password");
            else S->wifi_wrong = 1;
        }
    } else if (svc_starts(t, "CTRL-EVENT-CONNECTED") || svc_starts(t, "CTRL-EVENT-DISCONNECTED") ||
               svc_starts(t, "CTRL-EVENT-TERMINATING")) {
        poll_soon(S, 200);
    }
}

void svc_wifi_init(svc_core *S)
{
    if (cfg_get(CFG_WIFI_ON) && S->have_sys) wifi_on(S);
}

void svc_wifi_tick(svc_core *S)
{
    if (S->st.wifi == LINK_OFF) return;
    if (S->wifi_until && S->now >= S->wifi_until) {
        if (S->st.wifi == LINK_STARTING) failed(S, CORE_ERR_TIMEOUT, "Wi-Fi did not start");
        else if (S->wifi_join > 0) join_end(S, CORE_ERR_TIMEOUT, "could not join the network");
        S->wifi_until = 0;
    }
    if (S->wifi_scan_due && S->now >= S->wifi_scan_due) { S->wifi_scan_due = 0; list_read(S); }
    if (S->wifi_poll && S->now >= S->wifi_poll && !S->wifi_polling && S->st.wifi != LINK_FAILED && S->st.wifi != LINK_STARTING) {
        svc_job j = { .work = poll_work, .done = poll_done };
        S->wifi_poll = 0;
        S->wifi_polling = svc_job_add(S, &j) == CORE_OK;
        if (!S->wifi_polling) poll_soon(S, 2000);
    }
    svc_wake_at(S, S->wifi_until);
    svc_wake_at(S, S->wifi_scan_due);
    if (!S->wifi_polling) svc_wake_at(S, S->wifi_poll);
}

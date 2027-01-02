/* fake.c - see fake.h */
#include "fake.h"

#include <stdarg.h>

fake F;
int fails, checks;

static void note(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(F.log + F.log_n, sizeof F.log - F.log_n, fmt, ap);
    va_end(ap);
    if (n > 0 && F.log_n + (size_t)n + 1 < sizeof F.log) { F.log_n += (size_t)n; F.log[F.log_n++] = '\n'; F.log[F.log_n] = 0; }
}

const char *fake_get(const char *path)
{
    for (int i = 0; i < 64; i++) if (F.f[i].used && !strcmp(F.f[i].path, path)) return F.f[i].text;
    return NULL;
}

void fake_put(const char *path, const char *text)
{
    int slot = -1;
    for (int i = 0; i < 64; i++) {
        if (F.f[i].used && !strcmp(F.f[i].path, path)) { slot = i; break; }
        if (!F.f[i].used && slot < 0) slot = i;
    }
    if (slot < 0) { printf("fake: full\n"); exit(2); }
    F.f[slot].used = text != NULL;
    snprintf(F.f[slot].path, sizeof F.f[slot].path, "%s", path);
    snprintf(F.f[slot].text, sizeof F.f[slot].text, "%s", text ? text : "");
}

static void both(void)       /* the one thing that must never be */
{
    const char *lun = fake_get(SYS_LUN), *m = fake_get("/proc/mounts");
    if (lun && lun[strspn(lun, "\n ")] && m && svc_mounted(m, CARD_DIR)) F.mounted_bad++;
}

void fake_mount(const char *dev, const char *dir, int on)
{
    char m[2048], out[2048] = "", key[64];
    snprintf(m, sizeof m, "%s", fake_get("/proc/mounts"));
    snprintf(key, sizeof key, " %s ", dir);
    for (char *l = strtok(m, "\n"); l; l = strtok(NULL, "\n"))
        if (!strstr(l, key)) { strcat(out, l); strcat(out, "\n"); }
    if (on) { strcat(out, dev); strcat(out, key); strcat(out, "vfat rw 0 0\n"); }
    fake_put("/proc/mounts", out);
    both();
}

static int64_t f_now(void *c) { (void)c; return F.now; }
static void f_pause(void *c, int ms) { (void)c; F.now += ms; }

static int f_read(void *c, const char *p, char *b, size_t cap)
{
    (void)c;
    const char *t = fake_get(p);
    if (!t) return CORE_ERR_NOENT;
    return snprintf(b, cap, "%s", t) >= (int)cap ? (int)cap - 1 : (int)strlen(b);
}

static int f_node(void *c, const char *p, const char *t)
{
    (void)c;
    note("node %s=%s", p, t);
    if (!fake_get(p)) return CORE_ERR_NOENT;
    if (F.node_fail && strstr(p, F.node_fail)) return CORE_ERR_IO;
    if (!strcmp(p, "/sys/power/state")) {
        F.slept++;
        if (!F.sleep_rc) F.now += F.sleep_ms;
        if (F.in_sleep) F.in_sleep();
        return F.sleep_rc;
    }
    if (!strcmp(p, SYS_GADGET "functions")) {
        char keep[128] = "", in[128];
        if (!strcmp(fake_get(SYS_GADGET "enable"), "1")) return CORE_ERR_BUSY;    /* as the driver does */
        snprintf(in, sizeof in, "%s", t);
        for (char *w = strtok(in, ","); w; w = strtok(NULL, ","))
            if (!F.skip_function || strcmp(w, F.skip_function)) { if (*keep) strcat(keep, ","); strcat(keep, w); }
        fake_put(p, keep);
        return CORE_OK;
    }
    if (!strcmp(p, SYS_GADGET "enable") && *t == '0') fake_put(SYS_GADGET "state", "DISCONNECTED\n");
    fake_put(p, t);
    both();
    return CORE_OK;
}

static int f_exists(void *c, const char *p) { (void)c; return fake_get(p) != NULL; }
static int f_remove(void *c, const char *p) { (void)c; note("rm %s", p); fake_put(p, NULL); return CORE_OK; }

static int f_run(void *c, const char *const a[], int ms)
{
    (void)c; (void)ms;
    note("run %s%s%s%s%s", a[0], a[1] ? " " : "", a[1] ? a[1] : "", a[1] && a[2] ? " " : "", a[1] && a[2] ? a[2] : "");
    if (strstr(a[0], "udhcpc")) F.wpa_ip = 1;
    return F.run_rc;
}

static int f_ask(void *c, const char *s, const char *m, char *r, size_t cap, int ms)
{
    (void)c; (void)ms;
    note("ask %s %s", s, m);
    if (F.ask_rc < 0) return F.ask_rc;
    if (r) snprintf(r, cap, "%s", F.ask_reply);
    return r ? (int)strlen(r) : 0;
}

static fake_net *net_of(int id)
{
    for (int i = 0; i < 8; i++) if (F.net[i].used && F.net[i].id == id) return &F.net[i];
    return NULL;
}

static int f_wpa(void *c, const char *cmd, char *r, size_t cap)
{
    char a[16] = "", b[128] = "";
    int id = -1;
    (void)c;
    note("wpa %s", cmd);
    if (!F.wpa_up) { r[0] = 0; return CORE_ERR_NOENT; }
    const char *out = "FAIL\n";
    static char big[4096];
    fake_net *cur = net_of(F.wpa_cur);
    if (!strcmp(cmd, "PING")) out = "PONG\n";
    else if (!strcmp(cmd, "SCAN") || !strcmp(cmd, "SAVE_CONFIG") || !strcmp(cmd, "RECONNECT") || !strcmp(cmd, "ENABLE_NETWORK all")) out = "OK\n";
    else if (!strcmp(cmd, "SCAN_RESULTS")) out = F.scan;
    else if (!strcmp(cmd, "SIGNAL_POLL")) out = "RSSI=-51\nLINKSPEED=65\n";
    else if (!strcmp(cmd, "STATUS")) {
        int up = cur && (cur->open || !strcmp(cur->psk, F.good_psk));
        uint8_t raw[32] = { 0 };
        char ssid[33] = "";
        if (cur) { size_t n = strlen(cur->ssid_hex) / 2; svc_unhex(raw, n, cur->ssid_hex); memcpy(ssid, raw, n); ssid[n] = 0; }
        if (!up) snprintf(big, sizeof big, "wpa_state=SCANNING\n");
        else snprintf(big, sizeof big, "bssid=02:00:00:00:00:01\nssid=%s\nid=%d\nwpa_state=COMPLETED\n%s", ssid, cur->id, F.wpa_ip ? "ip_address=192.0.2.7\n" : "");
        out = big;
    } else if (!strcmp(cmd, "LIST_NETWORKS")) {
        int n = snprintf(big, sizeof big, "network id / ssid / bssid / flags\n");
        for (int i = 0; i < 8; i++) {
            if (!F.net[i].used) continue;
            uint8_t raw[32];
            size_t k = strlen(F.net[i].ssid_hex) / 2;
            svc_unhex(raw, k, F.net[i].ssid_hex);
            n += snprintf(big + n, sizeof big - (size_t)n, "%d\t%.*s\tany\t%s\n", F.net[i].id, (int)k, (char *)raw, F.net[i].id == F.wpa_cur ? "[CURRENT]" : "");
        }
        out = big;
    } else if (!strcmp(cmd, "ADD_NETWORK")) {
        for (int i = 0; i < 8; i++)
            if (!F.net[i].used) {
                memset(&F.net[i], 0, sizeof F.net[i]);
                F.net[i].used = 1;
                F.net[i].id = F.wpa_next_id++;
                snprintf(big, sizeof big, "%d\n", F.net[i].id);
                out = big;
                break;
            }
    } else if (sscanf(cmd, "SET_NETWORK %d %15s %127s", &id, a, b) == 3 && net_of(id)) {
        if (!strcmp(a, "ssid")) snprintf(net_of(id)->ssid_hex, 65, "%s", b);
        if (!strcmp(a, "psk")) snprintf(net_of(id)->psk, 65, "%s", b);
        if (!strcmp(a, "key_mgmt")) net_of(id)->open = 1;
        out = "OK\n";
    } else if (!strcmp(cmd, "REMOVE_NETWORK all")) {
        for (int i = 0; i < 8; i++) F.net[i].used = 0;
        F.wpa_cur = -1;
        out = "OK\n";
    } else if (sscanf(cmd, "SELECT_NETWORK %d", &id) == 1 && net_of(id)) { F.wpa_cur = id; out = "OK\n"; }
    else if (sscanf(cmd, "REMOVE_NETWORK %d", &id) == 1 && net_of(id)) { net_of(id)->used = 0; if (F.wpa_cur == id) F.wpa_cur = -1; out = "OK\n"; }
    snprintf(r, cap, "%s", out);
    return (int)strlen(r);
}

static int f_mount(void *c, const char *dev, const char *d)
{
    (void)c;
    note("mount %s %s", dev, d);
    if (!fake_get(dev)) return CORE_ERR_NOENT;
    if (F.mount_rc) return F.mount_rc;
    fake_mount(dev, d, 1);
    return CORE_OK;
}

static int f_umount(void *c, const char *d, int lazy)
{
    (void)c;
    note("umount %s%s", d, lazy ? " lazy" : "");
    if (!lazy && F.umount_busy_times > 0) { F.umount_busy_times--; return CORE_ERR_BUSY; }
    if (!lazy && F.umount_rc) return F.umount_rc;
    fake_mount("", d, 0);
    return CORE_OK;
}

static int f_space(void *c, const char *d, uint64_t *a, uint64_t *b) { (void)c; (void)d; *a = 1000; *b = 5000; return CORE_OK; }
static void f_sync(void *c) { (void)c; note("sync"); if (F.in_sync) F.in_sync(); }
static int f_busy(void *c) { (void)c; return F.busy; }
static void f_halt(void *c, int again, int s) { (void)c; F.halted++; F.halt_mode = again; F.halt_sync = s; note("halt %d%s", again, s ? "" : " no sync"); }
static int f_clock(void *c, int64_t t) { (void)c; note("clock %lld", (long long)t); return CORE_OK; }
static int f_flush(void *c) { (void)c; note("flush"); return CORE_OK; }
static int u_open(void *c) { (void)c; F.uac_handles++; note("uac open"); return 7; }
static void u_close(void *c, int h) { (void)c; (void)h; F.uac_handles--; note("uac close"); }
static int u_format(void *c, int h, uint32_t *f, uint32_t *r) { (void)c; (void)h; *f = F.uac_fmt; *r = F.uac_rate; F.uac_changed = 0; return CORE_OK; }
static int u_read(void *c, int h, void *d, size_t n)
{
    (void)c; (void)h;
    if (F.uac_changed || F.uac_state == 2) return CORE_ERR_IO;
    if (F.uac_state == 0) return 0;
    memset(d, 0x11, n);
    return (int)n;
}

const svc_os fake_os = {
    NULL, f_now, f_pause, f_read, f_node, f_exists, f_remove, f_run, f_ask, f_wpa, f_mount, f_umount, f_space, f_sync,
    f_halt, f_clock, f_flush, u_open, u_close, u_format, u_read
};

static void on_event(void *ctx, const svc_event *e)
{
    (void)ctx;
    if (F.ev_n < 256) F.ev[F.ev_n++] = *e;
    note("event %d %d %s", (int)e->type, (int)e->value, e->text);
    if (e->type == SVC_EV_RELEASE_AUDIO && F.auto_release) svc_audio_released(e->value);
}

void fake_reset(void)
{
    memset(&F, 0, sizeof F);
    F.now = 1000000;
    F.ask_reply = "OK";
    F.wpa_cur = -1;
    F.scan = "bssid / frequency / signal level / flags / ssid\n";
    F.auto_release = 1;
    F.busy = 1;
    F.uac_fmt = 1;
    F.uac_rate = 48000;
    F.wpa_ip = 1;
    fake_put(SYS_BATTERY "capacity", "80\n");
    fake_put(SYS_BATTERY "voltage_now", "3950000\n");
    fake_put(SYS_BATTERY "status", "Discharging\n");
    fake_put(SYS_USB_ON, "0\n");
    fake_put(SYS_AC_ON, "0\n");
    fake_put(SYS_LED, "1\n");
    fake_put("/sys/class/switch/headset/state", "1\n");
    fake_put("/sys/class/switch/lineout/state", "0\n");
    fake_put("/sys/class/switch/balance/state", "0\n");
    fake_put("/sys/class/switch/spdif/state", "0\n");
    fake_put("/proc/asound/cards", " 0 [halley2        ]: halley2 - halley2\n");
    fake_put("/dev/mmcblk0", "");
    fake_put("/dev/mmcblk0p1", "");
    fake_put("/proc/mounts", "rootfs / rootfs rw 0 0\n");
    fake_mount("/dev/mmcblk0p1", CARD_DIR, 1);
    static const char *const g[] = { "idVendor", "idProduct", "bDeviceClass", "bDeviceSubClass", "bDeviceProtocol" };
    for (size_t i = 0; i < sizeof g / sizeof *g; i++) { char p[96]; snprintf(p, sizeof p, SYS_GADGET "%s", g[i]); fake_put(p, "0"); }
    fake_put(SYS_GADGET "enable", "1");
    fake_put(SYS_GADGET "functions", "adb");
    fake_put(SYS_GADGET "state", "CONFIGURED\n");
    fake_put(SYS_LUN, "");
    fake_put("/sys/class/android_usb/f_uac_sa/dsd_native_enable", "on");
    fake_put("/tmp/start.ok", "");
    fake_put("/sys/power/state", "");
    fake_put("/proc/jz/reset/reset", "");
    fake_put(GATE_USB, "");
}

void fake_start(void)
{
    svc_hooks h = { NULL, on_event, f_busy };
    svc_G.running = 0;
    svc_core_init(&svc_G, &fake_os, &h, 1);
}

static void jobs(void)
{
    svc_job *j;
    while ((j = svc_job_next(&svc_G))) {
        j->work(&svc_G, j);
        svc_job_finish(&svc_G);
    }
}

void run_for(int ms)
{
    int64_t end = F.now + ms;
    for (;;) {
        svc_step(&svc_G);
        F.steps++;
        if (svc_G.job_count && !svc_G.job_running) { jobs(); continue; }    /* running here: a worker that hangs */
        if (svc_G.cmd_count) continue;
        if (F.now >= end) return;
        F.now = svc_G.wake > F.now ? (svc_G.wake < end ? svc_G.wake : end) : F.now + 1;
    }
}

int said(const char *t)
{
    int n = 0;
    for (const char *p = F.log; (p = strstr(p, t)); p += strlen(t)) n++;
    return n;
}
void log_clear(void) { F.log_n = 0; F.log[0] = 0; }
int evs(svc_event_type t) { int n = 0; for (int i = 0; i < F.ev_n; i++) n += F.ev[i].type == t; return n; }
const svc_event *ev_last(svc_event_type t)
{
    static const svc_event none = { (svc_event_type)0, -999, "" };
    for (int i = F.ev_n; i--;) if (F.ev[i].type == t) return &F.ev[i];
    return &none;
}
void ev_clear(void) { F.ev_n = 0; }

void uevent(const char *lines)
{
    char b[512];
    size_t n = strlen(lines);
    memcpy(b, lines, n + 1);
    for (size_t i = 0; i < n; i++) if (b[i] == '|') b[i] = 0;
    svc_on_uevent(&svc_G, b, n + 1);
}

const svc_status *status_now(void) { static svc_status s; svc_get_status(&s); return &s; }

/* ---- a stand-in for core/engine/dec_open.c: "RAW1", then 16-bit stereo at 44.1 kHz ---- */
typedef struct raw { const dec_io *io; } raw;

static int raw_read(void *st, void *dst, int max)
{
    uint8_t b[1024 * 4];
    int32_t *o = dst;
    int64_t r = dec_io_full(((raw *)st)->io, b, (size_t)(max > 1024 ? 1024 : max) * 4);
    if (r < 0) return (int)r;
    for (int64_t i = 0; i < r / 4 * 2; i++) o[i] = (int32_t)((uint32_t)b[2 * i] << 16 | (uint32_t)b[2 * i + 1] << 24);
    return (int)(r / 4);
}
static int raw_seek(void *st, int64_t f)
{
    const dec_io *io = ((raw *)st)->io;
    return io->seek ? io->seek(io->ctx, 4 + f * 4) : CORE_ERR_UNSUPP;
}
static void raw_close(void *st) { free(st); }
static const dec_ops raw_ops = { "raw", NULL, NULL, raw_read, raw_seek, raw_close };

int dec_open(decoder *d, const dec_io *io, const char *ext)
{
    char m[4096];
    memset(d, 0, sizeof *d);
    if (!strcmp(ext, "slow") && dec_io_full(io, m, sizeof m) < 0) return CORE_ERR_IO;   /* the real one reads as much first */
    if (dec_io_full(io, m, 4) != 4 || memcmp(m, "RAW1", 4) || strcmp(ext, "raw")) return CORE_ERR_UNSUPP;
    raw *s = malloc(sizeof *s);
    if (!s) return CORE_ERR_NOMEM;
    s->io = io;
    d->ops = &raw_ops;
    d->state = s;
    d->info.codec = CODEC_PCM;
    d->info.fmt = (core_format){ 44100, 2, 16, SAMPLE_S32 };
    d->info.frames = io->size > 0 ? (io->size - 4) / 4 : -1;
    return CORE_OK;
}

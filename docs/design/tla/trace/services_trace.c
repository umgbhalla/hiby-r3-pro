/* services_trace.c - runs the real card, USB and power code of app/core/services with the fake system
 * of its own tests, in a random order of events, and writes what happened as a TLA+ module.
 * TLC then checks that Lifecycle.tla allows it: see LifecycleTrace.tla and run_trace.sh.
 *
 *   services_trace FIRST_SEED COUNT STEPS > Logs.tla
 *
 * Three files are included, not linked, so that a job can be named by its work function.
 * The worker thread is played by nesting: at each system call of a job the other side may run. */
#include "fake.h"
#include "svc_card.c"
#undef JACK_POLL
#include "svc_usb.c"
#include "svc_power.c"

#include <setjmp.h>

static struct {                 /* the world, and a stand-in for engine/player.c */
    int card, slot;             /* card: number of the card, slot: it is in */
    int mounted, lent_card;     /* number of the card that is mounted, or behind lun/file; 0 none */
    int susp, off;
    int eng, scan;              /* card number of the open file, 0 none */
    int want, stop, lent;       /* as Lifecycle.tla; lent as in player.c:on_service */
    struct { int k, n; } pq[256];
    int pq_n;
    int in_work, refuse, hang, crash_ok, depth;
} W;
static jmp_buf out;
enum { OUT_CRASH = 1, OUT_HANG, OUT_OFF, OUT_END };
static int left, first;
static svc_os os;

static int chance(int percent) { return rand() % 100 < percent; }

/* ---- the log ---- */
static const char *use(int number) { return !number ? "none" : W.slot && number == W.card ? "live" : "stale"; }
static const char *job_name(const svc_job *j)
{
    return j->work == mount_work ? "mount" : j->work == gone_work ? "gone" : j->work == eject_work ? "eject"
         : j->work == usb_work ? (j->a == USB_STORAGE ? "storage" : "charge") : j->work == suspend_work ? "suspend"
         : j->work == off_work ? "off" : NULL;
}

/* who: whose step it was. rc: how the worker's job ended, "-" when it did not end now. */
static void snap(const char *who, const char *rc)
{
    svc_core *S = &svc_G;
    static const char *const ev[] = { "rel", "res", "off" };
    const char *name, *sep = "";
#define B(x) ((x) ? "TRUE" : "FALSE")
    printf("%s[who |-> \"%s\", rc |-> \"%s\", cardIn |-> %s, mnt |-> \"%s\", lun |-> \"%s\", lost |-> %s, susp |-> %s, power |-> \"%s\",\n"
           "  cards |-> %s, ejected |-> %s, mounting |-> %s, tries |-> %d, usbMode |-> \"%s\", usbBusy |-> %s, waiting |-> \"%s\",\n"
           "  released |-> %s, offMode |-> \"%s\", offArmed |-> %s, eng |-> \"%s\", scan |-> \"%s\", lent |-> %s, want |-> %s, ncmd |-> %d,\n  jobs |-> <<",
           first ? "" : ",\n ", who, rc, B(W.slot), W.mounted ? use(W.mounted) : "no", W.lent_card ? use(W.lent_card) : "empty",
           B(S->pulled[0]), B(W.susp), W.off ? "off" : "on", B(S->st.cards & 1), B(S->ejected[0]), B(S->mounting[0]), S->mount_tries[0],
           S->st.usb_mode == USB_STORAGE ? "storage" : "charge", B(S->usb_busy),
           !S->waiting ? "no" : !S->wait_until ? "job" : S->waiting == WAIT_USB ? "usb" : "suspend", B(S->released),
           S->off_mode ? "off" : "no", B(S->off_at), use(W.eng), use(W.scan), B(W.lent), B(W.want), S->cmd_count);
    first = 0;
    for (int i = 0; i < S->job_count; i++)
        if ((name = job_name(&S->jobs[(S->job_head + i) % SVC_JOBS]))) { printf("%s\"%s\"", sep, name); sep = ", "; }
    printf(">>, jrun |-> %s, pq |-> <<", B(S->job_running && job_name(&S->jobs[S->job_head])));
    for (int i = 0; i < W.pq_n; i++) printf("%s\"%s\"", i ? ", " : "", ev[W.pq[i].k]);
    printf(">>]");
}

static void on_ev(void *ctx, const svc_event *e)
{
    (void)ctx;
    int k = e->type == SVC_EV_RELEASE_AUDIO ? 0 : e->type == SVC_EV_RESUMED ? 1 : e->type == SVC_EV_POWER_OFF ? 2 : -1;
    if (k < 0) return;
    if (k < 2) W.lent = k == 0;
    if (W.pq_n == 256) { fprintf(stderr, "events pile up\n"); exit(2); }
    W.pq[W.pq_n].k = k;
    W.pq[W.pq_n++].n = e->value;
}

/* ---- what can happen at any moment ---- */
static void player(void)
{
    if (W.want && !W.eng && !W.scan) { int n = W.want; W.want = W.stop = 0; svc_audio_released(n); }
    else if (W.want && chance(10)) W.want = 0;                    /* ctl_let_go gave up: no answer */
    else if (W.stop && W.eng) W.eng = 0;
    else if (W.stop && W.scan) W.scan = 0;
    else if (W.stop) W.stop = 0;
    else if (W.pq_n) {
        int k = W.pq[0].k, n = W.pq[0].n;
        memmove(W.pq, W.pq + 1, sizeof *W.pq * (size_t)--W.pq_n);
        if (k != 1) W.stop = 1;
        if (k == 0) W.want = n;
    } else if (!W.lent && W.mounted && W.mounted == W.card && W.slot && svc_G.st.cards & 1) {
        if (chance(50)) { if (!W.eng) W.eng = W.card; else W.eng = 0; }
        else { if (!W.scan) W.scan = W.card; else W.scan = 0; }
    } else if (W.eng) W.eng = 0;
    else if (W.scan) W.scan = 0;
    else return;
    snap("player", "-");
}

static void card(void)
{
    if (W.slot) {
        W.slot = 0;
        fake_put("/dev/mmcblk0p1", NULL);
        fake_put("/dev/mmcblk0", NULL);
        uevent("remove@/x|ACTION=remove|SUBSYSTEM=block|DEVNAME=mmcblk0p1");
        snap("pull", "-");
        return;
    }
    W.slot = 1;
    W.card++;
    fake_put("/dev/mmcblk0", "");
    fake_put("/dev/mmcblk0p1", "");
    uevent("add@/x|ACTION=add|SUBSYSTEM=block|DEVNAME=mmcblk0p1");
    snap("insert", "-");
}

static void command(void)
{
    switch (rand() % 12) {
    case 0: case 1: case 2: case 3: svc_usb_set_mode(USB_STORAGE); snap("storage", "-"); break;
    case 4: case 5: svc_usb_set_mode(USB_CHARGE); snap("charge", "-"); break;
    case 6: case 7: case 8: svc_card_eject(0); snap("eject", "-"); break;
    case 9: case 10: svc_suspend(); snap("suspend", "-"); break;
    default: if (chance(20)) { svc_power_off(); snap("off", "-"); }
    }
}

static void step(void)
{
    /* let the player read its events before a long wait, as 20 s of real time do */
    int64_t d = svc_G.wake - F.now;
    if (svc_G.waiting && svc_G.wait_until && chance(8)) F.now = svc_G.wait_until;     /* a player that is late */
    else F.now += W.pq_n || W.stop || W.want ? rand() % 200 : d > 0 ? d : 1;
    if (chance(10)) uevent(chance(70) ? "c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=CONFIGURED"
                                      : "c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=DISCONNECTED");
    svc_step(&svc_G);
    snap("services", "-");
}

static void anything(void)
{
    int r = rand() % 100;
    if (left-- <= 0) longjmp(out, OUT_END);
    if (r < 7) card();
    else if (r < 17) command();
    else if (r < 50) player();
    else if (r < 51 && W.crash_ok) longjmp(out, OUT_CRASH);
    else step();
}

/* ---- the system as the worker sees it. Each call may let the others go first. ---- */
static void before(void)
{
    if (!W.in_work || W.depth) return;
    W.depth++;
    while (chance(40)) anything();
    W.depth--;
}
static void after(void) { if (W.in_work && !W.depth) snap("worker", "-"); }

static int t_read(void *c, const char *p, char *b, size_t cap) { before(); int r = fake_os.read(c, p, b, cap); after(); return r; }
static int t_exists(void *c, const char *p) { before(); int r = fake_os.exists(c, p); after(); return r; }
static void t_pause(void *c, int ms) { (void)c; (void)ms; before(); after(); }
static void t_sync(void *c)
{
    (void)c;
    before();
    if (W.hang && W.in_work && !W.depth && chance(30)) { snap("hang", "-"); longjmp(out, OUT_HANG); }
    after();
}
static int t_mount(void *c, const char *dev, const char *dir)
{
    before();
    int r = chance(20) ? CORE_ERR_IO : fake_os.mount(c, dev, dir);
    if (!r) W.mounted = W.card;
    after();
    return r;
}
static int t_umount(void *c, const char *dir, int lazy)
{
    before();
    int r = !lazy && W.mounted && (W.eng == W.mounted || W.scan == W.mounted) ? CORE_ERR_BUSY : fake_os.umount(c, dir, lazy);
    if (!r) W.mounted = 0;
    after();
    return r;
}
static int t_node(void *c, const char *p, const char *t)
{
    int r;
    before();
    if (!strcmp(p, SYS_LUN)) {
        r = *t == '\n' ? (W.refuse ? CORE_ERR_BUSY : CORE_OK) : W.slot ? CORE_OK : CORE_ERR_IO;
        if (!r) { fake_os.node(c, p, t); W.lent_card = *t == '\n' ? 0 : W.card; }
    } else if (!strcmp(p, "/sys/power/state")) {
        r = chance(20) ? CORE_ERR_IO : CORE_OK;
        if (!r) { W.susp = 1; snap("worker", "-"); W.susp = 0; snap("wake", "-"); return r; }
    } else {
        r = chance(2) ? CORE_ERR_IO : fake_os.node(c, p, t);
    }
    after();
    return r;
}
static int t_run(void *c, const char *const a[], int ms)
{
    if (!strcmp(a[0], "/sbin/poweroff") && chance(50)) { before(); W.off = 1; snap("worker", "-"); longjmp(out, OUT_OFF); }
    before();
    int r = fake_os.run(c, a, ms);
    after();
    return r;
}
static void t_halt(void *c, int again, int with_sync)
{
    (void)c; (void)again;
    if (with_sync) before();
    W.off = 1;
    snap(with_sync ? "worker" : "services", "-");
    longjmp(out, OUT_OFF);
}

static void work(void)
{
    svc_job *j = svc_job_next(&svc_G);
    if (!j) return;
    int known = job_name(j) != NULL;
    snap("dispatch", "-");
    W.refuse = chance(20);
    W.in_work = known;
    j->work(&svc_G, j);
    W.in_work = 0;
    if (known) snap("worker", !j->rc ? "ok" : j->work == usb_work && j->l ? "lent" : "fail");
    svc_job_finish(&svc_G);
    snap("done", "-");
}

static void start(void)
{
    svc_hooks h = { NULL, on_ev, NULL };
    svc_G.running = 0;
    svc_core_init(&svc_G, &os, &h, 1);
}

static void run(unsigned seed, int steps)
{
    volatile int hung = 0;
    srand(seed);
    fake_reset();
    memset(&W, 0, sizeof W);
    W.card = W.slot = 1;
    W.hang = seed % 4 == 1;
    W.crash_ok = seed % 4 == 2;
    fake_mount("", CARD_DIR, 0);
    fake_put(GATE_SUSPEND, "");
    left = steps;
    os = fake_os;
    os.read = t_read; os.exists = t_exists; os.pause = t_pause; os.sync = t_sync; os.mount = t_mount; os.umount = t_umount;
    os.node = t_node; os.run = t_run; os.halt = t_halt;
    first = 1;
    printf("<<");
    start();
    snap("start", "-");
    switch (setjmp(out)) {
    case OUT_CRASH:
        W.in_work = W.depth = W.eng = W.scan = W.want = W.stop = W.lent = W.pq_n = 0;
        start();
        snap("crash", "-");
        break;
    case OUT_HANG: W.in_work = W.depth = 0; hung = 1; break;
    case OUT_OFF: case OUT_END: printf(">>"); return;
    default: break;
    }
    for (;;) {
        anything();
        if (!hung && chance(60)) work();
    }
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    int seed = atoi(argv[1]), count = atoi(argv[2]), steps = atoi(argv[3]);
    printf("---- MODULE Logs ----\nLogs == <<\n");
    for (int i = 0; i < count; i++) { if (i) printf(",\n"); run((unsigned)(seed + i), steps); }
    printf(">>\n====\n");
    return 0;
}

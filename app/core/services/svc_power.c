/* svc_power.c - battery, charge state, LED, idle and sleep timers, power off, suspend, clock.
 *
 * Battery facts come only from battery/, usb/ and ac/ in /sys/class/power_supply. The
 * charger chip's own nodes and /sys/class/power_supply/axp_battery are never used. */
#include "svc_int.h"

#include <string.h>

#define POLL_MS       30000
#define POLL_LOW_MS   10000
#define OFF_WAIT_MS   5000
/* off_work needs at most about 25 s by itself. Later than this, a sync on a broken card hangs. */
#define OFF_LAST_MS   40000
/* Low-battery power off. Proposed numbers, the stock player has none (device check P2). */
#define LOW_MV        3300
#define LOW_EMPTY_MV  3500    /* at 0 percent */
#define LOW_READS     3
#define UPDATE_BATTERY 50
/* Sleep by itself (docs/design/SLEEP.md). 60 s is what the stock player waits in the dark. */
#define REST_MS       60000
#define REST_TRIES    3       /* in a row without success: then not before somebody uses the player */
#define REST_BATTERY  10      /* percent. Nobody watches the battery in sleep: below this the idle timer switches off */

/* LED patterns of the stock light driver. */
enum { LED_OFF = 0, LED_CHARGING = 6, LED_FULL = 8 };

static long node_num(svc_core *S, const char *path, long def)
{
    char b[32];
    return S->os->read(S->os->ctx, path, b, sizeof b) > 0 ? svc_num(b, def) : def;
}

/* 1 a cable is in, 0 none, -1 unknown. The USB socket is the only one; its charger may show up as "ac". */
static int cable_in(svc_core *S)
{
    long usb = node_num(S, SYS_USB_ON, -1);
    if (usb == 1 || node_num(S, SYS_AC_ON, 0) == 1) return 1;
    return usb == 0 ? 0 : -1;
}

static void led_apply(svc_core *S)
{
    int want = !cfg_get(CFG_LED) ? LED_OFF : S->st.charging ? LED_CHARGING : S->full ? LED_FULL : LED_OFF;
    if (want == S->led_now) return;
    if (S->os->node(S->os->ctx, SYS_LED, want == LED_OFF ? "0" : want == LED_CHARGING ? "6" : "8") == CORE_OK)
        S->led_now = want;
}

static void begin_off(svc_core *S, int mode, int low)
{
    if (S->off_mode) return;
    S->off_mode = mode;
    S->off_from = S->now;
    S->off_at = S->now + OFF_WAIT_MS;
    svc_event_out(S, SVC_EV_POWER_OFF, low, NULL);
}

static void battery_read(svc_core *S)
{
    char b[32];
    long pct = node_num(S, SYS_BATTERY "capacity", -1);
    long mv = node_num(S, SYS_BATTERY "voltage_now", -1);
    mv = mv < 0 ? -1 : mv / 1000;
    /* The gauge driver reports 100 percent and 8.4 V when it cannot read the chip. */
    int good = pct >= 0 && pct <= 100 && mv >= 2500 && mv <= 4500;
    if (good) {
        S->st.battery = (int8_t)pct;
        S->bad_reads = 0;
    } else if (++S->bad_reads >= 3) {
        S->st.battery = -1;
    }
    int cable = cable_in(S);
    S->st.usb_power = cable == 1;
    S->cable_unsure = cable < 0;
    if (S->os->read(S->os->ctx, SYS_BATTERY "status", b, sizeof b) <= 0) b[0] = 0;
    S->st.charging = svc_starts(b, "Charging") && S->st.usb_power;
    S->full = svc_starts(b, "Full") && S->st.usb_power;

    int low = good && !S->st.usb_power && (mv <= LOW_MV || (pct == 0 && mv <= LOW_EMPTY_MV));
    /* an extra uevent must not count as another reading */
    int early = low && S->low_reads && S->now < S->batt_next;
    if (!low) S->low_reads = 0;
    else if (!early) S->low_reads++;
    if (!early) S->batt_next = S->now + (low || (good && pct <= 5 && !S->st.usb_power) ? POLL_LOW_MS : POLL_MS);
    if (S->low_reads >= LOW_READS) begin_off(S, OFF_POWER, 1);
    led_apply(S);
}

void svc_power_init(svc_core *S)
{
    S->led_now = -1;
    S->idle_from = S->rest_from = S->now;
    battery_read(S);
}

void svc_power_uevent(svc_core *S)
{
    if (S->off_mode) return;
    battery_read(S);
    svc_publish(S);
}

int svc_want_release(svc_core *S, int who)
{
    if (S->waiting) return CORE_ERR_BUSY;
    S->waiting = who;
    S->released = 0;
    S->release_no = S->release_no % 1000000 + 1;
    S->wait_until = S->now + OFF_WAIT_MS;
    svc_event_out(S, SVC_EV_RELEASE_AUDIO, S->release_no, NULL);
    return CORE_OK;
}

void svc_release_over(svc_core *S, int who)
{
    if (S->waiting != who) return;
    S->waiting = 0;
    S->wait_until = 0;
    svc_event_out(S, SVC_EV_RESUMED, 0, NULL);
}

/* ---- power off ---------------------------------------------------------- */
static void off_work(svc_core *S, svc_job *j)
{
    const svc_os *os = S->os;
    os->flush_settings(os->ctx);
    os->sync(os->ctx);
    /* The stock boot counts a start as failed until this file exists. */
    for (int i = 0; i < 20 && os->exists(os->ctx, "/tmp/start.ok") != 1; i++) os->pause(os->ctx, 500);
    if (j->a == OFF_RECOVERY) {
        os->node(os->ctx, "/proc/jz/reset/reset", "recovery");
        os->pause(os->ctx, 5000);
        j->rc = CORE_ERR_IO;                       /* still here */
        return;
    }
    const char *const argv[] = { j->a == OFF_REBOOT ? "/sbin/reboot" : "/sbin/poweroff", NULL };
    os->run(os->ctx, argv, 5000);
    os->pause(os->ctx, 10000);
    os->halt(os->ctx, j->a == OFF_REBOOT, 1);
}

static void off_done(svc_core *S, svc_job *j)
{
    S->off_last = 0;
    if (j->rc) {
        S->off_mode = 0;                           /* the device still runs: take calls again */
        svc_error(S, j->rc, "the updater did not start");
    }
}

static void update_work(svc_core *S, svc_job *j)
{
    char mounts[SVC_TEXT];
    int n = S->os->read(S->os->ctx, "/proc/mounts", mounts, sizeof mounts);
    if (n <= 0 || !svc_mounted(mounts, CARD_DIR)) {
        svc_copy(j->s1, sizeof j->s1, "no card");
        j->rc = CORE_ERR_NOENT;
        return;
    }
    j->rc = svc_update_check(CARD_DIR, j->s1, sizeof j->s1);
}

static void update_done(svc_core *S, svc_job *j)
{
    S->checking = 0;
    if (j->rc) { svc_error(S, j->rc, j->s1); return; }
    if (S->off_mode) return;
    battery_read(S);
    if (!S->st.usb_power && S->st.battery < UPDATE_BATTERY) {
        svc_error(S, CORE_ERR_STATE, "charge the battery before an update");
        return;
    }
    begin_off(S, OFF_RECOVERY, 0);
}

/* ---- suspend and clock -------------------------------------------------- */

/* What the kernel does not put to sleep for us, or what would wake it at once. A running sleep timer keeps
 * the device awake: nothing could switch it off in time. */
static int must_stay(const svc_core *S)
{
    return S->st.bt != LINK_OFF || S->st.wifi != LINK_OFF || S->bt_scan_want || S->wifi_scan_want ||
           S->st.usb_mode != USB_CHARGE || S->usb_busy || S->st.usb_power || S->cable_unsure || (S->st.jacks & JACK_USB_DAC) ||
           S->checking || S->sleep_due || S->sleep_at;
}

static void suspend_work(svc_core *S, svc_job *j)
{
    S->os->flush_settings(S->os->ctx);
    S->os->sync(S->os->ctx);
    /* The last look. Letting go and the sync took up to some seconds: a cable or a key may have come. */
    if (cable_in(S) != 0 || (j->a && (atomic_load(&S->activity) || S->hooks.busy(S->hooks.ctx)))) { j->rc = CORE_ERR_CANCEL; return; }
    j->rc = S->os->node(S->os->ctx, "/sys/power/state", "mem");    /* returns after the wake */
}

/* The kernel says EBUSY when something woke it on the way down, and also when it could not freeze a program: after up to
 * 20 s, and every time again. So EBUSY is only fine when we see what came. */
static int somebody_came(svc_core *S)
{
    return atomic_load(&S->activity) || cable_in(S) != 0 || (S->hooks.busy && S->hooks.busy(S->hooks.ctx));
}

static void suspend_done(svc_core *S, svc_job *j)
{
    S->now = S->os->now(S->os->ctx);
    /* Our own try that failed is no use of the player: the idle timer goes on and can still switch off. */
    if (!j->rc || !j->a) S->idle_from = S->now;
    if (!j->rc) {
        S->rest_fails = 0;
        /* A plug that was changed in sleep gives no event. The next one may be headphones on somebody's ears. */
        cfg_set(CFG_LINEOUT, 0);
    } else if (j->rc != CORE_ERR_CANCEL && !(j->a && somebody_came(S))) {
        if (j->a) S->rest_fails++;
        if (!j->a || S->rest_fails == REST_TRIES) svc_error(S, j->rc, "could not sleep");
    }
    S->rest_from = S->now;
    S->batt_next = S->now;
    svc_jack_read(S);                              /* before the player chooses its output again */
    svc_publish(S);
    svc_card_check(S, 0);
    /* Also after a failure. It makes the player write the output port again, and that is what starts the
     * audio clock: the kernel leaves it off after a sleep. */
    svc_release_over(S, WAIT_SUSPEND);
}

/* Goes to sleep when nothing has needed the device for REST_MS. */
static void rest_tick(svc_core *S, int active)
{
    if (active) S->rest_fails = 0;
    if (active || S->waiting || S->job_count || must_stay(S) || S->st.battery < REST_BATTERY ||
        S->rest_fails >= REST_TRIES || !S->hooks.busy || S->hooks.busy(S->hooks.ctx)) {
        S->rest_from = S->now;
        return;
    }
    if (S->now < S->rest_from + REST_MS) { svc_wake_at(S, S->rest_from + REST_MS); return; }
    S->rest_from = S->now;                         /* without the file: look again in a minute */
    if (S->os->exists(S->os->ctx, GATE_SLEEP) != 1 || svc_want_release(S, WAIT_SUSPEND)) return;
    S->rest_self = 1;
    svc_wake_at(S, S->wait_until);
}

static void clock_work(svc_core *S, svc_job *j)
{
    static const char *const argv[] = { "/sbin/hwclock", "-w", "--utc", NULL };
    j->rc = S->os->set_clock(S->os->ctx, j->l);
    if (!j->rc && S->os->run(S->os->ctx, argv, 5000) != 0) j->rc = CORE_ERR_IO;
}

static void clock_done(svc_core *S, svc_job *j)
{
    if (j->rc) svc_error(S, j->rc, "the clock was not stored");
}

void svc_power_cmd(svc_core *S, const svc_cmd *c)
{
    switch (c->kind) {
    case CMD_RELEASED:
        if (c->a == S->release_no) S->released = 1;    /* an answer to an older request does not count */
        if (S->off_mode && S->off_at) {            /* quiet already: no need for the whole 5 s */
            int64_t t = S->off_from + 1000;
            if (t < S->now) t = S->now;
            if (t < S->off_at) S->off_at = t;
        }
        break;
    case CMD_SLEEP:
        S->sleep_at = 0;
        S->sleep_due = c->a ? S->now + (int64_t)c->a * 60000 : 0;
        if (c->a) cfg_set(CFG_SLEEP_MIN, c->a);
        break;
    case CMD_SUSPEND:
        if (must_stay(S) || svc_want_release(S, WAIT_SUSPEND))
            svc_error(S, CORE_ERR_BUSY, "first turn off Bluetooth, Wi-Fi, USB and timer");
        else S->rest_self = 0;
        break;
    case CMD_OFF:
        if (c->a != OFF_RECOVERY) { begin_off(S, c->a, 0); break; }
        if (!S->checking) {
            svc_job j = { .work = update_work, .done = update_done };
            S->checking = svc_job_add(S, &j) == CORE_OK;
            if (!S->checking) svc_error(S, CORE_ERR_BUSY, "busy, try again");
        }
        break;
    case CMD_CLOCK: {
        svc_job j = { .work = clock_work, .done = clock_done, .l = c->l };
        if (svc_job_add(S, &j)) svc_error(S, CORE_ERR_BUSY, "the clock was not stored");
        break;
    }
    case CMD_LED:
        cfg_set(CFG_LED, c->a);
        led_apply(S);
        break;
    default:
        break;
    }
}

void svc_power_tick(svc_core *S)
{
    if (S->off_mode) {
        if (!S->off_at) {
            if (!S->off_last) return;
            if (S->now < S->off_last) { svc_wake_at(S, S->off_last); return; }
            S->off_last = 0;                       /* the worker hangs: from here, and without a sync */
            if (S->off_mode == OFF_RECOVERY) S->os->node(S->os->ctx, "/proc/jz/reset/reset", "recovery");
            S->os->halt(S->os->ctx, S->off_mode != OFF_POWER, 0);
            return;
        }
        if (S->now >= S->off_at) {
            svc_job j = { .work = off_work, .done = off_done, .a = S->off_mode };
            S->off_at = 0;
            S->off_last = S->now + OFF_LAST_MS;
            svc_jobs_drop(S);                      /* what has not started will not start */
            svc_job_add(S, &j);
            svc_wake_at(S, S->off_last);
        } else {
            svc_wake_at(S, S->off_at);
        }
        return;
    }
    if (S->waiting && S->wait_until) {
        if (S->released || S->now >= S->wait_until) {
            int ok = S->released;
            S->wait_until = 0;
            if (S->waiting == WAIT_USB) svc_usb_released(S, ok);
            else if (!ok) {
                if (S->rest_self) S->rest_fails++;
                else svc_error(S, CORE_ERR_BUSY, "the audio device is in use");
                svc_release_over(S, WAIT_SUSPEND);
            } else {
                svc_job j = { .work = suspend_work, .done = suspend_done, .a = S->rest_self };
                if (svc_job_add(S, &j)) { j.rc = CORE_ERR_BUSY; suspend_done(S, &j); }
            }
        } else {
            svc_wake_at(S, S->wait_until);
        }
    }
    if (S->now >= S->batt_next) battery_read(S);
    led_apply(S);                                  /* the setting may have changed */

    /* On the way to sleep it stays set, for the last look in suspend_work. */
    int active = S->waiting == WAIT_SUSPEND ? atomic_load(&S->activity) : atomic_exchange(&S->activity, 0);
    rest_tick(S, active);
    /* While a sleep is on its way the idle timer is not asked: after the sleep the clock has jumped, and this thread may run
     * before the worker has said so. It is not set back either, or tries that fail would put it off for ever. */
    if (active || S->waiting == WAIT_USB || S->st.usb_power || S->st.usb_mode != USB_CHARGE || S->checking) S->idle_from = S->now;
    int idle_min = (int)cfg_get(CFG_IDLE_OFF_MIN);
    if (idle_min > 0 && S->waiting != WAIT_SUSPEND) {
        int64_t due = S->idle_from + (int64_t)idle_min * 60000;
        if (S->now >= due) { begin_off(S, OFF_POWER, 0); svc_wake_at(S, S->off_at); return; }
        svc_wake_at(S, due);
    }

    if (S->sleep_due && S->now >= S->sleep_due) {
        S->sleep_due = 0;
        S->sleep_at = S->now + 60000;
        svc_event_out(S, SVC_EV_SLEEP_DUE, 0, NULL);
    }
    svc_wake_at(S, S->sleep_due);
    if (S->sleep_at) {
        /* The player powers off after its fade. This is the net under it. A touch in the
         * last 40 s calls it off; earlier "activity" is only the music that fades. */
        if (active && S->now > S->sleep_at - 40000) S->sleep_at = 0;
        else if (S->now >= S->sleep_at) { S->sleep_at = 0; begin_off(S, OFF_POWER, 0); }
        svc_wake_at(S, S->sleep_at);
    }
    svc_wake_at(S, S->batt_next);
    if (S->off_mode) svc_wake_at(S, S->off_at);
}

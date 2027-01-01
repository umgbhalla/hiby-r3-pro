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

/* LED patterns of the stock light driver. */
enum { LED_OFF = 0, LED_CHARGING = 6, LED_FULL = 8 };

static long node_num(svc_core *S, const char *path, long def)
{
    char b[32];
    return S->os->read(S->os->ctx, path, b, sizeof b) > 0 ? svc_num(b, def) : def;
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
    S->st.usb_power = node_num(S, SYS_USB_ON, 0) == 1 || node_num(S, SYS_AC_ON, 0) == 1;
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
    S->idle_from = S->now;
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
static void suspend_work(svc_core *S, svc_job *j)
{
    S->os->flush_settings(S->os->ctx);
    S->os->sync(S->os->ctx);
    j->rc = S->os->node(S->os->ctx, "/sys/power/state", "mem");    /* returns after the power key */
}

static void suspend_done(svc_core *S, svc_job *j)
{
    S->now = S->os->now(S->os->ctx);
    if (j->rc) svc_error(S, j->rc, "could not suspend");
    S->idle_from = S->now;
    S->batt_next = S->jack_next = S->now;
    svc_card_check(S, 0);
    svc_release_over(S, WAIT_SUSPEND);             /* also after a failure: the audio device is free again */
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
        if (S->st.bt != LINK_OFF || S->st.wifi != LINK_OFF || S->st.usb_mode != USB_CHARGE || S->usb_busy ||
            svc_want_release(S, WAIT_SUSPEND))
            svc_error(S, CORE_ERR_BUSY, "turn off Bluetooth, Wi-Fi and USB first");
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
            else if (!ok) { svc_error(S, CORE_ERR_BUSY, "the audio device is in use"); svc_release_over(S, WAIT_SUSPEND); }
            else {
                svc_job j = { .work = suspend_work, .done = suspend_done };
                if (svc_job_add(S, &j)) { j.rc = CORE_ERR_BUSY; suspend_done(S, &j); }
            }
        } else {
            svc_wake_at(S, S->wait_until);
        }
    }
    if (S->now >= S->batt_next) battery_read(S);
    led_apply(S);                                  /* the setting may have changed */

    int active = atomic_exchange(&S->activity, 0);
    if (active || S->st.usb_power || S->st.usb_mode != USB_CHARGE || S->checking) S->idle_from = S->now;
    int idle_min = (int)cfg_get(CFG_IDLE_OFF_MIN);
    if (idle_min > 0) {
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

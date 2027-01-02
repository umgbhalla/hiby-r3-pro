/* test_logic.c - the services against a device in memory. */
#include "fake.h"

#include <unistd.h>

#define A1 "AA:BB:CC:00:11:22"
#define A2 "AA:BB:CC:00:11:33"

static char dir[64] = "/tmp/core_svc_XXXXXX";

static void begin(void)
{
    char p[96];
    snprintf(p, sizeof p, "%s/settings.txt", dir);
    unlink(p);
    cfg_init(dir);
    fake_reset();
}

static void sys(const char *t) { svc_on_sys(&svc_G, t); run_for(0); }

/* ---- battery, LED, timers, power off ------------------------------------ */
static void t_battery(void)
{
    begin();
    fake_start();
    CHECK_INT(status().battery, 80);
    CHECK_INT(status().charging, 0);
    CHECK_INT(status().cards, 0);                        /* whatever was mounted before us is mounted anew */
    CHECK_INT(status().jacks, JACK_HEADSET);
    CHECK_STR(fake_get(SYS_LED), "0");                   /* the boot light goes off */
    CHECK_INT(F.ev_n, 0);                                /* what is there at start is no news */
    CHECK_INT(said("axp"), 0);
    run_for(1100);
    CHECK_INT(said("umount /mnt/sd_0 lazy"), 1);
    CHECK_INT(said("\nmount /dev/mmcblk0p1 /mnt/sd_0"), 1);
    CHECK_INT(status().cards, 1);
    ev_clear();

    fake_put(SYS_BATTERY "status", "Charging\n");
    fake_put(SYS_USB_ON, "1\n");
    uevent("change@/x|ACTION=change|SUBSYSTEM=power_supply|POWER_SUPPLY_NAME=battery");
    CHECK_INT(status().charging, 1);
    CHECK_INT(status().usb_power, 1);
    CHECK_INT(evs(SVC_EV_STATUS), 1);
    CHECK_STR(fake_get(SYS_LED), "6");
    fake_put(SYS_BATTERY "status", "Full\n");
    run_for(31000);
    CHECK_STR(fake_get(SYS_LED), "8");
    svc_led(0);
    run_for(0);
    CHECK_STR(fake_get(SYS_LED), "0");
    CHECK_INT(cfg_get(CFG_LED), 0);

    /* the gauge driver's "I cannot read the chip": 100 percent at 8.4 V */
    fake_put(SYS_BATTERY "capacity", "100\n");
    fake_put(SYS_BATTERY "voltage_now", "8400000\n");
    run_for(31000);
    CHECK_INT(status().battery, 80);                     /* one bad reading: keep the last good one */
    run_for(70000);
    CHECK_INT(status().battery, -1);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
}

static void t_low(void)
{
    begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    fake_start();
    fake_put(SYS_BATTERY "capacity", "0\n");
    fake_put(SYS_BATTERY "voltage_now", "3450000\n");
    for (int i = 0; i < 20; i++) uevent("c@/x|ACTION=change|SUBSYSTEM=power_supply");   /* many events are one reading */
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    run_for(10000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    run_for(11000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 1);
    CHECK_INT(ev_last(SVC_EV_POWER_OFF)->value, 1);
    run_for(3000);
    CHECK_INT(said("poweroff"), 0);                      /* the promised 5 s */
    run_for(3000);
    CHECK_INT(said("run /sbin/poweroff"), 1);
    CHECK(strstr(F.log, "flush\nsync\nrun /sbin/poweroff") != NULL);
    CHECK_INT(F.halted, 1);                              /* poweroff did nothing: the net under it */

    /* plugged in: never */
    begin();
    fake_start();
    fake_put(SYS_BATTERY "capacity", "0\n");
    fake_put(SYS_BATTERY "voltage_now", "3200000\n");
    fake_put(SYS_USB_ON, "1\n");
    run_for(600000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
}

static void t_idle_sleep(void)
{
    begin();
    cfg_set(CFG_IDLE_OFF_MIN, 5);
    fake_start();
    for (int i = 0; i < 10; i++) { run_for(60000); svc_activity(); }
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    run_for(299000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    run_for(20000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 1);
    CHECK_INT(ev_last(SVC_EV_POWER_OFF)->value, 0);

    /* nothing runs more often than every 10 s when nothing happens */
    begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    cfg_flush(1);
    fake_start();
    run_for(1000);
    F.steps = 0;
    run_for(600000);
    CHECK(F.steps <= 90);
    printf("  idle: %d wakeups in 10 minutes\n", F.steps);

    CHECK_INT(svc_sleep_timer(-1), CORE_ERR_ARG);
    CHECK_INT(svc_sleep_timer(181), CORE_ERR_ARG);
    CHECK_INT(svc_sleep_timer(30), CORE_OK);
    run_for(0);
    CHECK_INT(status().sleep_left_s, 1800);
    CHECK_INT(cfg_get(CFG_SLEEP_MIN), 30);
    ev_clear();
    run_for(600000);
    CHECK_INT(status().sleep_left_s, 1200);
    CHECK_INT(evs(SVC_EV_STATUS), 0);                    /* the count-down is no event */
    svc_sleep_timer(0);
    run_for(0);
    CHECK_INT(status().sleep_left_s, -1);
    run_for(2000000);
    CHECK_INT(evs(SVC_EV_SLEEP_DUE), 0);
    svc_sleep_timer(1);
    run_for(60000);
    CHECK_INT(evs(SVC_EV_SLEEP_DUE), 1);
    run_for(5000);
    svc_activity();                                      /* the fade still plays */
    run_for(50000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    run_for(6000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 1);
}

static void t_off(void)
{
    begin();
    fake_put("/tmp/start.ok", NULL);
    fake_start();
    svc_reboot();
    run_for(0);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 1);
    svc_bt_enable(1);                                    /* nothing new now */
    svc_audio_released(0);
    run_for(900);
    CHECK_INT(said("reboot"), 0);
    int64_t t = F.now;
    run_for(200);
    CHECK_INT(said("run /sbin/reboot"), 1);
    CHECK(F.now - t >= 10000);                           /* waited for the boot mark */
    CHECK_INT(F.halt_mode, 1);
    CHECK_INT(said("BT:ON"), 0);

    begin();
    fake_start();
    CHECK_INT(svc_start_updater(), CORE_ERR_UNSUPP);     /* the gate file is not there */
    CHECK_INT(svc_suspend(), CORE_ERR_UNSUPP);
    fake_put(GATE_RECOVERY, "");
    CHECK_INT(svc_start_updater(), CORE_OK);
    run_for(0);                                          /* /mnt/sd_0 on this Mac has no package */
    CHECK_INT(evs(SVC_EV_ERROR), 1);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_NOENT);
    CHECK_INT(said("recovery"), 0);

    fake_put(GATE_SUSPEND, "");
    CHECK_INT(svc_suspend(), CORE_OK);
    run_for(0);
    CHECK(strstr(F.log, "flush\nsync\nnode /sys/power/state=mem") != NULL);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
    F.auto_release = 0;                                  /* a player that does not let go */
    log_clear();
    ev_clear();
    svc_suspend();
    run_for(6000);
    CHECK_INT(said("state=mem"), 0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_BUSY);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
    /* an answer to that old request must not count for the next one */
    svc_suspend();
    run_for(0);
    svc_audio_released(ev_last(SVC_EV_RELEASE_AUDIO)->value - 1);
    run_for(100);
    CHECK_INT(said("state=mem"), 0);
    svc_audio_released(ev_last(SVC_EV_RELEASE_AUDIO)->value);
    run_for(100);
    CHECK_INT(said("state=mem"), 1);
    CHECK_INT(evs(SVC_EV_RESUMED), 2);

    CHECK_INT(svc_set_clock(0), CORE_ERR_ARG);
    CHECK_INT(svc_set_clock(4102444800), CORE_ERR_ARG);
    CHECK_INT(svc_set_clock(1800000000), CORE_OK);
    run_for(0);
    CHECK(strstr(F.log, "clock 1800000000\nrun /sbin/hwclock -w --utc") != NULL);
}

/* ---- sleep by itself: docs/design/SLEEP.md, docs/design/tla/RealSleep.tla ---- */
static void plug(void) { fake_put(SYS_USB_ON, "1\n"); }
static void touch(void) { svc_activity(); }
static void cable_lost(void) { fake_put(SYS_USB_ON, NULL); }
static void wakes(void) { F.busy = 1; }
static void rest_begin(void)            /* dark, quiet, allowed, on battery */
{
    begin();
    fake_start();
    fake_put(GATE_SLEEP, "");
    fake_put("/sys/class/switch/lineout/state", "0");
    run_for(2000);
    ev_clear();
    log_clear();
    F.busy = 0;
    F.sleep_ms = 8 * 3600 * 1000;
    F.in_sleep = wakes;
}

static void t_rest(void)
{
    /* without the file: never, and the idle timer does its work */
    rest_begin();
    fake_put(GATE_SLEEP, NULL);
    run_for(290000);
    CHECK_INT(F.slept + evs(SVC_EV_RELEASE_AUDIO), 0);
    run_for(20000);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 1);

    /* a minute of rest, one sleep of 8 hours. The idle timer, 5 minutes, does not count them */
    rest_begin();
    cfg_set(CFG_LINEOUT, 1);
    run_for(55000);
    CHECK_INT(F.slept, 0);
    run_for(20000);
    CHECK_INT(F.slept, 1);
    CHECK(strstr(F.log, "flush\nsync\nnode /sys/power/state=mem") != NULL);
    CHECK_INT(evs(SVC_EV_RELEASE_AUDIO), 1);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
    CHECK_INT(cfg_get(CFG_LINEOUT), 0);                  /* the plug may be another one now */
    CHECK_INT(evs(SVC_EV_POWER_OFF) + evs(SVC_EV_ERROR), 0);
    run_for(200000);                                     /* lit: awake */
    CHECK_INT(F.slept, 1);
    F.busy = 0;                                          /* dark again: a minute later it sleeps again */
    run_for(80000);
    CHECK_INT(F.slept, 2);

    /* the services thread runs before the worker has said that the sleep is over */
    rest_begin();
    for (int i = 0; i < 1000 && !(svc_G.waiting && svc_G.job_count); i++) { svc_step(&svc_G); if (!svc_G.job_count) F.now += 100; }
    svc_job *j = svc_job_next(&svc_G);
    CHECK(j != NULL);
    if (j) {
        j->work(&svc_G, j);
        CHECK_INT(F.slept, 1);
        svc_step(&svc_G);
        CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
        svc_job_finish(&svc_G);
        run_for(1000);
        CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
        CHECK_INT(evs(SVC_EV_RESUMED), 1);
    }

    /* each of these alone keeps it awake */
    for (int i = 0; i < 11; i++) {
        rest_begin();
        cfg_set(CFG_IDLE_OFF_MIN, 0);
        switch (i) {
        case 0: F.busy = 1; break;
        case 1: plug(); uevent("c@/x|ACTION=change|SUBSYSTEM=power_supply"); break;
        case 2: fake_put(SYS_AC_ON, "1\n"); uevent("c@/x|ACTION=change|SUBSYSTEM=power_supply"); break;
        case 3: svc_G.st.bt = LINK_IDLE; break;
        case 4: svc_G.st.wifi = LINK_CONNECTED; break;
        case 5: svc_sleep_timer(100); break;
        case 6: fake_put("/proc/asound/cards", " 0 [halley2]: x\n 1 [DAC]: USB-Audio - DAC\n"); break;
        case 7: fake_put(SYS_BATTERY "capacity", "9\n"); break;
        case 8: fake_put(SYS_USB_ON, NULL); break;       /* unknown is not "no cable" */
        case 9: fake_put(SYS_USB_ON, "x\n"); break;
        default: fake_put(SYS_BATTERY "capacity", "x"); fake_put(SYS_BATTERY "voltage_now", "x"); svc_G.st.battery = -1; break;
        }
        run_for(i >= 6 && i <= 9 ? 32000 : 0);           /* those are seen by the next look */
        run_for(300000);
        CHECK_INT(F.slept, 0);
        CHECK_INT(evs(SVC_EV_RELEASE_AUDIO), 0);
    }
    rest_begin();                                        /* a volume key in the dark, every 50 s */
    for (int i = 0; i < 6; i++) { run_for(50000); svc_activity(); }
    CHECK_INT(F.slept, 0);

    /* the last moment: cable, key, or music, with the audio already released */
    static void (*const late[])(void) = { plug, touch, wakes, cable_lost };
    for (int i = 0; i < 4; i++) {
        rest_begin();
        F.in_sync = late[i];
        run_for(75000);
        CHECK_INT(evs(SVC_EV_RELEASE_AUDIO), 1);
        CHECK_INT(F.slept, 0);
        CHECK_INT(evs(SVC_EV_RESUMED), 1);
        CHECK_INT(evs(SVC_EV_ERROR), 0);
    }

    /* something the kernel saw and we did not: EBUSY, no error, and a new try a minute later */
    rest_begin();
    F.sleep_rc = CORE_ERR_BUSY;
    F.in_sleep = NULL;
    run_for(75000);
    CHECK_INT(F.slept, 1);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
    F.sleep_rc = 0;
    F.in_sleep = wakes;
    run_for(75000);
    CHECK_INT(F.slept, 2);
    CHECK_INT(evs(SVC_EV_ERROR), 0);

    /* a kernel that cannot: three tries, one message, then quiet until somebody uses the player */
    rest_begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    F.sleep_rc = CORE_ERR_IO;
    F.in_sleep = NULL;
    run_for(1000000);
    CHECK_INT(F.slept, 3);
    CHECK_INT(evs(SVC_EV_ERROR), 1);
    CHECK_INT(evs(SVC_EV_RESUMED), 3);
    svc_activity();
    run_for(80000);
    CHECK_INT(F.slept, 4);

    /* a program that cannot be frozen: EBUSY every time. Three tries in an hour, not sixty */
    rest_begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    F.sleep_rc = CORE_ERR_BUSY;
    F.in_sleep = NULL;
    run_for(3600000);
    CHECK_INT(F.slept, 3);
    CHECK_INT(evs(SVC_EV_ERROR), 1);
    CHECK_INT(evs(SVC_EV_RESUMED), 3);

    /* EBUSY because a key came does not count, however often */
    rest_begin();
    F.sleep_rc = CORE_ERR_BUSY;
    F.in_sleep = touch;
    run_for(600000);
    CHECK(F.slept >= 8);
    CHECK_INT(evs(SVC_EV_ERROR), 0);
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);

    /* sleep that never works, and a player that does not let go: Player Off still comes, at its time */
    for (int i = 0; i < 3; i++) {
        rest_begin();
        F.sleep_rc = i == 1 ? CORE_ERR_IO : CORE_ERR_BUSY;
        F.in_sleep = NULL;
        F.auto_release = i != 2;
        run_for(270000);
        CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
        CHECK_INT(F.slept, i == 2 ? 0 : 3);
        run_for(40000);
        CHECK_INT(evs(SVC_EV_POWER_OFF), 1);
    }

    /* a player that does not let go */
    rest_begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    F.auto_release = 0;
    run_for(1000000);
    CHECK_INT(evs(SVC_EV_RELEASE_AUDIO), 3);
    CHECK_INT(evs(SVC_EV_RESUMED), 3);
    CHECK_INT(F.slept + evs(SVC_EV_ERROR), 0);

    /* asked for, and the kernel refuses: says so at once */
    rest_begin();
    fake_put(GATE_SUSPEND, "");
    F.sleep_rc = CORE_ERR_BUSY;
    F.in_sleep = NULL;
    CHECK_INT(svc_suspend(), CORE_OK);
    run_for(100);
    CHECK_INT(F.slept, 1);
    CHECK_INT(evs(SVC_EV_ERROR), 1);

    /* asked for, with a cable in: no */
    rest_begin();
    fake_put(GATE_SUSPEND, "");
    plug();
    uevent("c@/x|ACTION=change|SUBSYSTEM=power_supply");
    CHECK_INT(svc_suspend(), CORE_OK);
    run_for(100);
    CHECK_INT(F.slept, 0);
    CHECK_INT(evs(SVC_EV_ERROR), 1);
}

/* The worker hangs in a sync on a broken card: power off must still come. */
static void t_off_hangs(void)
{
    static const int mode[3] = { OFF_POWER, OFF_REBOOT, OFF_RECOVERY };
    for (int i = 0; i < 3; i++) {
        begin();
        fake_start();
        svc_cmd c = { .kind = CMD_OFF, .a = mode[i] };
        svc_post(&c);
        if (mode[i] == OFF_RECOVERY) { run_for(0); svc_G.off_mode = OFF_RECOVERY; svc_G.off_at = F.now + 5000; }
        run_for(4900);
        F.now += 200;
        svc_step(&svc_G);
        CHECK(svc_job_next(&svc_G) != NULL);             /* taken, and never finished */
        log_clear();
        run_for(39000);
        CHECK_INT(F.halted, 0);
        run_for(2000);
        CHECK_INT(F.halted, 1);
        CHECK_INT(F.halt_mode, mode[i] != OFF_POWER);
        CHECK_INT(F.halt_sync, 0);
        CHECK_INT(said("node /proc/jz/reset/reset=recovery"), mode[i] == OFF_RECOVERY);
        run_for(60000);
        CHECK_INT(F.halted, 1);
    }

    /* jobs that never started take their marks back, without a message */
    begin();
    fake_start();
    run_for(0);
    svc_G.mounting[0] = svc_G.usb_busy = svc_G.checking = 1;
    svc_G.waiting = WAIT_USB;
    svc_usb_released(&svc_G, 1);
    CHECK_INT(svc_G.job_count, 1);
    ev_clear();
    svc_jobs_drop(&svc_G);
    CHECK_INT(svc_G.job_count, 0);
    CHECK_INT(svc_G.usb_busy, 0);
    CHECK_INT(svc_G.st.usb_mode, USB_CHARGE);
    CHECK_INT(evs(SVC_EV_ERROR), 0);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
}

/* ---- jacks, keys, card -------------------------------------------------- */
static void t_jack(void)
{
    begin();
    fake_start();
    cfg_set(CFG_LINEOUT, 1);
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=0");
    CHECK_INT(evs(SVC_EV_JACK), 1);                      /* in the same call, no step needed */
    CHECK_INT(ev_last(SVC_EV_JACK)->value, 0);
    CHECK_INT(cfg_get(CFG_LINEOUT), 0);
    cfg_set(CFG_LINEOUT, 1);                             /* with nothing plugged in: the next plug may be headphones */
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=1");
    CHECK_INT(cfg_get(CFG_LINEOUT), 0);
    cfg_set(CFG_LINEOUT, 1);
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=0");
    CHECK_INT(cfg_get(CFG_LINEOUT), 0);
    ev_clear();
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=1");
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=0");
    ev_clear();
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=balance|SWITCH_STATE=1");
    CHECK_INT(status().jacks, JACK_BALANCED);
    uevent("c@/x|ACTION=change|SUBSYSTEM=switch|SWITCH_NAME=other|SWITCH_STATE=1");
    CHECK_INT(evs(SVC_EV_JACK), 1);
    fake_put("/sys/class/switch/headset/state", "0");
    fake_put("/sys/class/switch/balance/state", "1");
    fake_put("/sys/class/switch/spdif/state", "1");      /* an event we missed */
    run_for(31000);
    CHECK_INT(status().jacks, JACK_BALANCED | JACK_SPDIF);
    fake_put("/sys/class/switch/spdif/state", NULL);     /* unreadable is not unplugged */
    run_for(31000);
    CHECK_INT(status().jacks, JACK_BALANCED | JACK_SPDIF);
    fake_put("/proc/asound/cards", " 0 [halley2]: x\n 1 [DAC]: USB-Audio - DAC\n");
    uevent("add@/x|ACTION=add|SUBSYSTEM=sound");
    run_for(400);
    CHECK(status().jacks & JACK_USB_DAC);

    svc_on_key(&svc_G, KEYS_HEADSET, 164, 1);
    svc_on_key(&svc_G, KEYS_HEADSET, 164, 0);
    svc_on_key(&svc_G, KEYS_HEADSET, 164, 2);
    svc_on_key(&svc_G, KEYS_HEADSET, 30, 1);
    CHECK_INT(evs(SVC_EV_KEY), 1);
    CHECK_INT(ev_last(SVC_EV_KEY)->value, SVC_KEY_PLAY);
    cfg_set(CFG_HEADSET_KEYS, 0);
    svc_on_key(&svc_G, KEYS_HEADSET, 163, 1);
    CHECK_INT(evs(SVC_EV_KEY), 1);
    svc_on_key(&svc_G, KEYS_BT, 163, 1);
    CHECK_INT(ev_last(SVC_EV_KEY)->value, SVC_KEY_NEXT);

    /* hostile kernel text: not ended, empty */
    svc_on_uevent(&svc_G, "SUBSYSTEM=switch", 16);
    svc_on_uevent(&svc_G, "", 0);
    svc_on_uevent(&svc_G, "", 1);
}

static void t_card(void)
{
    begin();
    fake_start();
    run_for(1100);
    log_clear();
    ev_clear();
    CHECK_INT(status().card_free, 1000);
    CHECK_INT(status().card_size, 5000);

    /* eject: busy, then fine, and it stays out */
    F.umount_rc = CORE_ERR_BUSY;
    svc_card_eject(0);
    run_for(5000);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_BUSY);
    CHECK_INT(status().cards, 1);
    F.umount_rc = 0;
    svc_card_eject(0);
    run_for(100000);
    CHECK_INT(status().cards, 0);
    CHECK_INT(ev_last(SVC_EV_CARD)->value, 0);
    CHECK_INT(status().card_size, 0);
    CHECK_INT(said("mount /dev"), 0);
    CHECK_INT(svc_card_eject(2), CORE_ERR_ARG);

    /* taken out and put back */
    fake_put("/dev/mmcblk0", NULL);
    fake_put("/dev/mmcblk0p1", NULL);
    uevent("remove@/x|ACTION=remove|SUBSYSTEM=block|DEVNAME=mmcblk0");
    run_for(0);
    fake_put("/dev/mmcblk0", "");
    fake_put("/dev/mmcblk0p1", "");
    uevent("add@/x|ACTION=add|SUBSYSTEM=block|DEVNAME=mmcblk0p1");
    run_for(1100);
    CHECK_INT(said("\nmount /dev/mmcblk0p1 /mnt/sd_0"), 1);
    CHECK_INT(said("MOUNT:"), 0);                        /* sys_server would only queue it */
    CHECK_INT(status().cards, 1);

    /* out and in again before anybody looked: the old mount is dead, although both nodes are there */
    log_clear();
    ev_clear();
    uevent("remove@/x|ACTION=remove|SUBSYSTEM=block|DEVNAME=mmcblk0p1");
    uevent("remove@/x|ACTION=remove|SUBSYSTEM=block|DEVNAME=mmcblk0");
    uevent("add@/x|ACTION=add|SUBSYSTEM=block|DEVNAME=mmcblk0");
    uevent("add@/x|ACTION=add|SUBSYSTEM=block|DEVNAME=mmcblk0p1");
    run_for(5000);
    CHECK_INT(said("umount /mnt/sd_0 lazy"), 1);
    CHECK_INT(said("\nmount /dev/mmcblk0p1 /mnt/sd_0"), 1);
    CHECK_INT(evs(SVC_EV_CARD), 2);                      /* gone, back */
    CHECK_INT(status().cards, 1);

    /* pulled out without asking: the event comes at once, the folder is cleaned up */
    fake_put("/dev/mmcblk0", NULL);
    fake_put("/dev/mmcblk0p1", NULL);
    ev_clear();
    log_clear();
    uevent("remove@/x|ACTION=remove|SUBSYSTEM=block|DEVNAME=mmcblk0");
    run_for(0);
    CHECK_INT(evs(SVC_EV_CARD), 1);
    CHECK_INT(said("umount /mnt/sd_0 lazy"), 1);

    /* a card that cannot be mounted: three quick tries, one message, then a quiet try every 30 s */
    ev_clear();
    log_clear();
    F.mount_rc = CORE_ERR_IO;
    fake_put("/dev/mmcblk0", "");
    uevent("add@/x|ACTION=add|SUBSYSTEM=block|DEVNAME=mmcblk0");
    run_for(10000);
    int quick = said("mount /dev/mmcblk0 /mnt/sd_0");
    CHECK(quick == 3 || quick == 4);                    /* a slow one may fall in between */
    run_for(90000);
    CHECK_INT(said("mount /dev/mmcblk0 /mnt/sd_0"), quick + 3);
    CHECK_INT(evs(SVC_EV_ERROR), 1);
    CHECK_INT(status().cards, 0);
    F.mount_rc = 0;
    run_for(31000);
    CHECK_INT(status().cards, 1);

    CHECK_INT(svc_mounted("a /mnt/sd_01 x\nb /mnt/sd_0\n", "/mnt/sd_0"), 0);
    CHECK_INT(svc_mounted("a /mnt/sd_0 vfat", "/mnt/sd_0"), 1);
}

/* ---- USB ---------------------------------------------------------------- */
static void t_usb(void)
{
    begin();
    fake_start();
    CHECK_INT(status().usb_mode, USB_CHARGE);
    fake_put(GATE_USB, NULL);
    CHECK_INT(svc_usb_set_mode(USB_STORAGE), SVC_DEV ? CORE_ERR_UNSUPP : CORE_OK);
    fake_put(GATE_USB, "");
    CHECK_INT(svc_usb_set_mode((svc_usb_mode)3), CORE_ERR_ARG);

    F.umount_busy_times = 2;                             /* a file is closed a little late */
    CHECK_INT(svc_usb_set_mode(USB_STORAGE), CORE_OK);
    run_for(100);
    CHECK_INT(evs(SVC_EV_RELEASE_AUDIO), 1);
    CHECK_INT(status().usb_mode, USB_STORAGE);
    CHECK_INT(status().cards, 0);
    CHECK_STR(fake_get(SYS_LUN), "/dev/mmcblk0p1");
    CHECK_STR(fake_get(SYS_GADGET "functions"), SVC_DEV ? "mass_storage,adb" : "mass_storage");
    CHECK_STR(fake_get(SYS_GADGET "enable"), "1");
    CHECK_INT(F.mounted_bad, 0);
    fake_put(SYS_GADGET "state", "CONFIGURED\n");
    uevent("c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=CONFIGURED");
    run_for(0);
    CHECK_INT(status().usb_connected, 1);
    run_for(600000);                                     /* stays, and is not idle */
    CHECK_INT(status().usb_mode, USB_STORAGE);
    CHECK_INT(said("\nmount /dev"), 0);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);                   /* the audio device is ours again */
    CHECK_INT(evs(SVC_EV_POWER_OFF), 0);
    svc_card_eject(0);
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_NOENT);

    /* a short reset by the computer is not an unplug */
    uevent("c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=DISCONNECTED");
    run_for(1000);
    uevent("c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=CONFIGURED");
    run_for(10000);
    CHECK_INT(status().usb_mode, USB_STORAGE);
    /* unplugged: the card comes back */
    fake_put(SYS_GADGET "state", "DISCONNECTED\n");
    uevent("c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=DISCONNECTED");
    run_for(3500);
    CHECK_INT(status().usb_mode, USB_CHARGE);
    CHECK_INT(said("\nmount /dev/mmcblk0p1 /mnt/sd_0"), 1);
    CHECK_STR(fake_get(SYS_LUN), "\n");
    if (SVC_DEV) { CHECK_STR(fake_get(SYS_GADGET "functions"), "adb"); CHECK_STR(fake_get(SYS_GADGET "enable"), "1"); }
    CHECK_INT(status().cards, 1);
    CHECK_INT(F.mounted_bad, 0);

    /* "Eject" on the computer: the cable stays in, and the card comes back at once */
    fake_put(SYS_GADGET "state", "CONFIGURED\n");
    log_clear();
    svc_usb_set_mode(USB_STORAGE);
    run_for(5000);
    CHECK_INT(status().usb_mode, USB_STORAGE);
    fake_put(SYS_LUN, "\n");
    run_for(1500);
    CHECK_INT(status().usb_mode, USB_CHARGE);
    CHECK_INT(said("\nmount /dev/mmcblk0p1 /mnt/sd_0"), 1);
    CHECK_INT(status().cards, 1);
    CHECK_INT(F.mounted_bad, 0);

    /* the card is in use and stays so */
    F.umount_rc = CORE_ERR_BUSY;
    ev_clear();
    svc_usb_set_mode(USB_STORAGE);
    run_for(100);
    CHECK_INT(status().usb_mode, USB_CHARGE);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_BUSY);
    CHECK_INT(F.mounted_bad, 0);
    if (SVC_DEV) CHECK_STR(fake_get(SYS_GADGET "functions"), "adb");
    F.umount_rc = 0;

    /* the player does not let go of the DAC */
    F.auto_release = 0;
    ev_clear();
    svc_usb_set_mode(USB_DAC);
    run_for(6000);
    CHECK_INT(status().usb_mode, USB_CHARGE);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_BUSY);
    CHECK_INT(evs(SVC_EV_RESUMED), 1);
    F.auto_release = 1;

    /* no computer answers: back, so adb is never lost for long */
    svc_usb_set_mode(USB_DAC);
    run_for(100);
    CHECK_INT(status().usb_mode, USB_DAC);
    CHECK_STR(fake_get(SYS_GADGET "functions"), SVC_DEV ? "uac_sa,hid,adb" : "uac_sa,hid");
    CHECK_STR(fake_get("/sys/class/android_usb/f_uac_sa/dsd_native_enable"), "off");
    run_for(21000);
    if (SVC_DEV) CHECK_INT(status().usb_mode, USB_CHARGE);
    else { svc_usb_set_mode(USB_CHARGE); run_for(100); }

    /* the driver does not know the adb function in this mix: refused, adb alone comes back */
    if (SVC_DEV) {
        F.skip_function = "uac_sa";
        svc_usb_set_mode(USB_DAC);
        run_for(100);
        CHECK_INT(status().usb_mode, USB_CHARGE);
        CHECK_STR(fake_get(SYS_GADGET "functions"), "adb");
        F.skip_function = NULL;
    }
    /* a write to lun/file fails */
    F.node_fail = "lun/file";
    svc_usb_set_mode(USB_STORAGE);
    run_for(5000);
    CHECK_INT(status().usb_mode, USB_CHARGE);
    CHECK_INT(F.mounted_bad, 0);
    F.node_fail = NULL;

    /* no card */
    fake_put("/dev/mmcblk0", NULL);
    fake_put("/dev/mmcblk0p1", NULL);
    fake_mount("", CARD_DIR, 0);
    svc_usb_set_mode(USB_STORAGE);
    run_for(100);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_NOENT);

    /* our process died while the card was lent: do not mount it, give it back later */
    begin();
    fake_mount("", CARD_DIR, 0);
    fake_put(SYS_LUN, "/dev/mmcblk0p1\n");
    fake_start();
    run_for(5000);
    CHECK_INT(status().usb_mode, USB_STORAGE);
    CHECK_INT(said("mount /dev"), 0);
    svc_usb_set_mode(USB_CHARGE);
    run_for(100);
    CHECK_INT(said("mount /dev"), 1);
    CHECK_INT(F.mounted_bad, 0);
}

/* ---- live: the USB DAC -------------------------------------------------- */
static void t_usb_live(void)
{
    decoder d;
    static int32_t pcm[8192 * 2];
    begin();
    fake_start();
    CHECK_INT(svc_live_open(LIVE_USB, &d), CORE_ERR_STATE);
    svc_usb_set_mode(USB_DAC);
    run_for(100);
    fake_put(SYS_GADGET "state", "CONFIGURED\n");
    uevent("c@/x|ACTION=change|SUBSYSTEM=android_usb|USB_STATE=CONFIGURED");
    F.uac_changed = 1;
    run_for(5000);
    CHECK_INT(evs(SVC_EV_LIVE), 0);
    F.uac_state = 1;
    run_for(600);
    CHECK_INT(evs(SVC_EV_LIVE), 1);
    CHECK_INT(ev_last(SVC_EV_LIVE)->value, LIVE_USB);
    CHECK_INT(svc_live_open(LIVE_USB, &d), CORE_OK);
    CHECK_INT(d.info.fmt.rate, 48000);
    CHECK_INT(d.info.fmt.bits, 32);
    CHECK_INT(dec_read(&d, pcm, 8192), 1024);
    CHECK_INT(pcm[0], 0x11111111);
    F.uac_state = 0;                                     /* late: silence, and not for ever */
    int64_t t = F.now;
    int n = dec_read(&d, pcm, 8192);
    CHECK(n > 0 && pcm[0] == 0 && F.now - t <= 200);
    for (int i = 0; i < 30 && n > 0; i++) n = dec_read(&d, pcm, 8192);
    CHECK_INT(n, 0);
    F.uac_state = 1;
    CHECK_INT(dec_read(&d, pcm, 512), 512);
    F.uac_rate = 96000;
    F.uac_changed = 1;
    CHECK_INT(dec_read(&d, pcm, 512), 0);                /* new rate: this stream is over */
    ev_clear();
    dec_close(&d);
    run_for(600);
    CHECK_INT(F.ev[0].value, LIVE_NONE);
    CHECK_INT(ev_last(SVC_EV_LIVE)->value, LIVE_USB);
    CHECK_INT(svc_live_open(LIVE_USB, &d), CORE_OK);
    CHECK_INT(d.info.fmt.rate, 96000);
    decoder d2;
    CHECK_INT(svc_live_open(LIVE_USB, &d2), CORE_ERR_BUSY);
    svc_usb_set_mode(USB_CHARGE);
    run_for(100);
    CHECK_INT(dec_read(&d, pcm, 512), 0);
    dec_close(&d);
    run_for(100);
    CHECK_INT(F.uac_handles, 0);
}

/* ---- Bluetooth ---------------------------------------------------------- */
static void t_bt(void)
{
    svc_bt_device v[8];
    begin();
    fake_start();
    CHECK_INT(svc_bt_connect("AA:BB:CC:00:11:2"), CORE_ERR_ARG);
    CHECK_INT(svc_bt_connect(A1 ";reboot"), CORE_ERR_ARG);
    CHECK_INT(svc_bt_connect(NULL), CORE_ERR_ARG);
    svc_bt_scan(1);
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_STATE);
    svc_bt_enable(1);
    run_for(0);
    CHECK_INT(status().bt, LINK_STARTING);
    CHECK_INT(said("BT:ON"), 1);
    CHECK_INT(status().bt_scanning, 0);
    svc_bt_scan(1);                                      /* the switch asks for both at once: this one waits */
    run_for(0);
    CHECK_INT(said("BT:SCAN"), 0);
    CHECK_INT(status().bt_scanning, 1);
    sys("BT:ON:WAITINIT");
    run_for(2100);
    CHECK_INT(said("BT:ON"), 2);
    sys("BT:ON:OK");
    CHECK_INT(status().bt, LINK_IDLE);
    CHECK_INT(said("BT:SCAN"), 1);
    run_for(21000);
    CHECK_INT(status().bt_scanning, 0);
    log_clear();
    CHECK_INT(cfg_get(CFG_BT_ON), 1);
    fake_put(BT_LIST_FILE, "[{\"Name\":\"Old\",\"Address\":\"" A1 "\",\"Paired\":true,\"Icon\":\"audio-card\"}]");
    sys("BT:LIST:OK");
    CHECK_INT(svc_bt_devices(v, 8), 1);
    CHECK_STR(v[0].name, "Old");
    CHECK_INT(v[0].paired, 1);

    fake_put(BT_SCAN_FILE, "stale");
    svc_bt_scan(1);
    run_for(0);
    CHECK_INT(said("rm /data/bt_scan.txt"), 1);          /* before the request */
    fake_put(BT_SCAN_FILE, "{\"devices\":[{\"Name\":\"New\\u00e9\",\"Address\":\"" A2 "\",\"Class\":\"0x240404\"}]}");
    run_for(3100);
    CHECK_INT(svc_bt_devices(v, 8), 2);
    CHECK_STR(v[1].name, "New\xc3\xa9");
    CHECK_INT(v[1].audio, 1);
    CHECK_INT(v[1].paired, 0);
    run_for(20000);
    CHECK_INT(said("BT:CANCEL_SCAN"), 1);

    svc_bt_pair("aa:bb:cc:00:11:33");
    run_for(0);
    CHECK_INT(said("BT:PAIR:" A2), 1);
    CHECK_INT(status().bt, LINK_CONNECTING);
    svc_bt_connect(A1);
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_BUSY);
    sys("BT:PAIR:OK");
    CHECK_INT(said("BT:CONNECT:" A2), 1);
    sys("BT:CHANGE dev_AA_BB_CC_00_11_33 AudioSink connected");
    CHECK_INT(status().bt, LINK_CONNECTED);
    CHECK_STR(status().bt_addr, A2);
    CHECK_STR(status().bt_name, "New\xc3\xa9");
    sys("BT:CONNECT:OK");
    sys("BT:CODEC hci0 Playback LDAC");
    CHECK_STR(status().bt_codec, "LDAC");

    core_tags t;
    memset(&t, 0, sizeof t);
    strcpy(t.title, "a\nTrackChanged End");
    strcpy(t.artist, "%s%n");
    log_clear();
    svc_bt_now_playing(&t, 200000, 0, 1);
    run_for(0);
    CHECK_INT(said("ask /var/run/bt_media_server TrackChanged Title=a TrackChanged End\n"), 1);
    CHECK_INT(said("Artist=%s%n\n"), 1);
    CHECK_INT(said("Status=playing"), 1);
    log_clear();
    svc_bt_now_playing(&t, 200000, 5000, 0);
    run_for(0);
    CHECK_INT(said("TrackChanged"), 0);
    CHECK_INT(said("Status=paused"), 1);
    CHECK_INT(said("Position=5000"), 1);

    /* another device's news does not end our link */
    sys("BT:CHANGE " A1 " AudioSink disconnected");
    sys("BT:CHANGE " A2 " HID disconnected");
    CHECK_INT(status().bt, LINK_CONNECTED);
    sys("BT:CHANGE " A2 " AudioSink disconnected");
    CHECK_INT(status().bt, LINK_IDLE);
    CHECK_STR(status().bt_addr, "");

    svc_bt_connect(A1);
    run_for(31000);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_TIMEOUT);
    CHECK_INT(status().bt, LINK_IDLE);
    svc_bt_forget(A2);
    run_for(0);
    sys("BT:UNPAIR:OK");
    CHECK_INT(svc_bt_devices(v, 8), 1);

    /* codec: only written when it changes */
    fake_put("/etc/bluetooth/audio.conf", "[General]\nDefaultCodec=AAC\n");
    log_clear();
    svc_bt_set_codec(BT_AAC);
    run_for(0);
    CHECK_INT(said("bt_codec"), 0);
    svc_bt_set_codec(BT_SBC);
    run_for(0);
    CHECK_INT(said("run /bin/sh /usr/bin/bt_codec SBC"), 1);
    CHECK_INT(svc_bt_set_codec((svc_bt_codec)9), CORE_ERR_ARG);

    svc_bt_enable(0);
    run_for(0);
    CHECK_INT(status().bt, LINK_OFF);
    sys("BT:CHANGE " A2 " AudioSink connected");         /* late */
    CHECK_INT(status().bt, LINK_OFF);

    F.ask_rc = CORE_ERR_NOENT;                           /* sys_server is not there */
    svc_bt_enable(1);
    run_for(0);
    CHECK_INT(status().bt, LINK_FAILED);
    F.ask_rc = 0;
    svc_bt_enable(1);
    run_for(31000);                                      /* never answers */
    CHECK_INT(status().bt, LINK_FAILED);
}

/* ---- Wi-Fi -------------------------------------------------------------- */
static void t_wifi(void)
{
    svc_wifi_net v[8];
    begin();
    svc_wpa_psk("correct horse", "Home", 4, (uint8_t *)v);
    fake_start();
    svc_hex(F.good_psk, v, 32);
    CHECK_INT(svc_wifi_connect("", NULL), CORE_ERR_ARG);
    CHECK_INT(svc_wifi_connect("123456789012345678901234567890123", NULL), CORE_ERR_ARG);
    CHECK_INT(svc_wifi_connect("Home", "short"), CORE_ERR_ARG);
    CHECK_INT(svc_wifi_connect("Home", "has\nnewline!"), CORE_ERR_ARG);
    svc_wifi_enable(1);
    run_for(0);
    CHECK_INT(said("WIFI:ON:wlan0"), 1);
    CHECK_INT(status().wifi, LINK_STARTING);
    svc_wifi_scan();
    run_for(0);
    CHECK_INT(status().wifi_scanning, 1);
    F.wpa_up = 1;
    sys("WIFI:ON:OK");
    CHECK_INT(status().wifi, LINK_IDLE);
    CHECK_INT(status().wifi_scanning, 1);
    run_for(7000);
    CHECK_INT(status().wifi_scanning, 0);

    F.scan = "bssid / frequency / signal level / flags / ssid\n"
             "02:00:00:00:00:01\t2412\t-70\t[WPA2-PSK-CCMP][ESS]\tHome\n"
             "02:00:00:00:00:02\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\tHome\n"
             "02:00:00:00:00:03\t2412\t-30\t[ESS]\tCaf\\xc3\\xa9\ttab\n"
             "02:00:00:00:00:04\t2412\t-20\t[ESS]\t\\x00\\x00\n"
             "garbage\n";
    svc_wifi_scan();
    run_for(0);
    svc_on_wpa(&svc_G, "<3>CTRL-EVENT-SCAN-RESULTS ");
    run_for(0);
    CHECK_INT(svc_wifi_networks(v, 8), 2);
    CHECK_STR(v[0].ssid, "Caf\xc3\xa9\ttab");
    CHECK_INT(v[0].secured, 0);
    CHECK_STR(v[1].ssid, "Home");
    CHECK_INT(v[1].rssi, -40);
    CHECK_INT(v[1].secured, 1);

    /* wrong password: said so, and nothing is left behind */
    log_clear();
    svc_wifi_connect("Home", "wrong password");
    run_for(1500);
    CHECK_INT(status().wifi, LINK_CONNECTING);
    svc_on_wpa(&svc_G, "<3>CTRL-EVENT-SSID-TEMP-DISABLED id=0 ssid=\"Home\" auth_failures=1 duration=10 reason=WRONG_KEY");
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_ARG);
    CHECK_INT(said("REMOVE_NETWORK"), 1);
    CHECK_INT(said("SAVE_CONFIG"), 0);
    CHECK_INT(said("wrong password"), 0);                /* never in clear text */
    CHECK_INT(status().wifi, LINK_IDLE);

    /* right password, and the address comes only after we ask for one */
    F.wpa_ip = 0;
    svc_wifi_connect("Home", "correct horse");
    run_for(2500);
    CHECK_INT(status().wifi, LINK_CONNECTING);           /* linked, but no address: not connected */
    run_for(6000);
    CHECK_INT(said("run /sbin/udhcpc -i wlan0"), 1);
    CHECK_INT(status().wifi, LINK_CONNECTED);
    CHECK_STR(status().wifi_ip, "192.0.2.7");
    CHECK_STR(status().wifi_ssid, "Home");
    CHECK_INT(status().wifi_rssi, -51);
    CHECK_INT(said("SAVE_CONFIG"), 1);
    CHECK_INT(said("correct horse"), 0);
    for (size_t i = 0; i + 13 < sizeof svc_G; i++)       /* nor in our memory */
        if (!memcmp((const char *)&svc_G + i, "correct horse", 13)) { CHECK(!"password left in memory"); break; }

    /* the same name again with a wrong password, while the old link is up */
    ev_clear();
    svc_wifi_connect("Home", "another wrong");
    run_for(26000);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_ERR_TIMEOUT);
    CHECK_INT(said("SAVE_CONFIG"), 1);

    /* receivers wait for Wi-Fi */
    F.wpa_cur = -1;
    svc_on_wpa(&svc_G, "<3>CTRL-EVENT-DISCONNECTED bssid=02:00:00:00:00:01 reason=3");
    run_for(300);
    CHECK_INT(status().wifi, LINK_IDLE);
    svc_airplay(1);
    svc_dlna(1);
    run_for(0);
    CHECK_INT(said("SHAIRPORT"), 0);
    svc_wifi_connect("Home", NULL);                      /* the saved one */
    run_for(1500);
    CHECK_INT(status().wifi, LINK_CONNECTED);
    CHECK_INT(said("SHAIRPORT:TURN_ON:R3PRO"), 1);
    CHECK_INT(said("SHAIRPORT:TURN_OFF"), 1);            /* an old one would not talk to us */
    CHECK_INT(said("DLNA:TURN_ON:R3PRO"), 1);
    CHECK_INT(status().airplay, 1);
    svc_wifi_forget("Home");
    run_for(600);
    CHECK_INT(said("SAVE_CONFIG"), 2);
    svc_wifi_enable(0);
    run_for(0);
    CHECK(strstr(F.log, "SHAIRPORT:TURN_OFF") && strstr(strstr(F.log, "SHAIRPORT:TURN_OFF"), "WIFI:OFF:wlan0"));
    CHECK_INT(status().wifi, LINK_OFF);
    CHECK_INT(status().airplay, 0);
    CHECK_INT(svc_wifi_networks(v, 8), 0);

    /* forget all networks. Off: the file goes, and nothing is started */
    fake_put("/data/wpa_supplicant.conf", "network={ }");
    log_clear();
    ev_clear();
    CHECK_INT(svc_wifi_forget_all(), CORE_OK);
    F.wpa_up = 0;
    run_for(0);
    CHECK_INT(said("rm /data/wpa_supplicant.conf"), 1);
    CHECK_INT(said("WIFI:ON"), 0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_OK);
    CHECK_INT(status().wifi, LINK_OFF);
    /* while it starts: not before the script is done with the file */
    log_clear();
    ev_clear();
    svc_wifi_enable(1);
    run_for(0);
    svc_wifi_forget_all();
    run_for(0);
    CHECK_INT(status().wifi, LINK_STARTING);
    CHECK_INT(said("rm "), 0);
    CHECK_INT(said("REMOVE_NETWORK"), 0);
    F.wpa_up = 1;
    sys("WIFI:ON:OK");
    run_for(0);
    CHECK_INT(said("REMOVE_NETWORK all"), 1);
    CHECK_INT(said("SAVE_CONFIG"), 1);
    CHECK_INT(said("rm "), 0);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_OK);
    /* connected, with Bluetooth and settings beside it */
    svc_wifi_connect("Home", "correct horse");
    run_for(9000);
    CHECK_INT(status().wifi, LINK_CONNECTED);
    fake_put("/data/bt_list.txt", "x");
    svc_wifi_forget_all();
    run_for(5000);
    CHECK(status().wifi != LINK_CONNECTED && status().wifi != LINK_OFF);
    CHECK_INT(cfg_get(CFG_WIFI_ON), 1);
    CHECK(fake_get("/data/bt_list.txt") != NULL);
    for (int i = 0; i < 8; i++) CHECK_INT(F.net[i].used, 0);
    /* in the middle of joining: that one is not kept either, and nothing is said about it */
    svc_wifi_connect("Home", "correct horse");
    run_for(0);
    CHECK_INT(status().wifi, LINK_CONNECTING);
    ev_clear();
    svc_wifi_forget_all();
    run_for(30000);
    CHECK_INT(ev_last(SVC_EV_ERROR)->value, CORE_OK);
    CHECK_INT(status().wifi, LINK_IDLE);
    for (int i = 0; i < 8; i++) CHECK_INT(F.net[i].used, 0);
    /* it starts, and is switched off again */
    svc_wifi_enable(0);
    run_for(0);
    F.wpa_up = 0;
    svc_wifi_enable(1);
    run_for(0);
    log_clear();
    svc_wifi_forget_all();
    svc_wifi_enable(0);
    run_for(0);
    CHECK_INT(said("rm /data/wpa_supplicant.conf"), 1);
    CHECK_INT(said("REMOVE_NETWORK all"), 1);

    /* wpa_supplicant was up before us: taken over, not started twice */
    begin();
    cfg_set(CFG_WIFI_ON, 1);
    F.wpa_up = 1;
    fake_start();
    run_for(0);
    CHECK_INT(said("WIFI:ON"), 0);
    CHECK_INT(status().wifi, LINK_IDLE);
}

static void t_limits(void)
{
    svc_status s;
    begin();
    svc_G.running = 0;
    CHECK_INT(svc_bt_enable(1), CORE_ERR_STATE);
    CHECK_INT(svc_usb_set_mode(USB_DAC), SVC_DEV ? CORE_ERR_STATE : CORE_ERR_STATE);
    svc_get_status(&s);
    CHECK_INT(s.battery, -1);
    svc_get_status(NULL);
    fake_start();
    int rc = 0, n = 0;
    while (!(rc = svc_wifi_scan()) && n < 100) n++;
    CHECK_INT(n, SVC_CMDS);
    CHECK_INT(rc, CORE_ERR_BUSY);
    run_for(0);
    CHECK_INT(svc_bt_devices(NULL, 1), CORE_ERR_ARG);

    /* the stock player is alive: we leave its sockets alone and say no */
    begin();
    svc_hooks h = { NULL, NULL, NULL };
    svc_core_init(&svc_G, &fake_os, &h, 0);
    svc_bt_enable(1);
    run_for(0);
    CHECK_INT(status().bt, LINK_FAILED);
    CHECK_INT(said("ask"), 0);
}

/* Random words from every side, in any order. Looks for crashes and for a card in two places. */
static void t_storm(unsigned seed, int rounds)
{
    static const char *const words[] = {
        "BT:ON:OK", "BT:ON:FAIL", "BT:ON:WAITINIT", "BT:PAIR:OK", "BT:PAIR:FAIL", "BT:CONNECT:OK", "BT:CONNECT:FAIL",
        "BT:DISCONNECT:OK", "BT:UNPAIR:OK", "BT:SCAN:OK", "BT:SCAN:FAIL", "BT:LIST:OK", "BT:CHANGE " A1 " AudioSink connected",
        "BT:CHANGE x AudioSink disconnected", "BT:CHANGE ", "BT:CODEC ", "BT:CODEC x Playback ", "WIFI:ON:OK", "WIFI:ON:FAIL",
        "WIFI:OFF:OK", "MOUNT:MOUNT:OK:", "MOUNT:MOUNT:FAIL:", "", ":", "BT:"
    };
    static const char *const ue[] = {
        "x|SUBSYSTEM=block|ACTION=add|DEVNAME=mmcblk0p1", "x|SUBSYSTEM=block|ACTION=remove|DEVNAME=mmcblk0p1", "x|SUBSYSTEM=android_usb|USB_STATE=CONFIGURED",
        "x|SUBSYSTEM=android_usb|USB_STATE=DISCONNECTED", "x|SUBSYSTEM=power_supply", "x|SUBSYSTEM=switch|SWITCH_NAME=headset|SWITCH_STATE=0",
        "x|SUBSYSTEM=switch|SWITCH_NAME=lineout|SWITCH_STATE=1", "x|SUBSYSTEM=sound"
    };
    begin();
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    F.wpa_up = 1;
    fake_put(BT_LIST_FILE, "AB (" A1 ")\n");
    fake_start();
    srand(seed);
    for (int i = 0; i < rounds; i++) {
        char r[64];
        int a = rand() % 24;
        F.ev_n = 0;
        if (F.log_n > 60000) log_clear();
        switch (a) {
        case 0: svc_bt_enable(rand() & 1); break;
        case 1: svc_bt_pair(A1); break;
        case 2: svc_bt_connect(A2); break;
        case 3: svc_bt_disconnect(A1); break;
        case 4: svc_bt_forget(A1); break;
        case 5: svc_bt_scan(rand() & 1); break;
        case 6: svc_wifi_enable(rand() & 1); break;
        case 7: svc_wifi_connect("Home", rand() & 1 ? "correct horse" : NULL); break;
        case 8: svc_wifi_forget("Home"); break;
        case 9: svc_wifi_scan(); break;
        case 10: case 11: svc_usb_set_mode((svc_usb_mode)(rand() % 3)); break;
        case 12: svc_card_eject(0); break;
        case 13: F.umount_rc = rand() & 1 ? CORE_ERR_BUSY : 0; break;
        case 14: F.node_fail = rand() & 1 ? "lun/file" : rand() & 1 ? "functions" : NULL; break;
        case 15: F.ask_rc = rand() % 3 ? 0 : CORE_ERR_TIMEOUT; break;
        case 16: {
            int in = rand() & 1;
            fake_put("/dev/mmcblk0", in ? "" : NULL);
            fake_put("/dev/mmcblk0p1", in ? "" : NULL);
            if (!in) fake_mount("", CARD_DIR, 0);
            break;
        }
        case 17: F.mount_rc = rand() % 3 ? 0 : CORE_ERR_IO; break;
        case 18: F.auto_release = rand() & 1; break;
        case 19: svc_on_dmr(&svc_G, rand() & 1 ? "set_uri:http://x/y" : "stop", r, sizeof r); break;
        case 20: svc_airplay(rand() & 1); break;
        case 21: svc_wifi_forget_all(); break;
        default: break;
        }
        if (rand() & 1) svc_on_sys(&svc_G, words[(size_t)rand() % (sizeof words / sizeof *words)]);
        if (!(rand() & 3)) uevent(ue[(size_t)rand() % (sizeof ue / sizeof *ue)]);
        if (!(rand() & 7)) svc_on_wpa(&svc_G, rand() & 1 ? "<3>CTRL-EVENT-SSID-TEMP-DISABLED reason=WRONG_KEY" : "<3>CTRL-EVENT-CONNECTED");
        run_for(rand() % 4 ? rand() % 700 : rand() % 40000);
        if (F.mounted_bad) break;
        CHECK(svc_G.job_count == 0);
    }
    CHECK_INT(F.mounted_bad, 0);
}

int main(int argc, char **argv)
{
    if (!mkdtemp(dir)) return 2;
    t_battery();
    t_low();
    t_idle_sleep();
    t_off();
    t_rest();
    t_off_hangs();
    t_jack();
    t_card();
    t_usb();
    t_usb_live();
    t_bt();
    t_wifi();
    t_limits();
    int rounds = argc > 1 ? atoi(argv[1]) : 3000;
    for (unsigned s = 1; s <= 10 && !fails; s++) t_storm(s, rounds);
    cfg_close();
    char p[96];
    snprintf(p, sizeof p, "%s/settings.txt", dir);
    unlink(p);
    rmdir(dir);
    printf("test_logic: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

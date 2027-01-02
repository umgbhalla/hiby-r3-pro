/* svc_int.h - inside core/services only.
 *
 * Two threads. The services thread owns svc_core and never waits. The worker runs one
 * job at a time and may wait; while it works, the services thread leaves S->res alone.
 * done() runs on the services thread, and the next job starts after it. So no state needs
 * a lock except what other threads read or write: the part under "shared". */
#ifndef SVC_INT_H
#define SVC_INT_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE          /* before any system header */
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include <pthread.h>
#include <stdatomic.h>

#include "services.h"
#include "settings.h"
#include "svc_os.h"
#include "svc_util.h"

#define SVC_BT_MAX    32
#define SVC_NET_MAX   32
#define SVC_JOBS      24
#define SVC_CMDS      32
#define SVC_TEXT      4096

#define DIR_DATA      "/data/hibyui/"
#define GATE_USB      DIR_DATA "allow_usb"        /* development build: lets us switch the gadget */
#define GATE_SUSPEND  DIR_DATA "allow_suspend"    /* until device check P1 */
#define GATE_RECOVERY DIR_DATA "allow_recovery"   /* until device check R1 */
#define GATE_SLEEP    "/ui_data/real_sleep"       /* lets the device go to sleep by itself: docs/design/SLEEP.md */

#define SOCK_SYS      "/var/run/sys_server"
#define SOCK_MEDIA    "/var/run/bt_media_server"
#define SYS_BATTERY   "/sys/class/power_supply/battery/"
#define SYS_USB_ON    "/sys/class/power_supply/usb/online"
#define SYS_AC_ON     "/sys/class/power_supply/ac/online"
#define SYS_LED       "/sys/bus/i2c/devices/2-0030/led_pattern"
#define SYS_GADGET    "/sys/class/android_usb/android0/"
#define SYS_LUN       SYS_GADGET "f_mass_storage/lun/file"
#define CARD_DIR      "/mnt/sd_0"
#define BT_SCAN_FILE  "/data/bt_scan.txt"
#define BT_LIST_FILE  "/data/bt_list.txt"
#define WPA_CONF      "/data/wpa_supplicant.conf" /* wifi_on.sh makes an empty one when it is missing (k25-wifi.md 5.2) */

/* A development build keeps adb in every USB mode. A release build sets SVC_RELEASE. */
#ifdef SVC_RELEASE
#define SVC_DEV 0
#else
#define SVC_DEV 1
#endif

typedef struct svc_core svc_core;
typedef struct svc_job svc_job;
struct svc_job {
    void (*work)(svc_core *S, svc_job *j);   /* worker thread */
    void (*done)(svc_core *S, svc_job *j);   /* services thread, may be NULL */
    int  rc, a, b;
    int64_t l;
    char s1[136], s2[72];
};

typedef enum svc_cmd_kind {
    CMD_NONE, CMD_BT_ENABLE, CMD_BT_SCAN, CMD_BT_PAIR, CMD_BT_CONNECT, CMD_BT_DISCONNECT, CMD_BT_FORGET,
    CMD_BT_CODEC, CMD_WIFI_ENABLE, CMD_WIFI_SCAN, CMD_WIFI_CONNECT, CMD_WIFI_FORGET, CMD_WIFI_FORGET_ALL, CMD_AIRPLAY, CMD_DLNA,
    CMD_USB_MODE, CMD_RELEASED, CMD_EJECT, CMD_SLEEP, CMD_SUSPEND, CMD_OFF, CMD_CLOCK, CMD_LED
} svc_cmd_kind;

typedef struct svc_cmd {
    int     kind, a;
    int64_t l;
    char    s1[72], s2[72];
} svc_cmd;

/* What the worker hands back besides rc. Only valid inside work() and its done(). */
typedef union svc_result {
    svc_bt_device bt[SVC_BT_MAX];
    svc_wifi_net  net[SVC_NET_MAX];
    struct { uint64_t free_bytes, size; } space;
    struct { int completed, rssi, id; char ssid[33], ip[16]; } wifi;
} svc_result;

enum { OFF_POWER = 1, OFF_REBOOT, OFF_RECOVERY };
enum { WAIT_NONE = 0, WAIT_USB, WAIT_SUSPEND };    /* who waits for svc_audio_released */
enum { BTOP_NONE = 0, BTOP_ON, BTOP_PAIR, BTOP_CONNECT, BTOP_DISCONNECT, BTOP_FORGET };
enum { KEYS_HEADSET = 0, KEYS_BT };

struct svc_core {
    const svc_os *os;
    svc_hooks hooks;
    int64_t   now, wake;              /* time of this step; when the next one is needed */
    int       have_sys;               /* the stock result socket is ours */
    svc_status st;                    /* working copy */
    svc_job   jobs[SVC_JOBS];         /* ring; jobs[head] may be at the worker */
    int       job_head, job_count, job_running;
    svc_result res;
    char      text[SVC_TEXT];         /* worker's file and reply buffer */

    /* power */
    int64_t  batt_next, sleep_due, sleep_at, idle_from, off_at, off_from;
    int      bad_reads, low_reads, off_mode, led_now, full, checking;
    int      waiting, released;       /* WAIT_; stays until the work that needed it is over */
    int      release_no;              /* number of that request; the answer repeats it */
    int64_t  wait_until;              /* 0: answered, the work goes on */
    int64_t  off_last;                /* then the services thread ends it, whatever the worker does */
    int      dropping;                /* jobs are being thrown away: their done() must stay quiet */
    int64_t  rest_from;               /* since when nothing stands against sleep */
    int      rest_self, rest_fails;   /* this sleep is our own idea; how often that went wrong in a row */
    int      cable_unsure;            /* the node could not be read: no sleep, the charger may be in */
    /* jacks and cards */
    int64_t  snd_check, jack_next, card_check, card_next;
    uint8_t  ejected[2], mount_tries[2], mounting[2], present[2];
    uint8_t  pulled[2];               /* a remove event came: what is mounted is dead, even if a card is in again */
    /* usb */
    svc_usb_mode usb_want;
    int      usb_busy, usb_seen;      /* seen: the computer has configured us since the switch */
    int64_t  usb_watch, usb_leave, usb_look;
    /* bluetooth */
    int      bt_op, bt_scanning, bt_tries;
    int      bt_scan_want, wifi_scan_want;         /* asked for while the radio still starts */
    int      wifi_clear_want;                      /* the same for forgetting all networks */
    int64_t  bt_until, bt_retry, bt_scan_end, bt_scan_read;
    char     bt_target[18];
    svc_bt_device bt_dev[SVC_BT_MAX];
    int      bt_count;
    /* wifi */
    int      wifi_join, wifi_is_new, wifi_polling, wifi_dhcp, wifi_wrong;
    int64_t  wifi_until, wifi_poll, wifi_scan_due, wifi_ip_wait;
    char     wifi_target[33];
    svc_wifi_net wifi_net[SVC_NET_MAX];
    int      wifi_count;
    int      wpa_events;              /* svc_loop keeps the event socket open while this is 1 */
    /* live */
    int64_t  uac_poll;

    /* ---- shared, under mu ---- */
    pthread_mutex_t mu;
    pthread_cond_t  cond;
    int        running, quit;         /* running: API calls are taken */
    svc_status pub;
    int64_t    pub_sleep;
    svc_cmd    cmds[SVC_CMDS];
    int        cmd_head, cmd_count;
    svc_bt_device pub_bt[SVC_BT_MAX];
    svc_wifi_net  pub_net[SVC_NET_MAX];
    int        pub_bt_n, pub_net_n;
    core_tags  np_tags;
    int64_t    np_dur, np_pos;
    int        np_state, np_new;      /* 1 track, 2 state only */
    svc_job   *to_worker;
    int        worker_done;
    int        uac;                   /* USB DAC handle that waits for sound, -1 none */
    int        uac_lent;              /* 1: a live decoder reads the gadget, 2: and it must stop */
    int        air_fresh;             /* this run of ours has started shairport itself */
    int        air_fd;                /* AirPlay sound socket that waits for sound, -1 none */
    int64_t    uac_told, air_told;    /* when SVC_EV_LIVE went out, 0 when nobody was told */
    int        live_open, live_pending, live_closed;
    struct {
        char    url[512];
        unsigned gen, active;         /* each opened track has a number; 0 in active: none may go on */
        dec_io *opening;              /* the connection of a track that is being opened */
        int     paused, finished, told;
        int     say;                  /* dmrd waits for it: 1 the sound began, 2 it is over and not by the remote */
        int     on, asked;            /* the remote wants sound; the player was told and has not opened it yet */
        int64_t stop_at, pos_at;      /* when to say that nothing follows, and the next "set_position" */
        int64_t seek;                 /* seconds, -1 none */
        int32_t pos, dur;             /* seconds */
        int     can_seek;
    } dl;
    struct { char title[128], artist[128]; } tag[LIVE_DLNA + 1];   /* by svc_live */
    int64_t    air_tag_at;            /* when the last text came: those of one song come together */
    char       live_fmt[64];          /* of the source opened last */
    int        live_quiet;            /* USB, AirPlay: nothing comes just now */
    atomic_int activity;
};

extern svc_core svc_G;

/* ---- svc_core.c ---- */
/* Everything but the threads. hooks may be NULL. */
void svc_core_init(svc_core *S, const svc_os *os, const svc_hooks *hooks, int have_sys);
void svc_step(svc_core *S);                      /* commands, finished job, timers; sets S->wake */
int  svc_job_add(svc_core *S, const svc_job *j); /* services thread */
void svc_jobs_drop(svc_core *S);                 /* all that have not started: done() with CORE_ERR_CANCEL */
svc_job *svc_job_next(svc_core *S);              /* the job to run now, or NULL */
void svc_job_finish(svc_core *S);                /* calls done() and drops it */
void svc_wake_at(svc_core *S, int64_t t);
void svc_event_out(svc_core *S, svc_event_type t, int32_t value, const char *text);
void svc_error(svc_core *S, int code, const char *text);
void svc_publish(svc_core *S);
int  svc_ask_sys(svc_core *S, svc_job *j, const char *msg);   /* worker: OK or an error */
int  svc_post(const svc_cmd *c);                 /* any thread */
void svc_kick(void);                             /* svc_loop.c: wakes the services thread */
/* svc_loop.c: svc_start with another svc_os; root is put before the socket paths. For tests. */
int  svc_start_at(const svc_os *os, const svc_hooks *hooks, const char *root);

/* ---- what the outside feeds in ---- services thread */
void svc_on_uevent(svc_core *S, const char *buf, size_t n);
void svc_on_sys(svc_core *S, const char *text);
void svc_on_wpa(svc_core *S, const char *text);
void svc_on_key(svc_core *S, int from, int code, int value);
void svc_on_dmr(svc_core *S, const char *text, char *reply, size_t cap);
void svc_on_airplay(svc_core *S, int fd);        /* takes the socket */
void svc_on_air_text(svc_core *S, const char *text);

/* ---- modules ---- init, tick, command */
void svc_power_init(svc_core *S);
void svc_power_tick(svc_core *S);
void svc_power_cmd(svc_core *S, const svc_cmd *c);
void svc_power_uevent(svc_core *S);
int  svc_want_release(svc_core *S, int who);     /* raises SVC_EV_RELEASE_AUDIO; < 0 when already waiting */
void svc_release_over(svc_core *S, int who);     /* raises SVC_EV_RESUMED when who had asked */

void svc_card_init(svc_core *S);
void svc_card_tick(svc_core *S);
void svc_card_cmd(svc_core *S, const svc_cmd *c);
void svc_card_sys(svc_core *S, const char *text);
void svc_card_check(svc_core *S, int delay_ms);
void svc_card_pulled(svc_core *S, const char *devname);
void svc_jack_set(svc_core *S, int bit, int on);
void svc_jack_read(svc_core *S);
void svc_jack_tick(svc_core *S);
int  svc_mounted(const char *mounts, const char *dir);

int  svc_lun_empty(svc_core *S);                 /* no card is lent to a computer */
void svc_usb_init(svc_core *S);
void svc_usb_tick(svc_core *S);
void svc_usb_cmd(svc_core *S, const svc_cmd *c);
void svc_usb_released(svc_core *S, int ok);
void svc_usb_state(svc_core *S, const char *state);

void svc_bt_init(svc_core *S);
void svc_bt_tick(svc_core *S);
void svc_bt_cmd(svc_core *S, const svc_cmd *c);
void svc_bt_sys(svc_core *S, const char *text);
void svc_bt_play(svc_core *S);

void svc_wifi_init(svc_core *S);
void svc_wifi_tick(svc_core *S);
void svc_wifi_cmd(svc_core *S, const svc_cmd *c);
void svc_wifi_sys(svc_core *S, const char *text);

void svc_live_tick(svc_core *S);
void svc_live_stop_usb(svc_core *S);              /* the gadget is about to go */
void svc_live_drop(svc_core *S);                  /* mu held: the DLNA track ends, also one that is being opened */

/* ---- settings.c ---- */
int svc_cfg_wait(void);

/* ---- svc_update.c ---- Checks the package that recovery would pick on this card.
 * path gets its name. why gets a short reason when it is refused. Reads only. */
int svc_update_check(const char *card_dir, char *why, size_t cap);

#endif

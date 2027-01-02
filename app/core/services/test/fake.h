/* fake.h - svc_os in memory, and a stepper that runs both threads' work in turn.
 * Everything the services do to the outside is written to a log, in order. */
#ifndef FAKE_H
#define FAKE_H

#include "svc_int.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_INT(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); checks++; \
    if (a_ != b_) { fails++; printf("FAIL %s:%d: %s is %lld, not %lld\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)
#define CHECK_STR(a, b) do { const char *a_ = (a), *b_ = (b); checks++; \
    if (strcmp(a_, b_)) { fails++; printf("FAIL %s:%d: %s is \"%s\", not \"%s\"\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)

typedef struct fake_net { int id, used; char ssid_hex[65], psk[65]; int open; } fake_net;

typedef struct fake {
    int64_t now;
    struct { char path[96], text[2048]; int used; } f[64];
    char    log[65536];
    size_t  log_n;
    int     mounted_bad;         /* set when the card was mounted and lent at once */
    int     umount_rc, umount_busy_times, mount_rc, run_rc, halted, halt_mode, halt_sync;
    const char *ask_reply;       /* "OK" */
    int     ask_rc;
    const char *node_fail;       /* writes to a path that contains this fail */
    const char *skip_function;   /* the gadget driver does not know this one */
    /* wpa_supplicant */
    int     wpa_up, wpa_cur, wpa_next_id, wpa_ip;
    fake_net net[8];
    char    good_psk[65];
    const char *scan;
    /* the USB DAC gadget */
    int     uac_handles, uac_state;   /* state: 0 silent, 1 plays, 2 stopped */
    uint32_t uac_rate, uac_fmt;
    int     uac_changed;
    /* events */
    svc_event ev[256];
    int     ev_n;
    int     auto_release;        /* answer SVC_EV_RELEASE_AUDIO at once */
    int     steps;
    /* sleep */
    int     busy;                /* what the player says */
    int     slept, sleep_rc;     /* how often "mem" was written; what that gives */
    int     sleep_ms;            /* how long a sleep lasts */
    void  (*in_sync)(void);      /* happens while the worker syncs, the last moment before the last look */
    void  (*in_sleep)(void);     /* happens while the device sleeps, or what makes the kernel refuse */
} fake;

extern fake F;
extern const svc_os fake_os;

void fake_reset(void);                                 /* a device with a card, 80 percent, on battery */
void fake_put(const char *path, const char *text);     /* NULL removes */
const char *fake_get(const char *path);
void fake_mount(const char *dev, const char *dir, int on);
void fake_start(void);                                 /* cfg defaults, svc_core_init */
void run_for(int ms);                                  /* steps, jobs and timers */
int  said(const char *text);                           /* how often the log has it */
void log_clear(void);
int  evs(svc_event_type t);                            /* how many of this type */
const svc_event *ev_last(svc_event_type t);
void ev_clear(void);
void uevent(const char *lines);                        /* '|' between the lines */
const svc_status *status_now(void);
#define status() (*status_now())

#endif

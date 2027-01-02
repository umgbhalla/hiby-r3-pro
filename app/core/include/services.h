/* services.h - Bluetooth, Wi-Fi, USB, storage, battery, power, jacks and keys.
 * svc_ calls post a job to the services thread and return at once. Results arrive as
 * svc_event through the hook, on that thread. Owner: core/services.
 *
 * Radio work goes through the stock sys_server socket and scripts (CORE-SPEC section 8).
 * Names, keys and addresses come from outside: nothing unchecked may reach a shell. */
#ifndef SERVICES_H
#define SERVICES_H

#include "decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum svc_event_type {
    SVC_EV_STATUS = 1,   /* something in svc_status changed */
    SVC_EV_JACK,         /* value: new jacks; unplug must silence within 50 ms */
    SVC_EV_CARD,         /* value: new cards */
    SVC_EV_BT_LIST,      /* scan or pairing changed the device list */
    SVC_EV_WIFI_LIST,
    SVC_EV_KEY,          /* value: svc_key. Headset button and Bluetooth remote */
    SVC_EV_LIVE,         /* value: svc_live that now has sound for us, LIVE_NONE when it ended */
    SVC_EV_RELEASE_AUDIO,/* value: a number. Close the audio device and every file on the card, then
                          * svc_audio_released(number). Open nothing until SVC_EV_RESUMED */
    SVC_EV_SLEEP_DUE,    /* the sleep timer ended: fade, pause, then power off */
    SVC_EV_POWER_OFF,    /* value: 1 low battery. Save and go quiet; power goes in 5 s */
    SVC_EV_RESUMED,      /* follows every SVC_EV_RELEASE_AUDIO, also when the work failed: back from
                          * suspend, or the USB mode has changed. The output must be routed again */
    SVC_EV_ERROR         /* value: CORE_ERR_*, text says what failed. CORE_OK: text says what was done */
} svc_event_type;

typedef struct svc_event {
    svc_event_type type;
    int32_t        value;
    char           text[64];
} svc_event;

typedef struct svc_hooks {
    void *ctx;
    void (*event)(void *ctx, const svc_event *ev);
    /* 1 while the player needs the device awake: a lit screen, music, a scan. Asked from both threads of the
     * services, so it must not wait. NULL: the device never goes to sleep by itself. */
    int (*busy)(void *ctx);
} svc_hooks;

int  svc_start(const svc_hooks *hooks);
void svc_stop(void);
void svc_get_status(svc_status *out);      /* any thread, never blocks */

/* ---- Bluetooth ---- */
int svc_bt_enable(int on);
int svc_bt_scan(int on);                   /* stops by itself after 12 s */
int svc_bt_devices(svc_bt_device *out, int max);
int svc_bt_pair(const char *addr);         /* and connect */
int svc_bt_connect(const char *addr);
int svc_bt_disconnect(const char *addr);
int svc_bt_forget(const char *addr);
int svc_bt_set_codec(svc_bt_codec codec);  /* takes effect at the next connection */
/* What a car or headset shows. Times in ms. */
int svc_bt_now_playing(const core_tags *tags, int64_t duration_ms, int64_t position_ms, int playing);

/* ---- Wi-Fi ---- */
int svc_wifi_enable(int on);
int svc_wifi_scan(void);
int svc_wifi_networks(svc_wifi_net *out, int max);
int svc_wifi_connect(const char *ssid, const char *password);  /* NULL: open, or use the saved one */
int svc_wifi_forget(const char *ssid);
/* Every saved network with its password, and nothing else: Bluetooth, the switches and all settings stay. Works with
 * Wi-Fi off too. Ends with SVC_EV_ERROR, value CORE_OK when all are gone. */
int svc_wifi_forget_all(void);
/* Receivers, through the stock helpers. Each needs Wi-Fi and takes over playback when used. */
int svc_airplay(int on);
int svc_dlna(int on);

/* ---- live sound ---- */
/* Call after SVC_EV_LIVE, then hand the result to eng_play_live. For LIVE_DLNA this asks a server and may take
 * 20 s, less when the remote or svc_stop ends it: not for a thread that others wait for. read() waits at most 200 ms and
 * then gives silence; it returns 0 when the source stops or changes its rate (a new
 * SVC_EV_LIVE follows). The engine closes it. */
int svc_live_open(svc_live kind, decoder *out);
/* What the source says about itself. Texts are "" and times -1 when it does not. */
typedef struct svc_live_info {
    char    title[128], artist[128];
    char    format[64];                    /* "FLAC 24 bit, 48 kHz" */
    int64_t position_ms, duration_ms;
    uint8_t paused;                        /* the remote paused, or sends nothing just now */
    uint8_t can_seek;
} svc_live_info;
void svc_live_get(svc_live kind, svc_live_info *out);
/* DLNA only, others give CORE_ERR_UNSUPP: our own play, pause and seek. The remote can go on after our pause. */
int  svc_live_pause(svc_live kind, int on);
int  svc_live_seek(svc_live kind, int64_t ms);
/* Byte stream for an http:// address (radio, DLNA). https gives CORE_ERR_UNSUPP. Blocks up to 5 s. */
int  svc_http_open(const char *url, dec_io *out);
void svc_http_close(dec_io *io);
void svc_http_cancel(dec_io *io);          /* any thread: a read that waits gives up, and so do all later ones */

/* ---- USB and storage ---- */
int svc_usb_set_mode(svc_usb_mode mode);   /* raises SVC_EV_RELEASE_AUDIO first when it must */
/* n: the value of SVC_EV_RELEASE_AUDIO. Say it only when the device really is closed: no answer
 * within 5 s calls the work off. After SVC_EV_POWER_OFF with 0: quiet, no need to wait the 5 s. */
int svc_audio_released(int n);
int svc_card_eject(int card);              /* sync and unmount; CORE_ERR_BUSY event when in use */

/* ---- power ---- */
int svc_sleep_timer(int minutes);          /* 0 cancels */
int svc_activity(void);                    /* a key or touch, or audio playing: restarts the idle timer */
int svc_suspend(void);                     /* sleep now; off until check P1 passes. By itself: docs/design/SLEEP.md */
int svc_power_off(void);
int svc_reboot(void);
int svc_start_updater(void);               /* reboots into recovery; the UI must have asked twice */
int svc_set_clock(int64_t unix_seconds);   /* system time and the hardware clock */
int svc_led(int on);

#ifdef __cplusplus
}
#endif
#endif

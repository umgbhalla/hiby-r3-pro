/* svc_usb.c - what a computer sees: the SD card, a USB DAC, or only a charging device.
 *
 * One rule protects the card: it is never mounted here and lent to a computer at the same
 * time. So f_mass_storage/lun/file is set only after the unmount worked, and a mount
 * happens only after lun/file reads back empty. Development builds keep adb in every mode. */
#include "svc_int.h"

#include <stdio.h>
#include <string.h>

#define WATCH_MS 20000     /* no computer took the new mode: go back, or adb would be lost */
#define LEAVE_MS 3000      /* unplugged for this long: the mode ends */
#define EJECT_MS 1000      /* how often to look whether the computer has ejected the card */

static int node(svc_core *S, const char *name, const char *text)
{
    char p[96];
    snprintf(p, sizeof p, SYS_GADGET "%s", name);
    return S->os->node(S->os->ctx, p, text);
}

static int reads_as(svc_core *S, const char *path, const char *want)
{
    char b[160];
    if (S->os->read(S->os->ctx, path, b, sizeof b) < 0) return 0;
    b[strcspn(b, "\r\n")] = 0;
    return !strcmp(b, want);
}

typedef struct gadget { const char *vendor, *product, *cls, *sub, *proto, *functions; } gadget;

static const gadget gadgets[3] = {
#if SVC_DEV
    { "32BB", "0101", "0", "0", "0", "mass_storage,adb" },
    { "32BB", "0004", "239", "2", "1", "uac_sa,hid,adb" },
    { "18d1", "d002", "0", "0", "0", "adb" }
#else
    { "32BB", "0101", "0", "0", "0", "mass_storage" },
    { "32BB", "0004", "239", "2", "1", "uac_sa,hid" },
    { NULL, NULL, NULL, NULL, NULL, NULL }        /* charging needs no gadget */
#endif
};

static int gadget_set(svc_core *S, int mode)
{
    const gadget *g = &gadgets[mode];
    int rc = node(S, "enable", "0");
    if (rc || !g->functions) return rc;
    if (mode == USB_DAC) rc = S->os->node(S->os->ctx, "/sys/class/android_usb/f_uac_sa/dsd_native_enable", "off");
    if (!rc) rc = node(S, "idVendor", g->vendor);
    if (!rc) rc = node(S, "idProduct", g->product);
    if (!rc) rc = node(S, "bDeviceClass", g->cls);
    if (!rc) rc = node(S, "bDeviceSubClass", g->sub);
    if (!rc) rc = node(S, "bDeviceProtocol", g->proto);
    if (!rc) rc = node(S, "functions", g->functions);
    /* The driver skips a function it does not know and still says yes, so look. */
    if (!rc && !reads_as(S, SYS_GADGET "functions", g->functions)) rc = CORE_ERR_UNSUPP;
    if (!rc) rc = node(S, "enable", "1");
    if (!rc && !reads_as(S, SYS_GADGET "enable", "1")) rc = CORE_ERR_IO;
    return rc;
}

int svc_lun_empty(svc_core *S)
{
    char b[160];
    int n = S->os->read(S->os->ctx, SYS_LUN, b, sizeof b);
    return n == CORE_ERR_NOENT || (n >= 0 && b[strspn(b, " \r\n")] == 0);
}

static int lun_close(svc_core *S)
{
    if (svc_lun_empty(S)) return CORE_OK;
    /* The driver refuses while the computer has locked the medium; with the gadget off it lets go. */
    for (int i = 0; i < 10; i++) {
        S->os->node(S->os->ctx, SYS_LUN, "\n");
        if (svc_lun_empty(S)) return CORE_OK;
        S->os->pause(S->os->ctx, 200);
    }
    return CORE_ERR_BUSY;
}

static int card_free(svc_core *S)
{
    char m[SVC_TEXT];
    for (int i = 0; i < 6; i++) {
        if (S->os->read(S->os->ctx, "/proc/mounts", m, sizeof m) <= 0) return CORE_ERR_IO;
        if (!svc_mounted(m, CARD_DIR)) return CORE_OK;
        S->os->sync(S->os->ctx);
        if (S->os->umount(S->os->ctx, CARD_DIR, 0) != CORE_OK) S->os->pause(S->os->ctx, 300);
    }
    return CORE_ERR_BUSY;
}

/* a: new mode, b: old mode */
static void usb_work(svc_core *S, svc_job *j)
{
    int rc = CORE_OK;
    if (j->b == USB_STORAGE) {
        rc = node(S, "enable", "0");
        if (!rc) rc = lun_close(S);
        if (rc) { gadget_set(S, USB_STORAGE); j->rc = rc; j->l = 1; return; }   /* still lent: change nothing */
    }
    if (j->a == USB_STORAGE) {
        const char *dev = S->os->exists(S->os->ctx, "/dev/mmcblk0p1") == 1 ? "/dev/mmcblk0p1" : "/dev/mmcblk0";
        if (S->os->exists(S->os->ctx, dev) != 1) rc = CORE_ERR_NOENT;
        if (!rc) rc = card_free(S);
        if (!rc) rc = node(S, "enable", "0");
        if (!rc) rc = S->os->node(S->os->ctx, SYS_LUN, dev);
        if (!rc && !reads_as(S, SYS_LUN, dev)) rc = CORE_ERR_IO;
    }
    if (!rc) rc = gadget_set(S, j->a);
    j->rc = rc;
    if (rc && j->a != USB_CHARGE) {
        node(S, "enable", "0");
        if (lun_close(S)) { j->l = 1; return; }    /* l: the card is still lent */
        gadget_set(S, USB_CHARGE);
    }
}

static void usb_done(svc_core *S, svc_job *j)
{
    S->now = S->os->now(S->os->ctx);
    S->usb_busy = 0;
    S->st.usb_mode = !j->rc ? (svc_usb_mode)j->a : j->rc == CORE_ERR_CANCEL ? (svc_usb_mode)j->b   /* never started */
                   : j->l ? USB_STORAGE : USB_CHARGE;
    S->st.usb_connected = 0;
    S->usb_seen = 0;
    S->usb_leave = 0;
    S->usb_look = S->now + EJECT_MS;
    /* A release build may become a DAC before the cable is in; adb must never wait that long. */
    S->usb_watch = S->st.usb_mode == USB_STORAGE || (S->st.usb_mode == USB_DAC && SVC_DEV) ? S->now + WATCH_MS : 0;
    if (j->rc) svc_error(S, j->rc, j->rc == CORE_ERR_BUSY ? "the card is in use" : "the USB mode could not be changed");
    if (S->st.usb_mode != USB_STORAGE) { S->mount_tries[0] = 0; S->ejected[0] = 0; }
    svc_card_check(S, 0);
    svc_usb_state(S, NULL);
    svc_release_over(S, WAIT_USB);
}

static void usb_go(svc_core *S)
{
    svc_job j = { .work = usb_work, .done = usb_done, .a = (int)S->usb_want, .b = (int)S->st.usb_mode };
    if (S->st.usb_mode == USB_DAC) svc_live_stop_usb(S);
    if (svc_job_add(S, &j)) {
        S->usb_busy = 0;
        svc_error(S, CORE_ERR_BUSY, "busy, try again");
        svc_release_over(S, WAIT_USB);
    }
}

static void usb_switch(svc_core *S, svc_usb_mode mode)
{
    if (S->usb_busy) { svc_error(S, CORE_ERR_BUSY, "the USB mode is changing"); return; }
    if (mode == S->st.usb_mode) return;
    S->usb_want = mode;
    S->usb_busy = 1;
    if (mode == USB_CHARGE) { usb_go(S); return; }
    /* Storage needs every file on the card closed; as a DAC our own music must be off. */
    if (svc_want_release(S, WAIT_USB)) { S->usb_busy = 0; svc_error(S, CORE_ERR_BUSY, "busy, try again"); }
}

void svc_usb_released(svc_core *S, int ok)
{
    if (ok) { usb_go(S); return; }
    S->usb_busy = 0;
    svc_error(S, CORE_ERR_BUSY, "the audio device is in use");
    svc_release_over(S, WAIT_USB);
}

void svc_usb_cmd(svc_core *S, const svc_cmd *c) { usb_switch(S, (svc_usb_mode)c->a); }

/* state: text of the uevent, or NULL to read the node */
void svc_usb_state(svc_core *S, const char *state)
{
    char b[32];
    if (!state) {
        if (S->os->read(S->os->ctx, SYS_GADGET "state", b, sizeof b) <= 0) return;
        state = b;
    }
    if (S->usb_busy) return;                       /* our own switch causes these */
    int on = svc_starts(state, "CONFIGURED");
    S->st.usb_connected = (uint8_t)on;
    if (on) { S->usb_seen = 1; S->usb_watch = S->usb_leave = 0; }
    else if (S->st.usb_mode != USB_CHARGE && S->usb_seen && !S->usb_leave) S->usb_leave = S->now + LEAVE_MS;
}

void svc_usb_init(svc_core *S)
{
    char f[160];
    /* Somebody before us (our own crashed process) may have left the card lent. */
    if (!svc_lun_empty(S)) S->st.usb_mode = USB_STORAGE;
    else if (S->os->read(S->os->ctx, SYS_GADGET "functions", f, sizeof f) > 0 && strstr(f, "uac_sa")) S->st.usb_mode = USB_DAC;
    svc_usb_state(S, NULL);
    if (S->st.usb_mode != USB_CHARGE && !S->usb_seen) S->usb_watch = S->now + WATCH_MS;
}

void svc_usb_tick(svc_core *S)
{
    if (S->usb_busy) return;
    /* "Eject" on the computer: the driver closes the card by itself and says nothing. Seen on the player with macOS. */
    if (S->st.usb_mode == USB_STORAGE && S->now >= S->usb_look) {
        S->usb_look = S->now + EJECT_MS;
        if (svc_lun_empty(S)) { usb_switch(S, USB_CHARGE); return; }
    }
    if (S->st.usb_mode == USB_STORAGE) svc_wake_at(S, S->usb_look);
    if (S->st.usb_mode != USB_CHARGE) {
        int lost = S->usb_watch && S->now >= S->usb_watch;
        if (lost || (S->usb_leave && S->now >= S->usb_leave)) {
            S->usb_watch = S->usb_leave = 0;
            svc_usb_state(S, NULL);                /* a last look: an event may have been missed */
            if (!S->st.usb_connected) {
                if (lost) svc_error(S, CORE_ERR_TIMEOUT, "no computer answered");
                S->usb_watch = S->usb_leave = 0;
                usb_switch(S, USB_CHARGE);
                return;
            }
        }
    }
    svc_wake_at(S, S->usb_watch);
    svc_wake_at(S, S->usb_leave);
}

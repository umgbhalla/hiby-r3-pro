/* svc_card.c - jacks, the SD card and a USB stick.
 *
 * A card counts as present when its block device exists and /proc/mounts lists its folder.
 * We mount and unmount ourselves, in the worker. sys_server would only queue a mount and say OK, and
 * its mount could then run after the card was lent to a computer: two systems writing to one card. */
#include "svc_int.h"

#include <string.h>

#define JACK_POLL  30000     /* only a net under the kernel events */
#define TRIES      3

static const struct { const char *part, *disk, *dir; } slot[2] = {
    { "/dev/mmcblk0p1", "/dev/mmcblk0", "/mnt/sd_0" },
    { "/dev/sda1",      "/dev/sda",     "/mnt/udisk_0" }
};

/* ---- jacks -------------------------------------------------------------- */
void svc_jack_set(svc_core *S, int bit, int on)
{
    int old = S->st.jacks, now = on ? old | bit : old & ~bit;
    if (now == old) return;
    /* Before the event: whoever reacts to it must not see line-out still on. Also when a plug goes in: it was
     * chosen for the one before, and the next may be headphones on somebody's ears. */
    if (bit & (JACK_HEADSET | JACK_LINEOUT)) cfg_set(CFG_LINEOUT, 0);
    S->st.jacks = (uint8_t)now;
    atomic_store(&S->activity, 1);                 /* somebody is there: not the moment to go to sleep */
    svc_event_out(S, SVC_EV_JACK, now, NULL);
}

static void usb_dac_read(svc_core *S)
{
    char b[1024];
    int n = S->os->read(S->os->ctx, "/proc/asound/cards", b, sizeof b);
    svc_jack_set(S, JACK_USB_DAC, n > 0 && strstr(b, "USB-Audio") != NULL);
}

void svc_jack_read(svc_core *S)
{
    static const struct { const char *path; int bit; } sw[] = {
        { "/sys/class/switch/headset/state", JACK_HEADSET }, { "/sys/class/switch/lineout/state", JACK_LINEOUT },
        { "/sys/class/switch/balance/state", JACK_BALANCED }, { "/sys/class/switch/spdif/state", JACK_SPDIF }
    };
    for (size_t i = 0; i < sizeof sw / sizeof *sw; i++) {
        char b[16];
        /* unreadable: keep what we have rather than invent an unplug */
        if (S->os->read(S->os->ctx, sw[i].path, b, sizeof b) > 0) svc_jack_set(S, sw[i].bit, svc_num(b, 0) != 0);
    }
    usb_dac_read(S);
    S->jack_next = S->now + JACK_POLL;
}

void svc_jack_tick(svc_core *S)
{
    if (S->snd_check && S->now >= S->snd_check) { S->snd_check = 0; usb_dac_read(S); }
    if (S->now >= S->jack_next) svc_jack_read(S);
    svc_wake_at(S, S->snd_check);
    svc_wake_at(S, S->jack_next);
}

/* ---- cards -------------------------------------------------------------- */
int svc_mounted(const char *m, const char *dir)
{
    size_t n = strlen(dir);
    while (*m) {
        size_t line = strcspn(m, "\n");
        const char *f = memchr(m, ' ', line);
        if (f && line - (size_t)(f + 1 - m) > n && !memcmp(f + 1, dir, n) && f[1 + n] == ' ') return 1;
        m += line + (m[line] != 0);
    }
    return 0;
}

void svc_card_check(svc_core *S, int delay)
{
    int64_t t = S->now + delay;
    if (!S->card_check || delay == 0 || t > S->card_check) S->card_check = t;
}

static void space_work(svc_core *S, svc_job *j)
{
    j->rc = S->os->space(S->os->ctx, slot[j->a].dir, &S->res.space.free_bytes, &S->res.space.size);
}

static void space_done(svc_core *S, svc_job *j)
{
    if (j->rc || !(S->st.cards >> j->a & 1)) return;
    S->st.card_free = S->res.space.free_bytes;
    S->st.card_size = S->res.space.size;
}

static void mount_work(svc_core *S, svc_job *j)
{
    if (!j->a && !svc_lun_empty(S)) { j->rc = CORE_ERR_BUSY; return; }     /* never while it is lent */
    j->rc = S->os->mount(S->os->ctx, j->b ? slot[j->a].disk : slot[j->a].part, slot[j->a].dir);
}

static void mount_done(svc_core *S, svc_job *j)
{
    S->mounting[j->a] = 0;
    svc_card_check(S, j->rc ? 1000 : 0);           /* /proc/mounts has the last word */
}

static void gone_work(svc_core *S, svc_job *j) { j->rc = S->os->umount(S->os->ctx, slot[j->a].dir, 1); }

static void gone_done(svc_core *S, svc_job *j)
{
    S->mounting[j->a] = 0;
    svc_card_check(S, 1000);                       /* another card may be in already */
}

static void eject_work(svc_core *S, svc_job *j)
{
    /* a cover or a lyrics file may be open for a moment longer than the music */
    for (int i = 0; i < 5; i++) {
        S->os->sync(S->os->ctx);
        j->rc = S->os->umount(S->os->ctx, slot[j->a].dir, 0);
        if (j->rc != CORE_ERR_BUSY) break;
        S->os->pause(S->os->ctx, 300);
    }
}

static void eject_done(svc_core *S, svc_job *j)
{
    if (j->rc) { S->ejected[j->a] = 0; svc_error(S, j->rc, "the card is in use"); }
    svc_card_check(S, 0);
}

/* again: the slow round. A card that was busy or asleep when it went in must not stay away until a restart. */
static void card_look(svc_core *S, int again)
{
    char m[SVC_TEXT];
    int had = S->st.cards, now = 0;
    if (S->os->read(S->os->ctx, "/proc/mounts", m, sizeof m) <= 0) return;
    for (int i = 0; i < 2; i++) {
        int part = S->os->exists(S->os->ctx, slot[i].part) == 1;
        int there = part || S->os->exists(S->os->ctx, slot[i].disk) == 1;
        int mounted = svc_mounted(m, slot[i].dir);
        svc_job j = { .a = i };
        if (S->mounting[i]) {                      /* its done() looks again */
            now |= had & 1 << i;
        } else if (!there || S->pulled[i]) {
            S->ejected[i] = S->mount_tries[i] = 0;
            if (mounted) {                         /* pulled out while in use */
                j.work = gone_work;
                j.done = gone_done;
                S->mounting[i] = svc_job_add(S, &j) == CORE_OK;
            }
            /* the event may be ahead of the /dev node; or there was no room for the job */
            if (mounted ? !S->mounting[i] : S->pulled[i]) svc_card_check(S, 1000);
            if (!mounted || S->mounting[i]) S->pulled[i] = 0;
        } else if (mounted) {
            S->mount_tries[i] = 0;
            now |= 1 << i;
            if (!(had >> i & 1)) { j.work = space_work; j.done = space_done; svc_job_add(S, &j); }
        } else if (!S->ejected[i] && S->st.usb_mode != USB_STORAGE && !S->usb_busy && S->have_sys) {
            if (S->mount_tries[i] < TRIES || (again && S->mount_tries[i] > TRIES)) {
                if (S->mount_tries[i] < TRIES) S->mount_tries[i]++;
                S->mounting[i] = 1;
                j.work = mount_work;
                j.done = mount_done;
                j.b = !part;                       /* a card without a partition table */
                if (svc_job_add(S, &j)) S->mounting[i] = 0;
            } else if (S->mount_tries[i] == TRIES) {
                S->mount_tries[i]++;               /* say it once for each insertion */
                svc_error(S, CORE_ERR_IO, "the card could not be read");
            }
        }
    }
    if (now == had) return;
    S->st.cards = (uint8_t)now;
    if (!(now & 1) && !(now & 2)) S->st.card_free = S->st.card_size = 0;
    svc_event_out(S, SVC_EV_CARD, now, NULL);
}

void svc_card_pulled(svc_core *S, const char *dev)
{
    if (svc_starts(dev, "mmcblk0")) S->pulled[0] = 1;
    if (svc_starts(dev, "sda")) S->pulled[1] = 1;
}

/* What is mounted already was mounted by a player before us. The card may have been changed since, and no event
 * tells us so: unmount it and mount what is there now. */
void svc_card_init(svc_core *S)
{
    char m[SVC_TEXT];
    if (S->have_sys && S->os->read(S->os->ctx, "/proc/mounts", m, sizeof m) > 0)
        for (int i = 0; i < 2; i++) S->pulled[i] = (uint8_t)svc_mounted(m, slot[i].dir);
    card_look(S, 0);
}

void svc_card_tick(svc_core *S)
{
    if ((S->card_check && S->now >= S->card_check) || S->now >= S->card_next) {
        int again = S->now >= S->card_next;
        S->card_check = 0;
        if (again) S->card_next = S->now + JACK_POLL;      /* looking because of an event must not put this off */
        card_look(S, again);
    }
    svc_wake_at(S, S->card_check);
    svc_wake_at(S, S->card_next);
}

void svc_card_cmd(svc_core *S, const svc_cmd *c)
{
    svc_job j = { .work = eject_work, .done = eject_done, .a = c->a };
    if (!(S->st.cards >> c->a & 1)) { svc_error(S, CORE_ERR_NOENT, "no card"); return; }
    if (S->usb_busy) { svc_error(S, CORE_ERR_BUSY, "busy, try again"); return; }
    S->ejected[c->a] = 1;
    if (svc_job_add(S, &j)) { S->ejected[c->a] = 0; svc_error(S, CORE_ERR_BUSY, "busy, try again"); }
}

void svc_card_sys(svc_core *S, const char *text)
{
    if (svc_starts(text, "MOUNT:MOUNT:")) svc_card_check(S, 0);
}

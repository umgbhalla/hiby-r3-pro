/* svc_loop.c - the two threads and everything the services thread listens to:
 * kernel events (netlink), the sockets the stock programs connect to, wpa_supplicant's
 * events, and the keys of a headset or a Bluetooth remote. */
#include "svc_int.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/input.h>
#include <linux/netlink.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define CLIENTS   6
#define KEY_DEVS  4
#define STACK     98304      /* 64 KB is enough on musl; file buffers of 4 KB live on it */

enum { L_SYS = 0, L_AIR, L_META, L_DMR, LISTENERS };
static const char *const listen_path[LISTENERS] = {
    "/var/run/sys_client", "/var/run/airplay_socket_server", "/var/run/airplay_meta_server",
    "/dmr_streamer"          /* dmrd uses a relative name; its folder is taken to be / (device check) */
};

typedef struct client { int fd, kind; int64_t until; } client;
typedef struct keydev { int fd, from, num; } keydev;

static struct {
    pthread_t main, worker;
    int     started;
    char    root[64];
    int     uevent, wpa, listener[LISTENERS];
    char    wpa_name[108];
    int64_t wpa_next, keys_at;
    client  cl[CLIENTS];
    keydev  key[KEY_DEVS];
} G;
static int wake_fd[2] = { -1, -1 };                /* made once, never closed: late kicks are harmless */
static pthread_mutex_t start_mu = PTHREAD_MUTEX_INITIALIZER;

void svc_kick(void)
{
    if (wake_fd[1] >= 0) {
        ssize_t r = write(wake_fd[1], "", 1);      /* full: a wakeup is waiting already */
        (void)r;
    }
}

static void mark(int fd)
{
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
}

static void shut(int *fd)
{
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

/* ---- sockets ------------------------------------------------------------ */
static int addr_of(struct sockaddr_un *a, const char *path)
{
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    int n = snprintf(a->sun_path, sizeof a->sun_path, "%s%s", G.root, path);
    return n > 0 && (size_t)n < sizeof a->sun_path ? 0 : -1;
}

/* A listener there already belongs to the living stock player: then we leave it alone. */
static int listen_at(const char *path)
{
    struct sockaddr_un a;
    if (addr_of(&a, path)) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) { close(fd); return -1; }
    close(fd);
    unlink(a.sun_path);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    mark(fd);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8)) { close(fd); return -1; }
    chmod(a.sun_path, 0600);
    return fd;
}

static void take_client(svc_core *S, int kind)
{
    int fd = accept(G.listener[kind], NULL, NULL);
    if (fd < 0) return;
    mark(fd);
    if (kind == L_AIR) { svc_on_airplay(S, fd); return; }
    for (int i = 0; i < CLIENTS; i++)
        if (G.cl[i].fd < 0) {
            G.cl[i].fd = fd;
            G.cl[i].kind = kind;
            G.cl[i].until = kind == L_META ? INT64_MAX : S->os->now(S->os->ctx) + 2000;
            return;
        }
    close(fd);
}

static void serve(svc_core *S, client *c)
{
    char b[1024], reply[64] = "OK";
    ssize_t r = recv(c->fd, b, sizeof b - 1, MSG_DONTWAIT);
    if (r < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (r > 0 && c->kind == L_META) { b[r] = 0; svc_on_air_text(S, b); return; }    /* shairport closes it */
    if (r > 0) {
        b[r] = 0;
        if (c->kind == L_SYS) svc_on_sys(S, b);
        else svc_on_dmr(S, b, reply, sizeof reply);
        if (reply[0]) { ssize_t w = send(c->fd, reply, strlen(reply), MSG_NOSIGNAL | MSG_DONTWAIT); (void)w; }
    }
    shut(&c->fd);
}

static void wpa_events(svc_core *S)
{
    struct sockaddr_un me, to;
    if (!S->wpa_events) {
        if (G.wpa >= 0) { shut(&G.wpa); unlink(G.wpa_name); }
        return;
    }
    if (G.wpa >= 0 || S->now < G.wpa_next) { if (G.wpa < 0) svc_wake_at(S, G.wpa_next); return; }
    G.wpa_next = S->now + 10000;
    if (addr_of(&me, "/tmp/.core_wpa_ev") || addr_of(&to, "/var/run/wpa_supplicant/wlan0")) return;
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return;
    mark(fd);
    unlink(me.sun_path);
    if (bind(fd, (struct sockaddr *)&me, sizeof me) || connect(fd, (struct sockaddr *)&to, sizeof to) ||
        send(fd, "ATTACH", 6, MSG_NOSIGNAL) != 6) {
        close(fd);
        unlink(me.sun_path);
        return;
    }
    svc_copy(G.wpa_name, sizeof G.wpa_name, me.sun_path);
    G.wpa = fd;
}

static void wpa_read(svc_core *S)
{
    char b[512];
    for (int i = 0; i < 16; i++) {
        ssize_t r = recv(G.wpa, b, sizeof b - 1, MSG_DONTWAIT);
        if (r < 0) {
            if (errno == EAGAIN || errno == EINTR) return;
            shut(&G.wpa);                          /* wpa_supplicant has gone */
            return;
        }
        b[r] = 0;
        svc_on_wpa(S, b);
    }
}

/* ---- kernel events and keys --------------------------------------------- */
#ifdef __linux__
static int uevent_open(void)
{
    struct sockaddr_nl a = { .nl_family = AF_NETLINK, .nl_groups = 1 };
    int size = 131072, fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
    if (bind(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -1; }
    return fd;
}

static void uevent_read(svc_core *S)
{
    char b[4096];
    for (int i = 0; i < 64; i++) {
        struct sockaddr_nl from = { 0 };
        socklen_t n = sizeof from;
        ssize_t r = recvfrom(G.uevent, b, sizeof b, MSG_DONTWAIT, (struct sockaddr *)&from, &n);
        if (r < 0 && errno == ENOBUFS) {           /* some were lost: look at everything */
            S->jack_next = S->batt_next = S->now;
            svc_card_check(S, 0);
            continue;
        }
        if (r <= 0) return;
        if (from.nl_pid) continue;                 /* only the kernel may tell us */
        if (r > 8 && !memcmp(b, "add@", 4) && memmem(b, (size_t)r, "/input", 6)) G.keys_at = S->now + 300;
        svc_on_uevent(S, b, (size_t)r);
    }
}

static void keys_find(void)
{
    for (int num = 0; num < 16; num++) {
        char p[32], name[64] = "";
        struct input_id id;
        int slot = -1, have = 0;
        for (int i = 0; i < KEY_DEVS; i++) {
            if (G.key[i].fd < 0) slot = i;
            else if (G.key[i].num == num) have = 1;
        }
        if (have || slot < 0) continue;
        snprintf(p, sizeof p, "/dev/input/event%d", num);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(&id, 0, sizeof id);
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        ioctl(fd, EVIOCGID, &id);
        int from = !strcmp(name, "earpods_adc") ? KEYS_HEADSET : id.bustype == BUS_BLUETOOTH ? KEYS_BT : -1;
        if (from < 0) { close(fd); continue; }     /* the device's own keys belong to the UI */
        G.key[slot].fd = fd;
        G.key[slot].from = from;
        G.key[slot].num = num;
    }
}

static void keys_read(svc_core *S, keydev *k)
{
    /* The kernel's record: two 32-bit times, type, code, value. libc's struct may be longer. */
    struct { uint32_t sec, usec; uint16_t type, code; int32_t value; } e[16];
    ssize_t r = read(k->fd, e, sizeof e);
    if (r < 0 && errno != EAGAIN && errno != EINTR) { shut(&k->fd); return; }
    for (ssize_t i = 0; i < r / (ssize_t)sizeof *e; i++)
        if (e[i].type == EV_KEY) svc_on_key(S, k->from, e[i].code, e[i].value);
}
#else
static int uevent_open(void) { return -1; }
static void uevent_read(svc_core *S) { (void)S; }
static void keys_find(void) { }
static void keys_read(svc_core *S, keydev *k) { (void)S; (void)k; }
#endif

/* ---- threads ------------------------------------------------------------ */
static void *worker_main(void *arg)
{
    svc_core *S = arg;
#ifdef __linux__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 5);
#endif
    pthread_mutex_lock(&S->mu);
    while (!S->quit) {
        svc_job *j = S->to_worker;
        if (!j) { pthread_cond_wait(&S->cond, &S->mu); continue; }
        pthread_mutex_unlock(&S->mu);
        j->work(S, j);
        pthread_mutex_lock(&S->mu);
        S->to_worker = NULL;
        S->worker_done = 1;
        svc_kick();
    }
    pthread_mutex_unlock(&S->mu);
    return NULL;
}

static void *services_main(void *arg)
{
    svc_core *S = arg;
#ifdef __linux__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 5);
#endif
    G.keys_at = S->now;
    for (;;) {
        struct pollfd p[4 + LISTENERS + CLIENTS + KEY_DEVS];
        int n = 0, done, air;
        pthread_mutex_lock(&S->mu);
        int quit = S->quit;
        done = S->worker_done;
        S->worker_done = 0;
        pthread_mutex_unlock(&S->mu);
        if (quit) break;
        S->now = S->os->now(S->os->ctx);
        if (done) svc_job_finish(S);
        svc_step(S);
        svc_job *j = svc_job_next(S);
        if (j) {
            pthread_mutex_lock(&S->mu);
            S->to_worker = j;
            pthread_cond_signal(&S->cond);
            pthread_mutex_unlock(&S->mu);
        }
        wpa_events(S);
        if (G.keys_at && S->now >= G.keys_at) { G.keys_at = 0; keys_find(); }
        svc_wake_at(S, G.keys_at);

        p[n++] = (struct pollfd){ .fd = wake_fd[0], .events = POLLIN };
        p[n++] = (struct pollfd){ .fd = G.uevent, .events = POLLIN };      /* -1 is skipped by poll */
        p[n++] = (struct pollfd){ .fd = G.wpa, .events = POLLIN };
        pthread_mutex_lock(&S->mu);
        air = S->air_told ? -1 : S->air_fd;        /* told: the engine will open it, do not spin on it */
        pthread_mutex_unlock(&S->mu);
        p[n++] = (struct pollfd){ .fd = air, .events = POLLIN };
        for (int i = 0; i < LISTENERS; i++) p[n++] = (struct pollfd){ .fd = G.listener[i], .events = POLLIN };
        for (int i = 0; i < CLIENTS; i++) {
            if (G.cl[i].fd >= 0 && S->now >= G.cl[i].until) shut(&G.cl[i].fd);
            if (G.cl[i].fd >= 0 && G.cl[i].until != INT64_MAX) svc_wake_at(S, G.cl[i].until);
            p[n++] = (struct pollfd){ .fd = G.cl[i].fd, .events = POLLIN };
        }
        for (int i = 0; i < KEY_DEVS; i++) p[n++] = (struct pollfd){ .fd = G.key[i].fd, .events = POLLIN };

        int64_t wait = S->wake - S->os->now(S->os->ctx);
        int r = poll(p, (nfds_t)n, wait < 0 ? 0 : wait > 10000 ? 10000 : (int)wait);
        if (r <= 0) continue;
        S->now = S->os->now(S->os->ctx);
        n = 0;
        if (p[n++].revents) { char b[64]; while (read(wake_fd[0], b, sizeof b) > 0) { } }
        if (p[n++].revents) uevent_read(S);
        if (p[n++].revents && G.wpa >= 0) wpa_read(S);
        n++;                                       /* AirPlay sound: the next step looks at it */
        for (int i = 0; i < LISTENERS; i++) if (p[n++].revents) take_client(S, i);
        /* a slot filled just now has no event yet: p holds the old number there */
        for (int i = 0; i < CLIENTS; i++, n++) if (p[n].revents && G.cl[i].fd == p[n].fd) serve(S, &G.cl[i]);
        for (int i = 0; i < KEY_DEVS; i++, n++) if (p[n].revents) keys_read(S, &G.key[i]);
    }
    return NULL;
}

/* After the threads have ended. A live decoder that is still open closes its own handle. */
static void close_all(svc_core *S)
{
    struct sockaddr_un a;
    svc_live_stop_usb(S);
    shut(&S->air_fd);
    shut(&G.uevent);
    if (G.wpa >= 0) { shut(&G.wpa); unlink(G.wpa_name); }
    for (int i = 0; i < LISTENERS; i++)
        if (G.listener[i] >= 0) {
            shut(&G.listener[i]);
            if (!addr_of(&a, listen_path[i])) unlink(a.sun_path);
        }
    for (int i = 0; i < CLIENTS; i++) shut(&G.cl[i].fd);
    for (int i = 0; i < KEY_DEVS; i++) shut(&G.key[i].fd);
}

static void halt_core(svc_core *S)
{
    pthread_mutex_lock(&S->mu);
    S->running = 0;
    S->quit = 1;
    svc_live_drop(S);                              /* somebody may still wait for a server */
    pthread_cond_broadcast(&S->cond);
    pthread_mutex_unlock(&S->mu);
    svc_kick();
}

int svc_start_at(const svc_os *os, const svc_hooks *hooks, const char *root)
{
    svc_core *S = &svc_G;
    pthread_attr_t at;
    int rc = CORE_OK;
    pthread_mutex_lock(&start_mu);
    if (G.started) { pthread_mutex_unlock(&start_mu); return CORE_ERR_STATE; }
    if (wake_fd[0] < 0) {
        int fd[2];
        if (pipe(fd)) { pthread_mutex_unlock(&start_mu); return CORE_ERR_IO; }
        mark(fd[0]);
        mark(fd[1]);
        wake_fd[0] = fd[0];
        wake_fd[1] = fd[1];
    }
    svc_copy(G.root, sizeof G.root, root);
    G.wpa = -1;
    G.wpa_next = 0;
    for (int i = 0; i < CLIENTS; i++) G.cl[i].fd = -1;
    for (int i = 0; i < KEY_DEVS; i++) G.key[i].fd = -1;
    /* first the ears, then the first look: nothing can happen in between unseen */
    G.uevent = uevent_open();
    for (int i = 0; i < LISTENERS; i++) G.listener[i] = listen_at(listen_path[i]);
    svc_core_init(S, os, hooks, G.listener[L_SYS] >= 0);

    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, STACK);
    if (pthread_create(&G.worker, &at, worker_main, S)) rc = CORE_ERR_NOMEM;
    else if (pthread_create(&G.main, &at, services_main, S)) {
        rc = CORE_ERR_NOMEM;
        halt_core(S);
        pthread_join(G.worker, NULL);
    }
    pthread_attr_destroy(&at);
    if (rc) { halt_core(S); close_all(S); }
    else G.started = 1;
    pthread_mutex_unlock(&start_mu);
    return rc;
}

int svc_start(const svc_hooks *hooks) { return svc_start_at(svc_os_posix(""), hooks, ""); }

void svc_stop(void)
{
    svc_core *S = &svc_G;
    pthread_mutex_lock(&start_mu);
    if (G.started) {
        halt_core(S);
        pthread_join(G.main, NULL);
        pthread_join(G.worker, NULL);              /* waits for the job it has: a few seconds at worst */
        close_all(S);
        G.started = 0;
    }
    pthread_mutex_unlock(&start_mu);
}

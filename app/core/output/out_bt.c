/* out_bt.c - Bluetooth. Our static binary cannot load the stock glibc ALSA plug-in, so the stock
 * "aplay" does, and we feed it 16-bit samples through a pipe (CORE-SPEC section 8; device check B2).
 *
 * The address is checked character by character before it goes into a file. No shell is used.
 * All memory and the list of descriptors to close are prepared in open(), so starting the child
 * later does not allocate. */
#define _GNU_SOURCE
#include "out_internal.h"
#include "out_kern.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __linux__
#include <sys/syscall.h>
#endif

#define BT_PIPE     16384    /* bytes; about 90 ms at 44.1 kHz */
#define BT_LATENCY  200000   /* us from aplay's input to the ear: a guess until B2 measures it */
#define BT_MAX_FD   128

static const char *bt_program = "/usr/bin/aplay";
static const char *bt_conf = "/tmp/hibyui-bt.conf";   /* RAM, written at each connection */

void out_bt_set_program(const char *path, const char *conf)
{
    bt_program = path ? path : "/usr/bin/aplay";
    bt_conf = conf ? conf : "/tmp/hibyui-bt.conf";
}

typedef struct bt {
    char     conf[CORE_PATH + 24];
    int      slot;                 /* a descriptor number kept for the child's end of the pipe */
    int      fd;                   /* our end */
    pid_t    pid;
    uint32_t rate;
    int64_t  written, base_us;     /* frames sent; when frame 0 would have been heard */
    posix_spawn_file_actions_t act;
    posix_spawnattr_t attr;
    uint8_t  buf[OUT_CHUNK * 4];
} bt;

int out_bt_addr_ok(const char *m)
{
    int i;
    if (!m) return 0;
    for (i = 0; i < 17; i++) {
        char c = m[i];
        if (i % 3 == 2) { if (c != ':') return 0; }
        else if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return m[17] == 0;
}

static int write_conf(const char *mac)
{
    char t[256];
    int n = snprintf(t, sizeof t,
        "</usr/share/alsa/alsa.conf>\npcm.bt {\n type bluetooth\n bdaddr %s\n profile a2dp\n}\n", mac);
    int fd = open(bt_conf, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    int ok;
    if (fd < 0) return CORE_ERR_NOSPC;
    ok = write(fd, t, (size_t)n) == n;
    if (close(fd) != 0) ok = 0;
    return ok ? CORE_OK : CORE_ERR_NOSPC;
}

static int bt_open(void **st, const char *mac)
{
    bt *b;
    sigset_t none, def;
    struct sigaction sa;
    int e, i;

    *st = NULL;
    if (!out_bt_addr_ok(mac)) return CORE_ERR_ARG;
    if (write_conf(mac) < 0) return CORE_ERR_NOSPC;
    b = calloc(1, sizeof *b);
    if (!b) return CORE_ERR_NOMEM;
    b->fd = -1;
    b->pid = -1;
    snprintf(b->conf, sizeof b->conf, "ALSA_CONFIG_PATH=%s", bt_conf);
    b->slot = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (b->slot < 0) { free(b); return CORE_ERR_NOENT; }
    if (posix_spawn_file_actions_init(&b->act) != 0) { close(b->slot); free(b); return CORE_ERR_NOMEM; }
    if (posix_spawnattr_init(&b->attr) != 0) {
        posix_spawn_file_actions_destroy(&b->act);
        close(b->slot);
        free(b);
        return CORE_ERR_NOMEM;
    }
    e  = posix_spawn_file_actions_adddup2(&b->act, b->slot, 0);
    e |= posix_spawn_file_actions_addopen(&b->act, 1, "/dev/null", O_WRONLY, 0);
    e |= posix_spawn_file_actions_addopen(&b->act, 2, "/dev/null", O_WRONLY, 0);
    sigemptyset(&none);
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);
    sigaddset(&def, SIGTERM);
    sigaddset(&def, SIGINT);
    sigaddset(&def, SIGHUP);
    e |= posix_spawnattr_setsigmask(&b->attr, &none);
    e |= posix_spawnattr_setsigdefault(&b->attr, &def);
#ifdef __APPLE__
    i = POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
    /* Ours are close-on-exec already; this is for the rest of the program. Closing a number that
     * is not open is harmless in musl. */
    for (i = 3; i < BT_MAX_FD; i++) e |= posix_spawn_file_actions_addclose(&b->act, i);
    i = 0;
#endif
    e |= posix_spawnattr_setflags(&b->attr, (short)(i | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF));
    /* A dead child must give an error from write(), not end the player. */
    if (sigaction(SIGPIPE, NULL, &sa) == 0 && sa.sa_handler == SIG_DFL) {
        sa.sa_handler = SIG_IGN;
        sigaction(SIGPIPE, &sa, NULL);
    }
    *st = b;
    if (e != 0) {
        *st = NULL;
        posix_spawn_file_actions_destroy(&b->act);
        posix_spawnattr_destroy(&b->attr);
        close(b->slot);
        free(b);
        return CORE_ERR_NOMEM;
    }
    return CORE_OK;
}

static void stop_child(bt *b)
{
    int i, st;
    if (b->fd >= 0) { close(b->fd); b->fd = -1; }
    if (b->pid <= 0) return;
    kill(b->pid, SIGTERM);
    for (i = 0; i < 20; i++) {
        pid_t r = waitpid(b->pid, &st, WNOHANG);
        if (r == b->pid || (r < 0 && errno == ECHILD)) { b->pid = -1; return; }
        out_kern_cur->sleep_us(5000);
    }
    kill(b->pid, SIGKILL);
    while (waitpid(b->pid, &st, 0) < 0 && errno == EINTR) { }
    b->pid = -1;
}

static int bt_configure(void *st, out_params *p)
{
    bt *b = st;
    int pfd[2], e;
    char rate[12];
    char *argv[16];
    char *envp[3];
    int n = 0;

    if (p->mode != OUT_PCM) return CORE_ERR_UNSUPP;
    if (p->rate != 44100 && p->rate != 48000 && p->rate != 88200 && p->rate != 96000)
        return CORE_ERR_UNSUPP;
    stop_child(b);

    snprintf(rate, sizeof rate, "%u", (unsigned)p->rate);
    argv[n++] = (char *)(uintptr_t)"aplay";
    argv[n++] = (char *)(uintptr_t)"-q";
    argv[n++] = (char *)(uintptr_t)"-D";
    argv[n++] = (char *)(uintptr_t)"bt";
    argv[n++] = (char *)(uintptr_t)"-t";
    argv[n++] = (char *)(uintptr_t)"raw";
    argv[n++] = (char *)(uintptr_t)"-f";
    argv[n++] = (char *)(uintptr_t)"S16_LE";
    argv[n++] = (char *)(uintptr_t)"-c";
    argv[n++] = (char *)(uintptr_t)"2";
    argv[n++] = (char *)(uintptr_t)"-r";
    argv[n++] = rate;
    argv[n] = NULL;
    envp[0] = b->conf;
    envp[1] = (char *)(uintptr_t)"PATH=/usr/bin:/bin:/usr/sbin:/sbin";
    envp[2] = NULL;

    if (pipe(pfd) != 0) return CORE_ERR_NOENT;
    if (fcntl(pfd[1], F_SETFD, FD_CLOEXEC) < 0 || fcntl(pfd[1], F_SETFL, O_NONBLOCK) < 0 ||
        dup2(pfd[0], b->slot) < 0 || fcntl(b->slot, F_SETFD, FD_CLOEXEC) < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return CORE_ERR_NOENT;
    }
    close(pfd[0]);
#ifdef F_SETPIPE_SZ
    (void)fcntl(pfd[1], F_SETPIPE_SZ, BT_PIPE);
#endif
    e = posix_spawn(&b->pid, bt_program, &b->act, &b->attr, argv, envp);
    /* Our copy of the reading end must go, or a dead child would never be noticed. */
    {
        int nul = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (nul >= 0) { dup2(nul, b->slot); close(nul); fcntl(b->slot, F_SETFD, FD_CLOEXEC); }
        else e = e ? e : ENOENT;
    }
    if (e != 0) {
        close(pfd[1]);
        if (b->pid > 0) stop_child(b);
        b->pid = -1;
        return CORE_ERR_NOENT;
    }
#ifdef __linux__
    {   /* the audio thread may be real-time; the child must not be */
        int prio = 0;
        (void)syscall(SYS_sched_setscheduler, b->pid, 0, &prio);
    }
#endif
    b->fd = pfd[1];
    b->rate = p->rate;
    b->written = 0;
    b->base_us = 0;
    p->bits = 16;
    p->period_frames = OUT_CHUNK;
    p->periods = 4;
    return CORE_OK;
}

static int bt_write(void *st, const void *frames, int n)
{
    bt *b = st;
    const int32_t *in = frames;
    struct pollfd pf;
    ssize_t r;
    int i;

    if (b->fd < 0) return CORE_ERR_STATE;
    if (n <= 0) return CORE_ERR_ARG;
    if (n > PIPE_BUF / 4) n = PIPE_BUF / 4;       /* a pipe takes this whole or not at all */
    if (n > OUT_CHUNK) n = OUT_CHUNK;
    pf.fd = b->fd;
    pf.events = POLLOUT;
    pf.revents = 0;
    r = poll(&pf, 1, OUT_WAIT_MS);
    if (r == 0 || (r < 0 && errno == EINTR)) return 0;
    for (i = 0; i < n * 2; i++) {
        uint32_t v = (uint32_t)out_round(in[i], 16);
        b->buf[i * 2] = (uint8_t)v;
        b->buf[i * 2 + 1] = (uint8_t)(v >> 8);
    }
    r = write(b->fd, b->buf, (size_t)n * 4);
    if (r < 0 && (errno == EAGAIN || errno == EINTR)) { out_kern_cur->sleep_us(5000); return 0; }
    if (r < 0 || r % 4 != 0) return CORE_ERR_NOENT;      /* the child is gone */
    if (b->written == 0) b->base_us = out_kern_cur->now_us() + BT_LATENCY;
    b->written += r / 4;
    return (int)(r / 4);
}

/* aplay tells us nothing, so this follows the clock. Inferred, good to about 0.2 s. */
static int bt_delay(void *st)
{
    bt *b = st;
    int64_t now, heard;
    if (b->fd < 0 || b->written == 0) return 0;
    now = out_kern_cur->now_us();
    heard = now <= b->base_us ? 0 : (now - b->base_us) * b->rate / 1000000;
    if (heard >= b->written) {               /* it ran dry: what comes next is late by this much */
        b->base_us = now - b->written * 1000000 / b->rate;
        return 0;
    }
    return b->written - heard > INT32_MAX ? INT32_MAX : (int)(b->written - heard);
}

static int bt_drop(void *st) { stop_child(st); return CORE_OK; }

static int bt_drain(void *st)
{
    bt *b = st;
    int64_t end = out_kern_cur->now_us() + 3000000;
    while (bt_delay(b) > 0 && out_kern_cur->now_us() < end) out_kern_cur->sleep_us(10000);
    stop_child(b);
    return CORE_OK;
}

static void bt_close(void *st)
{
    bt *b = st;
    if (!b) return;
    stop_child(b);
    posix_spawn_file_actions_destroy(&b->act);
    posix_spawnattr_destroy(&b->attr);
    close(b->slot);
    free(b);
}

const out_sink_ops out_sink_bt = {
    "bluetooth", bt_open, bt_configure, bt_write, bt_delay, bt_drop, bt_drain, bt_close
};

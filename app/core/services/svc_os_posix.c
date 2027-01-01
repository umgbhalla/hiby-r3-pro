/* svc_os_posix.c - the real svc_os. Linux-only calls have a stand-in, so it also builds on a Mac. */
#include "svc_int.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/mount.h>
#include <sys/reboot.h>
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static char root_dir[96];

static int full(char *out, size_t cap, const char *path)
{
    int n = snprintf(out, cap, "%s%s", root_dir, path);
    return n < 0 || (size_t)n >= cap ? CORE_ERR_ARG : CORE_OK;
}

static int err(void)
{
    switch (errno) {
    case ENOENT: case ENODEV: case ENXIO: case ENOTDIR: return CORE_ERR_NOENT;
    case EBUSY:  return CORE_ERR_BUSY;
    case ENOSPC: return CORE_ERR_NOSPC;
    case ENOMEM: return CORE_ERR_NOMEM;
    default:     return CORE_ERR_IO;
    }
}

static int64_t os_now(void *c)
{
    struct timespec t;
    (void)c;
#ifdef CLOCK_BOOTTIME
    if (clock_gettime(CLOCK_BOOTTIME, &t))
#endif
        clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void os_pause(void *c, int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000 };
    (void)c;
    while (nanosleep(&t, &t) && errno == EINTR) { }
}

static int os_read(void *c, const char *path, char *buf, size_t cap)
{
    char p[256];
    size_t got = 0;
    (void)c;
    if (!cap) return CORE_ERR_ARG;
    buf[0] = 0;
    if (full(p, sizeof p, path)) return CORE_ERR_ARG;
    int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return err();
    while (got < cap - 1) {
        ssize_t r = read(fd, buf + got, cap - 1 - got);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) { int e = err(); close(fd); buf[0] = 0; return e; }
        if (!r) break;
        got += (size_t)r;
    }
    close(fd);
    buf[got] = 0;
    return (int)got;
}

static int os_node(void *c, const char *path, const char *text)
{
    char p[256];
    (void)c;
    if (full(p, sizeof p, path)) return CORE_ERR_ARG;
    int fd = open(p, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return err();
    ssize_t w;
    do w = write(fd, text, strlen(text)); while (w < 0 && errno == EINTR);
    int rc = w == (ssize_t)strlen(text) ? CORE_OK : w < 0 ? err() : CORE_ERR_IO;
    close(fd);
    return rc;
}

static int os_exists(void *c, const char *path)
{
    char p[256];
    (void)c;
    return !full(p, sizeof p, path) && access(p, F_OK) == 0;
}

static int os_remove(void *c, const char *path)
{
    char p[256];
    (void)c;
    if (full(p, sizeof p, path)) return CORE_ERR_ARG;
    return unlink(p) == 0 || errno == ENOENT ? CORE_OK : err();
}

static int os_run(void *c, const char *const argv[], int timeout)
{
    static char *const env[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin", "HOME=/", NULL };
    char p[256], *args[8];
    int n = 0, st = 0;
    pid_t pid;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    sigset_t none, all;
    (void)c;
    if (full(p, sizeof p, argv[0])) return CORE_ERR_ARG;
    while (argv[n] && n < 7) { args[n] = (char *)(uintptr_t)argv[n]; n++; }
    args[n] = NULL;
    short fl = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETPGROUP;
    if (posix_spawn_file_actions_init(&fa)) return CORE_ERR_NOMEM;
    if (posix_spawnattr_init(&at)) { posix_spawn_file_actions_destroy(&fa); return CORE_ERR_NOMEM; }
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
#ifdef __APPLE__
    fl |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#else
    /* A helper that keeps our DAC or card open would block the next unmount. Closing a
     * number that is not open is no error in musl and glibc. */
    for (int fd = 3; fd < 128; fd++) posix_spawn_file_actions_addclose(&fa, fd);
#endif
    sigemptyset(&none);
    sigfillset(&all);
    sigdelset(&all, SIGKILL);
    sigdelset(&all, SIGSTOP);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &all);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, fl);
    int e = posix_spawn(&pid, p, &fa, &at, args, env);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (e) { errno = e; return err(); }
    for (int64_t end = os_now(NULL) + timeout;;) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : 255;
        if (w < 0 && errno != EINTR) return errno == ECHILD ? 0 : CORE_ERR_IO;   /* somebody else collects children */
        if (os_now(NULL) >= end) {
            kill(-pid, SIGKILL);
            waitpid(pid, &st, 0);
            return CORE_ERR_TIMEOUT;
        }
        os_pause(NULL, 20);
    }
}

static int sock_path(struct sockaddr_un *a, const char *path)
{
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    return full(a->sun_path, sizeof a->sun_path, path);
}

static int wait_io(int fd, short what, int64_t end)
{
    for (;;) {
        struct pollfd p = { .fd = fd, .events = what };
        int64_t left = end - os_now(NULL);
        if (left < 0) left = 0;
        int r = poll(&p, 1, (int)left);
        if (r > 0) return CORE_OK;
        if (!r) return CORE_ERR_TIMEOUT;
        if (errno != EINTR) return CORE_ERR_IO;
    }
}

static int os_ask(void *c, const char *sock, const char *msg, char *reply, size_t cap, int timeout)
{
    struct sockaddr_un a;
    int64_t end = os_now(NULL) + timeout;
    size_t n = strlen(msg) + 1, got = 0;           /* with the NUL: the other side uses C strings */
    (void)c;
    if (reply && cap) reply[0] = 0;
    if (sock_path(&a, sock)) return CORE_ERR_ARG;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0), rc = CORE_OK;
    if (fd < 0) return CORE_ERR_IO;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    /* A full queue on the other side is EAGAIN here, not "in progress". */
    while (connect(fd, (struct sockaddr *)&a, sizeof a)) {
        if (errno == EINTR) continue;
        if (errno == EINPROGRESS) { rc = wait_io(fd, POLLOUT, end); break; }
        if (errno != EAGAIN) { rc = CORE_ERR_NOENT; break; }
        if (os_now(NULL) >= end) { rc = CORE_ERR_TIMEOUT; break; }
        os_pause(NULL, 20);
    }
    for (size_t o = 0; !rc && o < n;) {
        ssize_t w = send(fd, msg + o, n - o, MSG_NOSIGNAL);
        if (w > 0) o += (size_t)w;
        else if (errno == EAGAIN) rc = wait_io(fd, POLLOUT, end);
        else if (errno != EINTR) rc = CORE_ERR_IO;
    }
    while (!rc && reply && got + 1 < cap) {
        rc = wait_io(fd, POLLIN, end);
        if (rc) break;
        ssize_t r = recv(fd, reply + got, cap - 1 - got, 0);
        if (r < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (r < 0) rc = CORE_ERR_IO;
        if (r <= 0) break;
        got += (size_t)r;
        if (memchr(reply, 0, got) || got >= 2) break;   /* answers are one short word in one piece */
    }
    if (reply && cap) reply[got < cap ? got : cap - 1] = 0;
    close(fd);
    return rc ? rc : (int)got;
}

static int os_wpa(void *c, const char *cmd, char *reply, size_t cap)
{
    struct sockaddr_un me, to;
    char name[48];
    int64_t end = os_now(NULL) + 2000;
    int rc = CORE_ERR_TIMEOUT;
    (void)c;
    reply[0] = 0;
    snprintf(name, sizeof name, "/tmp/.core_wpa_%d", (int)getpid());
    if (sock_path(&me, name) || sock_path(&to, "/var/run/wpa_supplicant/wlan0")) return CORE_ERR_ARG;
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return CORE_ERR_IO;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    unlink(me.sun_path);
    if (bind(fd, (struct sockaddr *)&me, sizeof me) || connect(fd, (struct sockaddr *)&to, sizeof to)) rc = CORE_ERR_NOENT;
    else if (send(fd, cmd, strlen(cmd), MSG_NOSIGNAL | MSG_DONTWAIT) < 0) rc = CORE_ERR_IO;
    else while ((rc = wait_io(fd, POLLIN, end)) == CORE_OK) {
        ssize_t r = recv(fd, reply, cap - 1, MSG_DONTWAIT);
        if (r < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (r < 0) { rc = CORE_ERR_IO; break; }
        if (r && reply[0] == '<') continue;        /* news, not the answer */
        reply[r] = 0;
        rc = (int)strlen(reply);
        break;
    }
    close(fd);
    unlink(me.sun_path);
    return rc;
}

/* Like the stock "mount -t vfat,exfat dev dir", without its options too: the kernel's own default
 * decides how names are spelled. noatime: playing must not write to the card. */
static int os_mount(void *c, const char *dev, const char *dir)
{
    (void)c;
#ifdef __linux__
    static const char *const type[] = { "vfat", "exfat" };
    char d[256], p[256];
    int first = 0;
    if (full(d, sizeof d, dev) || full(p, sizeof p, dir)) return CORE_ERR_ARG;
    if (mkdir(p, 0755) && errno != EEXIST) return err();
    for (size_t i = 0; i < sizeof type / sizeof *type; i++) {
        unsigned long fl = MS_NOATIME | MS_NOSUID | MS_NODEV;
        if (mount(d, p, type[i], fl, NULL) == 0) return CORE_OK;
        if (errno == EROFS || errno == EACCES) {       /* the card's lock switch is on */
            if (mount(d, p, type[i], fl | MS_RDONLY, NULL) == 0) return CORE_OK;
        }
        if (errno == EBUSY) return CORE_OK;            /* somebody mounted it: /proc/mounts tells who */
        if (!first) first = err();
    }
    return first;
#else
    (void)dev; (void)dir;
    return CORE_ERR_UNSUPP;
#endif
}

static int os_umount(void *c, const char *dir, int lazy)
{
    (void)c;
#ifdef __linux__
    char p[256];
    if (full(p, sizeof p, dir)) return CORE_ERR_ARG;
    if (umount2(p, lazy ? MNT_DETACH : 0) == 0 || errno == EINVAL) return CORE_OK;   /* EINVAL: not mounted */
    return err();
#else
    (void)dir; (void)lazy;
    return CORE_ERR_UNSUPP;
#endif
}

static int os_space(void *c, const char *dir, uint64_t *fr, uint64_t *size)
{
    struct statvfs s;
    char p[256];
    (void)c;
    if (full(p, sizeof p, dir)) return CORE_ERR_ARG;
    if (statvfs(p, &s)) return err();
    *fr = (uint64_t)s.f_bavail * s.f_frsize;
    *size = (uint64_t)s.f_blocks * s.f_frsize;
    return CORE_OK;
}

static void os_sync(void *c) { (void)c; sync(); }

static void os_halt(void *c, int again, int with_sync)
{
    (void)c;
#ifdef __linux__
    if (with_sync) sync();
    reboot(again ? RB_AUTOBOOT : RB_POWER_OFF);
#else
    (void)again; (void)with_sync;
#endif
}

static int os_clock(void *c, int64_t t)
{
    (void)c;
#ifdef __linux__
    struct timeval tv;
    memset(&tv, 0, sizeof tv);
    tv.tv_sec = (time_t)t;
    return settimeofday(&tv, NULL) ? CORE_ERR_IO : CORE_OK;
#else
    (void)t;
    return CORE_ERR_UNSUPP;
#endif
}

static int os_flush(void *c) { (void)c; return cfg_flush(1); }

/* The UAC gadget. Numbers from docs/re: the driver compares plain command numbers 0 and 1. */
static int uac_open(void *c)
{
    char p[256];
    (void)c;
    if (full(p, sizeof p, "/dev/uac_sa")) return CORE_ERR_ARG;
    int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    return fd < 0 ? err() : fd;
}

static void uac_close(void *c, int h) { (void)c; if (h >= 0) close(h); }

static int uac_format(void *c, int h, uint32_t *fmt, uint32_t *rate)
{
    (void)c;
#ifdef __linux__
    uint32_t v[3] = { 0, 0, 0 };
    if (ioctl(h, 1, v) < 0) return CORE_ERR_IO;
    *fmt = v[0];
    *rate = v[1];
    return CORE_OK;
#else
    (void)h; (void)fmt; (void)rate;
    return CORE_ERR_UNSUPP;
#endif
}

static int uac_read(void *c, int h, void *dst, size_t n)
{
    (void)c;
    ssize_t r = read(h, dst, n);
    return r < 0 ? CORE_ERR_IO : (int)r;
}

const svc_os *svc_os_posix(const char *root)
{
    static const svc_os os = {
        .now = os_now, .pause = os_pause, .read = os_read, .node = os_node, .exists = os_exists,
        .remove = os_remove, .run = os_run, .ask = os_ask, .wpa = os_wpa, .mount = os_mount, .umount = os_umount,
        .space = os_space, .sync = os_sync, .halt = os_halt, .set_clock = os_clock, .flush_settings = os_flush,
        .uac_open = uac_open, .uac_close = uac_close, .uac_format = uac_format, .uac_read = uac_read
    };
    svc_copy(root_dir, sizeof root_dir, root ? root : "");
    return &os;
}

/* out_kern.c - real system calls. On a host without ALSA every open fails. */
#define _GNU_SOURCE
#include "out_kern.h"
#include "out_kabi.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

static int64_t real_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void real_sleep(int us)
{
    struct timespec t;
    if (us <= 0) return;
    t.tv_sec = us / 1000000;
    t.tv_nsec = (long)(us % 1000000) * 1000;
    while (nanosleep(&t, &t) != 0 && errno == EINTR) { }
}

#ifdef __linux__
#include <sys/syscall.h>

static int real_open(const char *path)
{
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

static int real_close(int fd) { return close(fd) != 0 ? -errno : 0; }

/* Not ioctl(): musl's wrapper may translate sound structures that hold times. */
static int real_ioctl(int fd, uint32_t req, void *arg)
{
    long r = syscall(SYS_ioctl, fd, (unsigned long)req, arg);
    return r < 0 ? -errno : (int)r;
}

static int real_writei(int fd, const void *buf, uint32_t frames)
{
    k_xferi x;
    int r;
    x.result = 0;
    x.buf = (uint32_t)(uintptr_t)buf;    /* the device is a 32-bit machine */
    x.frames = frames;
    r = real_ioctl(fd, K_PCM_WRITEI, &x);
    return r < 0 ? r : x.result;
}

static int real_wait(int fd, int ms)
{
    struct pollfd p = { fd, POLLOUT, 0 };
    int r = poll(&p, 1, ms);
    if (r < 0) return errno == EINTR ? 0 : -errno;
    return r > 0;
}
#else
static int real_open(const char *path) { (void)path; return -ENOENT; }
static int real_close(int fd) { (void)fd; return -EBADF; }
static int real_ioctl(int fd, uint32_t req, void *arg) { (void)fd; (void)req; (void)arg; return -EBADF; }
static int real_writei(int fd, const void *b, uint32_t n) { (void)fd; (void)b; (void)n; return -EBADF; }
static int real_wait(int fd, int ms) { (void)fd; (void)ms; return -EBADF; }
#endif

static const out_kern real_kern = {
    real_open, real_close, real_ioctl, real_writei, real_wait, real_now, real_sleep
};
const out_kern *out_kern_cur = &real_kern;

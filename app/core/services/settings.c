/* settings.c - see include/settings.h.
 *
 * File layout: a first line "# sum=<crc32> len=<bytes>" over everything after it, then
 * "name=value" lines. The sum tells a damaged file from a good one. A file without that
 * line (written by hand) is read line by line. */
#include "svc_int.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FILE_MAX   8192
#define EXTRA_MAX  4096       /* unknown lines and comments that we keep */
#define HEAD       "# sum="
#define SAVE_AFTER 2000       /* ms from the first change */
#define RETRY      30000      /* ms after a failed save */

static const cfg_info info[CFG_COUNT] = {
#define CORE_SETTING_INFO(id, name, def, lo, hi) { name, def, lo, hi },
    CORE_SETTINGS(CORE_SETTING_INFO)
#undef CORE_SETTING_INFO
};

static _Atomic int32_t value[CFG_COUNT];   /* all 0 before cfg_init: volume 0 is silent */
static atomic_uint     changes;            /* counts cfg_set calls that changed something */
static pthread_mutex_t write_lock = PTHREAD_MUTEX_INITIALIZER;  /* one writer. Taken before file_lock */
static pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;   /* what follows. Never held while the flash is written */
static char     dir_path[192];
static char     extra[EXTRA_MAX + 1];
static size_t   extra_len;
static unsigned saved;                     /* changes at the last good save */
static int64_t  first_ms, retry_ms;        /* 0: none */
static int      ready;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000 + 1;
}

static int32_t clamp(int id, long v)
{
    return v < info[id].min ? info[id].min : v > info[id].max ? info[id].max : (int32_t)v;
}

static int32_t get(int id) { return atomic_load_explicit(&value[id], memory_order_relaxed); }
static void put(int id, int32_t v) { atomic_store_explicit(&value[id], v, memory_order_relaxed); }

static void defaults(void)
{
    for (int i = 0; i < CFG_COUNT; i++) put(i, info[i].def);
    extra_len = 0;
}

/* A whole number with nothing behind it. Values outside 32 bits are clamped later. */
static int parse_num(const char *s, long *out)
{
    char *end;
    if (*s != '-' && (*s < '0' || *s > '9')) return 0;
    errno = 0;
    *out = strtol(s, &end, 10);
    while (*end == ' ' || *end == '\t') end++;
    return *end == 0;
}

static void keep_line(const char *line)
{
    size_t n = strlen(line);
    if (!n || extra_len + n + 1 > EXTRA_MAX) return;
    memcpy(extra + extra_len, line, n);
    extra_len += n;
    extra[extra_len++] = '\n';
}

static void parse_lines(char *p)
{
    while (*p) {
        size_t n = strcspn(p, "\r\n");
        char *next = p + n + (p[n] != 0), *eq;
        p[n] = 0;
        long v;
        int id = CFG_COUNT;
        if (*p != '#' && (eq = strchr(p, '=')) != NULL) {
            *eq = 0;
            for (id = 0; id < CFG_COUNT && strcmp(p, info[id].name); id++) { }
            *eq = '=';
            if (id < CFG_COUNT && parse_num(eq + 1, &v)) put(id, clamp(id, v));
        }
        if (id == CFG_COUNT) keep_line(p);   /* ours with a bad value is dropped, the rest is kept */
        p = next;
    }
}

/* Reads the file into buf. Length, or < 0. */
static int read_file(char *buf, size_t cap)
{
    char path[224];
    snprintf(path, sizeof path, "%s/settings.txt", dir_path);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return CORE_ERR_NOENT;
    size_t got = 0;
    ssize_t r = 0;
    while (got < cap && ((r = read(fd, buf + got, cap - got)) > 0 || (r < 0 && errno == EINTR)))
        if (r > 0) got += (size_t)r;
    close(fd);
    return r < 0 ? CORE_ERR_IO : (int)got;
}

static void load(void)
{
    static char buf[FILE_MAX + 2];
    int n = read_file(buf, FILE_MAX + 1);
    if (n <= 0 || n > FILE_MAX) return;
    buf[n] = 0;
    if (strlen(buf) != (size_t)n) return;            /* NUL bytes: blocks that were never written */
    char *body = buf;
    if (svc_starts(buf, HEAD)) {
        char *e, *nl = strchr(buf, '\n');
        unsigned long sum = strtoul(buf + strlen(HEAD), &e, 16), len;
        if (!nl || !svc_starts(e, " len=")) return;
        len = strtoul(e + 5, &e, 10);
        body = nl + 1;
        size_t have = (size_t)(buf + n - body);
        if (e != nl || len != have || svc_crc32(0, body, have) != (uint32_t)sum) return;
    }
    parse_lines(body);
}

int cfg_init(const char *dir)
{
    if (!dir || !*dir || strlen(dir) >= sizeof dir_path) return CORE_ERR_ARG;
    pthread_mutex_lock(&write_lock);
    pthread_mutex_lock(&file_lock);
    strcpy(dir_path, dir);
    defaults();
    load();
    /* These cuts are for this run. They do not make the file dirty: nothing was changed. */
    int32_t v = get(CFG_VOLUME);
    if (v > get(CFG_VOLUME_BOOT_MAX)) v = get(CFG_VOLUME_BOOT_MAX);
    if (v > get(CFG_VOLUME_MAX)) v = get(CFG_VOLUME_MAX);
    put(CFG_VOLUME, v);
    put(CFG_LINEOUT, 0);
    saved = atomic_load(&changes);
    first_ms = retry_ms = 0;
    ready = 1;
    pthread_mutex_unlock(&file_lock);
    pthread_mutex_unlock(&write_lock);
    return CORE_OK;
}

int32_t cfg_get(cfg_id id)
{
    return (unsigned)id < CFG_COUNT ? get((int)id) : 0;
}

int32_t cfg_set(cfg_id id, int32_t v)
{
    if ((unsigned)id >= CFG_COUNT) return 0;
    v = clamp((int)id, v);
    if (atomic_exchange_explicit(&value[id], v, memory_order_relaxed) != v)
        atomic_fetch_add(&changes, 1);
    return v;
}

const cfg_info *cfg_describe(cfg_id id)
{
    return (unsigned)id < CFG_COUNT ? &info[id] : NULL;
}

void cfg_reset(void)
{
    for (int i = 0; i < CFG_COUNT; i++) {
        int32_t v = info[i].def;
        /* A reset never makes it louder. */
        if (i == CFG_VOLUME && get(i) < v) v = get(i);
        cfg_set((cfg_id)i, v);
    }
}

static int write_all(int fd, const char *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return w < 0 && errno == ENOSPC ? CORE_ERR_NOSPC : CORE_ERR_IO;
        p += w;
        n -= (size_t)w;
    }
    return CORE_OK;
}

static char file_text[FILE_MAX + 1];       /* under write_lock */

/* file_lock held: the whole file as it should be now, at *from in file_text. Returns its length. */
static size_t compose(size_t *from)
{
    char *buf = file_text, head[48];
    size_t at = sizeof head, n = at;                  /* room for the first line */
    for (int i = 0; i < CFG_COUNT; i++)
        n += (size_t)snprintf(buf + n, sizeof file_text - n, "%s=%d\n", info[i].name, (int)get(i));
    if (n + extra_len <= FILE_MAX) { memcpy(buf + n, extra, extra_len); n += extra_len; }
    int h = snprintf(head, sizeof head, HEAD "%08x len=%zu\n", (unsigned)svc_crc32(0, buf + at, n - at), n - at);
    at -= (size_t)h;
    memcpy(buf + at, head, (size_t)h);
    *from = at;
    return n - at;
}

/* write_lock held. cfg_init, the only one that changes dir_path, takes it too. */
static int save(const char *text, size_t n)
{
    static char old[FILE_MAX + 2];
    char path[224], tmp[224];
    if (read_file(old, sizeof old) == (int)n && !memcmp(old, text, n)) return CORE_OK;  /* spare the flash */

    snprintf(path, sizeof path, "%s/settings.txt", dir_path);
    snprintf(tmp, sizeof tmp, "%s/settings.txt.new", dir_path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return errno == ENOSPC ? CORE_ERR_NOSPC : CORE_ERR_IO;
    int rc = write_all(fd, text, n);
    if (!rc && fsync(fd)) rc = CORE_ERR_IO;
    if (close(fd) && !rc) rc = CORE_ERR_IO;
    if (!rc && rename(tmp, path)) rc = CORE_ERR_IO;
    if (rc) { unlink(tmp); return rc; }
    fd = open(dir_path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { fsync(fd); close(fd); }            /* the file is whole either way */
    return CORE_OK;
}

int cfg_flush(int now)
{
    int rc = CORE_OK, due = 0;
    size_t at = 0, n = 0;
    int64_t t = now_ms();
    pthread_mutex_lock(&write_lock);
    pthread_mutex_lock(&file_lock);
    unsigned c = atomic_load(&changes);
    if (ready && c != saved) {
        if (!first_ms) first_ms = t;
        due = now || (t - first_ms >= SAVE_AFTER && t >= retry_ms);
        if (due) n = compose(&at);
    }
    pthread_mutex_unlock(&file_lock);
    if (due) {
        rc = save(file_text + at, n);
        pthread_mutex_lock(&file_lock);
        if (rc) retry_ms = t + RETRY;
        else { saved = c; first_ms = retry_ms = 0; }
        pthread_mutex_unlock(&file_lock);
    }
    pthread_mutex_unlock(&write_lock);
    return rc;
}

/* For the services thread: ms until the next useful cfg_flush(0), -1 when nothing waits. */
int svc_cfg_wait(void)
{
    int w = -1;
    pthread_mutex_lock(&file_lock);
    if (ready && atomic_load(&changes) != saved) {
        int64_t t = now_ms(), at;
        if (!first_ms) first_ms = t;
        at = first_ms + SAVE_AFTER > retry_ms ? first_ms + SAVE_AFTER : retry_ms;
        w = at > t ? (int)(at - t) : 0;
    }
    pthread_mutex_unlock(&file_lock);
    return w;
}

void cfg_close(void)
{
    cfg_flush(1);
    pthread_mutex_lock(&file_lock);
    ready = 0;
    pthread_mutex_unlock(&file_lock);
}

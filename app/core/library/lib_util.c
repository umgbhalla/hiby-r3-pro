/* lib_util.c - files, checksums, buffers. Owner: core/library. */
#include "lib_int.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

int lib_fopen(lib_file *f, const char *path)
{
    struct stat st;
    f->size = 0;
    f->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (f->fd < 0) return errno == ENOENT ? CORE_ERR_NOENT : CORE_ERR_IO;
    if (fstat(f->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        lib_fclose(f);
        return CORE_ERR_IO;
    }
    f->size = (int64_t)st.st_size;
    return CORE_OK;
}

void lib_fclose(lib_file *f)
{
    if (f->fd >= 0) close(f->fd);
    f->fd = -1;
}

_Thread_local bool lib_read_failed;

void *lib_alloc(size_t n)
{
    void *p = malloc(n);
    if (!p) lib_read_failed = true;
    return p;
}

size_t lib_pread(const lib_file *f, int64_t off, void *dst, size_t n)
{
    size_t got = 0;
    if (off < 0 || off >= f->size) return 0;
    while (got < n) {
        ssize_t r = pread(f->fd, (uint8_t *)dst + got, n - got, (off_t)(off + (int64_t)got));
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) lib_read_failed = true;
        if (r <= 0) break;
        got += (size_t)r;
    }
    return got;
}

bool lib_pread_all(const lib_file *f, int64_t off, void *dst, size_t n)
{
    return lib_pread(f, off, dst, n) == n;
}

uint8_t *lib_slurp(const char *path, size_t max, size_t *len)
{
    lib_file f;
    if (lib_fopen(&f, path) != CORE_OK) return NULL;
    uint8_t *p = NULL;
    if (f.size >= 0 && (uint64_t)f.size <= max) {
        size_t n = (size_t)f.size;
        p = lib_alloc(n + 1);
        if (p && !lib_pread_all(&f, 0, p, n)) { free(p); p = NULL; }
        if (p) { p[n] = 0; if (len) *len = n; }
    }
    lib_fclose(&f);
    return p;
}

int lib_write_atomic(const char *path, const void *data, size_t len)
{
    char tmp[CORE_PATH + 8], dir[CORE_PATH];
    if (strlen(path) >= CORE_PATH) return CORE_ERR_ARG;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return CORE_ERR_IO;
    const uint8_t *p = data;
    int err = CORE_OK;
    while (len) {
        ssize_t w = write(fd, p, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { err = errno == ENOSPC ? CORE_ERR_NOSPC : CORE_ERR_IO; break; }
        p += w;
        len -= (size_t)w;
    }
    if (err == CORE_OK && fsync(fd) != 0) err = errno == ENOSPC ? CORE_ERR_NOSPC : CORE_ERR_IO;
    if (close(fd) != 0 && err == CORE_OK) err = CORE_ERR_IO;
    if (err == CORE_OK && rename(tmp, path) != 0) err = CORE_ERR_IO;
    if (err != CORE_OK) { unlink(tmp); return err; }
    lib_scopy(dir, sizeof dir, path);
    char *s = strrchr(dir, '/');
    if (s) *(s == dir ? s + 1 : s) = 0;
    else lib_scopy(dir, sizeof dir, ".");
    int d = open(dir, O_RDONLY | O_CLOEXEC);
    if (d >= 0) { (void)fsync(d); close(d); }
    return CORE_OK;
}

uint32_t lib_crc32(uint32_t crc, const void *p, size_t n)
{
    static const uint32_t t[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c };
    const uint8_t *b = p;
    crc = ~crc;
    while (n--) {
        crc ^= *b++;
        crc = (crc >> 4) ^ t[crc & 15];
        crc = (crc >> 4) ^ t[crc & 15];
    }
    return ~crc;
}

uint64_t lib_hash64(const void *p, size_t n, uint64_t h)
{
    const uint8_t *b = p;
    while (n--) { h ^= *b++; h *= 1099511628211ull; }
    return h;
}

bool lib_join(char *dst, size_t cap, const char *dir, const char *name)
{
    size_t d = strlen(dir), n = strlen(name);
    while (d > 1 && dir[d - 1] == '/') d--;
    bool slash = !(d == 1 && dir[0] == '/');
    if (d + n + 2 > cap) return false;
    memcpy(dst, dir, d);
    if (slash) dst[d++] = '/';
    memcpy(dst + d, name, n + 1);
    return true;
}

void lib_buf_add(lib_buf *b, const void *p, size_t n)
{
    if (b->fail || !n) return;
    if (n > b->cap - b->len) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap - b->len < n) {
            if (cap > (size_t)64 << 20) { b->fail = true; return; }
            cap *= 2;
        }
        uint8_t *q = realloc(b->p, cap);
        if (!q) { b->fail = lib_read_failed = true; return; }
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->len, p, n);
    b->len += n;
}

void lib_buf_str(lib_buf *b, const char *s) { lib_buf_add(b, s, strlen(s)); }

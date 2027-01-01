/* eng_file.c - a file as a dec_io, with one 64 KiB buffer.
 * The kernel is told to fetch the next 512 KiB in the background, so a slow card delays the
 * decoder only when it falls more than that behind. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "eng_int.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* 64-bit file offsets everywhere: a 32-bit off_t would fail on big files */
_Static_assert(sizeof(off_t) == 8, "off_t must be 64 bit");

static int fill(eng_file *f, int64_t pos)
{
    size_t got = 0;
    ssize_t r;
    /* Start on a 4 KiB edge: cards read those faster, and a small step back stays inside. */
    int64_t at = pos & ~(int64_t)4095;
    f->buf_len = 0;
#ifdef __linux__
    if (at + ENG_FILE_AHEAD / 2 > f->ahead || at < f->ahead - 2 * ENG_FILE_AHEAD) {
        posix_fadvise(f->fd, (off_t)at, ENG_FILE_AHEAD, POSIX_FADV_WILLNEED);
        f->ahead = at + ENG_FILE_AHEAD;
    }
#endif
    while (got < ENG_FILE_BUF) {
        r = pread(f->fd, f->buf + got, ENG_FILE_BUF - got, (off_t)(at + (int64_t)got));
        if (r < 0) {
            if (errno == EINTR) continue;
            if (got > (size_t)(pos - at)) break;  /* give what is good; the error comes back next time */
            return CORE_ERR_IO;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    f->buf_pos = at;
    f->buf_len = got;
    return CORE_OK;
}

static int64_t f_read(void *ctx, void *dst, size_t n)
{
    eng_file *f = ctx;
    size_t have, off;
    if (!n) return 0;
    if (f->pos < f->buf_pos || f->pos >= f->buf_pos + (int64_t)f->buf_len) {
        int r;
        if (f->pos >= f->size) return 0;
        if ((r = fill(f, f->pos)) < 0) return r;
        /* The file is shorter than it was when opened: a card that went away. */
        if (f->pos >= f->buf_pos + (int64_t)f->buf_len) return CORE_ERR_IO;
    }
    off = (size_t)(f->pos - f->buf_pos);
    have = f->buf_len - off;
    if (n > have) n = have;
    memcpy(dst, f->buf + off, n);
    f->pos += (int64_t)n;
    return (int64_t)n;
}

static int f_seek(void *ctx, int64_t pos)
{
    eng_file *f = ctx;
    if (pos < 0) return CORE_ERR_ARG;
    f->pos = pos;
    return CORE_OK;
}

int eng_file_open(eng_file *f, const char *path, uint8_t *buf, dec_io *io)
{
    struct stat st;
    memset(f, 0, sizeof *f);
    memset(io, 0, sizeof *io);
    /* O_NONBLOCK: a named pipe with a music name must not hang us */
    f->fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (f->fd < 0) return errno == ENOENT || errno == ENOTDIR ? CORE_ERR_NOENT : CORE_ERR_IO;
    if (fstat(f->fd, &st) || !S_ISREG(st.st_mode)) {
        close(f->fd);
        f->fd = -1;
        return CORE_ERR_UNSUPP;
    }
    f->size = (int64_t)st.st_size;
    f->buf = buf;
    io->ctx = f;
    io->read = f_read;
    io->seek = f_seek;
    io->size = f->size;
    return CORE_OK;
}

void eng_file_close(eng_file *f)
{
    if (f->fd >= 0) close(f->fd);
    f->fd = -1;
}

void eng_file_ext(const char *path, char ext[8])
{
    const char *dot = strrchr(path, '.');
    int i = 0;
    ext[0] = 0;
    if (!dot || strchr(dot, '/')) return;
    for (dot++; *dot && i < 7; dot++, i++) ext[i] = (char)(*dot >= 'A' && *dot <= 'Z' ? *dot + 32 : *dot);
    ext[*dot ? 0 : i] = 0;  /* too long: not one of ours */
}

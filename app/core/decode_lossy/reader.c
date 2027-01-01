/* reader.c - windowed access to a dec_io. */
#include "dl.h"

void dec_rd_init(dl_rd *r, const dec_io *io)
{
    r->io = *io;
    r->pos = 0;
    r->iopos = 0;
    r->len = 0;
    r->err = 0;
}

static int64_t rd_some(dl_rd *r, uint8_t *dst, size_t n)
{
    int64_t got = r->io.read(r->io.ctx, dst, n);
    if (got < 0 || (uint64_t)got > n) {
        r->err = 1;
        return -1;
    }
    r->iopos += got;
    return got;
}

const uint8_t *dec_rd_at(dl_rd *r, int64_t off, size_t want, size_t *avail)
{
    *avail = 0;
    if (off < 0 || want > DL_RD_CAP) return NULL;
    if (off >= r->pos && off + (int64_t)want <= r->pos + (int64_t)r->len) {
        *avail = (size_t)(r->pos + (int64_t)r->len - off);
        return r->buf + (off - r->pos);
    }
    if (off >= r->pos && off <= r->pos + (int64_t)r->len) { /* keep the tail */
        size_t keep = (size_t)(r->pos + (int64_t)r->len - off);
        memmove(r->buf, r->buf + (off - r->pos), keep);
        r->len = keep;
    } else {
        r->len = 0;
    }
    r->pos = off;

    int64_t next = off + (int64_t)r->len;
    if (r->iopos != next) {
        if (r->io.seek) {
            if (r->io.seek(r->io.ctx, next) < 0) {
                r->err = 1;
                r->len = 0;
                return NULL;
            }
            r->iopos = next;
        } else {
            if (r->iopos > next) { /* a stream cannot go back */
                r->len = 0;
                return NULL;
            }
            while (r->iopos < next) { /* skip forward; r->len is 0 here */
                int64_t left = next - r->iopos;
                if (rd_some(r, r->buf, left > (int64_t)DL_RD_CAP ? DL_RD_CAP : (size_t)left) <= 0) return NULL;
            }
        }
    }
    while (r->len < want) {
        int64_t got = rd_some(r, r->buf + r->len, DL_RD_CAP - r->len);
        if (got <= 0) break;
        r->len += (size_t)got;
    }
    *avail = r->len;
    return r->len ? r->buf : NULL;
}

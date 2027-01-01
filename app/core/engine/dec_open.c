/* dec_open.c - finds the decoder for a file: by content first, the extension only breaks ties. */
#include "eng_int.h"

#include <string.h>

#define MAX_DECODERS 32

static int read_at(const dec_io *io, int64_t pos, uint8_t *dst, size_t n)
{
    if (io->seek) { int r = io->seek(io->ctx, pos); if (r < 0) return r; }
    return (int)dec_io_full(io, dst, n);
}

int dec_open(decoder *d, const dec_io *io, const char *ext)
{
    uint8_t head[4096];
    int i, got;
    memset(d, 0, sizeof *d);
    if (!io || !io->read) return CORE_ERR_ARG;
    if (io->seek) {
        int64_t at = 0;
        got = read_at(io, 0, head, sizeof head);
        /* Step over ID3v2 tags to see the real start. A cover picture can make them big. */
        for (i = 0; i < 4 && got >= 10 && !memcmp(head, "ID3", 3); i++) {
            if ((head[6] | head[7] | head[8] | head[9]) & 0x80) break;
            at += 10 + (((int64_t)head[6] << 21) | (head[7] << 14) | (head[8] << 7) | head[9]);
            if (head[5] & 0x10) at += 10;
            if (io->size >= 0 && at >= io->size) break;
            got = read_at(io, at, head, sizeof head);
        }
        if (got < 0) return got;
    } else {
        got = 0;  /* a stream cannot be read twice: only the extension can tell */
    }
    return eng_dec_open_head(d, io, ext, head, (size_t)got);
}

int eng_dec_open_head(decoder *d, const dec_io *io, const char *ext, const uint8_t *head, size_t got)
{
    const dec_ops *const *const tables[3] = { dec_lossless, dec_lossy, dec_dsd };
    const dec_ops *ops[MAX_DECODERS];
    int score[MAX_DECODERS], n = 0, i, t, err = CORE_ERR_UNSUPP;
    memset(d, 0, sizeof *d);
    if (!ext) ext = "";
    for (t = 0; t < 3; t++)
        for (i = 0; tables[t][i] && n < MAX_DECODERS; i++) {
            int s = tables[t][i]->probe(head, got, ext);
            if (s > 0) { ops[n] = tables[t][i]; score[n++] = s; }
        }
    while (n > 0) {
        int best = 0, r;
        for (i = 1; i < n; i++) if (score[i] > score[best]) best = i;
        if (io->seek && (r = io->seek(io->ctx, 0)) < 0) return r;
        memset(&d->info, 0, sizeof d->info);
        d->state = NULL;
        r = ops[best]->open(io, &d->state, &d->info);
        if (r >= 0) {
            const core_format *f = &d->info.fmt;
            /* One check for all decoders, so that nobody after this has to doubt it. */
            uint32_t lo = f->sample == SAMPLE_DSD8 ? 1000000u : 1000u, hi = f->sample == SAMPLE_DSD8 ? 50000000u : 1536000u;
            if (f->channels >= 1 && f->channels <= 8 && f->rate >= lo && f->rate <= hi) {
                d->ops = ops[best];
                return CORE_OK;
            }
            ops[best]->close(d->state);
            r = CORE_ERR_UNSUPP;
        }
        if (r != CORE_ERR_UNSUPP) err = r;  /* "damaged" says more than "not mine" */
        if (r == CORE_ERR_IO || r == CORE_ERR_NOMEM) break;
        ops[best] = ops[n - 1];
        score[best] = score[n - 1];
        n--;
        if (!io->seek) break;  /* the bytes are gone */
    }
    memset(d, 0, sizeof *d);
    return err;
}

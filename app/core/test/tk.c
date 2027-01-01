/* tk.c - see tk.h */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "tk.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

int tk_fails, tk_checks;

uint8_t *tk_load(const char *path, size_t *size, size_t max)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    uint8_t *p = NULL;
    *size = 0;
    if (!f) return NULL;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 0 && (uint64_t)st.st_size <= max) {
        size_t n = (size_t)st.st_size;
        p = malloc(n ? n : 1);
        if (p && fread(p, 1, n, f) != n) { free(p); p = NULL; }
        if (p) *size = n;
    }
    fclose(f);
    return p;
}

int tk_save(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int bad = size && fwrite(data, 1, size, f) != size;
    if (fclose(f)) bad = 1;
    return bad ? -1 : 0;
}

const char *tk_ext(const char *path, char out[8])
{
    const char *dot = strrchr(path, '.');
    int i = 0;
    if (dot && !strchr(dot, '/'))
        for (dot++; dot[i] && i < 7; i++)
            out[i] = (char)(dot[i] >= 'A' && dot[i] <= 'Z' ? dot[i] + 32 : dot[i]);
    out[i] = 0;
    return out;
}

void tk_join(char *out, size_t cap, const char *a, const char *b)
{
    if ((size_t)snprintf(out, cap, "%s/%s", a, b) >= cap) {
        fprintf(stderr, "path too long: %s/%s\n", a, b);
        exit(2);
    }
}

uint32_t tk_rand(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9e3779b9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}

static int64_t mem_read(void *ctx, void *dst, size_t n)
{
    tk_mem *m = ctx;
    if (m->fail_after && ++m->reads > m->fail_after) return CORE_ERR_IO;
    size_t left = m->size - m->pos;
    if (m->chunk && n) {
        size_t k = 1 + tk_rand(&m->rnd) % m->chunk;
        if (n > k) n = k;
    }
    if (n > left) n = left;
    if (n) memcpy(dst, m->data + m->pos, n);
    m->pos += n;
    return (int64_t)n;
}

static int mem_seek(void *ctx, int64_t pos)
{
    tk_mem *m = ctx;
    if (pos < 0) return CORE_ERR_ARG;
    m->pos = (uint64_t)pos > m->size ? m->size : (size_t)pos;
    return CORE_OK;
}

dec_io tk_mem_io(tk_mem *m, const uint8_t *data, size_t size)
{
    memset(m, 0, sizeof *m);
    m->data = data;
    m->size = size;
    m->rnd = 1;
    return (dec_io){ m, mem_read, mem_seek, (int64_t)size };
}

static int64_t file_read(void *ctx, void *dst, size_t n)
{
    size_t r = fread(dst, 1, n, ctx);
    return r == 0 && ferror((FILE *)ctx) ? CORE_ERR_IO : (int64_t)r;
}

static int file_seek(void *ctx, int64_t pos)
{
    return pos < 0 || fseeko(ctx, (off_t)pos, SEEK_SET) ? CORE_ERR_IO : CORE_OK;
}

int tk_file_io(dec_io *io, const char *path)
{
    struct stat st;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) { fclose(f); return -1; }
    *io = (dec_io){ f, file_read, file_seek, (int64_t)st.st_size };
    return 0;
}

void tk_file_io_close(dec_io *io)
{
    if (io->ctx) fclose(io->ctx);
    io->ctx = NULL;
}

static void le(uint8_t *p, uint32_t v, int n)
{
    for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static int wav_header(tk_wav *w)
{
    uint8_t h[44];
    uint32_t bps = (uint32_t)(w->bits / 8 * w->channels);
    memcpy(h, "RIFF", 4);     le(h + 4, 36 + w->bytes, 4);
    memcpy(h + 8, "WAVEfmt ", 8); le(h + 16, 16, 4); le(h + 20, 1, 2);
    le(h + 22, (uint32_t)w->channels, 2); le(h + 24, w->rate, 4);
    le(h + 28, w->rate * bps, 4); le(h + 32, bps, 2); le(h + 34, (uint32_t)w->bits, 2);
    memcpy(h + 36, "data", 4); le(h + 40, w->bytes, 4);
    return fwrite(h, 1, 44, w->f) == 44 ? 0 : -1;
}

int tk_wav_open(tk_wav *w, const char *path, uint32_t rate, int channels, int bits)
{
    *w = (tk_wav){ fopen(path, "wb"), 0, rate, channels, bits == 16 ? 16 : 32 };
    return w->f ? wav_header(w) : -1;
}

int tk_wav_write(tk_wav *w, const int32_t *frames, int n)
{
    int width = w->bits / 8;
    for (int i = 0; i < n * w->channels; i++) {
        uint8_t b[4];
        le(b, (uint32_t)frames[i] >> (32 - w->bits), width);
        if (fwrite(b, 1, (size_t)width, w->f) != (size_t)width) return -1;
        w->bytes += (uint32_t)width;
    }
    return 0;
}

int tk_wav_close(tk_wav *w)
{
    if (!w->f) return -1;
    int bad = fseek(w->f, 0, SEEK_SET) || wav_header(w);
    if (fclose(w->f)) bad = 1;
    w->f = NULL;
    return bad ? -1 : 0;
}

double tk_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

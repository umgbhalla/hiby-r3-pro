/* dsd_tool.c - measurements, host or device. No sound is made.
 *   dsd_tool bench             time the converter on 10 s of DSD for every rate
 *   dsd_tool decode FILE       read a DSF/DFF, convert to 88.2 kHz, discard, time it (check L3)
 *   dsd_tool dop OUT.raw       10 s of 1 kHz DSD64 at -40 dB as DoP, S24_LE 176400 (check D2) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dsd.h"
#include "dsd_mod.h"

static double now(clockid_t id)
{
    struct timespec t;
    clock_gettime(id, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static int64_t file_read(void *ctx, void *dst, size_t n)
{
    size_t r = fread(dst, 1, n, ctx);
    return r == 0 && ferror((FILE *)ctx) ? -1 : (int64_t)r;
}
static int file_seek(void *ctx, int64_t pos) { return fseeko(ctx, (off_t)pos, SEEK_SET) ? -1 : 0; }

#define FRAMES 16384
static uint8_t in[FRAMES * 2];
static int32_t out[FRAMES * 2];

static int bench(void)
{
    static const uint32_t dsd[] = { 2822400, 5644800, 11289600 }, pcm[] = { 44100, 88200, 176400 };
    uint32_t s = 1;
    for (int i = 0; i < FRAMES * 2; i++) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; in[i] = (uint8_t)s; }
    for (int r = 0; r < 3; r++) for (int p = 0; p < 3; p++) {
        dsd2pcm *c = dsd2pcm_new(dsd[r], pcm[p]);
        if (!c) return 1;
        int blocks = (int)(10 * (dsd[r] / 8) / FRAMES);
        double t = now(CLOCK_PROCESS_CPUTIME_ID);
        int64_t check = 0;
        for (int i = 0; i < blocks; i++) {
            if (dsd2pcm_run(c, in, FRAMES, out, FRAMES) < 0) return 1;
            check += out[0];
        }
        t = now(CLOCK_PROCESS_CPUTIME_ID) - t;
        double audio = (double)blocks * FRAMES / (dsd[r] / 8);
        printf("DSD %-9u to %-7u %.3f s CPU for %.1f s of sound: %.2f%% (%lld)\n",
               dsd[r], pcm[p], t, audio, 100 * t / audio, (long long)(check & 1));
        dsd2pcm_free(c);
    }
    return 0;
}

static int decode(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    dec_io io = { f, file_read, file_seek, -1 };
    if (!fseeko(f, 0, SEEK_END)) io.size = (int64_t)ftello(f);
    uint8_t head[4096];
    rewind(f);
    size_t n = fread(head, 1, sizeof head, f);
    rewind(f);
    const dec_ops *ops = NULL;
    for (int i = 0; dec_dsd[i] && !ops; i++)
        if (dec_dsd[i]->probe(head, n, "") > 50) ops = dec_dsd[i];
    void *s;
    dec_info info;
    int e = ops ? ops->open(&io, &s, &info) : CORE_ERR_UNSUPP;
    if (e < 0) { printf("%s: %s\n", path, core_strerror(e)); fclose(f); return 1; }
    dsd2pcm *c = dsd2pcm_new(info.fmt.rate, 88200);
    if (!c) return 1;
    int step = (int)(info.fmt.rate / 8 / 88200);
    double t = now(CLOCK_MONOTONIC), cpu = now(CLOCK_PROCESS_CPUTIME_ID);
    int64_t frames = 0;
    int r;
    while ((r = ops->read(s, in, FRAMES)) > 0) {
        frames += r;
        int pad = (step - r % step) % step; /* only the last block needs it */
        memset(in + 2 * r, DSD_IDLE, (size_t)pad * 2);
        if (dsd2pcm_run(c, in, r + pad, out, FRAMES) < 0) return 1;
    }
    t = now(CLOCK_MONOTONIC) - t;
    cpu = now(CLOCK_PROCESS_CPUTIME_ID) - cpu;
    double audio = (double)frames / (info.fmt.rate / 8);
    printf("%s: DSD %u, %.1f s of sound, %.2f s CPU (%.1f%%), %.2f s wall%s\n", path, info.fmt.rate,
           audio, cpu, audio > 0 ? 100 * cpu / audio : 0, t, r < 0 ? ", read error" : "");
    dsd2pcm_free(c);
    ops->close(s);
    fclose(f);
    return r < 0;
}

static int dop(const char *path)
{
    enum { N = 2822400 / 8 * 10 };
    uint8_t *d = malloc((size_t)N * 2);
    int32_t *p = malloc((size_t)N * sizeof *p);
    FILE *f = fopen(path, "wb");
    if (!d || !p || !f) { perror(path); return 1; }
    dsd_mod_sine(d, 2, N, 2822400, 1000, 0.01);
    for (int i = 0; i < N; i++) d[2 * i + 1] = d[2 * i];
    unsigned phase = 0;
    int frames = dsd_pack_dop(d, N, p, &phase);
    for (int i = 0; i < frames * 2; i++) { /* S24_LE: 24 bits in the low part of 32 */
        uint32_t v = (uint32_t)p[i] >> 8;
        uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), 0 };
        if (fwrite(b, 1, 4, f) != 4) { perror(path); return 1; }
    }
    if (fclose(f)) { perror(path); return 1; }
    printf("%s: %d frames, S24_LE stereo 176400 Hz\n", path, frames);
    free(d);
    free(p);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "bench")) return bench();
    if (argc == 3 && !strcmp(argv[1], "decode")) return decode(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "dop")) return dop(argv[2]);
    fprintf(stderr, "usage: dsd_tool bench | decode FILE | dop OUT.raw\n");
    return 2;
}

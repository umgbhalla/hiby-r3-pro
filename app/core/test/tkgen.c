/* tkgen.c - test data that ffmpeg cannot make. Owner: core-testkit.
 *   tkgen samples DIR                  known-sample WAV files
 *   tkgen dsd DIR                      DSF and DFF with their expected bytes
 *   tkgen trunc IN OUT PERMILLE        the first part of a file
 *   tkgen corrupt IN OUT SEED N [SKIP] N bytes overwritten, none of the first SKIP */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void die(const char *m) { fprintf(stderr, "tkgen: %s\n", m); exit(1); }

static FILE *create(const char *dir, const char *name)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) die(p);
    return f;
}

static void le(FILE *f, uint64_t v, int n) { for (int i = 0; i < n; i++) fputc((int)(v >> (8 * i)) & 255, f); }
static void be(FILE *f, uint64_t v, int n) { for (int i = n - 1; i >= 0; i--) fputc((int)(v >> (8 * i)) & 255, f); }
static void tag(FILE *f, const char *t) { fwrite(t, 1, 4, f); }
static void done(FILE *f) { if (ferror(f) || fclose(f)) die("write failed"); }

static void wav(const char *dir, const char *name, int bits, int channels, uint32_t frames,
                int32_t (*sample)(uint32_t, int))
{
    FILE *f = create(dir, name);
    uint32_t width = (uint32_t)(bits / 8), data = frames * width * (uint32_t)channels;
    tag(f, "RIFF"); le(f, 36 + data, 4); tag(f, "WAVE"); tag(f, "fmt "); le(f, 16, 4); le(f, 1, 2);
    le(f, (uint32_t)channels, 2); le(f, 44100, 4); le(f, 44100 * width * (uint32_t)channels, 4);
    le(f, width * (uint32_t)channels, 2); le(f, (uint32_t)bits, 2); tag(f, "data"); le(f, data, 4);
    for (uint32_t i = 0; i < frames; i++)
        for (int c = 0; c < channels; c++)
            le(f, (uint32_t)sample(i, c), (int)width);
    done(f);
}

/* every 16-bit value once on each side */
static int32_t ramp16(uint32_t i, int c) { return (int16_t)(c ? 32767 - i : i - 32768); }

static int32_t edge(uint32_t i, int bits)
{
    int64_t max = (1LL << (bits - 1)) - 1;
    static const int pick[8] = { 0, 1, -1, 2, -2, 3, -3, 4 };
    if (i % 64 < 8) {
        int64_t v[8] = { max, -max - 1, max - 1, -max, 0, 1, -1, max / 2 };
        return (int32_t)v[i % 8];
    }
    uint32_t h = i * 2654435761u;
    return i % 64 < 16 ? pick[i % 8] : (int32_t)h >> (32 - bits);
}
static int32_t edge16(uint32_t i, int c) { return edge(i + (uint32_t)c * 7, 16); }
static int32_t edge24(uint32_t i, int c) { return edge(i + (uint32_t)c * 7, 24); }
static int32_t edge32(uint32_t i, int c) { return edge(i + (uint32_t)c * 7, 32); }

/* second order sigma-delta, 1 kHz at half scale. Bytes are MSB-first, oldest in the top bit. */
static void dsd_tone(uint8_t *out, size_t bytes, int ch)
{
    double i1 = 0, i2 = 0, y = 1, c = 1, s = 0;
    const double step = 2 * 3.14159265358979323846 * (ch ? 1500.0 : 1000.0) / 2822400.0;
    const double cs = 1 - step * step / 2, sn = step - step * step * step / 6;
    for (size_t i = 0; i < bytes; i++) {
        unsigned v = 0;
        for (int b = 0; b < 8; b++) {
            double x = 0.5 * s, nc = c * cs - s * sn;
            s = s * cs + c * sn; c = nc;
            i1 += x - y; i2 += i1 - y;
            y = i2 >= 0 ? 1 : -1;
            v = v << 1 | (y > 0);
        }
        out[i] = (uint8_t)v;
    }
}

static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0xf0) >> 4 | (v & 0x0f) << 4);
    v = (uint8_t)((v & 0xcc) >> 2 | (v & 0x33) << 2);
    return (uint8_t)((v & 0xaa) >> 1 | (v & 0x55) << 1);
}

static void dsd(const char *dir)
{
    enum { BLOCK = 4096, BLOCKS = 35, N = BLOCK * BLOCKS };  /* 0.4 s of DSD64 */
    uint8_t *ch[2] = { malloc(N), malloc(N) };
    if (!ch[0] || !ch[1]) die("no memory");
    dsd_tone(ch[0], N, 0);
    dsd_tone(ch[1], N, 1);

    FILE *f = create(dir, "tone.dsdref");  /* interleaved, as a decoder must give it */
    for (size_t i = 0; i < N; i++) { fputc(ch[0][i], f); fputc(ch[1][i], f); }
    done(f);

    f = create(dir, "tone.dsf");
    uint64_t data = 2ull * N;
    tag(f, "DSD "); le(f, 28, 8); le(f, 28 + 52 + 12 + data, 8); le(f, 0, 8);
    tag(f, "fmt "); le(f, 52, 8); le(f, 1, 4); le(f, 0, 4); le(f, 2, 4); le(f, 2, 4);
    le(f, 2822400, 4); le(f, 1, 4); le(f, 8ull * N, 8); le(f, BLOCK, 4); le(f, 0, 4);
    tag(f, "data"); le(f, 12 + data, 8);
    for (int b = 0; b < BLOCKS; b++)
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < BLOCK; i++) fputc(reverse(ch[c][b * BLOCK + i]), f);
    done(f);

    f = create(dir, "tone.dff");
    uint64_t prop = 4 + (12 + 4) + (12 + 10) + (12 + 20);
    tag(f, "FRM8"); be(f, 4 + (12 + 4) + (12 + prop) + (12 + data), 8); tag(f, "DSD ");
    tag(f, "FVER"); be(f, 4, 8); be(f, 0x01050000, 4);
    tag(f, "PROP"); be(f, prop, 8); tag(f, "SND ");
    tag(f, "FS  "); be(f, 4, 8); be(f, 2822400, 4);
    tag(f, "CHNL"); be(f, 10, 8); be(f, 2, 2); tag(f, "SLFT"); tag(f, "SRGT");
    tag(f, "CMPR"); be(f, 20, 8); tag(f, "DSD "); fputc(14, f); fwrite("not compressed", 1, 14, f); fputc(0, f);
    tag(f, "DSD "); be(f, data, 8);
    for (size_t i = 0; i < N; i++) { fputc(ch[0][i], f); fputc(ch[1][i], f); }
    done(f);
    free(ch[0]);
    free(ch[1]);
}

static uint8_t *load(const char *p, long *n)
{
    FILE *f = fopen(p, "rb");
    if (!f || fseek(f, 0, SEEK_END) || (*n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) die(p);
    uint8_t *d = malloc(*n ? (size_t)*n : 1);
    if (!d || fread(d, 1, (size_t)*n, f) != (size_t)*n) die(p);
    fclose(f);
    return d;
}

static void save(const char *p, const uint8_t *d, long n)
{
    FILE *f = fopen(p, "wb");
    if (!f || fwrite(d, 1, (size_t)n, f) != (size_t)n) die(p);
    done(f);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "samples")) {
        wav(argv[2], "ramp16.wav", 16, 2, 65536, ramp16);
        wav(argv[2], "edge16.wav", 16, 2, 20000, edge16);
        wav(argv[2], "edge24.wav", 24, 2, 20000, edge24);
        wav(argv[2], "edge32.wav", 32, 2, 20000, edge32);
        wav(argv[2], "one.wav", 16, 2, 1, edge16);
        wav(argv[2], "two_mono.wav", 16, 1, 2, edge16);
        wav(argv[2], "empty.wav", 16, 2, 0, edge16);
        wav(argv[2], "tiny.wav", 16, 2, 20, edge16);   /* smallest block ffmpeg's FLAC takes */
    } else if (argc == 3 && !strcmp(argv[1], "dsd")) {
        dsd(argv[2]);
    } else if (argc == 5 && !strcmp(argv[1], "trunc")) {
        long n;
        uint8_t *d = load(argv[2], &n);
        save(argv[3], d, (long)((long long)n * atoi(argv[4]) / 1000));
        free(d);
    } else if ((argc == 6 || argc == 7) && !strcmp(argv[1], "corrupt")) {
        long n, skip = argc == 7 ? atol(argv[6]) : 0;
        uint8_t *d = load(argv[2], &n);
        uint32_t x = (uint32_t)atoi(argv[4]) * 2654435761u + 1;
        for (int i = 0; i < atoi(argv[5]) && n > skip; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            long at = skip + (long)(x % (uint32_t)(n - skip));
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            d[at] = (uint8_t)x;
        }
        save(argv[3], d, n);
        free(d);
    } else {
        die("usage: samples DIR | dsd DIR | trunc IN OUT PERMILLE | corrupt IN OUT SEED N [SKIP]");
    }
    return 0;
}

/* fuzz_library.c - damaged copies of every test file through every parser, under the sanitizers.
 * A mutation fuzzer with a fixed seed, not coverage guided. Usage: fuzz_library <dir> [iterations] */
#include "lib_index.h"
#include "dsd.h"

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

int dsd_iso_tracks(const dec_io *io, dsd_iso_track *out, int max, char album[CORE_TEXT])
{
    (void)io; (void)out; (void)max; (void)album;
    return CORE_ERR_UNSUPP;
}

static char files[256][CORE_PATH];
static int nfiles;

static void collect(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char p[CORE_PATH];
        struct stat st;
        if (e->d_name[0] == '.' || !lib_join(p, sizeof p, dir, e->d_name) || stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) collect(p);
        else if (nfiles < 256 && st.st_size < 600000 && st.st_size > 0) memcpy(files[nfiles++], p, sizeof p);
    }
    closedir(d);
}

static uint64_t rng = 88172645463325252ull;
static uint32_t rnd(uint32_t n)
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return n ? (uint32_t)(rng % n) : 0;
}

static size_t mutate(uint8_t *p, size_t n, size_t cap)
{
    static const uint32_t nasty[] = {0, 1, 2, 7, 8, 0x7F, 0x80, 0xFF, 0x7FFF, 0xFFFF, 0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu, 0xFFFFFFF0u};
    int k = 1 + (int)rnd(8);
    while (k--) {
        /* headers are at the front and the back; aim there half of the time */
        size_t w = n < 256 || rnd(2) ? rnd((uint32_t)n) : rnd(2) ? rnd(200) : n - 1 - rnd(200);
        switch (rnd(5)) {
        case 0: p[w] ^= (uint8_t)(1u << rnd(8)); break;
        case 1: p[w] = (uint8_t)rnd(256); break;
        case 2: {
            uint32_t v = nasty[rnd(14)];
            bool big = rnd(2);
            for (size_t i = 0; i < 4 && w + i < n; i++) p[w + i] = (uint8_t)(v >> (8 * (big ? 3 - i : i)));
            break;
        }
        case 3: n = w + 1; break;
        case 4: {
            size_t len = 1 + rnd(64);
            if (len > n - w) len = n - w;
            if (len > cap - n) len = cap - n;
            memmove(p + w + len, p + w, n - w);
            n += len;
            break;
        }
        }
        if (!n) n = 1;
    }
    return n;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    long iters = argc > 2 ? atol(argv[2]) : 3000;
    collect(argv[1]);
    char tmp[CORE_PATH + 32];
    uint16_t *px = malloc(240 * 240 * 2);
    uint8_t *buf = malloc(700000);
    lib_cue *cue = malloc(sizeof *cue);
    lib_m3u_entry *me = malloc(sizeof *me);
    long parsed = 0, pictures = 0;
    for (long i = 0; i < iters; i++) {
        static int pic[32], npic;
        if (!npic)
            for (int k = 0; k < nfiles && npic < 32; k++) {
                const char *x = lib_ext(files[k]);
                if (lib_ieq(x, "jpg") || lib_ieq(x, "png") || lib_ieq(x, "bmp")) pic[npic++] = k;
            }
        const char *src = files[npic && rnd(3) == 0 ? (uint32_t)pic[rnd((uint32_t)npic)] : rnd((uint32_t)nfiles)];
        size_t n = 0;
        uint8_t *orig = lib_slurp(src, 600000, &n);
        if (!orig) continue;
        memcpy(buf, orig, n);
        free(orig);
        n = mutate(buf, n, 699999);
        snprintf(tmp, sizeof tmp, "%s/fuzz.%s", argv[1], lib_ext(src));
        FILE *f = fopen(tmp, "wb");
        if (!f) return 1;
        fwrite(buf, 1, n, f);
        fclose(f);
        lib_meta m;
        if (lib_meta_read(tmp, &m, LIB_WANT_TEXT) == CORE_OK) parsed++;
        lib_meta_free(&m);
        /* the same bytes as a picture, as a sheet and as a list */
        uint8_t *exact = malloc(n + 1);
        memcpy(exact, buf, n);
        if (lib_image(exact, n, 56, px) == CORE_OK) pictures++;
        exact[n] = 0;
        char *text = lib_load_text(tmp, 700000);
        if (text) {
            (void)lib_cue_parse(text, cue);
            const char *cur = text;
            for (int k = 0; k < 100 && lib_m3u_next(&cur, "/mnt/sd_0/x", me); k++) {}
            free(text);
        }
        free(exact);
        unlink(tmp);
    }
    printf("fuzz_library: %ld runs over %d seed files, %ld parsed as audio, %ld as pictures, no sanitizer report\n",
           iters, nfiles, parsed, pictures);
    free(px); free(buf); free(cue); free(me);
    return 0;
}

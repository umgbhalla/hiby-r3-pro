/* test_settings.c - the settings file: defaults, damage, limits, and a power cut at any byte. */
#include "fake.h"

#include <pthread.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char dir[64] = "/tmp/core_cfg_XXXXXX", file[96], tmp[96];

static void put(const char *text, size_t n)
{
    FILE *f = fopen(file, "wb");
    if (!f) exit(2);
    fwrite(text, 1, n, f);
    fclose(f);
}

static size_t get(char *b, size_t cap)
{
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    size_t n = fread(b, 1, cap - 1, f);
    fclose(f);
    b[n] = 0;
    return n;
}

static int in_range(void)
{
    for (int i = 0; i < CFG_COUNT; i++) {
        const cfg_info *c = cfg_describe((cfg_id)i);
        int32_t v = cfg_get((cfg_id)i);
        if (v < c->min || v > c->max) return 0;
    }
    return cfg_get(CFG_VOLUME) <= cfg_get(CFG_VOLUME_BOOT_MAX) && cfg_get(CFG_LINEOUT) == 0;
}

static void *writer(void *arg)
{
    for (int i = 0; i < 20000; i++) cfg_set(CFG_EQ_B0, (int32_t)(i % 100) * (arg ? 1 : -1));
    return NULL;
}

/* Takes the place of the C library's: a flash that can be slow. */
static atomic_int flash_us, flash_busy;
int fsync(int fd)
{
    (void)fd;
    flash_busy = 1;
    usleep((useconds_t)flash_us);
    flash_busy = 0;
    return 0;
}
static void *flusher(void *arg) { cfg_flush(1); return arg; }

int main(void)
{
    static char b[20000], good[9000];
    if (!mkdtemp(dir)) return 2;
    snprintf(file, sizeof file, "%s/settings.txt", dir);
    snprintf(tmp, sizeof tmp, "%s/settings.txt.new", dir);

    CHECK_INT(cfg_get(CFG_VOLUME), 0);                  /* before init: silent */
    CHECK_INT(cfg_init(NULL), CORE_ERR_ARG);
    CHECK_INT(cfg_init("/no/such/folder"), CORE_OK);    /* defaults, and we still run */
    CHECK_INT(cfg_get(CFG_VOLUME), 15);
    cfg_set(CFG_GAPLESS, 0);
    CHECK_INT(cfg_flush(1), CORE_ERR_IO);
    CHECK_INT(cfg_flush(0), CORE_OK);                   /* waits before the next try */

    CHECK_INT(cfg_init(dir), CORE_OK);
    CHECK_INT(cfg_get(CFG_GAPLESS), 1);
    CHECK_INT(cfg_flush(1), CORE_OK);
    CHECK_INT(access(file, F_OK), -1);                  /* nothing changed, nothing written */
    CHECK(cfg_describe((cfg_id)CFG_COUNT) == NULL && cfg_describe((cfg_id)-1) == NULL);
    CHECK_INT(cfg_get((cfg_id)999), 0);
    CHECK_INT(cfg_set((cfg_id)999, 5), 0);
    CHECK_INT(cfg_set(CFG_VOLUME, 1000), 100);
    CHECK_INT(cfg_set(CFG_BALANCE, INT32_MIN), -10);

    /* save, read again. Loud is cut at the next start, line out is off. */
    cfg_set(CFG_LINEOUT, 1);
    cfg_set(CFG_EQ_B3, -35);
    CHECK_INT(cfg_flush(0), CORE_OK);
    CHECK_INT(access(file, F_OK), -1);                  /* not yet: 2 s */
    CHECK(svc_cfg_wait() > 1000);
    usleep(2100000);
    CHECK_INT(svc_cfg_wait(), 0);
    CHECK_INT(cfg_flush(0), CORE_OK);
    CHECK_INT(access(file, F_OK), 0);
    CHECK_INT(access(tmp, F_OK), -1);
    CHECK_INT(svc_cfg_wait(), -1);
    CHECK_INT(cfg_init(dir), CORE_OK);
    CHECK_INT(cfg_get(CFG_EQ_B3), -35);
    CHECK_INT(cfg_get(CFG_BALANCE), -10);
    CHECK_INT(cfg_get(CFG_VOLUME), 30);
    CHECK_INT(cfg_get(CFG_LINEOUT), 0);
    CHECK_INT(svc_cfg_wait(), -1);                      /* the cut alone writes nothing */

    /* boot limit 100, but the user's own highest volume is 40 */
    put("volume=90\nvolume_boot_max=100\nvolume_max=40\n", 44);
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_VOLUME), 40);

    /* by hand: spaces, rubbish, unknown lines */
    const char *hand = "# mine\r\nvolume=12\nfuture_thing=7\ngapless=yes\nbalance=99999999999999999999\nshuffle=1x\n=3\nnonsense\nrepeat=2";
    put(hand, strlen(hand));
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_VOLUME), 12);
    CHECK_INT(cfg_get(CFG_GAPLESS), 1);
    CHECK_INT(cfg_get(CFG_SHUFFLE), 0);
    CHECK_INT(cfg_get(CFG_BALANCE), 10);
    CHECK_INT(cfg_get(CFG_REPEAT), 2);
    cfg_set(CFG_REPEAT, 1);
    CHECK_INT(cfg_flush(1), CORE_OK);
    get(b, sizeof b);
    CHECK(strstr(b, "future_thing=7\n") && strstr(b, "# mine\n") && strstr(b, "nonsense\n") && strstr(b, "repeat=1\n"));
    CHECK(!strstr(b, "gapless=yes"));
    struct stat st;
    CHECK(!stat(file, &st) && (st.st_mode & 0777) == 0600);

    /* any single byte changed, or the file cut anywhere: defaults or the same values, never others */
    size_t n = get(good, sizeof good);
    cfg_init(dir);
    int32_t want[CFG_COUNT];
    for (int i = 0; i < CFG_COUNT; i++) want[i] = cfg_get((cfg_id)i);
    int kept = 0, reset = 0, other = 0;
    for (size_t i = 0; i < n * 2; i++) {
        memcpy(b, good, n);
        size_t len = n;
        if (i < n) b[i] ^= (char)(1 << (i % 7)); else len = i - n;
        put(b, len);
        CHECK_INT(cfg_init(dir), CORE_OK);
        int same = 1, def = 1;
        for (int k = 0; k < CFG_COUNT; k++) {
            same &= cfg_get((cfg_id)k) == want[k];
            def &= cfg_get((cfg_id)k) == cfg_describe((cfg_id)k)->def;
        }
        if (same) kept++; else if (def) reset++; else other++;
        CHECK(in_range());
    }
    printf("  damage: %d kept, %d back to defaults, %d other\n", kept, reset, other);
    /* "other" can only come from damage to the sum line itself, which then reads as a hand-made file */
    CHECK(other <= 30);

    /* sizes and NUL bytes */
    memset(b, 'x', sizeof b);
    put(b, 9000);
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_VOLUME), 15);
    put("volume=20\n\0\0\0", 14);
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_VOLUME), 15);
    for (int i = 0; i < 8000; i++) b[i] = i % 40 == 39 ? '\n' : 'k';
    put(b, 8000);                                       /* more unknown lines than we can keep */
    cfg_init(dir);
    cfg_set(CFG_SHUFFLE, 1);
    CHECK_INT(cfg_flush(1), CORE_OK);
    CHECK(get(b, sizeof b) <= 8192);
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_SHUFFLE), 1);

    /* random files */
    srand(7);
    for (int i = 0; i < 20000; i++) {
        size_t len = (size_t)(rand() % 300), at = (size_t)rand() % n;
        for (size_t k = 0; k < len; k++) b[k] = (char)(rand() % 3 ? good[(at + k) % n] : rand());
        put(b, len);
        cfg_init(dir);
        if (!in_range()) { CHECK(!"out of range"); break; }
    }
    checks += 20000;

    /* leftovers of a power cut during the save */
    put(good, n);
    FILE *f = fopen(tmp, "w");
    if (f) { fputs("half", f); fclose(f); }
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_REPEAT), 1);
    cfg_set(CFG_REPEAT, 0);
    CHECK_INT(cfg_flush(1), CORE_OK);
    /* a folder we may not write to: the old file stays whole */
    chmod(dir, 0500);
    cfg_set(CFG_REPEAT, 2);
    if (geteuid()) CHECK_INT(cfg_flush(1), CORE_ERR_IO);
    chmod(dir, 0700);
    get(b, sizeof b);
    CHECK(strstr(b, "repeat=0\n") != NULL);

    /* While one thread writes to slow flash, the services loop asks how long to wait. It must not stand still. */
    {
        pthread_t w;
        struct timespec a, z;
        cfg_set(CFG_REPEAT, 1);
        flash_us = 600000;
        pthread_create(&w, NULL, flusher, NULL);
        for (int i = 0; i < 1000 && !flash_busy; i++) usleep(1000);
        CHECK(flash_busy);
        clock_gettime(CLOCK_MONOTONIC, &a);
        (void)svc_cfg_wait();
        clock_gettime(CLOCK_MONOTONIC, &z);
        CHECK((z.tv_sec - a.tv_sec) * 1000 + (z.tv_nsec - a.tv_nsec) / 1000000 < 200);
        pthread_join(w, NULL);
        flash_us = 0;
    }

    pthread_t th[2];
    pthread_create(&th[0], NULL, writer, NULL);
    pthread_create(&th[1], NULL, writer, &th);
    for (int i = 0; i < 50; i++) cfg_flush(1);
    pthread_join(th[0], NULL);
    pthread_join(th[1], NULL);
    cfg_set(CFG_VOLUME, 60);
    cfg_reset();
    CHECK_INT(cfg_get(CFG_VOLUME), 15);
    cfg_set(CFG_VOLUME, 3);
    cfg_reset();
    CHECK_INT(cfg_get(CFG_VOLUME), 3);                  /* a reset is never louder */
    cfg_close();
    cfg_init(dir);
    CHECK_INT(cfg_get(CFG_EQ_B0), 0);
    CHECK_INT(cfg_get(CFG_VOLUME), 3);
    cfg_close();
    unlink(file);
    rmdir(dir);
    printf("test_settings: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

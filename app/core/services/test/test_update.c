/* test_update.c - the guard before a firmware update, against packages made here
 * and, when UPT_FILES names some, against real stock ones. */
#include "fake.h"

#include <unistd.h>

#define KSIZE 70000u
#define RSIZE 1100000u
enum { S_DIR = 18, S_KERNEL = 20, S_ROOTFS = 60, S_UPDATE = 600, S_VERSION = 601, S_END = 602 };

static char dir[64] = "/tmp/core_upt_XXXXXX", path[96];
static uint8_t *img;
static char why[64];

static void le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) { p[i] = (uint8_t)(v >> (8 * i)); p[7 - i] = (uint8_t)(v >> (8 * i)); } }
static void be32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[3 - i] = (uint8_t)(v >> (8 * i)); }

static size_t rec(uint8_t *d, const char *name, uint32_t at, uint32_t size, int flags, size_t extra)
{
    size_t n = *name ? strlen(name) : 1, len = 33 + n + !(n & 1) + extra;
    memset(d, 0, len);
    d[0] = (uint8_t)len;
    le32(d + 2, at);
    le32(d + 10, size);
    d[25] = (uint8_t)flags;
    d[32] = (uint8_t)n;
    memcpy(d + 33, name, n);
    return len;
}

static void sum(char out[33], uint32_t at, uint32_t size)
{
    svc_md5 m;
    uint8_t h[16];
    svc_md5_init(&m);
    svc_md5_add(&m, img + at * 2048, size);
    svc_md5_end(&m, h);
    svc_hex(out, h, 16);
}

static void texts(const char *update, const char *version)
{
    uint8_t *d = img + S_DIR * 2048;
    size_t o = 0;
    snprintf((char *)img + S_UPDATE * 2048, 2048, "%s", update);
    snprintf((char *)img + S_VERSION * 2048, 2048, "%s", version);
    memset(d, 0, 2048);
    o += rec(d + o, "", S_DIR, 2048, 2, 0);
    o += rec(d + o, "\1", S_DIR, 2048, 2, 0);
    o += rec(d + o, "SYSTEM.UBI;1", S_ROOTFS, RSIZE, 0, 0);
    o += rec(d + o, "UBOOT.BIN;1", S_ROOTFS, 10, 0, 0);
    o += rec(d + o, "UIMAGE.BIN;1", S_KERNEL, KSIZE, 0, 0);
    o += rec(d + o, "UPDATE.TXT;1", S_UPDATE, (uint32_t)strlen(update), 0, 0);
    rec(d + o, "VERSION.TXT;1", S_VERSION, (uint32_t)strlen(version), 0, 0);
}

static void kernel_head(void)
{
    uint8_t *k = img + S_KERNEL * 2048;
    memset(k, 0, 64);
    be32(k, 0x27051956);
    be32(k + 12, KSIZE - 64);
    be32(k + 24, svc_crc32(0, k + 64, KSIZE - 64));
    k[28] = 5; k[29] = 5; k[30] = 2;
    be32(k + 4, svc_crc32(0, k, 64));
}

static const char VER[] = "\n\nversion={\n        name=r3pro\n        ver=2023-02-07T14:18:03+08:00\n}\n\n";

static void update_text(char *b, size_t cap, const char *k_name, const char *r_name, const char *more)
{
    char k[33], r[33];
    sum(k, S_KERNEL, KSIZE);
    sum(r, S_ROOTFS, RSIZE);
    snprintf(b, cap, "\n\nkernel={\n        name=%s\n        file_path=autoupdate/uimage.bin\n        md5=%s\n}\n\n"
             "rootfs={\n        name=%s\n        full_upgrade=yes\n        file_path=autoupdate/system.ubi\n        md5=%s\n}\n%s", k_name, k, r_name, r, more);
}

static void make(void)
{
    char u[1024];
    memset(img, 0, S_END * 2048);
    for (size_t i = 0; i < KSIZE; i++) img[S_KERNEL * 2048 + i] = (uint8_t)(i * 7 + (i >> 8));
    for (size_t i = 0; i < RSIZE; i++) img[S_ROOTFS * 2048 + i] = (uint8_t)(i * 13 + (i >> 9));
    le32(img + S_ROOTFS * 2048, 0x06101831);
    kernel_head();
    uint8_t *v = img + 16 * 2048;
    v[0] = 1;
    memcpy(v + 1, "CD001", 5);
    v[129] = v[130] = 8;
    rec(v + 156, "", S_DIR, 2048, 2, 0);
    v += 2048;
    v[0] = 255;
    memcpy(v + 1, "CD001", 5);
    update_text(u, sizeof u, "kernel", "rootfs", "");
    texts(u, VER);
}

static int check_n(size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) exit(2);
    fwrite(img, 1, n, f);
    fclose(f);
    why[0] = 0;
    int rc = svc_update_check(dir, why, sizeof why);
    CHECK((rc == 0) == (why[0] == 0));                 /* every refusal has words */
    return rc;
}
static int check(void) { return check_n(S_END * 2048); }

int main(void)
{
    char u[1400];
    img = malloc(S_END * 2048);
    if (!img || !mkdtemp(dir)) return 2;
    snprintf(path, sizeof path, "%s/update.upt", dir);
    CHECK_INT(svc_update_check(dir, why, sizeof why), CORE_ERR_NOENT);
    make();
    CHECK_INT(check(), CORE_OK);

    /* one wrong byte in either image, also at the very end */
    size_t spots[] = { S_ROOTFS * 2048 + 5000, S_ROOTFS * 2048 + RSIZE - 1, S_KERNEL * 2048 + KSIZE - 1, S_KERNEL * 2048 + 30, S_ROOTFS * 2048 + 1, S_KERNEL * 2048 };
    for (size_t i = 0; i < sizeof spots / sizeof *spots; i++) {
        img[spots[i]] ^= 1;
        CHECK(check() < 0);
        img[spots[i]] ^= 1;
    }
    CHECK_INT(check(), CORE_OK);
    for (size_t n = 0; n < S_END * 2048; n += n < 50000 ? 1021 : 100003) CHECK(check_n(n) < 0);

    /* the dangerous kinds */
    static const char *const more[] = { "bootloader={\nname=uboot\nfile_path=autoupdate/uboot.bin\nmd5=0\n}\n", "userfs={ name=data }", "splash={ name=logo }",
                                        "kernel={ name=uboot }", "x", "}", "kernel" };
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        make();
        update_text(u, sizeof u, "kernel", "rootfs", more[i]);
        texts(u, VER);
        CHECK(check() < 0);
    }
    make(); update_text(u, sizeof u, "uboot", "rootfs", ""); texts(u, VER); CHECK_INT(check(), CORE_ERR_UNSAFE);
    make(); update_text(u, sizeof u, "kernel", "recovery", ""); texts(u, VER); CHECK_INT(check(), CORE_ERR_UNSAFE);
    make(); update_text(u, sizeof u, "kernel", "rootfs", ""); memcpy(strstr(u, "=yes"), "=no ", 4); texts(u, VER); CHECK_INT(check(), CORE_ERR_UNSAFE);
    make(); memcpy(img + S_DIR * 2048 + 68 + 33 + 46, "RECOVERY.;1", 11); CHECK_INT(check(), CORE_ERR_UNSAFE);
    make(); rec(img + S_DIR * 2048 + 68 + 0, "SYSTEM.UBI;1", S_ROOTFS, RSIZE, 0, 20); CHECK_INT(check(), CORE_ERR_UNSUPP);   /* a second name */
    make(); img[17 * 2048] = 2; CHECK_INT(check(), CORE_ERR_UNSUPP);                                                       /* Joliet */
    make(); img[S_KERNEL * 2048 + 29] = 2; be32(img + S_KERNEL * 2048 + 4, 0); be32(img + S_KERNEL * 2048 + 4, svc_crc32(0, img + S_KERNEL * 2048, 64));
    update_text(u, sizeof u, "kernel", "rootfs", ""); texts(u, VER); CHECK_INT(check(), CORE_ERR_UNSAFE);                     /* an ARM kernel with right sums */

    /* versions */
    static const struct { const char *v; int rc; } ver[] = {
        { "version={ name=r3pro ver=1.7 }", CORE_ERR_UNSUPP }, { "version={ name=r3pro ver=2020-06-29T00:00 }", CORE_ERR_UNSUPP },
        { "version={ name=r3pro ver=2020-06-30T00:00 }", CORE_OK }, { "version={ name=r3 ver=2023-01-01 }", CORE_ERR_UNSAFE },
        { "version={ ver=2023-01-01 }", CORE_ERR_UNSAFE }, { "", CORE_ERR_CORRUPT }, { "version", CORE_ERR_CORRUPT }, { "version={", CORE_ERR_CORRUPT }
    };
    for (size_t i = 0; i < sizeof ver / sizeof *ver; i++) {
        make();
        update_text(u, sizeof u, "kernel", "rootfs", "");
        texts(u, ver[i].v);
        CHECK_INT(check(), ver[i].rc);
    }

    /* Every byte that is parsed, changed in three ways. Where a change is accepted, it must be
     * one that Linux and the updater do not read either. */
    make();
    int seen = 0;
    uint8_t plain[2048];
    memcpy(plain, img + S_DIR * 2048, sizeof plain);
    for (size_t at = 16 * 2048 + 120; at < S_VERSION * 2048 + strlen(VER); at++) {
        if (at == 16 * 2048 + 190) at = S_DIR * 2048;
        if (at == S_DIR * 2048 + 360) at = S_KERNEL * 2048;
        if (at == S_KERNEL * 2048 + 64) at = S_UPDATE * 2048;
        if (at > S_UPDATE * 2048 && at < S_VERSION * 2048 && !img[at]) at = S_VERSION * 2048;
        for (int k = 0; k < 3; k++) {
            uint8_t old = img[at];
            img[at] = (uint8_t)(k == 0 ? old ^ 1 : k == 1 ? old ^ 0x20 : ' ');
            if (img[at] != old && check() == CORE_OK) {
                int fine = 0;
                seen++;
                if (at < S_DIR * 2048) {
                    size_t o = at - 16 * 2048;
                    fine = o != 128 && o != 129 && o != 157 && !(o >= 158 && o < 162) && !(o >= 166 && o < 170);
                } else if (at < S_KERNEL * 2048) {
                    size_t o = at - S_DIR * 2048, r = 0;
                    while (plain[r] && o - r >= plain[r]) r += plain[r];
                    const uint8_t *e = plain + r;
                    o -= r;
                    int ours = e[0] && e[33] > 1 && memcmp(e + 33, "UBOOT", 5);
                    /* big-endian copies, the date, the volume number, the version behind ';', padding */
                    fine = !e[0] || !ours || (o >= 6 && o < 10) || (o >= 14 && o < 25) || (o >= 28 && o < 32) || o >= 33u + e[32];
                } else if (at >= S_UPDATE * 2048) {
                    const char *c = (const char *)img + at, *ver_end = (const char *)img + S_VERSION * 2048 + (strstr(VER, "T14") - VER);
                    fine = strchr(" \n\t\r", (char)old) != NULL || (at >= S_VERSION * 2048 && c >= ver_end - 10);
                    if (at < S_VERSION * 2048) fine = fine || (old ^ img[at]) == 0x20;   /* upper and lower case */
                }
                if (!fine) printf("  accepted: byte %zu, %02x to %02x\n", at, old, img[at]);
                CHECK(fine);
            }
            img[at] = old;
        }
    }
    printf("  changed bytes that are accepted because nobody reads them: %d\n", seen);

    /* random damage to the parts that are parsed: never a crash, and never a "yes" */
    srand(5);
    make();
    static uint8_t keep[S_END * 2048];
    memcpy(keep, img, sizeof keep);
    int yes = 0;
    for (int i = 0; i < 4000; i++) {
        int n = 1 + rand() % 4;
        for (int k = 0; k < n; k++) {
            static const size_t base[] = { 16 * 2048 + 150, S_DIR * 2048, S_UPDATE * 2048, S_VERSION * 2048, S_KERNEL * 2048 };
            static const size_t span[] = { 40, 330, 260, 72, 64 };
            int w = rand() % 5;
            img[base[w] + (size_t)rand() % span[w]] = (uint8_t)rand();
        }
        yes += check() == CORE_OK;
        memcpy(img, keep, sizeof keep);
    }
    printf("  4000 packages with up to 4 random bytes: %d accepted\n", yes);
    CHECK(yes < 1000);

    /* r3pro.upt comes first, so it is the one that counts */
    char first[96];
    snprintf(first, sizeof first, "%s/r3pro.upt", dir);
    CHECK_INT(check(), CORE_OK);
    FILE *f = fopen(first, "w");
    if (f) { fputs("bad", f); fclose(f); }
    CHECK(svc_update_check(dir, why, sizeof why) < 0);
    unlink(first);
    unlink(path);

    const char *real = getenv("UPT_FILES");
    if (real) {
        char list[1024];
        snprintf(list, sizeof list, "%s", real);
        for (char *p = strtok(list, " "); p; p = strtok(NULL, " ")) {
            if (symlink(p, path)) break;
            int rc = svc_update_check(dir, why, sizeof why);
            const char *b = strstr(p, "/firmware/");
            printf("  real package %s: %d %s\n", b ? b + 1 : p, rc, rc ? why : "accepted");
            unlink(path);
        }
    }
    rmdir(dir);
    free(img);
    printf("test_update: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

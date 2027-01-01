/* svc_update.c - looks at an update package before we reboot into the stock updater.
 *
 * The stock updater (docs/re/b47-recoveryd.md) writes the kernel before it checks the
 * system image, flashes any partition the package names, and runs a program from the
 * package as root. So a bad package can kill the device. We accept only the plain kind:
 * an ISO 9660 image with one kernel and one root file system, both with the right MD5,
 * with names and sizes that fit this device. Everything else is refused. */
#include "svc_int.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define SECTOR      2048
#define KERNEL_MAX  0x400000u                 /* U-Boot reads 4 MiB, whatever the partition holds */
#define ROOTFS_MAX  (480u * 126976u)          /* the volume's largest size */
#define ROOT_DIR_MAX 65536u
#define TEXT_MAX    2048

typedef struct part { uint32_t at, size; int found; } part;
typedef struct pkg {
    int     fd;
    int64_t size;
    part    kernel, rootfs, update, version;
    char   *why;
    size_t  cap;
} pkg;

static int no(pkg *p, int code, const char *why) { svc_copy(p->why, p->cap, why); return code; }

static int read_at(pkg *p, int64_t at, void *dst, size_t n)
{
    uint8_t *d = dst;
    if (at < 0 || (int64_t)n > p->size || at > p->size - (int64_t)n) return CORE_ERR_CORRUPT;
    while (n) {
        ssize_t r = pread(p->fd, d, n, (off_t)at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return CORE_ERR_IO;
        d += r; at += r; n -= (size_t)r;
    }
    return CORE_OK;
}

static uint32_t le(const uint8_t *b) { return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static uint32_t be(const uint8_t *b) { return b[3] | (uint32_t)b[2] << 8 | (uint32_t)b[1] << 16 | (uint32_t)b[0] << 24; }

static int read_root(pkg *p)
{
    uint8_t s[SECTOR];
    int rc = read_at(p, 16 * SECTOR, s, SECTOR);
    if (rc || s[0] != 1 || memcmp(s + 1, "CD001", 5)) return no(p, CORE_ERR_CORRUPT, "not an update package");
    uint32_t dir = le(s + 158), len = le(s + 166);
    /* Linux adds the second byte of a folder record to the start of the file, and would use
     * another block size if the image says so. Both must be plain, or we check the wrong bytes. */
    if (s[157] || s[128] || s[129] != 8) return no(p, CORE_ERR_UNSUPP, "the package has an unknown layout");
    /* A second tree (Joliet) could show other files than the ones we check. */
    if (read_at(p, 17 * SECTOR, s, SECTOR) || s[0] != 255 || memcmp(s + 1, "CD001", 5))
        return no(p, CORE_ERR_UNSUPP, "the package has an unknown layout");
    if (!len || len > ROOT_DIR_MAX || len % SECTOR) return no(p, CORE_ERR_CORRUPT, "the package is damaged");
    for (uint32_t off = 0; off < len; off += SECTOR) {
        if (read_at(p, ((int64_t)dir * SECTOR) + off, s, SECTOR)) return no(p, CORE_ERR_CORRUPT, "the package is damaged");
        for (size_t i = 0; i < SECTOR && s[i];) {
            size_t n = s[i], name = i + 32 < SECTOR ? s[i + 32] : 255;
            if (n < 34 || i + n > SECTOR || !name || 33 + name > n) return no(p, CORE_ERR_CORRUPT, "the package is damaged");
            const uint8_t *r = s + i;
            i += n;
            /* Extra bytes can carry a second name (Rock Ridge) that Linux would prefer. */
            if (n > 33 + name + !(name & 1)) return no(p, CORE_ERR_UNSUPP, "the package has an unknown layout");
            if (name == 1 && r[33] < 2) continue;              /* this folder and the one above */
            char f[40];
            size_t k = 0;
            while (k < name && k < sizeof f - 1 && r[33 + k] != ';') { f[k] = (char)r[33 + k]; k++; }
            f[k] = 0;
            part *t = !strncasecmp(f, "UIMAGE.BIN", 10) ? &p->kernel : !strncasecmp(f, "SYSTEM.UBI", 10) ? &p->rootfs :
                      !strncasecmp(f, "UPDATE.TXT", 10) ? &p->update : !strncasecmp(f, "VERSION.TXT", 11) ? &p->version : NULL;
            /* the updater runs a file called "recovery" from the package, as root */
            if (!strncasecmp(f, "recovery", 8)) return no(p, CORE_ERR_UNSAFE, "the package contains a program");
            if (!t) continue;                                  /* not listed in UPDATE.TXT, so never written */
            /* Linux lowers the case and drops ";1", so two spellings are one file. Only the usual one is taken. */
            for (size_t c = 0; c < k; c++) if (f[c] >= 'a' && f[c] <= 'z') t->found = 1;
            if (t->found || k != (t == &p->version ? 11u : 10u) || name != k + 2 || r[33 + k + 1] != '1' || r[1] || r[25] || r[26] || r[27]) return no(p, CORE_ERR_UNSUPP, "the package has an unknown layout");
            t->at = le(r + 2);
            t->size = le(r + 10);
            t->found = 1;
            if ((int64_t)t->at * SECTOR + t->size > p->size) return no(p, CORE_ERR_CORRUPT, "the package is cut short");
        }
    }
    if (!p->kernel.found || !p->rootfs.found || !p->update.found || !p->version.found)
        return no(p, CORE_ERR_CORRUPT, "the package is not complete");
    return CORE_OK;
}

/* ---- UPDATE.TXT and VERSION.TXT: "block={ key=value ... }" -------------- */
typedef struct block { char name[16], id[16], file[48], sum[40], full[8], ver[40]; } block;

static int word(const char **pp, char *out, size_t cap)
{
    const char *s = *pp;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strcspn(s, " \t\r\n={}");
    if (n >= cap) return -1;
    memcpy(out, s, n);
    out[n] = 0;
    *pp = s + n;
    return (int)n;
}

static int parse_blocks(const char *t, block *b, int max)
{
    int n = 0;
    for (;;) {
        char key[16], val[64];
        int w;
        t += strspn(t, " \t\r\n");
        if (!*t) return n;
        if (n == max) return -1;
        memset(&b[n], 0, sizeof b[n]);
        if (word(&t, b[n].name, sizeof b[n].name) <= 0 || t[0] != '=' || t[1] != '{') return -1;
        t += 2;
        while ((w = word(&t, key, sizeof key)) > 0) {
            if (*t++ != '=') return -1;
            if (word(&t, val, sizeof val) <= 0) return -1;
            char *d = NULL;
            size_t cap = 0;
#define FIELD(k, f) else if (!strcmp(key, k)) { d = b[n].f; cap = sizeof b[n].f; }
            if (0) { }
            FIELD("name", id) FIELD("file_path", file) FIELD("md5", sum) FIELD("full_upgrade", full) FIELD("ver", ver)
            else return -1;                        /* a key we do not know may change what is done */
#undef FIELD
            if (d[0] || strlen(val) >= cap) return -1;
            strcpy(d, val);
        }
        if (w < 0 || *t != '}') return -1;
        t++;
        n++;
    }
}

static int read_text(pkg *p, const part *f, char out[TEXT_MAX + 1])
{
    if (!f->size || f->size > TEXT_MAX) return CORE_ERR_CORRUPT;
    int rc = read_at(p, (int64_t)f->at * SECTOR, out, f->size);
    out[f->size] = 0;
    return rc ? rc : strlen(out) == f->size ? CORE_OK : CORE_ERR_CORRUPT;
}

static int check_sum(pkg *p, const part *f, const char *want, int uimage)
{
    enum { BUF = 32768 };
    svc_md5 m;
    uint8_t sum[16], expect[16], head[64];
    uint32_t left = f->size, crc = 0;
    int64_t at = (int64_t)f->at * SECTOR;
    int rc = CORE_OK, first = 1;
    if (svc_unhex(expect, 16, want)) return CORE_ERR_CORRUPT;
    uint8_t *b = malloc(BUF);
    if (!b) return CORE_ERR_NOMEM;
    svc_md5_init(&m);
    while (left && !rc) {
        size_t n = left < BUF ? left : BUF;
        rc = read_at(p, at, b, n);
        if (rc) break;
        svc_md5_add(&m, b, n);
        if (uimage) crc = svc_crc32(crc, b + (first ? 64 : 0), n - (first ? 64 : 0));
        if (first) memcpy(head, b, 64);            /* both files are far larger: checked before */
        first = 0;
        at += (int64_t)n;
        left -= (uint32_t)n;
    }
    free(b);
    if (rc) return rc;
    svc_md5_end(&m, sum);
    if (memcmp(sum, expect, 16)) return CORE_ERR_CORRUPT;
    if (uimage && crc != be(head + 24)) return CORE_ERR_CORRUPT;
    return CORE_OK;
}

static int check_heads(pkg *p)
{
    uint8_t h[64], z[64];
    if (p->kernel.size < 65536 || p->kernel.size > KERNEL_MAX) return no(p, CORE_ERR_UNSAFE, "the kernel has a wrong size");
    if (p->rootfs.size < 1048576 || p->rootfs.size > ROOTFS_MAX) return no(p, CORE_ERR_UNSAFE, "the system has a wrong size");
    if (read_at(p, (int64_t)p->kernel.at * SECTOR, h, 64)) return no(p, CORE_ERR_IO, "the card could not be read");
    memcpy(z, h, 64);
    memset(z + 4, 0, 4);
    if (be(h) != 0x27051956u || svc_crc32(0, z, 64) != be(h + 4) || be(h + 12) != p->kernel.size - 64)
        return no(p, CORE_ERR_UNSAFE, "the kernel is not valid");
    if (h[29] != 5) return no(p, CORE_ERR_UNSAFE, "the kernel is for another device");   /* 5: MIPS */
    if (read_at(p, (int64_t)p->rootfs.at * SECTOR, h, 64)) return no(p, CORE_ERR_IO, "the card could not be read");
    if (le(h) != 0x06101831u) return no(p, CORE_ERR_UNSAFE, "the system is not valid");   /* UBIFS */
    return CORE_OK;
}

static int check(pkg *p)
{
    char t[TEXT_MAX + 1];
    block b[4];
    const block *k = NULL, *r = NULL;
    int n, rc = read_root(p);
    if (rc) return rc;

    if (read_text(p, &p->version, t) || parse_blocks(t, b, 4) != 1 || strcmp(b[0].name, "version"))
        return no(p, CORE_ERR_CORRUPT, "the version is not readable");
    if (strcmp(b[0].id, "r3pro")) return no(p, CORE_ERR_UNSAFE, "the package is for another device");
    /* The updater refuses these too, but only after the reboot. */
    if (strlen(b[0].ver) < 10 || b[0].ver[0] != '2' || b[0].ver[4] != '-' || strncmp(b[0].ver, "2020-06-30", 10) < 0)
        return no(p, CORE_ERR_UNSUPP, "the package is too old for this device");

    if (read_text(p, &p->update, t) || (n = parse_blocks(t, b, 4)) < 0) return no(p, CORE_ERR_CORRUPT, "the package is damaged");
    for (int i = 0; i < n; i++) {
        if (!strcmp(b[i].name, "kernel") && !k) k = &b[i];
        else if (!strcmp(b[i].name, "rootfs") && !r) r = &b[i];
        else return no(p, CORE_ERR_UNSAFE, "the package changes the boot loader or your data");
    }
    if (!k || !r) return no(p, CORE_ERR_UNSUPP, "the package is not complete");
    if (strcmp(k->id, "kernel") || strcasecmp(k->file, "autoupdate/uimage.bin") || k->full[0] || k->ver[0] ||
        strcmp(r->id, "rootfs") || strcasecmp(r->file, "autoupdate/system.ubi") || strcmp(r->full, "yes") || r->ver[0])
        return no(p, CORE_ERR_UNSAFE, "the package writes to the wrong place");
    rc = check_heads(p);
    if (rc) return rc;
    /* The root file system first: it is the one the updater checks too late. */
    rc = check_sum(p, &p->rootfs, r->sum, 0);
    if (!rc) rc = check_sum(p, &p->kernel, k->sum, 1);
    if (rc) return no(p, rc, rc == CORE_ERR_CORRUPT ? "the package is damaged" : "the card could not be read");
    return CORE_OK;
}

int svc_update_check(const char *card, char *why, size_t cap)
{
    /* recovery tries these two, in this order */
    static const char *const names[] = { "r3pro.upt", "update.upt" };
    pkg p;
    memset(&p, 0, sizeof p);
    p.why = why;
    p.cap = cap;
    p.fd = -1;
    if (cap) why[0] = 0;
    for (int i = 0; i < 2 && p.fd < 0; i++) {
        char path[CORE_PATH];
        if (snprintf(path, sizeof path, "%s/%s", card, names[i]) >= (int)sizeof path) return CORE_ERR_ARG;
        p.fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    }
    if (p.fd < 0) return no(&p, CORE_ERR_NOENT, "no update file on the card");
    p.size = (int64_t)lseek(p.fd, 0, SEEK_END);
    int rc = p.size > 0 ? check(&p) : no(&p, CORE_ERR_IO, "the card could not be read");
    close(p.fd);
    return rc;
}

/* lib_art.c - cover pictures to px*px RGB565. JPEG baseline goes through TJpgDec at reduced
 * scale, PNG and BMP are streamed here, progressive JPEG uses stb_image under a memory cap
 * and falls back to its DC values (1/8 size) when that does not fit. Owner: core/library. */
#include "lib_int.h"

#include "tjpgd.h"

/* ---- memory cap for stb_image ---- */
#define IMG_BUDGET (6u << 20)
static _Thread_local size_t img_used;
typedef union img_head { size_t n; max_align_t align; } img_head;

void *lib_img_alloc(size_t n);
void *lib_img_realloc(void *p, size_t n);
void  lib_img_free(void *p);
unsigned char *lib_stbi_jpeg(const unsigned char *buf, int len, int *w, int *h);

void *lib_img_alloc(size_t n)
{
    if (n > IMG_BUDGET || img_used > IMG_BUDGET - n) return NULL;
    img_head *h = malloc(sizeof *h + n);
    if (!h) return NULL;
    h->n = n;
    img_used += n;
    return h + 1;
}
void lib_img_free(void *p)
{
    if (!p) return;
    img_head *h = (img_head *)p - 1;
    img_used -= h->n;
    free(h);
}
void *lib_img_realloc(void *p, size_t n)
{
    void *q = lib_img_alloc(n);
    if (!q) return NULL;
    if (p) {
        size_t old = ((img_head *)p - 1)->n;
        memcpy(q, p, old < n ? old : n);
        lib_img_free(p);
    }
    return q;
}

/* ---- centre crop and box filter ---- */
typedef struct sink {
    int px, n, side, cx, cy, sw, sh;
    uint32_t *sum;               /* n*n * {r, g, b, count} */
    int16_t  *err;               /* for row_565: two rows of errors, then one row of bytes. Same block */
    uint16_t *map;               /* source column or row inside the square -> box. Same block as sum */
} sink;

static bool sink_init(sink *s, int sw, int sh, int px)
{
    if (sw < 1 || sh < 1) return false;
    s->sw = sw; s->sh = sh; s->px = px;
    s->side = sw < sh ? sw : sh;
    s->cx = (sw - s->side) / 2;
    s->cy = (sh - s->side) / 2;
    s->n = s->side < px ? s->side : px;
    size_t boxes = (size_t)s->n * (size_t)s->n * 4 * sizeof *s->sum;
    size_t rows = (size_t)(px + 2) * (6 * sizeof *s->err + 4);
    s->sum = calloc(1, boxes + rows + (size_t)s->side * sizeof *s->map);
    if (!s->sum) return false;
    s->err = (int16_t *)((char *)s->sum + boxes);
    /* worked out once: two 64-bit divisions for each source pixel are slow on this CPU */
    s->map = (uint16_t *)((char *)s->sum + boxes + rows);
    for (int i = 0; i < s->side; i++) s->map[i] = (uint16_t)((int64_t)i * s->n / s->side);
    return true;
}
_Static_assert(LIB_ART_MAX_SIDE <= 65535, "map is 16 bits");

static void sink_px(sink *s, int x, int y, unsigned r, unsigned g, unsigned b)
{
    x -= s->cx; y -= s->cy;
    if (x < 0 || y < 0 || x >= s->side || y >= s->side) return;
    uint32_t *c = s->sum + 4 * ((size_t)s->map[y] * (size_t)s->n + s->map[x]);
    c[0] += r; c[1] += g; c[2] += b; c[3]++;
}

/* averages, then scales up bilinearly when the source was smaller than asked */
/* One row of 8-bit colours to RGB565. The panel has 32 or 64 steps a colour, so smooth skies show stripes. Each pixel hands
 * what it lost to its neighbours that are still to come (Floyd-Steinberg, every second row backwards). The result
 * depends on the picture only, so it never shimmers. e[0]: this row's share, e[1]: the next row's, px + 2 pixels each. */
static void row_565(const uint8_t *in, int px, int y, int16_t *const e[2], uint16_t *out)
{
    int back = y & 1, d = back ? -1 : 1;
    int16_t *now = e[back] + 3, *next = e[!back] + 3;
    memset(next - 3, 0, (size_t)(px + 2) * 3 * sizeof *next);
    for (int i = 0, x = back ? px - 1 : 0; i < px; i++, x += d) {
        unsigned q[3];
        for (int k = 0; k < 3; k++) {
            int top = k == 1 ? 63 : 31, at = 3 * x + k;
            int v = in[at] + (now[at] + (now[at] < 0 ? -8 : 8)) / 16;
            v = v < 0 ? 0 : v > 255 ? 255 : v;
            q[k] = (unsigned)((v * top + 127) / 255);
            int lost = v - (int)(k == 1 ? q[k] << 2 | q[k] >> 4 : q[k] << 3 | q[k] >> 2);
            now[at + 3 * d] = (int16_t)(now[at + 3 * d] + 7 * lost);
            next[at - 3 * d] = (int16_t)(next[at - 3 * d] + 3 * lost);
            next[at] = (int16_t)(next[at] + 5 * lost);
            next[at + 3 * d] = (int16_t)(next[at + 3 * d] + lost);
        }
        out[x] = (uint16_t)(q[0] << 11 | q[1] << 5 | q[2]);
    }
}

static void sink_finish(sink *s, uint16_t *out)
{
    int n = s->n, px = s->px;
    int16_t *const e[2] = { s->err, s->err + 3 * (px + 2) };
    uint8_t *row = (uint8_t *)(s->err + 6 * (px + 2));
    for (size_t i = 0; i < (size_t)n * (size_t)n; i++) {
        uint32_t *c = s->sum + 4 * i;
        if (c[3]) for (int k = 0; k < 3; k++) c[k] = (c[k] + c[3] / 2) / c[3];
    }
    if (n == px) {                   /* the usual case: one box is one pixel */
        for (int y = 0; y < n; y++) {
            const uint32_t *c = s->sum + 4 * (size_t)n * (size_t)y;
            for (int x = 0; x < n; x++, c += 4) { row[3 * x] = (uint8_t)c[0]; row[3 * x + 1] = (uint8_t)c[1]; row[3 * x + 2] = (uint8_t)c[2]; }
            row_565(row, px, y, e, out + (size_t)y * (size_t)px);
        }
        return;
    }
    for (int y = 0; y < px; y++) {
        int fy = y * (n - 1) * 256 / (px > 1 ? px - 1 : 1);
        int y0 = fy >> 8, y1 = y0 + 1 < n ? y0 + 1 : y0, wy = fy & 255;
        for (int x = 0; x < px; x++) {
            int fx = x * (n - 1) * 256 / (px > 1 ? px - 1 : 1);
            int x0 = fx >> 8, x1 = x0 + 1 < n ? x0 + 1 : x0, wx = fx & 255;
            for (int k = 0; k < 3; k++) {
                uint32_t a = s->sum[4 * (y0 * n + x0) + k], b = s->sum[4 * (y0 * n + x1) + k];
                uint32_t c = s->sum[4 * (y1 * n + x0) + k], d = s->sum[4 * (y1 * n + x1) + k];
                unsigned v = (unsigned)(((a * (unsigned)(256 - wx) + b * (unsigned)wx) * (unsigned)(256 - wy) +
                                   (c * (unsigned)(256 - wx) + d * (unsigned)wx) * (unsigned)wy) >> 16);
                row[3 * x + k] = (uint8_t)(v > 255 ? 255 : v);
            }
        }
        row_565(row, px, y, e, out + (size_t)y * (size_t)px);
    }
}

static bool dims_ok(uint32_t w, uint32_t h) { return w && h && w <= LIB_ART_MAX_SIDE && h <= LIB_ART_MAX_SIDE; }
#define STREAM_MAX_SIDE 8192           /* read piece by piece, a picture costs the same whatever its size */

/* ---- baseline JPEG ---- */
#define TJ_BUF 16384
typedef struct tj {
    const uint8_t *p;            /* the picture, or a buffer of TJ_BUF bytes when it comes from f */
    size_t n, pos;
    sink s;
    const lib_file *f;
    uint8_t *buf;
    int64_t  off;
    size_t   at, have;           /* what of the picture buf holds */
} tj;

static size_t tj_in(JDEC *jd, uint8_t *buf, size_t len)
{
    tj *t = jd->device;
    if (len > t->n - t->pos) len = t->n - t->pos;
    if (!t->f) { if (buf) memcpy(buf, t->p + t->pos, len); t->pos += len; return len; }
    for (size_t done = 0; buf && done < len;) {
        size_t pos = t->pos + done;
        if (pos < t->at || pos >= t->at + t->have) {
            size_t k = t->n - pos < TJ_BUF ? t->n - pos : TJ_BUF;
            t->have = 0;
            if (!lib_pread_all(t->f, t->off + (int64_t)pos, t->buf, k)) return done;
            t->at = pos;
            t->have = k;
        }
        size_t k = t->at + t->have - pos;
        if (k > len - done) k = len - done;
        memcpy(buf + done, t->buf + (pos - t->at), k);
        done += k;
    }
    t->pos += len;
    return len;
}

static int tj_out(JDEC *jd, void *bitmap, JRECT *r)
{
    tj *t = jd->device;
    const uint8_t *p = bitmap;
    for (int y = r->top; y <= r->bottom; y++)
        for (int x = r->left; x <= r->right; x++, p += 3)
            if (x < t->s.sw && y < t->s.sh) sink_px(&t->s, x, y, p[0], p[1], p[2]);
    return 1;
}

static int jpeg_tj(tj *src, int max_side, int px, uint16_t *out)
{
    JDEC jd;
    tj t = *src;
    size_t psz = 16384;
    void *pool = malloc(psz);
    if (!pool) return CORE_ERR_NOMEM;
    int err = CORE_ERR_CORRUPT;
    if (jd_prepare(&jd, tj_in, pool, psz, &t) == JDR_OK && jd.width && jd.height && jd.width <= max_side && jd.height <= max_side) {
        int side = jd.width < jd.height ? jd.width : jd.height;
        uint8_t scale = 0;
        while (scale < 3 && (side >> (scale + 1)) >= px) scale++;
        if (!sink_init(&t.s, jd.width >> scale, jd.height >> scale, px)) err = CORE_ERR_NOMEM;
        else if (jd_decomp(&jd, tj_out, scale) == JDR_OK) { sink_finish(&t.s, out); err = CORE_OK; }
        free(t.s.sum);
    }
    free(pool);
    return err;
}

static int jpeg_baseline(const uint8_t *p, size_t n, int px, uint16_t *out)
{
    tj t = { .p = p, .n = n };
    return jpeg_tj(&t, LIB_ART_MAX_SIDE, px, out);
}

/* A baseline JPEG straight from the file: shops put pictures of 15 MB into songs. Any error: not for this way. */
int lib_image_file(const lib_file *f, int64_t off, size_t n, int px, uint16_t *out)
{
    tj t = { .n = n, .f = f, .off = off };
    uint8_t h[2];
    if (!f || !out || px < 1 || px > 480 || n < 4 || n > LIB_ART_MAX_FILE) return CORE_ERR_ARG;
    if (!lib_pread_all(f, off, h, 2)) return CORE_ERR_IO;
    if (h[0] != 0xFF || h[1] != 0xD8) return CORE_ERR_UNSUPP;
    t.buf = malloc(TJ_BUF);
    if (!t.buf) return CORE_ERR_NOMEM;
    int err = jpeg_tj(&t, STREAM_MAX_SIDE, px, out);
    free(t.buf);
    return err;
}

/* ---- big JPEGs without the memory for all of it ---- progressive: DC values only, an eighth of the size.
 * Baseline: the lowest two by two values of each block, a quarter of the size. */
typedef struct dht { uint8_t count[16], sym[256]; bool set; } dht;
typedef struct bits { const uint8_t *p; size_t n, pos; uint32_t acc; int have; } bits;

static int bit(bits *b)
{
    if (!b->have) {
        uint8_t c = 0;
        if (b->pos < b->n) {
            c = b->p[b->pos];
            if (c != 0xFF) b->pos++;
            else if (b->pos + 1 < b->n && b->p[b->pos + 1] == 0) b->pos += 2;
            else c = 0;                          /* a marker: zeros until it is handled */
        }
        b->acc = c;
        b->have = 8;
    }
    return (int)(b->acc >> --b->have) & 1;
}

static int huff(bits *b, const dht *t)
{
    int code = 0, first = 0, index = 0;
    for (int len = 0; len < 16; len++) {
        code |= bit(b);
        int count = t->count[len];
        if (code - first < count) {
            int i = index + code - first;
            return i < 256 ? t->sym[i] : -1;
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

typedef struct pcomp { uint8_t id, h, v, q; int pred, bw, bh; int16_t *dc; bool done; } pcomp;

static int huff_value(bits *b, int t)   /* the t bits behind a symbol, t <= 15 */
{
    int v = 0;
    for (int k = 0; k < t; k++) v = v << 1 | bit(b);
    return t && v < (1 << (t - 1)) ? v - ((1 << t) - 1) : v;
}

/* The rest of a baseline block. Keeps the values at 1, 2 and 4 in zigzag order: across, down, both. */
static bool block_ac(bits *b, const dht *t, int16_t *lo)
{
    for (int k = 1; k < 64; k++) {
        int s = huff(b, t);
        if (s < 0) return false;
        if (!(s & 15)) { if (s != 0xF0) break; k += 15; continue; }
        k += s >> 4;
        int v = huff_value(b, s & 15);
        if (k == 1 || k == 2) lo[k] = (int16_t)v;
        if (k == 4) lo[3] = (int16_t)v;
    }
    return true;
}

static int jpeg_dc(const uint8_t *p, size_t n, int px, uint16_t *out, bool base)
{
    uint16_t q0[4][4] = {{0}};              /* for the values kept: 0, 1, 2 and 4 in zigzag order */
    dht dc[4], ac[4];
    const int keep = base ? 4 : 1, cell = base ? 4 : 8;   /* values kept of a block; picture points for one of ours */
    memset(dc, 0, sizeof dc);
    memset(ac, 0, sizeof ac);
    pcomp c[3];
    memset(c, 0, sizeof c);
    int nc = 0, w = 0, h = 0, hmax = 1, vmax = 1, mx = 0, my = 0, restart = 0, done = 0, err = CORE_ERR_CORRUPT;
    size_t pos = 2;
    while (pos + 4 <= n) {
        if (p[pos] != 0xFF) { pos++; continue; }
        unsigned m = p[pos + 1];
        if (m == 0xFF) { pos++; continue; }
        if (m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD8)) { pos += 2; continue; }
        if (m == 0xD9) break;
        size_t len = (size_t)p[pos + 2] << 8 | p[pos + 3];
        if (len < 2 || len > n - pos - 2) break;
        const uint8_t *s = p + pos + 4;
        size_t sl = len - 2;
        pos += 2 + len;
        if (m == 0xDB) {
            while (sl >= 65) {
                int wide = s[0] >> 4, id = s[0] & 3;
                size_t k = wide ? 129 : 65;
                if (sl < k) break;
                for (int i = 0; i < 4; i++) {
                    int z = i == 3 ? 4 : i;
                    q0[id][i] = wide ? (uint16_t)(s[1 + 2 * z] << 8 | s[2 + 2 * z]) : s[1 + z];
                }
                s += k; sl -= k;
            }
        } else if (m == 0xC4) {
            while (sl >= 17) {
                int cls = s[0] >> 4, id = s[0] & 3;
                size_t np = 0;
                for (int i = 0; i < 16; i++) np += s[1 + i];
                if (np > 256 || sl - 17 < np) break;
                if (cls == 0 || (cls == 1 && base)) {
                    dht *t = cls ? &ac[id] : &dc[id];
                    memcpy(t->count, s + 1, 16);
                    memcpy(t->sym, s + 17, np);
                    t->set = true;
                }
                s += 17 + np; sl -= 17 + np;
            }
        } else if (m == 0xDD && sl >= 2) {
            restart = s[0] << 8 | s[1];
        } else if (m == (base ? 0xC0u : 0xC2u)) {
            if (nc || sl < 6 || s[0] != 8) goto done;
            h = s[1] << 8 | s[2];
            w = s[3] << 8 | s[4];
            nc = s[5];
            if ((nc != 1 && nc != 3) || sl < 6 + 3 * (size_t)nc || !dims_ok((uint32_t)w, (uint32_t)h)) { nc = 0; goto done; }
            for (int i = 0; i < nc; i++) {
                c[i].id = s[6 + 3 * i];
                c[i].h = s[7 + 3 * i] >> 4;
                c[i].v = s[7 + 3 * i] & 15;
                c[i].q = s[8 + 3 * i] & 3;
                if (c[i].h < 1 || c[i].h > 4 || c[i].v < 1 || c[i].v > 4) goto done;
                if (c[i].h > hmax) hmax = c[i].h;
                if (c[i].v > vmax) vmax = c[i].v;
            }
            mx = (w + 8 * hmax - 1) / (8 * hmax);
            my = (h + 8 * vmax - 1) / (8 * vmax);
            for (int i = 0; i < nc; i++) {
                c[i].bw = mx * c[i].h;
                c[i].bh = my * c[i].v;
                c[i].dc = calloc((size_t)c[i].bw * (size_t)c[i].bh * (size_t)keep, sizeof *c[i].dc);
                if (!c[i].dc) { err = CORE_ERR_NOMEM; goto done; }
            }
        } else if (m == 0xDA) {
            if (!nc || sl < 1) goto done;
            int ns = s[0];
            if (ns < 1 || ns > nc || sl < 1 + 2 * (size_t)ns + 3) goto done;
            int ss = s[1 + 2 * ns], ah = s[3 + 2 * ns] >> 4, al = s[3 + 2 * ns] & 15;
            if (base) al = 0;
            else if (ss != 0 || ah != 0) continue;        /* entropy data is skipped by the marker search */
            pcomp *sc[3];
            const dht *tb[3], *ta[3];
            for (int i = 0; i < ns; i++) {
                sc[i] = NULL;
                for (int k = 0; k < nc; k++)
                    if (c[k].id == s[1 + 2 * i]) sc[i] = &c[k];
                tb[i] = &dc[(s[2 + 2 * i] >> 4) & 3];
                ta[i] = &ac[s[2 + 2 * i] & 3];
                if (!sc[i] || !tb[i]->set || sc[i]->done || (base && !ta[i]->set)) goto done;
                sc[i]->pred = 0;
            }
            int ux = mx, uy = my;
            if (ns == 1) {                           /* one component: its own block grid */
                ux = ((w * sc[0]->h + hmax - 1) / hmax + 7) / 8;
                uy = ((h * sc[0]->v + vmax - 1) / vmax + 7) / 8;
            }
            bits b = { p, n, pos, 0, 0 };
            int left = restart;
            for (int y = 0; y < uy; y++) {
                for (int x = 0; x < ux; x++) {
                    if (restart && !left) {
                        b.have = 0;
                        while (b.pos + 1 < b.n && !(b.p[b.pos] == 0xFF && b.p[b.pos + 1] >= 0xD0 && b.p[b.pos + 1] <= 0xD7)) b.pos++;
                        b.pos += 2;
                        for (int i = 0; i < ns; i++) sc[i]->pred = 0;
                        left = restart;
                    }
                    left--;
                    for (int i = 0; i < ns; i++) {
                        int bh = ns == 1 ? 1 : sc[i]->h, bv = ns == 1 ? 1 : sc[i]->v;
                        for (int v = 0; v < bv; v++)
                            for (int u = 0; u < bh; u++) {
                                int t = huff(&b, tb[i]);
                                if (t < 0 || t > 15) goto done;
                                int val = sc[i]->pred + huff_value(&b, t);
                                if (val < -32768) val = -32768;
                                if (val > 32767) val = 32767;
                                sc[i]->pred = val;
                                int16_t *at = sc[i]->dc + ((size_t)(y * bv + v) * (size_t)sc[i]->bw + (size_t)(x * bh + u)) * (size_t)keep;
                                at[0] = (int16_t)(val * (1 << (al & 3)));
                                if (base && !block_ac(&b, ta[i], at)) goto done;
                            }
                    }
                }
            }
            for (int i = 0; i < ns; i++) { sc[i]->done = true; done++; }
            pos = b.pos;
            if (done == nc) break;
        } else if (m >= 0xC0 && m <= 0xCF && m != 0xC8 && m != 0xCC) {
            goto done;
        }
    }
    if (nc && done == nc) {
        sink sk;
        int ow = (w + cell - 1) / cell, oh = (h + cell - 1) / cell, per = 8 / cell;
        if (!sink_init(&sk, ow, oh, px)) { err = CORE_ERR_NOMEM; goto done; }
        for (int y = 0; y < oh; y++)
            for (int x = 0; x < ow; x++) {
                int v[3] = {0, 128, 128};
                for (int i = 0; i < nc; i++) {
                    int bx = x * c[i].h / hmax, by = y * c[i].v / vmax;
                    const int16_t *at = c[i].dc + ((size_t)(by / per) * (size_t)c[i].bw + (size_t)(bx / per)) * (size_t)keep;
                    const uint16_t *q = q0[c[i].q];
                    int64_t sum = (int64_t)at[0] * q[0] * 256;
                    if (base) {                 /* the mean of each basis function over a quarter of the block, in 256ths */
                        int a = (int)at[1] * q[1], d = (int)at[2] * q[2];
                        int64_t e = (int64_t)at[3] * q[3];
                        sum += ((int64_t)(bx & 1 ? -a : a) + (by & 1 ? -d : d)) * 232 + ((bx ^ by) & 1 ? -e : e) * 210;
                    }
                    int val = (int)(sum / 2048 + 128);
                    v[i] = val < 0 ? 0 : val > 255 ? 255 : val;
                }
                int cb = v[1] - 128, cr = v[2] - 128;
                int r = v[0] + (359 * cr) / 256, g = v[0] - (88 * cb + 183 * cr) / 256, bb = v[0] + (454 * cb) / 256;
                if (nc == 1) r = g = bb = v[0];
                sink_px(&sk, x, y, (unsigned)(r < 0 ? 0 : r > 255 ? 255 : r), (unsigned)(g < 0 ? 0 : g > 255 ? 255 : g),
                        (unsigned)(bb < 0 ? 0 : bb > 255 ? 255 : bb));
            }
        sink_finish(&sk, out);
        free(sk.sum);
        err = CORE_OK;
    }
done:
    for (int i = 0; i < 3; i++) free(c[i].dc);
    return err;
}

/* Finds the frame type and size. Returns the SOF marker, or 0. */
static unsigned jpeg_sof(const uint8_t *p, size_t n, uint32_t *w, uint32_t *h)
{
    size_t pos = 2;
    while (pos + 9 <= n) {
        if (p[pos] != 0xFF) return 0;
        unsigned m = p[pos + 1];
        if (m == 0xFF) { pos++; continue; }
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { pos += 2; continue; }
        size_t len = (size_t)p[pos + 2] << 8 | p[pos + 3];
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            *h = (uint32_t)p[pos + 5] << 8 | p[pos + 6];
            *w = (uint32_t)p[pos + 7] << 8 | p[pos + 8];
            return m;
        }
        if (m == 0xDA || len < 2) return 0;
        pos += 2 + len;
    }
    return 0;
}

static int jpeg(const uint8_t *p, size_t n, int px, uint16_t *out)
{
    uint32_t w = 0, h = 0;
    unsigned sof = jpeg_sof(p, n, &w, &h);
    if (!sof || !dims_ok(w, h)) return CORE_ERR_UNSUPP;
    if (sof == 0xC0) {
        int err = jpeg_baseline(p, n, px, out);
        if (err == CORE_OK || err == CORE_ERR_NOMEM) return err;
        /* tjpgd knows three chroma layouts and wants chroma at 1x1. Others are legal: ffmpeg writes 4:4:4 as 1x2. */
    }
    /* stb needs about 8 bytes a pixel for a progressive picture, 6 for another one */
    if ((uint64_t)w * h * (sof == 0xC2 ? 8 : 6) <= IMG_BUDGET && n <= INT32_MAX) {
        int sw = 0, sh = 0;
        unsigned char *rgb = lib_stbi_jpeg(p, (int)n, &sw, &sh);
        if (rgb) {
            sink s;
            int err = CORE_ERR_NOMEM;
            if (dims_ok((uint32_t)sw, (uint32_t)sh) && sink_init(&s, sw, sh, px)) {
                const unsigned char *q = rgb;
                for (int y = 0; y < sh; y++)
                    for (int x = 0; x < sw; x++, q += 3) sink_px(&s, x, y, q[0], q[1], q[2]);
                sink_finish(&s, out);
                free(s.sum);
                err = CORE_OK;
            }
            lib_img_free(rgb);
            if (err == CORE_OK) return err;
        }
    }
    return sof == 0xC2 || sof == 0xC0 ? jpeg_dc(p, n, px, out, sof == 0xC0) : CORE_ERR_UNSUPP;
}

/* ---- PNG: a streaming inflate feeding a scanline filter ---- */
typedef struct png {
    const uint8_t *file;
    size_t n, next;              /* next chunk */
    const uint8_t *in;
    size_t in_n;
    uint32_t acc;
    int have;
    bool eof;
    uint8_t *win;
    uint32_t wpos, total;
    /* scanlines */
    uint32_t w, h, y, x, rowbytes, bpp;
    unsigned depth, type, npal;
    uint8_t *row, *prev;
    int filter;
    uint8_t pal[256 * 3], trns[256];
    sink s;
} png;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static int png_byte(png *g)
{
    while (!g->in_n) {
        if (g->next + 12 > g->n) { g->eof = true; return 0; }
        uint32_t len = be32(g->file + g->next);
        if (len > g->n - g->next - 8 || memcmp(g->file + g->next + 4, "IDAT", 4)) { g->eof = true; return 0; }
        g->in = g->file + g->next + 8;
        g->in_n = len;
        g->next += (size_t)len + 12;
    }
    g->in_n--;
    return *g->in++;
}

static uint32_t zbits(png *g, int k)
{
    while (g->have < k) {
        g->acc |= (uint32_t)png_byte(g) << g->have;
        g->have += 8;
    }
    uint32_t v = g->acc & ((1u << k) - 1);
    g->acc >>= k;
    g->have -= k;
    return v;
}

typedef struct zh { uint16_t count[16], sym[288]; } zh;

static bool zbuild(zh *h, const uint8_t *len, int n)
{
    uint16_t off[16] = {0};
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int i = 1; i < 16; i++) {
        left = left * 2 - h->count[i];
        if (left < 0) return false;
    }
    for (int i = 1; i < 15; i++) off[i + 1] = (uint16_t)(off[i] + h->count[i]);
    for (int i = 0; i < n; i++)
        if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
    return true;
}

static int zsym(png *g, const zh *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)zbits(g, 1);
        int count = h->count[len];
        if (code - first < count) return h->sym[index + code - first];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static void png_line(png *g)
{
    uint8_t *r = g->row;
    const uint8_t *u = g->prev;
    for (uint32_t i = 0; i < g->rowbytes; i++) {
        int a = i >= g->bpp ? r[i - g->bpp] : 0, b = u[i], c = i >= g->bpp ? u[i - g->bpp] : 0, v = 0;
        if (g->filter == 1) v = a;
        else if (g->filter == 2) v = b;
        else if (g->filter == 3) v = (a + b) / 2;
        else if (g->filter == 4) {
            int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
            v = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
        }
        r[i] = (uint8_t)(r[i] + v);
    }
    unsigned ch = g->type == 2 ? 3 : g->type == 4 ? 2 : g->type == 6 ? 4 : 1;
    unsigned step = g->depth == 16 ? 2 : 1;
    for (uint32_t x = 0; x < g->w; x++) {
        unsigned v[4] = {0, 0, 0, 255};
        if (g->depth >= 8) {
            const uint8_t *p = r + (size_t)x * ch * step;
            for (unsigned k = 0; k < ch; k++) v[k] = p[k * step];
        } else {
            uint32_t bitpos = x * g->depth;
            v[0] = (unsigned)(r[bitpos / 8] >> (8 - g->depth - bitpos % 8)) & ((1u << g->depth) - 1);
        }
        unsigned red, grn, blu, al = 255;
        if (g->type == 3) {
            unsigned i = v[0] < g->npal ? v[0] : 0;
            red = g->pal[3 * i]; grn = g->pal[3 * i + 1]; blu = g->pal[3 * i + 2];
            al = g->trns[i];
        } else if (g->type == 0 || g->type == 4) {
            red = grn = blu = g->depth < 8 ? v[0] * 255 / ((1u << g->depth) - 1) : v[0];
            if (g->type == 4) al = v[1];
        } else {
            red = v[0]; grn = v[1]; blu = v[2];
            if (g->type == 6) al = v[3];
        }
        if (al != 255) { red = red * al / 255; grn = grn * al / 255; blu = blu * al / 255; }
        sink_px(&g->s, (int)x, (int)g->y, red, grn, blu);
    }
    uint8_t *t = g->row; g->row = g->prev; g->prev = t;
    g->y++;
}

static bool png_emit(png *g, uint8_t c)
{
    g->win[g->wpos++ & 32767] = c;
    g->total++;
    if (g->y >= g->h) return false;
    if (g->filter < 0) {
        if (c > 4) return false;
        g->filter = c;
        g->x = 0;
    } else {
        g->row[g->x++] = c;
        if (g->x == g->rowbytes) { png_line(g); g->filter = -1; }
    }
    return true;
}

static bool png_inflate(png *g)
{
    static const uint16_t lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    zh lit, dist;
    uint32_t cmf = zbits(g, 8), flg = zbits(g, 8);
    if ((cmf & 15) != 8 || (cmf << 8 | flg) % 31 || (flg & 32)) return false;
    for (;;) {
        uint32_t final = zbits(g, 1), type = zbits(g, 2);
        if (g->eof || type == 3) return false;
        if (type == 0) {
            g->acc = 0; g->have = 0;
            uint32_t len = zbits(g, 16), nlen = zbits(g, 16);
            if ((len ^ 0xFFFF) != nlen) return false;
            while (len--) {
                uint8_t c = (uint8_t)zbits(g, 8);
                if (g->eof) return false;
                if (!png_emit(g, c)) return g->y >= g->h;
            }
        } else {
            uint8_t l[320] = {0};
            if (type == 1) {
                for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                if (!zbuild(&lit, l, 288)) return false;
                memset(l, 5, 30);
                if (!zbuild(&dist, l, 30)) return false;
            } else {
                int nlit = (int)zbits(g, 5) + 257, ndist = (int)zbits(g, 5) + 1, ncode = (int)zbits(g, 4) + 4;
                if (nlit > 286 || ndist > 30) return false;
                uint8_t cl[19] = {0};
                for (int i = 0; i < ncode; i++) cl[order[i]] = (uint8_t)zbits(g, 3);
                if (!zbuild(&lit, cl, 19)) return false;
                for (int i = 0; i < nlit + ndist;) {
                    int s = zsym(g, &lit), rep;
                    uint8_t v = 0;
                    if (s < 0 || g->eof) return false;
                    if (s < 16) { l[i++] = (uint8_t)s; continue; }
                    if (s == 16) { if (!i) return false; v = l[i - 1]; rep = 3 + (int)zbits(g, 2); }
                    else if (s == 17) rep = 3 + (int)zbits(g, 3);
                    else rep = 11 + (int)zbits(g, 7);
                    if (rep > nlit + ndist - i) return false;
                    while (rep--) l[i++] = v;
                }
                if (!zbuild(&lit, l, nlit) || !zbuild(&dist, l + nlit, ndist)) return false;
            }
            for (;;) {
                int s = zsym(g, &lit);
                if (s < 0 || g->eof) return false;
                if (s == 256) break;
                if (s < 256) {
                    if (!png_emit(g, (uint8_t)s)) return g->y >= g->h;
                    continue;
                }
                if (s > 285) return false;
                uint32_t len = lbase[s - 257] + zbits(g, lext[s - 257]);
                int d = zsym(g, &dist);
                if (d < 0 || d > 29) return false;
                uint32_t back = dbase[d] + zbits(g, dext[d]);
                if (back > g->total || back > 32768) return false;
                while (len--)
                    if (!png_emit(g, g->win[(g->wpos - back) & 32767])) return g->y >= g->h;
            }
        }
        if (g->y >= g->h) return true;
        if (final) return false;
    }
}

static int png_decode(const uint8_t *p, size_t n, int px, uint16_t *out)
{
    if (n < 33 || be32(p + 8) != 13 || memcmp(p + 12, "IHDR", 4)) return CORE_ERR_CORRUPT;
    png *g = calloc(1, sizeof *g);
    if (!g) return CORE_ERR_NOMEM;
    int err = CORE_ERR_CORRUPT;
    g->file = p; g->n = n;
    g->w = be32(p + 16); g->h = be32(p + 20);
    g->depth = p[24]; g->type = p[25];
    bool depth_ok = g->depth == 8 || (g->depth == 16 && g->type != 3) ||
                    ((g->depth == 1 || g->depth == 2 || g->depth == 4) && (g->type == 0 || g->type == 3));
    if (!dims_ok(g->w, g->h) || !depth_ok || g->type == 1 || g->type == 5 || g->type > 6) goto done;
    if (p[28]) { err = CORE_ERR_UNSUPP; goto done; }      /* interlaced */
    memset(g->trns, 255, sizeof g->trns);
    size_t pos = 33;
    while (pos + 12 <= n) {
        uint32_t len = be32(p + pos);
        if (len > n - pos - 8) goto done;
        if (!memcmp(p + pos + 4, "IDAT", 4)) break;
        if (!memcmp(p + pos + 4, "PLTE", 4) && len <= 768) {
            memcpy(g->pal, p + pos + 8, len);
            g->npal = len / 3;
        } else if (!memcmp(p + pos + 4, "tRNS", 4) && g->type == 3 && len <= 256) memcpy(g->trns, p + pos + 8, len);
        pos += (size_t)len + 12;
    }
    g->next = pos;
    if (g->type == 3 && !g->npal) goto done;
    unsigned ch = g->type == 2 ? 3 : g->type == 4 ? 2 : g->type == 6 ? 4 : 1;
    g->rowbytes = (g->w * ch * g->depth + 7) / 8;
    g->bpp = (ch * g->depth + 7) / 8;
    g->filter = -1;
    g->win = malloc(32768);
    g->row = calloc(1, g->rowbytes);
    g->prev = calloc(1, g->rowbytes);
    if (!g->win || !g->row || !g->prev || !sink_init(&g->s, (int)g->w, (int)g->h, px)) { err = CORE_ERR_NOMEM; goto done; }
    if (png_inflate(g) && g->y == g->h) { sink_finish(&g->s, out); err = CORE_OK; }
done:
    free(g->s.sum);
    free(g->win);
    free(g->row);
    free(g->prev);
    free(g);
    return err;
}

/* ---- BMP: 8, 24 and 32 bit, not compressed ---- */
static int bmp(const uint8_t *p, size_t n, int px, uint16_t *out)
{
    if (n < 54) return CORE_ERR_CORRUPT;
    #define LE32(o) ((uint32_t)p[o] | (uint32_t)p[(o) + 1] << 8 | (uint32_t)p[(o) + 2] << 16 | (uint32_t)p[(o) + 3] << 24)
    uint32_t data = LE32(10), hs = LE32(14), w = LE32(18), rh = LE32(22), comp = LE32(30), used = LE32(46);
    unsigned bpp = (unsigned)p[28] | (unsigned)p[29] << 8;
    bool top = rh > 0x7FFFFFFFu;
    uint32_t h = top ? 0u - rh : rh;
    if (hs < 40 || hs > 256 || !dims_ok(w, h) || (comp != 0 && !(comp == 3 && bpp == 32))) return CORE_ERR_UNSUPP;
    if (bpp != 8 && bpp != 24 && bpp != 32) return CORE_ERR_UNSUPP;
    size_t stride = ((size_t)w * bpp + 31) / 32 * 4, pal = 14 + hs, npal = used && used <= 256 ? used : 256;
    if (data > n || stride * h > n - data || (bpp == 8 && (pal > n || npal * 4 > n - pal))) return CORE_ERR_CORRUPT;
    sink s;
    if (!sink_init(&s, (int)w, (int)h, px)) return CORE_ERR_NOMEM;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *r = p + data + stride * (top ? y : h - 1 - y);
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *c = r + (size_t)x * (bpp / 8);
            if (bpp == 8) c = p + pal + 4 * (size_t)(*c < npal ? *c : 0);
            sink_px(&s, (int)x, (int)y, c[2], c[1], c[0]);
        }
    }
    sink_finish(&s, out);
    free(s.sum);
    return CORE_OK;
}

int lib_image(const uint8_t *p, size_t n, int px, uint16_t *out)
{
    if (!p || !out || px < 1 || px > 480 || n > LIB_ART_MAX_BYTES) return CORE_ERR_ARG;
    if (n > 3 && p[0] == 0xFF && p[1] == 0xD8) return jpeg(p, n, px, out);
    if (n > 8 && !memcmp(p, "\x89PNG\r\n\x1a\n", 8)) return png_decode(p, n, px, out);
    if (n > 2 && p[0] == 'B' && p[1] == 'M') return bmp(p, n, px, out);
    return CORE_ERR_UNSUPP;
}

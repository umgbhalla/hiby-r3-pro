/* svc_util.c - see svc_util.h. Written from the public descriptions of the algorithms
 * (RFC 1321, FIPS 180, RFC 2898, RFC 8259). */
#include "svc_util.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- hashes ------------------------------------------------------------- */
uint32_t svc_crc32(uint32_t crc, const void *data, size_t n)
{
    static const uint32_t t[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    const uint8_t *p = data;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = t[crc & 15] ^ (crc >> 4);
        crc = t[crc & 15] ^ (crc >> 4);
    }
    return ~crc;
}

static uint32_t rol(uint32_t v, unsigned s) { return (v << s) | (v >> (32 - s)); }
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void md5_block(uint32_t h[4], const uint8_t *p)
{
    static const uint32_t k[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391
    };
    static const uint8_t s[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], w[16];
    for (int i = 0; i < 16; i++) w[i] = le32(p + 4 * i);
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16)      { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) & 15; }
        else             { f = c ^ (b | ~d);       g = (7 * i) & 15; }
        f += a + k[i] + w[g];
        a = d; d = c; c = b;
        b += rol(f, s[(i >> 4) * 4 + (i & 3)]);
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}

void svc_md5_init(svc_md5 *m)
{
    memset(m, 0, sizeof *m);
    m->h[0] = 0x67452301; m->h[1] = 0xefcdab89; m->h[2] = 0x98badcfe; m->h[3] = 0x10325476;
}

void svc_md5_add(svc_md5 *m, const void *data, size_t n)
{
    const uint8_t *p = data;
    size_t have = (size_t)(m->len & 63);
    m->len += n;
    if (have) {
        size_t take = 64 - have < n ? 64 - have : n;
        memcpy(m->buf + have, p, take);
        p += take; n -= take;
        if (have + take < 64) return;
        md5_block(m->h, m->buf);
    }
    for (; n >= 64; p += 64, n -= 64) md5_block(m->h, p);
    if (n) memcpy(m->buf, p, n);
}

void svc_md5_end(svc_md5 *m, uint8_t out[16])
{
    static const uint8_t pad[64] = { 0x80 };
    uint64_t bits = m->len * 8;
    uint8_t tail[8];
    for (int i = 0; i < 8; i++) tail[i] = (uint8_t)(bits >> (8 * i));
    size_t have = (size_t)(m->len & 63);
    svc_md5_add(m, pad, have < 56 ? 56 - have : 120 - have);
    svc_md5_add(m, tail, 8);
    for (int i = 0; i < 16; i++) out[i] = (uint8_t)(m->h[i / 4] >> (8 * (i & 3)));
}

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i >= 16) w[i & 15] = rol(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5a827999; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
        else             { f = b ^ c ^ d;                   k = 0xca62c1d6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i & 15];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static const uint32_t sha1_start[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };

/* Hash of one key block that is already in h, then n bytes. n <= 119. */
static void sha1_tail(uint32_t h[5], const uint8_t *data, size_t n)
{
    uint8_t b[128] = { 0 };
    size_t blocks = n + 9 <= 64 ? 1 : 2;
    uint32_t bits = (uint32_t)(64 + n) * 8;
    memcpy(b, data, n);
    b[n] = 0x80;
    for (int i = 0; i < 4; i++) b[blocks * 64 - 1 - (size_t)i] = (uint8_t)(bits >> (8 * i));
    for (size_t i = 0; i < blocks; i++) sha1_block(h, b + 64 * i);
}

static void be_bytes(const uint32_t h[5], uint8_t out[20])
{
    for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i & 3)));
}

void svc_wpa_psk(const char *password, const void *ssid, size_t ssid_len, uint8_t out[32])
{
    uint8_t key[64] = { 0 }, msg[36], u[20], t[20];
    uint32_t in0[5], out0[5], h[5];
    size_t n = strlen(password);
    if (n > 64) n = 64;               /* callers allow 63 */
    if (ssid_len > 32) ssid_len = 32;
    memcpy(key, password, n);
    for (int i = 0; i < 64; i++) key[i] ^= 0x36;
    memcpy(in0, sha1_start, sizeof in0);
    sha1_block(in0, key);
    for (int i = 0; i < 64; i++) key[i] ^= 0x36 ^ 0x5c;
    memcpy(out0, sha1_start, sizeof out0);
    sha1_block(out0, key);
    for (int part = 0; part < 2; part++) {
        memcpy(msg, ssid, ssid_len);
        memset(msg + ssid_len, 0, 3);
        msg[ssid_len + 3] = (uint8_t)(part + 1);
        size_t len = ssid_len + 4;
        memset(t, 0, sizeof t);
        for (int r = 0; r < 4096; r++) {
            memcpy(h, in0, sizeof h);
            sha1_tail(h, r ? u : msg, r ? 20 : len);
            be_bytes(h, u);
            memcpy(h, out0, sizeof h);
            sha1_tail(h, u, 20);
            be_bytes(h, u);
            for (int i = 0; i < 20; i++) t[i] ^= u[i];
        }
        memcpy(out + 20 * part, t, part ? 12 : 20);
    }
    svc_wipe(key, sizeof key);
    svc_wipe(in0, sizeof in0);
    svc_wipe(out0, sizeof out0);
    svc_wipe(t, sizeof t);
    svc_wipe(u, sizeof u);
}

void svc_wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

/* ---- text --------------------------------------------------------------- */
void svc_hex(char *out, const void *data, size_t n)
{
    static const char d[] = "0123456789abcdef";
    const uint8_t *p = data;
    for (size_t i = 0; i < n; i++) { *out++ = d[p[i] >> 4]; *out++ = d[p[i] & 15]; }
    *out = 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int svc_unhex(void *out, size_t n, const char *hex)
{
    uint8_t *o = out;
    for (size_t i = 0; i < n; i++) {
        int a = hexval(hex[2 * i]);
        int b = a < 0 ? -1 : hexval(hex[2 * i + 1]);
        if (b < 0) return CORE_ERR_ARG;
        o[i] = (uint8_t)(a << 4 | b);
    }
    return hex[2 * n] ? CORE_ERR_ARG : CORE_OK;
}

/* Length of the valid UTF-8 character at s, 0 when it is not valid. */
static size_t utf8_len(const uint8_t *s)
{
    if (s[0] < 0x80) return 1;
    size_t n = s[0] >= 0xc2 && s[0] <= 0xdf ? 2 : (s[0] & 0xf0) == 0xe0 ? 3 : s[0] >= 0xf0 && s[0] <= 0xf4 ? 4 : 0;
    for (size_t i = 1; i < n; i++) if ((s[i] & 0xc0) != 0x80) return 0;
    if (n == 3 && ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] > 0x9f))) return 0;
    if (n == 4 && ((s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] > 0x8f))) return 0;
    return n;
}

static void copy_text(char *dst, size_t cap, const char *src, int clean)
{
    size_t o = 0;
    if (!cap) return;
    for (const uint8_t *s = (const uint8_t *)src; *s;) {
        size_t n = utf8_len(s), step = n ? n : 1;
        if (o + step >= cap) break;
        if (clean && !n) dst[o] = '?';
        else if (clean && (*s < 32 || *s == 127)) dst[o] = ' ';
        else memcpy(dst + o, s, step);
        o += step;
        s += step;
    }
    dst[o] = 0;
}

void svc_copy(char *dst, size_t cap, const char *src) { copy_text(dst, cap, src, 0); }
void svc_clean(char *dst, size_t cap, const char *src) { copy_text(dst, cap, src, 1); }

int svc_starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

static int mac_at(const char *s, int loose, char out[18])
{
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) {
            if (s[i] != ':' && !(loose && s[i] == '_')) return 0;
            out[i] = ':';
        } else {
            if (hexval(s[i]) < 0) return 0;
            out[i] = (char)(s[i] >= 'a' ? s[i] - 32 : s[i]);
        }
    }
    out[17] = 0;
    return 1;
}

int svc_is_mac(const char *s)
{
    char t[18];
    return s && mac_at(s, 0, t) && s[17] == 0;
}

int svc_find_mac(const char *text, char out[18])
{
    for (; *text; text++)
        if (mac_at(text, 1, out)) return 1;
    out[0] = 0;
    return 0;
}

long svc_num(const char *text, long def)
{
    while (*text && *text != '-' && (*text < '0' || *text > '9')) text++;
    if (!*text) return def;
    char *end;
    long v = strtol(text, &end, 10);
    return end == text || v == LONG_MAX || v == LONG_MIN ? def : v;
}

int svc_line_value(const char *text, const char *key, char *out, size_t cap)
{
    size_t k = strlen(key);
    out[0] = 0;
    while (*text) {
        size_t n = strcspn(text, "\r\n");
        if (n > k && !memcmp(text, key, k) && text[k] == '=') {
            size_t v = n - k - 1;
            if (v >= cap) v = cap - 1;
            memcpy(out, text + k + 1, v);
            out[v] = 0;
            return 1;
        }
        text += n;
        text += strspn(text, "\r\n");
    }
    return 0;
}

int svc_ssid_decode(const char *in, size_t n, char out[33])
{
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        int c = (uint8_t)in[i++];
        if (c == '\\' && i < n) {
            int e = in[i++];
            switch (e) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'e': c = 27; break;
            case 'x': {
                if (n - i < 2) return -1;
                int a = hexval(in[i]), b = hexval(in[i + 1]);
                if (a < 0 || b < 0) return -1;
                c = a << 4 | b;
                i += 2;
                break;
            }
            default: c = (uint8_t)e;
            }
        }
        if (!c || o >= 32) return -1;
        out[o++] = (char)c;
    }
    out[o] = 0;
    return (int)o;
}

/* ---- Bluetooth lists ---------------------------------------------------- */
typedef struct bt_node {
    svc_bt_device d;
    int8_t audio;        /* -1 unknown */
} bt_node;

typedef struct bt_ctx { svc_bt_device *out; int n, max; } bt_ctx;

static void bt_commit(bt_ctx *x, const bt_node *nd)
{
    if (!nd->d.addr[0]) return;
    int i = 0;
    while (i < x->n && strcmp(x->out[i].addr, nd->d.addr)) i++;
    if (i == x->max) return;
    if (i == x->n) x->n++;
    x->out[i] = nd->d;
    x->out[i].audio = nd->audio != 0;     /* unknown counts as audio: better listed than hidden */
    if (!x->out[i].name[0]) svc_copy(x->out[i].name, sizeof x->out[i].name, nd->d.addr);
}

/* Reads a JSON string at p (after the quote). Returns the place after the closing quote, NULL at the end. */
static const char *json_str(const char *p, const char *end, char *out, size_t cap)
{
    size_t o = 0;
    while (p < end && *p != '"') {
        char u[4];
        size_t n = 1;
        u[0] = *p++;
        if (u[0] == '\\') {
            if (p >= end) break;
            char c = *p++;
            if (c == 'u') {
                uint32_t v = 0;
                for (int pass = 0; pass < 2; pass++) {
                    uint32_t w = 0;
                    if (end - p < 4) return NULL;
                    for (int i = 0; i < 4; i++) {
                        int h = hexval(p[i]);
                        if (h < 0) return NULL;
                        w = w << 4 | (uint32_t)h;
                    }
                    p += 4;
                    if (!pass) {
                        v = w;
                        if (w < 0xd800 || w > 0xdbff || end - p < 6 || p[0] != '\\' || p[1] != 'u') break;
                        p += 2;
                    } else if (w >= 0xdc00 && w <= 0xdfff) {
                        v = 0x10000 + ((v - 0xd800) << 10) + (w - 0xdc00);
                    } else {
                        v = '?';
                    }
                }
                if (!v || (v >= 0xd800 && v <= 0xdfff)) v = '?';
                if (v < 0x80) u[0] = (char)v;
                else if (v < 0x800) { u[0] = (char)(0xc0 | v >> 6); u[1] = (char)(0x80 | (v & 63)); n = 2; }
                else if (v < 0x10000) {
                    u[0] = (char)(0xe0 | v >> 12); u[1] = (char)(0x80 | (v >> 6 & 63)); u[2] = (char)(0x80 | (v & 63)); n = 3;
                } else {
                    u[0] = (char)(0xf0 | v >> 18); u[1] = (char)(0x80 | (v >> 12 & 63));
                    u[2] = (char)(0x80 | (v >> 6 & 63)); u[3] = (char)(0x80 | (v & 63)); n = 4;
                }
            } else {
                u[0] = c == 'n' || c == 'r' || c == 't' || c == 'b' || c == 'f' ? ' ' : c;
            }
        }
        if (!u[0]) u[0] = '?';
        if (o + n < cap) { memcpy(out + o, u, n); o += n; }
        else cap = o + 1;                 /* full: keep reading, store nothing more */
    }
    out[o] = 0;
    return p < end ? p + 1 : NULL;
}

static int has_word(const char *s, const char *lower)
{
    size_t n = strlen(lower);
    for (; *s; s++) {
        size_t i = 0;
        while (i < n && ((s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i]) == lower[i]) i++;
        if (i == n) return 1;
    }
    return 0;
}

static void bt_value(bt_node *nd, const char *key, const char *val, int is_str)
{
    int yes = !strcmp(val, "true") || !strcmp(val, "yes") || !strcmp(val, "1");
    if (has_word(key, "address") || !strcmp(key, "MAC")) {     /* MAC: what bt-adapter of this player writes */
        char m[18];
        if (svc_is_mac(val) && svc_find_mac(val, m)) memcpy(nd->d.addr, m, sizeof m);
    } else if (!strcmp(key, "Alias")) {
        if (val[0]) svc_clean(nd->d.name, sizeof nd->d.name, val);
    } else if (!strcmp(key, "Name")) {
        if (!nd->d.name[0]) svc_clean(nd->d.name, sizeof nd->d.name, val);
    } else if (!strcmp(key, "Paired")) {
        nd->d.paired = (uint8_t)yes;
    } else if (!strcmp(key, "Connected")) {
        nd->d.connected = (uint8_t)yes;
    } else if (!strcmp(key, "Icon")) {
        if (svc_starts(val, "audio")) nd->audio = 1;
        else if (val[0] && nd->audio < 0) nd->audio = 0;
    } else if (!strcmp(key, "Class")) {
        char *e;
        unsigned long c = strtoul(val, &e, 0);
        if (e != val && c) {
            if ((c >> 8 & 31) == 4 || (c >> 18 & 1)) nd->audio = 1;   /* audio device, or "rendering" */
            else if (nd->audio < 0) nd->audio = 0;
        }
    } else if (is_str && (has_word(val, "0000110b-") || has_word(val, "audiosink") || has_word(val, "audio sink"))) {
        nd->audio = 1;                     /* the A2DP sink UUID, in any list */
    }
}

static int bt_json(const char *p, const char *end, bt_ctx *x)
{
    enum { DEEP = 8 };
    bt_node st[DEEP];
    uint8_t arr[DEEP];                     /* 1: this level is an array */
    char key[40] = "", val[160];
    int depth = -1, skip = 0, want_val = 0;
    while (p < end) {
        char c = *p++;
        if (c == '{' || c == '[') {
            if (depth + 1 >= DEEP) { skip++; continue; }
            if (skip) { skip++; continue; }
            depth++;
            arr[depth] = c == '[';
            if (depth && arr[depth]) st[depth] = st[depth - 1];   /* an array adds to its owner */
            else {
                memset(&st[depth], 0, sizeof st[depth]);
                st[depth].audio = -1;
                if (want_val && svc_is_mac(key)) svc_find_mac(key, st[depth].d.addr);
            }
            want_val = 0;
        } else if (c == '}' || c == ']') {
            if (skip) { skip--; continue; }
            if (depth < 0) return 0;
            if (arr[depth]) { if (depth) st[depth - 1] = st[depth]; }
            else bt_commit(x, &st[depth]);
            depth--;
            key[0] = 0;
            want_val = 0;
        } else if (c == '"') {
            p = json_str(p, end, val, sizeof val);
            if (!p) return 0;
            if (skip || depth < 0) continue;
            const char *q = p;
            while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
            if (!want_val && !arr[depth] && q < end && *q == ':') {
                svc_copy(key, sizeof key, val);
                p = q + 1;
                want_val = 1;
            } else {
                bt_value(&st[depth], arr[depth] ? "" : key, val, 1);
                want_val = 0;
            }
        } else if (c == ',') {
            want_val = 0;
        } else if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-') {
            size_t o = 0;
            p--;
            while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != '"' && (uint8_t)*p > ' ') {
                if (o < sizeof val - 1) val[o++] = *p;
                p++;
            }
            val[o] = 0;
            if (!skip && depth >= 0 && want_val) bt_value(&st[depth], key, val, 0);
            want_val = 0;
        }
    }
    return 1;
}

int svc_bt_list_parse(const char *text, size_t n, svc_bt_device *out, int max)
{
    bt_ctx x = { out, 0, max };
    const char *end = text + n, *p = text;
    while (p < end && (uint8_t)*p <= ' ') p++;
    if (p < end && (*p == '{' || *p == '[')) {
        bt_json(p, end, &x);
        return x.n;
    }
    while (p < end) {                      /* one device on each line */
        char line[320], *at = NULL;
        size_t o = 0;
        while (p < end && *p != '\n') { if (o < sizeof line - 1 && *p) line[o++] = *p; p++; }
        if (p < end) p++;
        line[o] = 0;
        bt_node nd;
        memset(&nd, 0, sizeof nd);
        nd.audio = -1;
        /* "name (address)", and a name may look like an address itself: the one that ends the line counts.
         * Else the first one: "address name". */
        for (char *m = line; *m; m++) {
            char t[18];
            if (!mac_at(m, 1, t) || (at && m[17 + strspn(m + 17, " \t\r)]")])) continue;
            at = m;
            memcpy(nd.d.addr, t, sizeof t);
        }
        if (!at) continue;
        /* the name is what is left without the address and the brackets round it */
        memmove(at, at + 17, strlen(at + 17) + 1);
        for (char *m = line; *m; m++) if (*m == '(' || *m == ')' || *m == '[' || *m == ']') *m = ' ';
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        size_t len = strlen(s);
        while (len && (uint8_t)s[len - 1] <= ' ') s[--len] = 0;
        svc_clean(nd.d.name, sizeof nd.d.name, s);
        bt_commit(&x, &nd);
    }
    return x.n;
}

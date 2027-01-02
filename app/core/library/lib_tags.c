/* lib_tags.c - ID3v1, ID3v2, APEv2, Vorbis comments, and the collector that turns raw
 * bytes into core_tags. Every length is checked against what is left. Owner: core/library. */
#include "lib_int.h"

#include <stdio.h>

#define FIELD_MAX      4096u
#define LONG_MAX_BYTES (256u << 10)
#define ID3_LOAD_MAX   (8u << 20)

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }

static bool long_field(int f) { return f == F_LYRICS || f == F_CUE; }

void lib_col_set(lib_col *c, int field, const void *p, size_t n, lib_enc enc)
{
    if (field < 0 || field >= F_COUNT || c->f[field].p) return;
    if (field == F_LYRICS) c->m->has_lyrics = 1;
    if (long_field(field) && !(c->flags & LIB_WANT_TEXT)) return;
    size_t max = long_field(field) ? LONG_MAX_BYTES : FIELD_MAX;
    if (n > max) n = max;
    const uint8_t *s = p;
    bool any = false;
    for (size_t i = 0; i < n && !any; i++) any = s[i] > ' ' && !(s[i] >= 0xFE);
    if (!any) return;
    uint8_t *q = lib_alloc(n);
    if (!q) return;
    memcpy(q, p, n);
    c->f[field].p = q;
    c->f[field].len = (uint32_t)n;
    c->f[field].enc = (uint8_t)enc;
}

void lib_col_key(lib_col *c, const char *key, size_t klen, const void *val, size_t vlen, lib_enc enc)
{
    static const struct { const char *k; int f; } map[] = {
        {"title", F_TITLE}, {"artist", F_ARTIST}, {"album", F_ALBUM},
        {"albumartist", F_ALBUMARTIST}, {"album artist", F_ALBUMARTIST}, {"album_artist", F_ALBUMARTIST},
        {"genre", F_GENRE}, {"composer", F_COMPOSER}, {"date", F_DATE}, {"year", F_DATE},
        {"originaldate", F_DATE}, {"tracknumber", F_TRACK}, {"track", F_TRACK},
        {"discnumber", F_DISC}, {"disc", F_DISC},
        {"replaygain_track_gain", F_RG_TG}, {"replaygain_album_gain", F_RG_AG},
        {"replaygain_track_peak", F_RG_TP}, {"replaygain_album_peak", F_RG_AP},
        {"r128_track_gain", F_R128_T}, {"r128_album_gain", F_R128_A},
        {"lyrics", F_LYRICS}, {"unsyncedlyrics", F_LYRICS}, {"unsynced lyrics", F_LYRICS},
        {"cuesheet", F_CUE},
    };
    char k[32];
    if (klen >= sizeof k) return;
    memcpy(k, key, klen);
    k[klen] = 0;
    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (lib_ieq(k, map[i].k)) { lib_col_set(c, map[i].f, val, vlen, enc); return; }
}

void lib_col_art(lib_col *c, lib_art_kind kind, int64_t off, int64_t len, int pic_type)
{
    int rank = pic_type == 3 ? 2 : 1;   /* a front cover beats the first picture */
    if (len <= 0 || len > (int64_t)LIB_ART_MAX_BYTES * 2 || off < 0 || off > UINT32_MAX || rank <= c->art_rank) return;
    c->art_rank = rank;
    c->m->art_kind = kind;
    c->m->art_off = (uint32_t)off;
    c->m->art_len = (uint32_t)len;
}

void lib_col_genre_num(lib_col *c, unsigned n)
{
    static const char *const g[] = {
        "Blues","Classic Rock","Country","Dance","Disco","Funk","Grunge","Hip-Hop","Jazz","Metal",
        "New Age","Oldies","Other","Pop","R&B","Rap","Reggae","Rock","Techno","Industrial",
        "Alternative","Ska","Death Metal","Pranks","Soundtrack","Euro-Techno","Ambient","Trip-Hop","Vocal","Jazz+Funk",
        "Fusion","Trance","Classical","Instrumental","Acid","House","Game","Sound Clip","Gospel","Noise",
        "Alternative Rock","Bass","Soul","Punk","Space","Meditative","Instrumental Pop","Instrumental Rock","Ethnic","Gothic",
        "Darkwave","Techno-Industrial","Electronic","Pop-Folk","Eurodance","Dream","Southern Rock","Comedy","Cult","Gangsta",
        "Top 40","Christian Rap","Pop/Funk","Jungle","Native American","Cabaret","New Wave","Psychedelic","Rave","Showtunes",
        "Trailer","Lo-Fi","Tribal","Acid Punk","Acid Jazz","Polka","Retro","Musical","Rock & Roll","Hard Rock" };
    if (n < sizeof g / sizeof *g) lib_col_set(c, F_GENRE, g[n], strlen(g[n]), ENC_UTF8);
}

/* ---- ID3v1 ---- */
void lib_id3v1(lib_col *c)
{
    uint8_t t[128];
    if (c->file->size < 128 || !lib_pread_all(c->file, c->file->size - 128, t, 128) || memcmp(t, "TAG", 3)) return;
    lib_col_set(c, F_TITLE, t + 3, 30, ENC_AUTO);
    lib_col_set(c, F_ARTIST, t + 33, 30, ENC_AUTO);
    lib_col_set(c, F_ALBUM, t + 63, 30, ENC_AUTO);
    lib_col_set(c, F_DATE, t + 93, 4, ENC_AUTO);
    if (!t[125] && t[126]) {
        char n[8];
        int k = snprintf(n, sizeof n, "%u", t[126]);
        lib_col_set(c, F_TRACK, n, (size_t)k, ENC_UTF8);
    }
    lib_col_genre_num(c, t[127]);
}

/* ---- ID3v2 ---- */
static uint32_t syncsafe(const uint8_t *p) { return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }

int64_t lib_id3v2_size(const lib_file *f, int64_t off)
{
    uint8_t h[10];
    if (!lib_pread_all(f, off, h, 10) || memcmp(h, "ID3", 3) || h[3] == 0xFF || h[3] < 2 || h[3] > 4) return 0;
    if ((h[6] | h[7] | h[8] | h[9]) & 0x80) return 0;
    return 10 + (int64_t)syncsafe(h + 6) + ((h[5] & 0x10) ? 10 : 0);
}

typedef struct src { const lib_file *f; const uint8_t *mem; int64_t base, len; } src;

static size_t src_read(const src *s, int64_t off, void *dst, size_t n)
{
    if (off < 0 || off >= s->len) return 0;
    if ((uint64_t)n > (uint64_t)(s->len - off)) n = (size_t)(s->len - off);
    if (s->mem) { memcpy(dst, s->mem + off, n); return n; }
    return lib_pread(s->f, s->base + off, dst, n);
}

static size_t deunsync(uint8_t *p, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        p[o++] = p[i];
        if (p[i] == 0xFF && i + 1 < n && p[i + 1] == 0) i++;
    }
    return o;
}

/* Where byte "clean" of the de-unsynchronised data sits in the stored data. */
static size_t raw_pos(const uint8_t *raw, size_t n, size_t clean)
{
    size_t o = 0, i = 0;
    for (; i < n && o < clean; i++, o++)
        if (raw[i] == 0xFF && i + 1 < n && raw[i + 1] == 0) i++;
    return i;
}

/* Length of a terminated string in the given ID3 encoding, terminator not counted. */
static size_t id3_strlen(const uint8_t *p, size_t n, int enc, size_t *skip)
{
    size_t i;
    if (enc == 1 || enc == 2) {
        for (i = 0; i + 1 < n; i += 2)
            if (!p[i] && !p[i + 1]) { *skip = i + 2; return i; }
    } else {
        for (i = 0; i < n; i++)
            if (!p[i]) { *skip = i + 1; return i; }
    }
    *skip = n;
    return n;
}

static lib_enc id3_enc(int e) { return e == 1 ? ENC_UTF16LE : e == 2 ? ENC_UTF16BE : e == 3 ? ENC_UTF8 : ENC_AUTO; }

static void id3_genre(lib_col *c, const uint8_t *p, size_t n, int enc)
{
    char g[CORE_TEXT];
    lib_convert(g, sizeof g, p, n, id3_enc(enc), false);
    const char *s = g;
    if (*s == '(') s++;
    unsigned v = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9' && digits < 4) { v = v * 10 + (unsigned)(*s++ - '0'); digits++; }
    if (digits && (!*s || (*s == ')' && !s[1]))) lib_col_genre_num(c, v);
    else if (digits && *s == ')') lib_col_set(c, F_GENRE, s + 1, strlen(s + 1), ENC_UTF8);
    else lib_col_set(c, F_GENRE, p, n, id3_enc(enc));
}

static void id3_text(lib_col *c, int field, const uint8_t *d, size_t n)
{
    if (n < 2) return;
    int enc = d[0];
    size_t skip, len = id3_strlen(d + 1, n - 1, enc, &skip);
    if (field == F_GENRE) id3_genre(c, d + 1, len, enc);
    else lib_col_set(c, field, d + 1, len, id3_enc(enc));
}

void lib_id3v2(lib_col *c, int64_t off, int64_t len_max)
{
    uint8_t h[10];
    if (!lib_id3v2_size(c->file, off) || !lib_pread_all(c->file, off, h, 10)) return;
    int ver = h[3];
    uint8_t flags = h[5];
    int64_t size = (int64_t)syncsafe(h + 6);
    if (ver == 2 && (flags & 0x40)) return;        /* compressed tag: undefined */
    if (size > len_max - 10) size = len_max - 10;
    if (size > c->file->size - off - 10) size = c->file->size - off - 10;
    if (size <= 0) return;

    src s = { c->file, NULL, off + 10, size };
    uint8_t *raw = NULL, *clean = NULL;
    size_t raw_len = 0;
    if ((flags & 0x80) && ver < 4) {               /* whole tag unsynchronised */
        if (size > (int64_t)ID3_LOAD_MAX) return;
        raw = lib_alloc((size_t)size);
        clean = lib_alloc((size_t)size);
        if (!raw || !clean) goto done;
        raw_len = lib_pread(c->file, off + 10, raw, (size_t)size);
        memcpy(clean, raw, raw_len);
        s.mem = clean;
        s.len = (int64_t)deunsync(clean, raw_len);
    }

    int64_t pos = 0;
    if (ver >= 3 && (flags & 0x40)) {              /* extended header */
        uint8_t e[4];
        if (src_read(&s, 0, e, 4) != 4) goto done;
        pos = ver == 4 ? (int64_t)syncsafe(e) : (int64_t)be32(e) + 4;
        if (pos < 4) goto done;
    }
    const size_t hl = ver == 2 ? 6 : 10;
    for (int frames = 0; frames < 2000 && pos >= 0 && pos <= s.len - (int64_t)hl; frames++) {
        uint8_t fh[10];
        if (src_read(&s, pos, fh, hl) != hl || !fh[0]) break;
        uint32_t fs;
        unsigned fmt = 0;
        if (ver == 2) fs = (uint32_t)fh[3] << 16 | (uint32_t)fh[4] << 8 | fh[5];
        else {
            fmt = fh[9];
            fs = be32(fh + 4);
            if (ver == 4 && !(fs & 0x80808080u)) {
                uint32_t ss = syncsafe(fh + 4);
                if (ss != fs) {            /* some writers use plain sizes in 2.4 */
                    uint8_t nx[1] = {0};
                    int64_t a = pos + 10 + (int64_t)ss;
                    bool ok = a == s.len || (src_read(&s, a, nx, 1) == 1 && (!nx[0] || (nx[0] >= 'A' && nx[0] <= 'Z')));
                    if (ok) fs = ss;
                }
            }
        }
        int64_t data = pos + (int64_t)hl;
        if (!fs || (int64_t)fs > s.len - data) break;
        pos = data + (int64_t)fs;

        char id[5] = {0};
        memcpy(id, fh, ver == 2 ? 3 : 4);
        static const char *const v2[] = {"TT2","TP1","TAL","TP2","TCO","TCM","TYE","TRK","TPA","TXX","PIC","ULT"};
        static const char *const v3[] = {"TIT2","TPE1","TALB","TPE2","TCON","TCOM","TYER","TRCK","TPOS","TXXX","APIC","USLT"};
        int kind = -1;
        for (int i = 0; i < 12; i++)
            if (!strcmp(id, ver == 2 ? v2[i] : v3[i])) kind = i;
        if (kind < 0 && !strcmp(id, "TDRC")) kind = 6;
        if (kind < 0) continue;

        bool funsync = false;
        int64_t n = fs;
        if (ver == 3) {
            if (fmt & 0xC0) continue;               /* compressed or encrypted */
            if (fmt & 0x20) { data++; n--; }
        } else if (ver == 4) {
            if (fmt & 0x0C) continue;
            if (fmt & 0x40) { data++; n--; }
            if (fmt & 0x01) { data += 4; n -= 4; }
            funsync = (fmt & 0x02) || (flags & 0x80);
        }
        if (n <= 1) continue;

        if (kind == 10) {                           /* picture */
            uint8_t ph[1024];
            size_t got = src_read(&s, data, ph, (size_t)(n < (int64_t)sizeof ph ? n : (int64_t)sizeof ph));
            if (got < 8) continue;
            int enc = ph[0];
            size_t i = 1, skip;
            if (ver == 2) i = 4;
            else { id3_strlen(ph + 1, got - 1, 0, &skip); i = 1 + skip; }
            if (i >= got) continue;
            int type = ph[i++];
            id3_strlen(ph + i, got - i, enc, &skip);
            i += skip;
            if (i >= got) continue;                 /* description longer than we look */
            if (raw) {
                size_t a = raw_pos(raw, raw_len, (size_t)data + i), b = raw_pos(raw, raw_len, (size_t)data + (size_t)n);
                lib_col_art(c, ART_UNSYNC, off + 10 + (int64_t)a, (int64_t)(b - a), type);
            } else {
                lib_col_art(c, funsync ? ART_UNSYNC : ART_RAW, s.base + data + (int64_t)i, n - (int64_t)i, type);
            }
            continue;
        }

        size_t max = kind == 11 ? LONG_MAX_BYTES : FIELD_MAX;
        if (kind == 11) {
            c->m->has_lyrics = 1;
            if (!(c->flags & LIB_WANT_TEXT)) continue;
        }
        size_t want = (uint64_t)n < max ? (size_t)n : max;
        uint8_t *d = lib_alloc(want);
        if (!d) continue;
        size_t got = src_read(&s, data, d, want);
        if (funsync) got = deunsync(d, got);
        if (kind == 9) {                            /* TXXX: description, value */
            if (got > 2) {
                int enc = d[0];
                size_t skip, len = id3_strlen(d + 1, got - 1, enc, &skip);
                char key[32];
                lib_convert(key, sizeof key, d + 1, len, id3_enc(enc), false);
                if (1 + skip < got)
                    lib_col_key(c, key, strlen(key), d + 1 + skip, got - 1 - skip, id3_enc(enc));
            }
        } else if (kind == 11) {                    /* USLT: encoding, language, description, text */
            if (got > 5) {
                int enc = d[0];
                size_t skip;
                id3_strlen(d + 4, got - 4, enc, &skip);
                if (4 + skip < got) lib_col_set(c, F_LYRICS, d + 4 + skip, got - 4 - skip, id3_enc(enc));
            }
        } else {
            static const int to[] = {F_TITLE, F_ARTIST, F_ALBUM, F_ALBUMARTIST, F_GENRE, F_COMPOSER, F_DATE, F_TRACK, F_DISC};
            id3_text(c, to[kind], d, got);
        }
        free(d);
    }
done:
    free(raw);
    free(clean);
}

/* ---- APEv2 ---- */
void lib_apev2(lib_col *c)
{
    uint8_t h[32];
    int64_t end = c->file->size;
    uint8_t v1[3];
    if (end >= 128 && lib_pread_all(c->file, end - 128, v1, 3) && !memcmp(v1, "TAG", 3)) end -= 128;
    if (end < 32 || !lib_pread_all(c->file, end - 32, h, 32) || memcmp(h, "APETAGEX", 8)) return;
    uint32_t size = le32(h + 12), count = le32(h + 16);
    if (size < 32 || size > (16u << 20) || (int64_t)size > end) return;
    int64_t pos = end - (int64_t)size, stop = end - 32;
    for (uint32_t i = 0; i < count && i < 1000 && pos < stop; i++) {
        uint8_t it[8 + 256];
        size_t got = lib_pread(c->file, pos, it, (size_t)(stop - pos < (int64_t)sizeof it ? stop - pos : (int64_t)sizeof it));
        if (got < 10) break;
        uint32_t vl = le32(it), fl = le32(it + 4);
        const uint8_t *z = memchr(it + 8, 0, got - 8);
        if (!z) break;
        size_t kl = (size_t)(z - (it + 8));
        int64_t val = pos + 8 + (int64_t)kl + 1;
        if ((int64_t)vl > stop - val) break;
        pos = val + (int64_t)vl;
        const char *key = (const char *)it + 8;
        if (lib_ieq(key, "Cover Art (Front)")) {    /* file name, NUL, picture */
            uint8_t nm[256];
            size_t g = lib_pread(c->file, val, nm, vl < sizeof nm ? vl : sizeof nm);
            const uint8_t *e = memchr(nm, 0, g);
            if (e) lib_col_art(c, ART_RAW, val + (e - nm) + 1, (int64_t)vl - (e - nm) - 1, 3);
        } else if (((fl >> 1) & 3) == 0 && vl) {
            size_t max = lib_ieq(key, "lyrics") || lib_ieq(key, "cuesheet") ? LONG_MAX_BYTES : FIELD_MAX;
            size_t want = vl < max ? vl : max;
            uint8_t *d = lib_alloc(want);
            if (!d) continue;
            lib_col_key(c, key, kl, d, lib_pread(c->file, val, d, want), ENC_AUTO);
            free(d);
        }
    }
}

/* ---- Vorbis comments ---- */
void lib_vorbis(lib_col *c, const uint8_t *p, size_t n)
{
    if (n < 8) return;
    uint32_t v = le32(p);
    if (v > n - 8) return;
    size_t pos = 4 + v;
    uint32_t count = le32(p + pos);
    pos += 4;
    for (uint32_t i = 0; i < count && n - pos >= 4; i++) {
        uint32_t len = le32(p + pos);
        pos += 4;
        if (len > n - pos) len = (uint32_t)(n - pos);   /* a cut block still gives its start */
        const uint8_t *s = p + pos, *eq = memchr(s, '=', len);
        pos += len;
        if (!eq) continue;
        size_t kl = (size_t)(eq - s);
        if (kl == 22) {
            char k[23];
            memcpy(k, s, 22);
            k[22] = 0;
            if (lib_ieq(k, "metadata_block_picture")) {
                c->m->art_kind = ART_OGG_B64;
                continue;
            }
        }
        lib_col_key(c, (const char *)s, kl, eq + 1, len - kl - 1, ENC_AUTO);
    }
}

size_t lib_b64(uint8_t *dst, const uint8_t *s, size_t n)
{
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];
        uint32_t v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26u;
        else if (c >= '0' && c <= '9') v = c - '0' + 52u;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') break;
        else continue;
        acc = acc << 6 | v;
        bits += 6;
        if (bits >= 8) { bits -= 8; dst[o++] = (uint8_t)(acc >> bits); }   /* dst may be s */
    }
    return o;
}

/* ---- collector to core_tags ---- */
static int to_int(const char *s, int max)
{
    while (*s == ' ') s++;
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); if (v > max) return max; }
    return v;
}

/* "-6.50 dB" in thousandths, without strtod */
static int32_t to_milli(const char *s, bool *ok)
{
    while (*s == ' ') s++;
    int sign = 1;
    if (*s == '-' || *s == '+') sign = *s++ == '-' ? -1 : 1;
    int64_t v = 0;
    int frac = -1;
    *ok = false;
    for (; (*s >= '0' && *s <= '9') || (*s == '.' && frac < 0); s++) {
        if (*s == '.') { frac = 0; continue; }
        *ok = true;
        if (frac >= 3) continue;
        v = v * 10 + (*s - '0');
        if (frac >= 0) frac++;
        if (v > 100000000) break;
    }
    if (frac < 0) frac = 0;
    for (; frac < 3; frac++) v *= 10;
    if (v > 1000000000) v = 1000000000;
    return (int32_t)(sign * v);
}

void lib_col_finish(lib_col *c);
void lib_col_finish(lib_col *c)
{
    core_tags *t = &c->m->tags;
    /* one legacy encoding for the whole file: short fields alone are hard to tell apart */
    lib_buf b = {0};
    for (int i = 0; i < F_COUNT; i++) {
        const lib_field *f = &c->f[i];
        if (!f->p || f->enc != ENC_AUTO || i == F_CUE) continue;
        size_t n = strnlen((const char *)f->p, f->len);
        if (lib_is_utf8(f->p, n)) continue;
        lib_buf_add(&b, f->p, n < 2048 ? n : 2048);
        lib_buf_add(&b, " ", 1);
    }
    lib_enc legacy = b.len ? lib_detect(b.p, b.len) : ENC_CP1252;
    free(b.p);

    char num[64];
    for (int i = 0; i < F_COUNT; i++) {
        lib_field *f = &c->f[i];
        if (!f->p) continue;
        lib_enc e = (lib_enc)f->enc;
        if (e == ENC_AUTO) e = lib_is_utf8(f->p, strnlen((const char *)f->p, f->len)) ? ENC_UTF8 : legacy;
        char *text = NULL;
        if (i == F_TITLE) lib_convert(t->title, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_ARTIST) lib_convert(t->artist, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_ALBUM) lib_convert(t->album, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_ALBUMARTIST) lib_convert(t->album_artist, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_GENRE) lib_convert(t->genre, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_COMPOSER) lib_convert(t->composer, CORE_TEXT, f->p, f->len, e, false);
        else if (i == F_LYRICS || i == F_CUE) {
            size_t cap = (size_t)f->len * 3 + 1;
            text = lib_alloc(cap);
            if (text) lib_convert(text, cap, f->p, f->len, (lib_enc)f->enc, true);
            if (i == F_LYRICS) { free(c->m->lyrics); c->m->lyrics = text; }
            else { free(c->m->cuesheet); c->m->cuesheet = text; }
        } else {
            lib_convert(num, sizeof num, f->p, f->len, e, false);
            bool ok;
            if (i == F_DATE) t->year = (uint16_t)to_int(num, 9999);
            else if (i == F_TRACK) t->track_no = (uint16_t)to_int(num, 9999);
            else if (i == F_DISC) t->disc_no = (uint16_t)to_int(num, 999);
            else if (i == F_RG_TG || i == F_RG_AG) {
                int32_t v = to_milli(num, &ok) / 10;
                if (ok && v > -6000 && v < 6000) *(i == F_RG_TG ? &t->rg.track_cdb : &t->rg.album_cdb) = (int16_t)v;
            } else if (i == F_RG_TP || i == F_RG_AP) {
                int64_t v = (int64_t)to_milli(num, &ok) * 4096 / 1000;
                if (ok && v > 0) *(i == F_RG_TP ? &t->rg.track_peak : &t->rg.album_peak) = (uint16_t)(v > 65535 ? 65535 : v);
            }
        }
    }
    /* Opus R128: Q7.8 dB against -23 LUFS; ReplayGain refers to -18 */
    for (int i = F_R128_T; i <= F_R128_A; i++) {
        int16_t *g = i == F_R128_T ? &t->rg.track_cdb : &t->rg.album_cdb;
        if (!c->f[i].p || *g != CORE_GAIN_NONE) continue;
        lib_convert(num, sizeof num, c->f[i].p, c->f[i].len, ENC_UTF8, false);
        const char *s = num;
        int sign = *s == '-' ? -1 : 1;
        if (*s == '-' || *s == '+') s++;
        *g = (int16_t)(sign * to_int(s, 32767) * 100 / 256 + 500);
    }
    for (int i = 0; i < F_COUNT; i++) { free(c->f[i].p); c->f[i].p = NULL; }
}

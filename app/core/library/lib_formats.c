/* lib_formats.c - per container: where the tags are, and rate, length, bit depth.
 * Decoders are not opened during a scan. Owner: core/library. */
#include "lib_int.h"

#include <stdio.h>

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[1] << 8 | p[0]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)le16(p + 2) << 16 | le16(p); }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p + 4) << 32 | le32(p); }

static void set_pcm(lib_meta *m, core_codec codec, uint32_t rate, unsigned ch, unsigned bits)
{
    m->codec = codec;
    m->fmt.rate = rate <= 50000000u ? rate : 0;
    m->fmt.channels = (uint8_t)(ch <= 8 ? ch : 0);
    m->fmt.bits = (uint8_t)(bits <= 32 ? bits : 0);
    m->fmt.sample = bits == 1 ? SAMPLE_DSD8 : SAMPLE_S32;
}

static void set_dur(lib_meta *m, uint64_t frames, uint32_t rate)
{
    if (!rate || frames > (uint64_t)1 << 48) return;
    uint64_t ms = frames / rate * 1000 + frames % rate * 1000 / rate;
    if (ms < UINT32_MAX) m->duration_ms = (uint32_t)ms;
}

/* ---- MPEG audio ---- */
typedef struct mp_hdr { uint32_t rate, bitrate, spf, len; unsigned ver, layer, mono; } mp_hdr;

static bool mp_parse(const uint8_t *p, mp_hdr *h)
{
    static const uint16_t br[5][16] = {
        {0,32,64,96,128,160,192,224,256,288,320,352,384,416,448,0},
        {0,32,48,56,64,80,96,112,128,160,192,224,256,320,384,0},
        {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0},
        {0,32,48,56,64,80,96,112,128,144,160,176,192,224,256,0},
        {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0} };
    static const uint32_t sr[3] = {44100, 48000, 32000};
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) return false;
    unsigned v = (p[1] >> 3) & 3, l = (p[1] >> 1) & 3, bi = p[2] >> 4, si = (p[2] >> 2) & 3, pad = (p[2] >> 1) & 1;
    if (v == 1 || l == 0 || bi == 0 || bi == 15 || si == 3) return false;
    h->ver = v == 3 ? 1 : 2;
    h->layer = 4 - l;
    h->rate = sr[si] >> (v == 3 ? 0 : v == 2 ? 1 : 2);
    int t = h->ver == 1 ? (int)h->layer - 1 : h->layer == 1 ? 3 : 4;
    h->bitrate = br[t][bi] * 1000u;
    h->spf = h->layer == 1 ? 384 : (h->layer == 3 && h->ver == 2) ? 576 : 1152;
    h->len = h->layer == 1 ? (12 * h->bitrate / h->rate + pad) * 4 : h->spf / 8 * h->bitrate / h->rate + pad;
    h->mono = (p[3] >> 6) == 3;
    return h->len > 4;
}

/* Without a Xing header only the frames tell the length, and the first ones may be silence at 32 kbit/s. Looks at
 * sixteen places, and when they differ at 64 in all. Returns bits per second, 0 when it found nothing. */
static uint32_t mpeg_rate(const lib_file *f, int64_t start, uint64_t bytes, const mp_hdr *first)
{
    uint8_t b[4096];
    uint64_t len = 0, frames = 0;
    bool same = true;
    for (int k = 0; k < 64 && (k < 16 || !same); k++) {
        unsigned place = k < 16 ? (unsigned)k * 4 : (unsigned)(k - 16) / 3 * 4 + 1 + (unsigned)(k - 16) % 3;   /* of 64 */
        size_t n = lib_pread(f, start + (int64_t)(bytes / 64 * place), b, sizeof b), i = 0;
        mp_hdr h, h2;
        for (; i + 4 <= n; i++)
            if (mp_parse(b + i, &h) && h.rate == first->rate && h.layer == first->layer && i + h.len + 4 <= n &&
                mp_parse(b + i + h.len, &h2) && h2.rate == h.rate && h2.layer == h.layer) break;
        while (i + 4 <= n && mp_parse(b + i, &h) && h.rate == first->rate && h.layer == first->layer) {
            same &= h.bitrate == first->bitrate;
            len += h.len;
            frames++;
            i += h.len;
        }
    }
    if (same) return first->bitrate;
    return frames ? (uint32_t)(len * 8 * first->rate / (frames * first->spf)) : 0;
}

static void mpeg_info(lib_col *c, int64_t start)
{
    uint8_t b[8192];
    size_t n = lib_pread(c->file, start, b, sizeof b);
    mp_hdr h, h2;
    size_t i = 0;
    bool found = false;
    for (; i + 4 <= n; i++) {
        if (!mp_parse(b + i, &h)) continue;
        if (i + h.len + 4 <= n && (!mp_parse(b + i + h.len, &h2) || h2.rate != h.rate || h2.layer != h.layer)) continue;
        found = true;
        break;
    }
    lib_meta *m = c->m;
    if (!found) { m->codec = CODEC_MP3; return; }
    set_pcm(m, h.layer == 1 ? CODEC_MP1 : h.layer == 2 ? CODEC_MP2 : CODEC_MP3, h.rate, h.mono ? 1 : 2, 16);
    uint64_t bytes = (uint64_t)(c->file->size - start - (int64_t)i);
    size_t x = i + 4 + (h.ver == 1 ? (h.mono ? 17 : 32) : (h.mono ? 9 : 17));
    uint32_t frames = 0;
    if (x + 12 <= n && (!memcmp(b + x, "Xing", 4) || !memcmp(b + x, "Info", 4)) && (b[x + 7] & 1))
        frames = be32(b + x + 8);
    else if (i + 36 + 18 <= n && !memcmp(b + i + 36, "VBRI", 4))
        frames = be32(b + i + 36 + 14);
    if (frames) {
        set_dur(m, (uint64_t)frames * h.spf, h.rate);
        if (m->duration_ms) m->bitrate = (uint32_t)(bytes * 8000 / m->duration_ms);
    } else {
        m->bitrate = mpeg_rate(c->file, start + (int64_t)i, bytes, &h);
        set_dur(m, bytes * 8, m->bitrate);
    }
}

static void aac_info(lib_col *c, int64_t start)
{
    static const uint32_t sr[16] = {96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350,0,0,0};
    uint8_t h[7];
    int64_t pos = start;
    uint32_t frames = 0, rate = 0;
    unsigned ch = 0;
    while (frames < 200 && lib_pread_all(c->file, pos, h, 7) && h[0] == 0xFF && (h[1] & 0xF6) == 0xF0) {
        unsigned len = (unsigned)(h[3] & 3) << 11 | (unsigned)h[4] << 3 | h[5] >> 5;
        if (len < 7) break;
        rate = sr[(h[2] >> 2) & 15];
        ch = (unsigned)(h[2] & 1) << 2 | h[3] >> 6;
        pos += len;
        frames++;
    }
    set_pcm(c->m, CODEC_AAC, rate, ch, 16);
    if (frames && rate && pos > start) {   /* length estimated from the first frames */
        uint64_t total = (uint64_t)(c->file->size - start) * frames / (uint64_t)(pos - start);
        set_dur(c->m, total * 1024, rate);
    }
}

/* ---- FLAC ---- */
static void flac(lib_col *c, int64_t start)
{
    uint8_t h[4];
    int64_t pos = start + 4;
    set_pcm(c->m, CODEC_FLAC, 0, 0, 0);
    for (int i = 0; i < 128; i++) {
        if (!lib_pread_all(c->file, pos, h, 4)) return;
        uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        unsigned type = h[0] & 127;
        pos += 4;
        if ((int64_t)len > c->file->size - pos) len = (uint32_t)(c->file->size - pos);
        if (type == 0 && len >= 34) {
            uint8_t s[34];
            if (!lib_pread_all(c->file, pos, s, 34)) return;
            uint32_t rate = (uint32_t)s[10] << 12 | (uint32_t)s[11] << 4 | s[12] >> 4;
            set_pcm(c->m, CODEC_FLAC, rate, ((s[12] >> 1) & 7) + 1u, (((s[12] & 1u) << 4) | (s[13] >> 4)) + 1u);
            set_dur(c->m, (uint64_t)(s[13] & 15) << 32 | be32(s + 14), rate);
            if (c->m->duration_ms) c->m->bitrate = (uint32_t)((uint64_t)c->file->size * 8000 / c->m->duration_ms);
        } else if (type == 4) {
            size_t want = len < (1u << 20) ? len : (1u << 20);
            uint8_t *d = lib_alloc(want ? want : 1);
            if (d) { lib_vorbis(c, d, lib_pread(c->file, pos, d, want)); free(d); }
            if (c->m->art_kind == ART_OGG_B64) c->m->art_kind = c->art_rank ? ART_RAW : ART_NONE;
        } else if (type == 6) {
            uint8_t p[1024];
            size_t g = lib_pread(c->file, pos, p, len < sizeof p ? len : sizeof p);
            if (g >= 32) {
                uint32_t pt = be32(p), ml = be32(p + 4);
                if (ml <= g - 12) {
                    uint32_t dl = be32(p + 8 + ml);
                    uint64_t at = 8u + (uint64_t)ml + 4 + dl + 16;
                    if (at + 4 <= len) {
                        uint8_t l[4];
                        if (lib_pread_all(c->file, pos + (int64_t)at, l, 4) && be32(l) <= len - at - 4)
                            lib_col_art(c, ART_RAW, pos + (int64_t)at + 4, be32(l), (int)(pt & 31));
                    }
                }
            }
        }
        pos += len;
        if (h[0] & 128) break;
    }
}

/* ---- Ogg ---- */
#define OGG_PACKET_MAX (12u << 20)

uint8_t *lib_ogg_comment(const lib_file *f, int64_t start, size_t *len, core_codec *codec,
                         core_format *fmt, uint32_t *serial, uint32_t *preskip)
{
    int64_t pos = start;
    lib_buf pk = {0};
    uint32_t want_serial = 0;
    int have = 0, packet = 0;
    *codec = CODEC_NONE;
    for (int pages = 0; pages < 4000; pages++) {
        uint8_t h[27 + 255];
        if (!lib_pread_all(f, pos, h, 27) || memcmp(h, "OggS", 4) || h[4]) break;
        unsigned ns = h[26];
        if (!lib_pread_all(f, pos + 27, h + 27, ns)) break;
        uint32_t ser = le32(h + 14);
        int64_t data = pos + 27 + ns;
        size_t body = 0;
        for (unsigned i = 0; i < ns; i++) body += h[27 + i];
        pos = data + (int64_t)body;
        if (have && ser != want_serial) continue;
        int64_t at = data;
        size_t run = 0;
        for (unsigned i = 0; i < ns; i++) {
            run += h[27 + i];
            if (h[27 + i] == 255 && i + 1 < ns) continue;
            if (run) {
                if (pk.len + run > OGG_PACKET_MAX) goto fail;
                size_t old = pk.len;
                uint8_t tmp[4096];
                for (size_t done = 0; done < run;) {
                    size_t k = run - done < sizeof tmp ? run - done : sizeof tmp;
                    if (!lib_pread_all(f, at + (int64_t)done, tmp, k)) goto fail;
                    lib_buf_add(&pk, tmp, k);
                    done += k;
                }
                if (pk.fail || pk.len != old + run) goto fail;
                at += (int64_t)run;
                run = 0;
            }
            if (h[27 + i] == 255) break;            /* goes on in the next page */
            const uint8_t *p = pk.p;
            if (packet == 0) {
                if (pk.len >= 30 && !memcmp(p, "\001vorbis", 7)) {
                    *codec = CODEC_VORBIS;
                    fmt->rate = le32(p + 12); fmt->channels = p[11]; fmt->bits = 16;
                } else if (pk.len >= 19 && !memcmp(p, "OpusHead", 8)) {
                    *codec = CODEC_OPUS;
                    fmt->rate = 48000; fmt->channels = p[9]; fmt->bits = 16;
                    *preskip = le16(p + 10);
                } else if (pk.len >= 51 && !memcmp(p, "\177FLAC", 5)) {
                    const uint8_t *s = p + 17;
                    *codec = CODEC_FLAC;
                    fmt->rate = (uint32_t)s[10] << 12 | (uint32_t)s[11] << 4 | s[12] >> 4;
                    fmt->channels = (uint8_t)(((s[12] >> 1) & 7) + 1);
                    fmt->bits = (uint8_t)((((s[12] & 1u) << 4) | (s[13] >> 4)) + 1);
                } else {
                    pk.len = 0;
                    break;                          /* another stream: look on */
                }
                have = 1;
                want_serial = ser;
                *serial = ser;
                packet = 1;
                pk.len = 0;
                continue;
            }
            size_t skip = *codec == CODEC_VORBIS ? 7 : *codec == CODEC_OPUS ? 8 : 4;
            if (pk.len <= skip) goto fail;
            memmove(pk.p, pk.p + skip, pk.len - skip);
            *len = pk.len - skip;
            return pk.p;
        }
    }
fail:
    free(pk.p);
    return NULL;
}

static void ogg(lib_col *c, int64_t start)
{
    size_t len = 0;
    core_codec codec;
    core_format fmt = {0};
    uint32_t serial = 0, preskip = 0;
    uint8_t *p = lib_ogg_comment(c->file, start, &len, &codec, &fmt, &serial, &preskip);
    if (!p) { c->m->codec = codec ? codec : CODEC_VORBIS; return; }
    lib_vorbis(c, p, len);
    free(p);
    set_pcm(c->m, codec, fmt.rate, fmt.channels, fmt.bits);

    /* length: the granule position of the last page */
    size_t tail = 65536 + 512;
    uint8_t *t = lib_alloc(tail);
    if (!t) return;
    int64_t at = c->file->size > (int64_t)tail ? c->file->size - (int64_t)tail : 0;
    size_t n = lib_pread(c->file, at, t, tail);
    for (size_t i = n >= 27 ? n - 26 : 0; i-- > 0;) {
        if (memcmp(t + i, "OggS", 4) || le32(t + i + 14) != serial) continue;
        uint64_t g = le64(t + i + 6);
        if (g == UINT64_MAX || g < preskip) continue;
        set_dur(c->m, g - preskip, fmt.rate);
        break;
    }
    free(t);
    if (c->m->duration_ms) c->m->bitrate = (uint32_t)((uint64_t)c->file->size * 8000 / c->m->duration_ms);
}

/* ---- MP4 ---- */
typedef struct mp4w {
    lib_col *c;
    int boxes;
    uint32_t timescale, trk_scale;   /* trk: of the track that is being read. Its kind is known only later */
    uint64_t duration, trk_dur;
    int is_audio, have_audio;
} mp4w;

static void mp4_item(mp4w *w, const uint8_t *type, int64_t pos, int64_t end)
{
    lib_col *c = w->c;
    uint8_t h[8];
    char key[32] = {0};
    while (end - pos >= 8 && w->boxes++ < 4000) {
        if (!lib_pread_all(c->file, pos, h, 8)) return;
        int64_t size = be32(h);
        if (size < 8 || size > end - pos) return;
        if (!memcmp(h + 4, "name", 4) && size > 12 && size - 12 < (int64_t)sizeof key) {
            if (!lib_pread_all(c->file, pos + 12, key, (size_t)size - 12)) return;
            key[size - 12] = 0;
        } else if (!memcmp(h + 4, "data", 4) && size >= 16) {
            uint8_t dh[8];
            if (!lib_pread_all(c->file, pos + 8, dh, 8)) return;
            uint32_t kind = be32(dh);
            int64_t at = pos + 16, n = size - 16;
            if (!memcmp(type, "covr", 4)) {
                lib_col_art(c, ART_RAW, at, n, 3);
                return;
            }
            int f = -1;
            static const struct { char t[5]; int f; } map[] = {
                {"\251nam", F_TITLE}, {"\251ART", F_ARTIST}, {"\251alb", F_ALBUM}, {"aART", F_ALBUMARTIST},
                {"\251gen", F_GENRE}, {"\251wrt", F_COMPOSER}, {"\251day", F_DATE}, {"\251lyr", F_LYRICS} };
            for (size_t i = 0; i < sizeof map / sizeof *map; i++)
                if (!memcmp(type, map[i].t, 4)) f = map[i].f;
            if (f == F_LYRICS) {
                c->m->has_lyrics = 1;
                if (!(c->flags & LIB_WANT_TEXT)) return;
            }
            size_t max = f == F_LYRICS ? (256u << 10) : 4096;
            size_t want = (uint64_t)n < max ? (size_t)n : max;
            uint8_t *d = lib_alloc(want ? want : 1);
            if (!d) return;
            size_t got = lib_pread(c->file, at, d, want);
            if (!memcmp(type, "trkn", 4) || !memcmp(type, "disk", 4)) {
                if (got >= 4) {
                    char num[8];
                    int k = snprintf(num, sizeof num, "%u", be16(d + 2));
                    if (be16(d + 2)) lib_col_set(c, type[0] == 't' ? F_TRACK : F_DISC, num, (size_t)k, ENC_UTF8);
                }
            } else if (!memcmp(type, "gnre", 4)) {
                if (got >= 2 && be16(d)) lib_col_genre_num(c, be16(d) - 1u);
            } else if (!memcmp(type, "----", 4)) {
                lib_col_key(c, key, strlen(key), d, got, ENC_UTF8);
            } else if (f >= 0) {
                lib_col_set(c, f, d, got, kind == 2 ? ENC_UTF16BE : ENC_AUTO);
            }
            free(d);
            return;
        }
        pos += size;
    }
}

static void mp4_walk(mp4w *w, int64_t pos, int64_t end, int depth, const uint8_t *parent)
{
    lib_col *c = w->c;
    uint8_t h[16];
    while (end - pos >= 8 && w->boxes++ < 4000) {
        if (!lib_pread_all(c->file, pos, h, 8)) return;
        uint64_t size = be32(h);
        int64_t hl = 8;
        if (size == 1) {
            if (!lib_pread_all(c->file, pos + 8, h + 8, 8)) return;
            size = be64(h + 8);
            hl = 16;
        } else if (size == 0) size = (uint64_t)(end - pos);
        if (size < (uint64_t)hl || size > (uint64_t)(end - pos)) return;
        int64_t body = pos + hl, stop = pos + (int64_t)size;
        const uint8_t *t = h + 4;
        uint8_t type[4];
        memcpy(type, t, 4);
        if (depth < 8) {
            if (!memcmp(type, "moov", 4) || !memcmp(type, "mdia", 4) || !memcmp(type, "minf", 4) ||
                !memcmp(type, "stbl", 4) || !memcmp(type, "udta", 4))
                mp4_walk(w, body, stop, depth + 1, type);
            else if (!memcmp(type, "trak", 4)) { w->is_audio = 0; w->trk_scale = 0; w->trk_dur = 0; mp4_walk(w, body, stop, depth + 1, type); }
            else if (!memcmp(type, "meta", 4)) {
                uint8_t v[8];   /* ISO meta has version and flags, QuickTime meta does not */
                int64_t skip = lib_pread_all(c->file, body, v, 8) && !memcmp(v + 4, "hdlr", 4) ? 0 : 4;
                mp4_walk(w, body + skip, stop, depth + 1, type);
            } else if (!memcmp(type, "ilst", 4)) mp4_walk(w, body, stop, depth + 1, type);
            else if (parent && !memcmp(parent, "ilst", 4)) mp4_item(w, type, body, stop);
        }
        uint8_t d[64];
        if (!memcmp(type, "mvhd", 4) || !memcmp(type, "mdhd", 4)) {
            size_t g = lib_pread(c->file, body, d, 32);
            uint32_t scale = 0;
            uint64_t dur = 0;
            if (g >= 32 && d[0] == 1) { scale = be32(d + 20); dur = be64(d + 24); }
            else if (g >= 20 && d[0] == 0) { scale = be32(d + 12); dur = be32(d + 16); }
            if (type[1] == 'v') { if (!w->have_audio) { w->timescale = scale; w->duration = dur; } }
            else { w->trk_scale = scale; w->trk_dur = dur; }
        } else if (!memcmp(type, "hdlr", 4)) {
            if (parent && !memcmp(parent, "mdia", 4) && lib_pread_all(c->file, body + 8, d, 4)) w->is_audio = !memcmp(d, "soun", 4);
        } else if (!memcmp(type, "stsd", 4) && w->is_audio && !w->have_audio) {
            size_t g = lib_pread(c->file, body, d, sizeof d);
            if (g >= 44) {
                core_codec codec = !memcmp(d + 12, "alac", 4) ? CODEC_ALAC : !memcmp(d + 12, "mp4a", 4) ? CODEC_AAC : CODEC_NONE;
                unsigned ch = be16(d + 32), bits = be16(d + 34);
                uint32_t rate = be32(d + 40) >> 16;
                if (codec == CODEC_ALAC) {          /* the cookie knows better */
                    uint8_t k[36];
                    if (lib_pread_all(c->file, body + 44, k, 36) && !memcmp(k + 4, "alac", 4)) {
                        bits = k[17]; ch = k[21]; rate = be32(k + 32);
                    }
                }
                set_pcm(c->m, codec, rate, ch, bits);
                w->have_audio = 1;
                if (w->trk_scale) { w->timescale = w->trk_scale; w->duration = w->trk_dur; }
            }
        }
        pos = stop;
    }
}

static void mp4(lib_col *c)
{
    mp4w w = { .c = c };
    c->m->codec = CODEC_AAC;
    mp4_walk(&w, 0, c->file->size, 0, NULL);
    set_dur(c->m, w.duration, w.timescale);
    if (c->m->duration_ms) c->m->bitrate = (uint32_t)((uint64_t)c->file->size * 8000 / c->m->duration_ms);
}

/* ---- RIFF WAVE and AIFF ---- */
static void chunk_text(lib_col *c, int field, int64_t at, uint32_t len)
{
    uint8_t d[512];
    size_t g = lib_pread(c->file, at, d, len < sizeof d ? len : sizeof d);
    lib_col_set(c, field, d, g, ENC_AUTO);
}

static void wave(lib_col *c)
{
    uint8_t h[40];
    int64_t pos = 12, data = -1, info = -1, info_len = 0;
    uint64_t data_len = 0, ds64_data = 0;
    uint32_t rate = 0, byterate = 0, align = 0;
    for (int i = 0; i < 200 && lib_pread_all(c->file, pos, h, 8); i++) {
        uint32_t len = le32(h + 4);
        int64_t body = pos + 8;
        uint64_t real = len;
        if (!memcmp(h, "ds64", 4) && len >= 16) {
            uint8_t d[16];
            if (lib_pread_all(c->file, body, d, 16)) ds64_data = le64(d + 8);
        } else if (!memcmp(h, "fmt ", 4) && len >= 16) {
            if (!lib_pread_all(c->file, body, h, 16)) break;
            rate = le32(h + 4); byterate = le32(h + 8); align = le16(h + 12);
            set_pcm(c->m, CODEC_PCM, rate, le16(h + 2), le16(h + 14));
        } else if (!memcmp(h, "data", 4)) {
            if (len == UINT32_MAX && ds64_data) real = ds64_data;
            if (!len) real = (uint64_t)(c->file->size - body);      /* never finalised: to the end, as the decoder does */
            data = body;
            data_len = real;
        } else if (!memcmp(h, "LIST", 4) && len >= 4) {
            uint8_t t[4];
            if (lib_pread_all(c->file, body, t, 4) && !memcmp(t, "INFO", 4)) { info = body + 4; info_len = (int64_t)len - 4; }
        } else if (!memcmp(h, "id3 ", 4) || !memcmp(h, "ID3 ", 4)) {
            lib_id3v2(c, body, (int64_t)len);
        }
        if (real > (uint64_t)(c->file->size - body)) break;
        pos = body + (int64_t)real + (int64_t)(real & 1);
    }
    c->m->codec = CODEC_PCM;
    if (data >= 0) {
        uint64_t avail = (uint64_t)(c->file->size - data);
        if (data_len > avail) data_len = avail;
        if (align) set_dur(c->m, data_len / align, rate);
        if (byterate <= UINT32_MAX / 8) c->m->bitrate = byterate * 8;
    }
    for (int i = 0; i < 64 && info >= 0 && info_len >= 8; i++) {
        if (!lib_pread_all(c->file, info, h, 8)) break;
        uint32_t len = le32(h + 4);
        if ((int64_t)len > info_len - 8) break;
        static const struct { char t[5]; int f; } map[] = {
            {"INAM", F_TITLE}, {"IART", F_ARTIST}, {"IPRD", F_ALBUM}, {"IGNR", F_GENRE}, {"ICRD", F_DATE},
            {"ITRK", F_TRACK}, {"IPRT", F_TRACK}, {"IMUS", F_COMPOSER} };
        for (size_t k = 0; k < sizeof map / sizeof *map; k++)
            if (!memcmp(h, map[k].t, 4)) chunk_text(c, map[k].f, info + 8, len);
        info += 8 + (int64_t)len + (len & 1);
        info_len -= 8 + (int64_t)len + (len & 1);
    }
}

static void aiff(lib_col *c)
{
    uint8_t h[26];
    int64_t pos = 12, name = -1, auth = -1;
    uint32_t name_len = 0, auth_len = 0;
    c->m->codec = CODEC_PCM;
    for (int i = 0; i < 200 && lib_pread_all(c->file, pos, h, 8); i++) {
        uint32_t len = be32(h + 4);
        int64_t body = pos + 8;
        if (!memcmp(h, "COMM", 4) && len >= 18) {
            if (!lib_pread_all(c->file, body, h, 18)) break;
            unsigned ch = be16(h), bits = be16(h + 6);
            uint32_t frames = be32(h + 2);
            int exp = (int)(be16(h + 8) & 0x7FFF) - 16383;   /* 80 bit float */
            uint32_t rate = exp >= 0 && exp < 31 ? (uint32_t)(be64(h + 10) >> (63 - exp)) : 0;
            set_pcm(c->m, CODEC_PCM, rate, ch, bits);
            set_dur(c->m, frames, rate);
            c->m->bitrate = (uint32_t)((uint64_t)c->m->fmt.rate * c->m->fmt.channels * c->m->fmt.bits);
        } else if (!memcmp(h, "NAME", 4)) { name = body; name_len = len; }
        else if (!memcmp(h, "AUTH", 4)) { auth = body; auth_len = len; }
        else if (!memcmp(h, "ID3 ", 4) || !memcmp(h, "id3 ", 4)) lib_id3v2(c, body, (int64_t)len);
        if ((int64_t)len > c->file->size - body) break;
        pos = body + (int64_t)len + (len & 1);
    }
    if (name >= 0) chunk_text(c, F_TITLE, name, name_len);   /* after ID3, which is richer */
    if (auth >= 0) chunk_text(c, F_ARTIST, auth, auth_len);
}

/* ---- DSD ---- */
static void dsf(lib_col *c)
{
    uint8_t h[80];
    c->m->codec = CODEC_DSD;
    if (!lib_pread_all(c->file, 0, h, 80) || memcmp(h + 28, "fmt ", 4)) return;
    uint64_t meta = le64(h + 20);
    uint32_t ch = le32(h + 52), rate = le32(h + 56);
    set_pcm(c->m, CODEC_DSD, rate, ch, 1);
    set_dur(c->m, le64(h + 64), rate);
    if (rate <= 50000000u && ch <= 8) c->m->bitrate = rate * ch;
    if (meta >= 28 && meta < (uint64_t)c->file->size) lib_id3v2(c, (int64_t)meta, c->file->size - (int64_t)meta);
}

static void dff(lib_col *c)
{
    uint8_t h[16];
    int64_t pos = 16, end = c->file->size, prop_end = 0;
    uint32_t rate = 0;
    unsigned ch = 2;
    uint64_t data = 0, dst_frames = 0;
    c->m->codec = CODEC_DSD;
    /* FRM8 children; PROP, DIIN and DST are entered by lowering the bar */
    for (int i = 0; i < 300 && pos <= end - 12 && lib_pread_all(c->file, pos, h, 12); i++) {
        uint64_t len = be64(h + 4);
        int64_t body = pos + 12;
        bool enter = false;
        if (len > (uint64_t)(end - body)) len = (uint64_t)(end - body);
        if (!memcmp(h, "PROP", 4)) { enter = true; prop_end = body + (int64_t)len; pos = body + 4; }
        else if (!memcmp(h, "DIIN", 4)) { enter = true; pos = body; }
        else if (!memcmp(h, "DST ", 4)) { c->m->codec = CODEC_DST; data = len; enter = true; pos = body; }
        else if (!memcmp(h, "FS  ", 4) && body < prop_end && lib_pread_all(c->file, body, h, 4)) rate = be32(h);
        else if (!memcmp(h, "CHNL", 4) && body < prop_end && lib_pread_all(c->file, body, h, 2)) ch = be16(h);
        else if (!memcmp(h, "FRTE", 4) && lib_pread_all(c->file, body, h, 4)) dst_frames = be32(h);
        else if (!memcmp(h, "DSD ", 4)) data = len;
        else if ((!memcmp(h, "DITI", 4) || !memcmp(h, "DIAR", 4)) && len > 4) {
            int f = h[2] == 'T' ? F_TITLE : F_ARTIST;
            uint8_t l[4];
            if (lib_pread_all(c->file, body, l, 4)) chunk_text(c, f, body + 4, be32(l) < len - 4 ? be32(l) : (uint32_t)(len - 4));
        } else if (!memcmp(h, "ID3 ", 4)) lib_id3v2(c, body, (int64_t)len);
        if (!enter) pos = body + (int64_t)len + (int64_t)(len & 1);
    }
    core_codec codec = c->m->codec;
    set_pcm(c->m, codec, rate, ch, 1);
    if (codec == CODEC_DST) set_dur(c->m, dst_frames, 75);
    else if (ch && ch <= 8) set_dur(c->m, data / ch * 8, rate);
    if (rate <= 50000000u && ch <= 8) c->m->bitrate = rate * ch;
}

/* ---- Monkey's Audio and WavPack ---- */
static void ape(lib_col *c, int64_t start)
{
    uint8_t h[32], d[24];
    c->m->codec = CODEC_APE;
    if (!lib_pread_all(c->file, start, h, 32) || memcmp(h, "MAC ", 4)) return;
    unsigned ver = le16(h + 4), ch, bits, comp;
    uint32_t rate, bpf, last, total;
    if (ver >= 3980) {
        uint32_t desc = le32(h + 8);
        if (desc < 32 || desc > 4096 || !lib_pread_all(c->file, start + desc, d, 24)) return;
        bpf = le32(d + 4); last = le32(d + 8); total = le32(d + 12);
        bits = le16(d + 16); ch = le16(d + 18); rate = le32(d + 20);
    } else {
        comp = le16(h + 6);
        unsigned flags = le16(h + 8);
        ch = le16(h + 10); rate = le32(h + 12); total = le32(h + 24); last = le32(h + 28);
        bits = (flags & 8) ? 24 : (flags & 1) ? 8 : 16;
        bpf = ver >= 3950 ? 73728u * 4 : (ver >= 3900 || (ver >= 3800 && comp == 4000)) ? 73728u : 9216u;
    }
    set_pcm(c->m, CODEC_APE, rate, ch, bits);
    if (total) set_dur(c->m, (uint64_t)(total - 1) * bpf + last, rate);
    if (c->m->duration_ms) c->m->bitrate = (uint32_t)((uint64_t)c->file->size * 8000 / c->m->duration_ms);
}

static void wavpack(lib_col *c)
{
    static const uint32_t sr[16] = {6000,8000,9600,11025,12000,16000,22050,24000,32000,44100,48000,64000,88200,96000,192000,0};
    uint8_t h[32];
    c->m->codec = CODEC_WAVPACK;
    if (!lib_pread_all(c->file, 0, h, 32) || memcmp(h, "wvpk", 4)) return;
    uint32_t total = le32(h + 12), flags = le32(h + 24), rate = sr[(flags >> 23) & 15];
    set_pcm(c->m, CODEC_WAVPACK, rate, (flags & 4) ? 1 : 2, ((flags & 3) + 1) * 8);
    if (total != UINT32_MAX) set_dur(c->m, total, rate);
    if (c->m->duration_ms) c->m->bitrate = (uint32_t)((uint64_t)c->file->size * 8000 / c->m->duration_ms);
}

/* Content first, the extension only when the content says nothing. */
void lib_parse_formats(lib_col *c, const char *ext)
{
    uint8_t h[16] = {0};
    int64_t start = 0;
    for (int i = 0; i < 4; i++) {
        int64_t s = lib_id3v2_size(c->file, start);
        if (!s || s > c->file->size - start) break;
        start += s;
    }
    size_t n = lib_pread(c->file, start, h, sizeof h);
    if (n < 4) return;
    if (!memcmp(h, "fLaC", 4)) { flac(c, start); if (start) lib_id3v2(c, 0, start); }
    else if (!memcmp(h, "OggS", 4)) ogg(c, start);
    else if (!memcmp(h, "RIFF", 4) || !memcmp(h, "RF64", 4)) wave(c);
    else if (!memcmp(h, "FORM", 4) && (!memcmp(h + 8, "AIFF", 4) || !memcmp(h + 8, "AIFC", 4))) aiff(c);
    else if (!memcmp(h + 4, "ftyp", 4)) mp4(c);
    else if (!memcmp(h, "DSD ", 4)) dsf(c);
    else if (!memcmp(h, "FRM8", 4)) dff(c);
    else if (!memcmp(h, "MAC ", 4)) { ape(c, start); lib_apev2(c); if (start) lib_id3v2(c, 0, start); lib_id3v1(c); }
    else if (!memcmp(h, "wvpk", 4)) { wavpack(c); lib_apev2(c); lib_id3v1(c); }
    else if (!memcmp(h, "\x30\x26\xB2\x75", 4)) c->m->codec = CODEC_WMA;   /* ASF tags are not read */
    else {
        if (start) lib_id3v2(c, 0, start);
        if ((h[0] == 0xFF && (h[1] & 0xF6) == 0xF0) || lib_ieq(ext, "aac")) aac_info(c, start);
        else if (lib_ieq(ext, "mp3") || lib_ieq(ext, "mp2") || lib_ieq(ext, "mp1")) mpeg_info(c, start);
        else return;
        lib_apev2(c);
        lib_id3v1(c);
    }
}

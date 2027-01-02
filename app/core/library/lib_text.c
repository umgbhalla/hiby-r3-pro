/* lib_text.c - UTF-8, legacy encodings, case folding, natural order. Owner: core/library. */
#include "lib_int.h"

bool lib_is_utf8(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        uint8_t c = s[i];
        size_t k;
        uint32_t v, min;
        if (c < 0x80) { i++; continue; }
        if ((c & 0xE0) == 0xC0) { k = 1; v = c & 0x1F; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { k = 2; v = c & 0x0F; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { k = 3; v = c & 0x07; min = 0x10000; }
        else return false;
        if (k >= n - i) return false;
        for (size_t j = 1; j <= k; j++) {
            if ((s[i + j] & 0xC0) != 0x80) return false;
            v = v << 6 | (s[i + j] & 0x3F);
        }
        if (v < min || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) return false;
        i += k + 1;
    }
    return true;
}

static uint32_t gbk_cp(uint8_t a, uint8_t b)
{
    if (a < 0x81 || a > 0xFE || b < 0x40 || b > 0xFE) return 0;
    return lib_tab_gbk[(a - 0x81) * 191 + (b - 0x40)];
}

static uint32_t sjis_cp(uint8_t a, uint8_t b)
{
    if (b < 0x40 || b > 0xFC) return 0;
    int row;
    if (a >= 0x81 && a <= 0x9F) row = a - 0x81;
    else if (a >= 0xE0 && a <= 0xFC) row = a - 0xE0 + 31;
    else return 0;
    return lib_tab_sjis[row * 189 + (b - 0x40)];
}

/* Russian words: letters C0..FF (and io), capitals only first or all through. Chinese trail
 * bytes are spread over A1..FE, so a few characters seldom look like this. */
static bool russian_shape(const uint8_t *s, size_t n)
{
    size_t long_run = 0, high = 0;
    for (size_t i = 0; i < n;) {
        if (s[i] < 0x80) { i++; continue; }
        size_t k = 0, upper = 0, later_upper = 0;
        for (; i < n && s[i] >= 0x80; i++, k++) {
            uint8_t c = s[i];
            if (c < 0xC0 && c != 0xA8 && c != 0xB8) return false;
            if ((c >= 0xC0 && c <= 0xDF) || c == 0xA8) { upper++; later_upper += k > 0; }
        }
        if (later_upper && upper != k) return false;
        high += k;
        if (k > long_run) long_run = k;
    }
    /* an all-capitals run could as well be Chinese: ask for some lower case */
    size_t low = 0;
    for (size_t i = 0; i < n; i++) low += s[i] >= 0xE0;
    return high >= 3 && long_run >= 3 && low * 2 >= high;
}

/* Western words: ASCII letters with high letters among them, singly or two together ("Canção", "Größe").
 * Inside a word these are lower case, or the word is in capitals. Russian and Chinese characters stand beside
 * their own kind, not beside ASCII letters. */
static bool is_ascii_letter(uint8_t c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
static bool western_shape(const uint8_t *s, size_t n)
{
    size_t joined = 0;
    for (size_t i = 0; i < n;) {
        size_t from = i, ascii = 0, ascii_low = 0;
        if (s[i] < 0x80 && !is_ascii_letter(s[i])) { i++; continue; }
        for (; i < n && (s[i] >= 0x80 || is_ascii_letter(s[i])); i++)
            if (s[i] < 0x80) { ascii++; ascii_low += s[i] >= 'a'; }
        for (size_t k = from; k < i; k++) {
            if (s[k] < 0x80) continue;
            size_t run = 1;
            while (k + run < i && s[k + run] >= 0x80) run++;
            if (run > 2 || (run == 2 && !ascii)) return false;
            bool inside = k > from && k + run < i;
            for (size_t j = k; j < k + run; j++) {
                uint8_t c = s[j];
                bool letter = c >= 0xC0 && c != 0xD7 && c != 0xF7;
                if (!letter && run > 1) return false;
                if (letter && c < 0xDF && j > from && (ascii_low || (run > 1 && !inside))) return false;
                joined += letter && ascii;
            }
            k += run - 1;
        }
    }
    return joined > 0;
}

/* How well the bytes read as each encoding. The tells:
 *  - Japanese text has kana: lead 0x82 or 0x83, which the other three hardly use.
 *  - Common Chinese characters have leads B0..D7; Russian lower case is E0..FF.
 *  - In Western text a high byte stands alone between ASCII letters. */
lib_enc lib_detect(const uint8_t *s, size_t n)
{
    size_t high = 0, cyr_low = 0, cyr_up = 0, runs = 0, odd_runs = 0, run = 0, lone = 0, beside_ascii = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];
        if (c >= 0x80) {
            high++;
            run++;
            if (c >= 0xE0) cyr_low++;
            else if (c >= 0xC0) cyr_up++;
            uint8_t p = i ? s[i - 1] : 0, q = i + 1 < n ? s[i + 1] : 0;
            bool pa = (p | 32) >= 'a' && (p | 32) <= 'z', qa = (q | 32) >= 'a' && (q | 32) <= 'z';
            if (p < 0x80 && q < 0x80) { lone++; if (pa || qa) beside_ascii++; }
        } else if (run) {
            runs++;
            odd_runs += run & 1;
            run = 0;
        }
    }
    if (run) { runs++; odd_runs += run & 1; }
    if (!high) return ENC_CP1252;

    size_t kana = 0, sj_bad = 0, sj_pairs = 0, gb_bad = 0, gb_common = 0, gb_pairs = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t a = s[i], b = i + 1 < n ? s[i + 1] : 0;
        if (a < 0x80 || (a >= 0xA1 && a <= 0xDF)) continue;   /* ASCII, half-width kana */
        if (!sjis_cp(a, b)) { sj_bad++; continue; }
        sj_pairs++;
        if ((a == 0x82 && b >= 0x9F) || (a == 0x83 && b <= 0x96)) kana++;
        i++;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t a = s[i], b = i + 1 < n ? s[i + 1] : 0;
        if (a < 0x80) continue;
        if (!gbk_cp(a, b)) { gb_bad++; continue; }
        gb_pairs++;
        if (a >= 0xB0 && a <= 0xD7 && b >= 0xA1) gb_common++;
        i++;
    }
    if (!sj_bad && kana && kana * 4 >= sj_pairs) return ENC_SJIS;
    if (lone == high && beside_ascii * 2 >= lone) return ENC_CP1252;
    if (western_shape(s, n)) return ENC_CP1252;
    if (russian_shape(s, n)) return ENC_CP1251;
    if (!gb_bad && gb_pairs && gb_common * 2 >= gb_pairs) return ENC_GBK;
    if ((cyr_low + cyr_up) * 10 >= high * 8 && cyr_low * 2 >= high) return ENC_CP1251;
    if (!sj_bad && sj_pairs && kana) return ENC_SJIS;
    if (!gb_bad && gb_pairs) return ENC_GBK;
    if (!sj_bad && sj_pairs) return ENC_SJIS;
    if ((cyr_low + cyr_up) * 10 >= high * 8 && runs && odd_runs) return ENC_CP1251;
    return ENC_CP1252;
}

size_t lib_utf8_put(char *d, uint32_t c)
{
    if (c < 0x80) { d[0] = (char)c; return 1; }
    if (c < 0x800) {
        d[0] = (char)(0xC0 | c >> 6); d[1] = (char)(0x80 | (c & 63));
        return 2;
    }
    if (c < 0x10000) {
        d[0] = (char)(0xE0 | c >> 12); d[1] = (char)(0x80 | (c >> 6 & 63)); d[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    d[0] = (char)(0xF0 | c >> 18); d[1] = (char)(0x80 | (c >> 12 & 63));
    d[2] = (char)(0x80 | (c >> 6 & 63)); d[3] = (char)(0x80 | (c & 63));
    return 4;
}

uint32_t lib_utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p;
    int k = 0;
    if (!c) return 0;
    if (c >= 0xF0) { c &= 7; k = 3; }
    else if (c >= 0xE0) { c &= 15; k = 2; }
    else if (c >= 0xC0) { c &= 31; k = 1; }
    p++;
    while (k-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
    *s = (const char *)p;
    return c;
}

size_t lib_convert(char *dst, size_t cap, const void *src, size_t n, lib_enc enc, bool keep_nl)
{
    const uint8_t *s = src;
    size_t i = 0, o = 0;
    if (!cap) return 0;
    if (n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF) { enc = ENC_UTF8; i = 3; }
    else if (n >= 2 && s[0] == 0xFF && s[1] == 0xFE) { enc = ENC_UTF16LE; i = 2; }
    else if (n >= 2 && s[0] == 0xFE && s[1] == 0xFF) { enc = ENC_UTF16BE; i = 2; }
    if (enc != ENC_UTF16LE && enc != ENC_UTF16BE) {
        size_t e = i;
        while (e < n && s[e]) e++;
        n = e;
        if (enc == ENC_AUTO || enc == ENC_UTF8) {
            if (lib_is_utf8(s + i, n - i)) enc = ENC_UTF8;
            else {
                /* a cut-off last character must not turn UTF-8 into something else */
                size_t t = n;
                while (t > i && n - t < 3 && (s[t - 1] & 0xC0) == 0x80) t--;
                if (t > i && s[t - 1] >= 0xC2 && lib_is_utf8(s + i, t - 1 - i)) { enc = ENC_UTF8; n = t - 1; }
                else enc = lib_detect(s + i, n - i);
            }
        }
    }
    while (i < n) {
        uint32_t c = s[i];
        if (enc == ENC_UTF16LE || enc == ENC_UTF16BE) {
            if (n - i < 2) break;
            int hi = enc == ENC_UTF16LE;
            c = (uint32_t)s[i + hi] << 8 | s[i + !hi];
            i += 2;
            if (!c) break;
            if (c >= 0xD800 && c < 0xDC00 && n - i >= 2) {
                uint32_t d = (uint32_t)s[i + hi] << 8 | s[i + !hi];
                if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i += 2; }
            }
            if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        } else if (c < 0x80) {
            i++;
        } else if (enc == ENC_UTF8) {
            int k = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            c &= 0x3Fu >> k;
            i++;
            while (k-- && i < n) c = c << 6 | (s[i++] & 63);
        } else if (enc == ENC_GBK || enc == ENC_SJIS) {
            uint32_t v = 0;
            if (enc == ENC_SJIS && c >= 0xA1 && c <= 0xDF) v = 0xFF61 + (c - 0xA1);
            else if (i + 1 < n) {
                v = enc == ENC_GBK ? gbk_cp(s[i], s[i + 1]) : sjis_cp(s[i], s[i + 1]);
                if (v) i++;
            }
            if (!v && enc == ENC_GBK && c == 0x80) v = 0x20AC;
            c = v ? v : 0xFFFD;
            i++;
        } else {
            if (enc == ENC_CP1251) { c = lib_tab_1251[c - 0x80]; if (!c) c = 0xFFFD; }
            else if (c < 0xA0) c = lib_tab_1252[c - 0x80];
            i++;
        }
        if (c < 0x20 || (c >= 0x7F && c < 0xA0)) {
            if (c == '\r') continue;
            if (!(keep_nl && c == '\n')) c = ' ';
        }
        char tmp[4];
        size_t k = lib_utf8_put(tmp, c);
        if (o + k >= cap) break;
        memcpy(dst + o, tmp, k);
        o += k;
    }
    while (o && dst[o - 1] == ' ') o--;
    dst[o] = 0;
    return o;
}

void lib_scopy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (!cap) return;
    if (n >= cap) {
        n = cap - 1;
        while (n && ((uint8_t)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

uint32_t lib_fold(uint32_t c)
{
    /* U+00C0..U+017F without their accents */
    static const char latin[] =
        "aaaaaaaceeeeiiiidnooooo\0ouuuuyts"
        "aaaaaaaceeeeiiiidnooooo\0ouuuuyty"
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllllll"
        "lnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c >= 0xC0 && c <= 0x17F) {
        char r = latin[c - 0xC0];
        return r ? (uint32_t)(uint8_t)r : c;
    }
    if (c >= 0x391 && c <= 0x3A9) return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c == 0x401 || c == 0x451) return 0x435;               /* io sorts and matches as ie */
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c >= 0xFF01 && c <= 0xFF5E) return lib_fold(c - 0xFEE0); /* full-width forms */
    if (c == 0x3000) return ' ';
    return c;
}

size_t lib_fold_str(char *dst, size_t cap, const char *s)
{
    size_t o = 0;
    uint32_t c;
    while ((c = lib_utf8_next(&s)) != 0) {
        char tmp[4];
        size_t k = lib_utf8_put(tmp, lib_fold(c));
        if (o + k >= cap) break;
        memcpy(dst + o, tmp, k);
        o += k;
    }
    if (cap) dst[o] = 0;
    return o;
}

/* Next folded character without moving. Digits are tested after folding, so that full-width
 * digits are numbers too: otherwise the order would not be a total one. */
static uint32_t peek(const char *s) { return lib_fold(lib_utf8_next(&s)); }
static bool is_digit(uint32_t c) { return c >= '0' && c <= '9'; }

/* Skips leading zeros, counted in *zeros, and counts the digits that follow. */
static size_t digits(const char **s, int *zeros)
{
    for (*zeros = 0; peek(*s) == '0'; ++*zeros) (void)lib_utf8_next(s);
    const char *p = *s;
    size_t n = 0;
    while (is_digit(peek(p))) { (void)lib_utf8_next(&p); n++; }
    return n;
}

int lib_foldcmp(const char *a, const char *b)
{
    int d = 0;      /* "7" and "07" are not the same name: decides when nothing else does */
    for (;;) {
        if (is_digit(peek(a)) && is_digit(peek(b))) {
            int za, zb;
            size_t na = digits(&a, &za), nb = digits(&b, &zb);
            if (!d) d = (za < zb) - (za > zb);
            if (na != nb) return na < nb ? -1 : 1;
            for (size_t i = 0; i < na; i++) {
                uint32_t x = lib_fold(lib_utf8_next(&a)), y = lib_fold(lib_utf8_next(&b));
                if (x != y) return x < y ? -1 : 1;
            }
            continue;
        }
        uint32_t ca = lib_fold(lib_utf8_next(&a)), cb = lib_fold(lib_utf8_next(&b));
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return d;
    }
}

int lib_natcmp(const char *a, const char *b)
{
    int d = lib_foldcmp(a, b);
    if (!d) d = strcmp(a, b);   /* a fixed order for names that fold alike */
    return d < 0 ? -1 : d > 0;
}

uint8_t lib_letter(const char *s)
{
    uint32_t c = lib_fold(lib_utf8_next(&s));
    return c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : '#';
}

bool lib_ieq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return false;
        if (!x) return true;
    }
}

const char *lib_ext(const char *name)
{
    const char *d = strrchr(name, '.'), *s = strrchr(name, '/');
    return d && (!s || d > s) ? d + 1 : "";
}

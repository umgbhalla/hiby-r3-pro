/* lib_cue.c - CUE sheets and M3U lists. Both are text from outside. Owner: core/library. */
#include "lib_int.h"

#include <stdio.h>

char *lib_load_text(const char *path, size_t max)
{
    size_t n = 0;
    uint8_t *raw = lib_slurp(path, max, &n);
    if (!raw) return NULL;
    size_t cap = n * 3 + 1;
    char *out = lib_alloc(cap);
    if (out) {
        lib_enc e = ENC_AUTO;
        if (n >= 2 && !((raw[0] == 0xFF && raw[1] == 0xFE) || (raw[0] == 0xFE && raw[1] == 0xFF)) &&
            !lib_is_utf8(raw, strnlen((char *)raw, n)))
            e = lib_detect(raw, strnlen((char *)raw, n));
        /* newlines are kept; CR is dropped by lib_convert */
        lib_convert(out, cap, raw, n, e, true);
    }
    free(raw);
    return out;
}

/* Copies the next line, trimmed. 0 at the end. */
static int next_line(const char **cur, char *line, size_t cap)
{
    const char *s = *cur;
    if (!*s) return 0;
    const char *e = strchr(s, '\n');
    size_t n = e ? (size_t)(e - s) : strlen(s);
    *cur = s + n + (e != NULL);
    while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) n--;
    if (n >= cap) n = cap - 1;
    memcpy(line, s, n);
    line[n] = 0;
    return 1;
}

static const char *keyword(const char *line, const char *kw)
{
    for (; *kw; kw++, line++)
        if ((*line | 32) != (*kw | 32)) return NULL;
    if (*line && *line != ' ' && *line != '\t') return NULL;
    while (*line == ' ' || *line == '\t') line++;
    return line;
}

static void unquote(char *dst, size_t cap, const char *s)
{
    if (*s == '"') {
        const char *e = strrchr(s + 1, '"');
        size_t n = e ? (size_t)(e - s - 1) : strlen(s + 1);
        char tmp[CORE_PATH];
        if (n >= sizeof tmp) n = sizeof tmp - 1;
        memcpy(tmp, s + 1, n);
        tmp[n] = 0;
        lib_scopy(dst, cap, tmp);
    } else lib_scopy(dst, cap, s);
}

static uint32_t number(const char **s)
{
    uint32_t v = 0;
    while (**s >= '0' && **s <= '9') { if (v < 10000000) v = v * 10 + (uint32_t)(**s - '0'); (*s)++; }
    return v;
}

int lib_cue_parse(const char *text, lib_cue *q)
{
    memset(q, 0, sizeof *q);
    char line[1024];
    lib_cue_track *t = NULL;
    bool audio = false, has_index = false;
    while (next_line(&text, line, sizeof line)) {
        const char *a;
        if ((a = keyword(line, "FILE")) != NULL) {
            if (q->n_files >= LIB_CUE_TRACKS) break;
            char name[256];
            if (*a == '"') unquote(name, sizeof name, a);
            else {                                   /* FILE name.wav WAVE */
                lib_scopy(name, sizeof name, a);
                char *sp = strrchr(name, ' ');
                if (sp) *sp = 0;
            }
            lib_scopy(q->files[q->n_files++], sizeof q->files[0], name);
        } else if ((a = keyword(line, "TRACK")) != NULL) {
            if (t && audio && has_index) q->n_tracks++;
            t = NULL;
            has_index = false;
            uint32_t num = number(&a);
            while (*a == ' ') a++;
            audio = keyword(a, "AUDIO") != NULL;
            if (q->n_tracks >= LIB_CUE_TRACKS || !q->n_files) continue;
            t = &q->tracks[q->n_tracks];
            memset(t, 0, sizeof *t);
            t->number = (uint16_t)(num < 1000 ? num : 0);
            t->file = (uint16_t)(q->n_files - 1);
            t->len75 = -1;
        } else if ((a = keyword(line, "INDEX")) != NULL) {
            uint32_t idx = number(&a);
            while (*a == ' ') a++;
            uint32_t m = number(&a), s = 0, f = 0;
            if (*a == ':') { a++; s = number(&a); }
            if (*a == ':') { a++; f = number(&a); }
            if (t && idx == 1 && m < 20000 && s < 60 && f < 75) {
                t->start75 = (int32_t)((m * 60 + s) * 75 + f);
                t->file = (uint16_t)(q->n_files - 1);   /* FILE may come between INDEX 00 and 01 */
                has_index = true;
            }
        } else if ((a = keyword(line, "TITLE")) != NULL) {
            unquote(t ? t->title : q->title, CORE_TEXT, a);
        } else if ((a = keyword(line, "PERFORMER")) != NULL) {
            unquote(t ? t->performer : q->performer, CORE_TEXT, a);
        } else if ((a = keyword(line, "REM")) != NULL) {
            const char *b;
            if ((b = keyword(a, "GENRE")) != NULL) unquote(q->genre, CORE_TEXT, b);
            else if ((b = keyword(a, "DATE")) != NULL) { uint32_t y = number(&b); q->year = (uint16_t)(y < 10000 ? y : 0); }
            else if ((b = keyword(a, "DISCNUMBER")) != NULL) { uint32_t d = number(&b); q->disc = (uint16_t)(d < 1000 ? d : 0); }
        }
    }
    if (t && audio && has_index && q->n_tracks < LIB_CUE_TRACKS) q->n_tracks++;
    for (int i = 0; i + 1 < q->n_tracks; i++) {
        lib_cue_track *c = &q->tracks[i], *n = c + 1;
        if (c->file == n->file && n->start75 > c->start75) c->len75 = n->start75 - c->start75;
    }
    return q->n_tracks;
}

/* Joins and tidies "." and "..". Paths written on Windows use backslashes. */
static bool resolve_path(char *dst, const char *base, const char *p)
{
    char tmp[CORE_PATH * 2];
    static const char *const drives[] = {"/mnt/sd_0", "/mnt/sd_1", "/mnt/udisk_0"};   /* stock a:, b:, c: */
    const char *pre = NULL;
    if ((p[0] | 32) >= 'a' && (p[0] | 32) <= 'z' && p[1] == ':') {
        int d = (p[0] | 32) - 'a';
        if (d > 2) return false;
        pre = drives[d];
        p += 2;
    }
    int n;
    if (pre) n = snprintf(tmp, sizeof tmp, "%s/%s", pre, p);
    else if (p[0] == '/' || p[0] == '\\') n = snprintf(tmp, sizeof tmp, "%s", p);
    else n = snprintf(tmp, sizeof tmp, "%s/%s", base, p);
    if (n < 0 || (size_t)n >= sizeof tmp) return false;
    for (char *c = tmp; *c; c++)
        if (*c == '\\') *c = '/';
    size_t o = 0;
    for (const char *s = tmp; *s;) {
        while (*s == '/') s++;
        size_t k = strcspn(s, "/");
        if (!k) break;
        if (k == 2 && s[0] == '.' && s[1] == '.') {
            while (o && dst[o - 1] != '/') o--;
            if (o) o--;
        } else if (!(k == 1 && s[0] == '.') || (!o && tmp[0] == '.')) {   /* "./x" stays "./x" */
            if (o + k + 2 > CORE_PATH) return false;
            if (o || tmp[0] == '/') dst[o++] = '/';
            memcpy(dst + o, s, k);
            o += k;
        }
        s += k;
    }
    dst[o] = 0;
    return o > 0;
}

int lib_m3u_next(const char **cur, const char *base, lib_m3u_entry *e)
{
    char line[CORE_PATH * 2];
    e->title[0] = 0;
    e->start75 = 0;
    while (next_line(cur, line, sizeof line)) {
        if (!line[0]) continue;
        if (line[0] == '#') {
            if (!strncmp(line, "#EXTINF:", 8)) {
                const char *c = strchr(line, ',');
                if (c) lib_scopy(e->title, sizeof e->title, c + 1);
            } else if (!strncmp(line, "#HIBY-CUE:", 10)) {
                const char *s = line + 10;
                uint32_t v = number(&s);
                e->start75 = (int32_t)(v < 100000000 ? v : 0);
            }
            continue;
        }
        if (!strncmp(line, "http://", 7) || !strncmp(line, "https://", 8)) {
            if (strlen(line) >= CORE_PATH) continue;
            memcpy(e->path, line, strlen(line) + 1);
            return 1;
        }
        if (resolve_path(e->path, base, line)) return 1;
        e->title[0] = 0;
        e->start75 = 0;
    }
    return 0;
}

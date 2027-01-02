/* player_eq.c - the headphone EQ files: the folder EQ on the card, and the one that is chosen. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "player_int.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define G pl_G
#define FILE_MAX 8192            /* AutoEq writes less than 1 KB */
#define LOOK_MAX 2000            /* names read from the folder */

/* Settings hold numbers only, so a file is known by a number made from its name (FNV-1a). Never 0. */
static int32_t name_id(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    h &= 0x7fffffffu;
    return h ? (int32_t)h : 1;
}

static int load(const char *dir, const char *name, eng_peq *q)
{
    char path[CORE_PATH + CORE_TEXT + 8], text[FILE_MAX + 1];
    size_t n = 0;
    ssize_t r = 0;
    int fd;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return CORE_ERR_NOENT;
    while (n < sizeof text && (r = read(fd, text + n, sizeof text - n)) > 0) n += (size_t)r;
    close(fd);
    if (r < 0) return CORE_ERR_NOENT;      /* the card was pulled out, or it is a folder */
    return n > FILE_MAX ? CORE_ERR_CORRUPT : eng_peq_parse(text, n, q);
}

/* "HD 650 ParametricEQ.txt" is shown as "HD 650". */
static void shown_name(char *s)
{
    static const char tail[] = " ParametricEQ";
    size_t n = strlen(s) - 4;
    s[n] = 0;
    if (n > sizeof tail - 1 && !strcasecmp(s + n - (sizeof tail - 1), tail)) s[n - (sizeof tail - 1)] = 0;
}

/* Worker thread. Looks at the folder again, and loads the chosen file. */
void pl_eq_read(void)
{
    char dir[CORE_PATH + 4], want_name[CORE_TEXT] = "";
    char name[PL_EQ_FILES][CORE_TEXT];
    pl_eq_file file[PL_EQ_FILES], mine;
    eng_peq q;
    int32_t want = cfg_get(CFG_HEADPHONE_EQ);
    int i, n = 0, look = 0, lent, r = CORE_ERR_NOENT;
    struct dirent *de;
    DIR *d;
    pthread_mutex_lock(&G.lk); lent = G.lent; pthread_mutex_unlock(&G.lk);
    if (lent) return;            /* the card is somebody else's now. Read again when it is back */
    snprintf(dir, sizeof dir, "%s/EQ", G.music[0] ? G.music : "/mnt/sd_0");
    d = opendir(dir);
    while (d && look++ < LOOK_MAX && (de = readdir(d))) {
        size_t len = strlen(de->d_name);
        if (de->d_name[0] == '.' || len < 5 || len >= CORE_TEXT || strcasecmp(de->d_name + len - 4, ".txt")) continue;
        if (name_id(de->d_name) == want) memcpy(want_name, de->d_name, len + 1);
        for (i = n; i > 0 && strcasecmp(de->d_name, name[i - 1]) < 0; i--)
            if (i < PL_EQ_FILES) memcpy(name[i], name[i - 1], CORE_TEXT);
        if (i < PL_EQ_FILES) memcpy(name[i], de->d_name, len + 1);
        if (n < PL_EQ_FILES) n++;
    }
    if (d) closedir(d);
    memset(file, 0, sizeof file);
    for (i = 0; i < n; i++) {
        file[i].id = name_id(name[i]);
        file[i].ok = load(dir, name[i], &q) == CORE_OK;
        memcpy(file[i].name, name[i], CORE_TEXT);
        shown_name(file[i].name);
    }
    if (want && want_name[0]) r = load(dir, want_name, &q);
    memset(&mine, 0, sizeof mine);
    if (want_name[0]) { mine.id = want; mine.ok = r == CORE_OK; memcpy(mine.name, want_name, CORE_TEXT); shown_name(mine.name); }
    pthread_mutex_lock(&G.lk);
    if (want && r == CORE_ERR_NOENT && G.peq_id == want) {   /* the card is out and the curve stays: so does its name */
        for (i = 0; i < G.eq_files; i++) if (G.eq_file[i].id == want) mine = G.eq_file[i];
        mine.ok = 1;
    }
    if (mine.id) {                                 /* the chosen one is always in the list */
        for (i = 0; i < n && file[i].id != want; i++) {}
        if (i == n) { if (n < PL_EQ_FILES) n++; i = n - 1; }
        file[i] = mine;
    }
    memcpy(G.eq_file, file, sizeof file);
    G.eq_files = n;
    if (r == CORE_OK) { G.peq = q; G.peq_id = want; }
    /* No card, or the file is gone: a curve that is loaded stays. A damaged file is off. */
    else if (G.peq_id != want || r != CORE_ERR_NOENT) { memset(&G.peq, 0, sizeof G.peq); G.peq_id = 0; }
    pthread_mutex_unlock(&G.lk);
    if (want && r != CORE_OK && r != CORE_ERR_NOENT) {      /* said once, not after every sleep */
        if (G.eq_told != want) pl_event_out(PL_EV_NOTICE, 0, r, "This EQ file cannot be used");
        G.eq_told = want;
    } else if (!want || r == CORE_OK) G.eq_told = 0;
    if (want) pl_apply_dsp();
    pl_event_out(PL_EV_SETTING, 0, CFG_HEADPHONE_EQ, NULL);
}

int pl_eq_files(pl_eq_file *out, int max)
{
    int n;
    if (!G.up || !out || max <= 0) return 0;
    pthread_mutex_lock(&G.lk);
    n = G.eq_files < max ? G.eq_files : max;
    memcpy(out, G.eq_file, (size_t)n * sizeof *out);
    pthread_mutex_unlock(&G.lk);
    return n;
}

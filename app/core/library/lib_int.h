/* lib_int.h - private to core/library. */
#ifndef LIB_INT_H
#define LIB_INT_H

#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include "library.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* ---- files ---- */
typedef struct lib_file { int fd; int64_t size; } lib_file;
int    lib_fopen(lib_file *f, const char *path);           /* regular files only */
void   lib_fclose(lib_file *f);
size_t lib_pread(const lib_file *f, int64_t off, void *dst, size_t n);  /* bytes got */
/* Set when the card gave an error (not at the end of a file) or there was no memory: what was read may have holes. */
extern _Thread_local bool lib_read_failed;
void  *lib_alloc(size_t n);                                 /* malloc that sets it */
bool   lib_pread_all(const lib_file *f, int64_t off, void *dst, size_t n);
/* Whole file, NUL added. NULL when missing, larger than max, or out of memory. */
uint8_t *lib_slurp(const char *path, size_t max, size_t *len);
/* temp file, fsync, rename, directory fsync */
int      lib_write_atomic(const char *path, const void *data, size_t len);
uint32_t lib_crc32(uint32_t crc, const void *p, size_t n);
uint64_t lib_hash64(const void *p, size_t n, uint64_t h);
#define LIB_HASH_INIT 1469598103934665603ull
bool     lib_join(char *dst, size_t cap, const char *dir, const char *name);

/* ---- growing buffer ---- */
typedef struct lib_buf { uint8_t *p; size_t len, cap; bool fail; } lib_buf;
void lib_buf_add(lib_buf *b, const void *p, size_t n);
void lib_buf_str(lib_buf *b, const char *s);

/* ---- text ---- */
typedef enum lib_enc { ENC_AUTO = 0, ENC_UTF8, ENC_UTF16LE, ENC_UTF16BE, ENC_GBK, ENC_SJIS, ENC_CP1251, ENC_CP1252 } lib_enc;
extern const uint16_t lib_tab_gbk[126 * 191], lib_tab_sjis[60 * 189], lib_tab_1251[128], lib_tab_1252[32];
bool     lib_is_utf8(const uint8_t *s, size_t n);
lib_enc  lib_detect(const uint8_t *s, size_t n);   /* of bytes that are not UTF-8 */
/* Converts to UTF-8, cut on a character boundary, NUL-terminated. Control characters become
 * spaces (newlines stay when keep_nl). A BOM overrides enc. Returns the length. */
size_t   lib_convert(char *dst, size_t cap, const void *src, size_t n, lib_enc enc, bool keep_nl);
uint32_t lib_utf8_next(const char **s);            /* 0 at the end */
size_t   lib_utf8_put(char *d, uint32_t c);
uint32_t lib_fold(uint32_t c);                     /* lower case, no accents */
size_t   lib_fold_str(char *dst, size_t cap, const char *s);
int      lib_foldcmp(const char *a, const char *b);      /* 0 for names that differ only in case, accents or width */
int      lib_natcmp(const char *a, const char *b);
uint8_t  lib_letter(const char *s);                /* 'A'..'Z' or '#' */
void     lib_scopy(char *dst, size_t cap, const char *src);   /* UTF-8 safe */
bool     lib_ieq(const char *a, const char *b);    /* ASCII, no case */
const char *lib_ext(const char *name);             /* after the last dot, or "" */

/* ---- tags ---- */
typedef enum lib_art_kind { ART_NONE = 0, ART_RAW, ART_UNSYNC, ART_OGG_B64 } lib_art_kind;
typedef struct lib_meta {
    core_tags    tags;
    core_codec   codec;
    core_format  fmt;
    uint32_t     duration_ms, bitrate;
    lib_art_kind art_kind;
    uint32_t     art_off, art_len;   /* in the file; for ART_OGG_B64 unused */
    uint8_t      has_lyrics, read_failed;   /* read_failed: what is here may have holes */
    char        *lyrics, *cuesheet;  /* UTF-8, only when asked for */
} lib_meta;
#define LIB_WANT_TEXT 1              /* keep lyrics and cuesheet */
/* 0, or CORE_ERR_*. A file with broken tags still returns 0 with what was readable. */
int  lib_meta_read(const char *path, lib_meta *m, int flags);
void lib_meta_free(lib_meta *m);

/* collector used by the tag parsers (lib_tags.c, lib_formats.c) */
enum { F_TITLE, F_ARTIST, F_ALBUM, F_ALBUMARTIST, F_GENRE, F_COMPOSER, F_DATE, F_TRACK, F_DISC,
       F_RG_TG, F_RG_AG, F_RG_TP, F_RG_AP, F_R128_T, F_R128_A, F_LYRICS, F_CUE, F_COUNT };
typedef struct lib_field { uint8_t *p; uint32_t len; uint8_t enc; } lib_field;
typedef struct lib_col {
    lib_field f[F_COUNT];
    lib_meta *m;
    const lib_file *file;
    int flags, art_rank;             /* 2: a front cover was taken */
} lib_col;
void lib_col_set(lib_col *c, int field, const void *p, size_t n, lib_enc enc);  /* first wins */
void lib_col_key(lib_col *c, const char *key, size_t klen, const void *val, size_t vlen, lib_enc enc);
void lib_col_art(lib_col *c, lib_art_kind kind, int64_t off, int64_t len, int pic_type);
void lib_col_genre_num(lib_col *c, unsigned n);
void lib_id3v2(lib_col *c, int64_t off, int64_t len_max);   /* tag starting at off */
int64_t lib_id3v2_size(const lib_file *f, int64_t off);      /* 0 when there is none */
void lib_id3v1(lib_col *c);
void lib_apev2(lib_col *c);
/* Vorbis comment block in memory; file_off is its place in the file, or -1 */
void lib_vorbis(lib_col *c, const uint8_t *p, size_t n);
void lib_parse_formats(lib_col *c, const char *ext);
/* Reassembled Ogg comment packet (for tags and art). Caller frees. */
uint8_t *lib_ogg_comment(const lib_file *f, int64_t start, size_t *len, core_codec *codec, core_format *fmt, uint32_t *serial, uint32_t *preskip);
size_t lib_b64(uint8_t *dst, const uint8_t *src, size_t n);

/* ---- art ---- */
/* Decodes a JPEG, PNG or BMP held in memory into px*px RGB565. */
int lib_image(const uint8_t *data, size_t n, int px, uint16_t *out);
int lib_image_file(const lib_file *f, int64_t off, size_t n, int px, uint16_t *out);   /* baseline JPEG only, few KB of memory */
#define LIB_ART_MAX_BYTES (8u << 20)      /* in memory */
#define LIB_ART_MAX_FILE  (64u << 20)     /* read piece by piece */
#define LIB_ART_MAX_SIDE  4096

/* ---- CUE and M3U ---- */
#define LIB_CUE_TRACKS 99
typedef struct lib_cue_track {
    uint16_t number, file;
    int32_t  start75, len75;
    char     title[CORE_TEXT], performer[CORE_TEXT];
} lib_cue_track;
typedef struct lib_cue {
    char     title[CORE_TEXT], performer[CORE_TEXT], genre[CORE_TEXT];
    uint16_t year, disc;
    int      n_files, n_tracks;
    char     files[LIB_CUE_TRACKS][256];
    lib_cue_track tracks[LIB_CUE_TRACKS];
} lib_cue;
/* text is UTF-8. Returns the number of audio tracks with an INDEX 01. */
int lib_cue_parse(const char *text, lib_cue *out);

typedef struct lib_m3u_entry { char path[CORE_PATH]; char title[CORE_TEXT]; int32_t start75; } lib_m3u_entry;
/* Next entry from *cursor, paths made absolute against base_dir. 0 at the end. */
int lib_m3u_next(const char **cursor, const char *base_dir, lib_m3u_entry *e);
/* Any text file as UTF-8, whatever it was saved as. NULL on failure. */
char *lib_load_text(const char *path, size_t max);

#endif

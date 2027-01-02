/* library.h - finds music, reads tags, and answers browse and search questions.
 * The index lives in RAM (limit 8 MiB, about 30000 tracks) and is saved to
 * <dir>/library.bin. We do not read or write the stock database.
 * Owner: core/library. */
#ifndef LIBRARY_H
#define LIBRARY_H

#include "core_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct library library;

typedef struct lib_hooks {
    void *ctx;
    void (*scan)(void *ctx, const lib_scan_status *s);  /* at most 4 per second; last one has running 0 */
} lib_hooks;

/* dir holds our index and playlists; loads what is there. */
library *lib_open(const char *dir, const lib_hooks *hooks);
void     lib_close(library *l);

/* ---- scan ---- lib_scan runs on the calling (worker) thread until done or cancelled.
 * Unchanged files (same size and time) are not opened again. Depth limit 10, dot files and
 * "System Volume Information" are skipped. One bad file never stops a scan. */
int  lib_scan(library *l, const char *const *roots, int n_roots, int force);
void lib_scan_cancel(library *l);           /* any thread. With no scan running it stops the next one */
/* Id for a file that was not scanned, or the existing id. 0 on failure. */
core_id lib_add_file(library *l, const char *path);

/* ---- lists ---- made on a worker thread, read from any thread. Counted in ids only. */
typedef struct lib_list lib_list;
lib_list *lib_query_run(library *l, const lib_query *q);          /* may take 100 ms */
int       lib_list_count(const lib_list *s);
int       lib_list_rows(library *l, const lib_list *s, int first, int n, lib_row *out);
int       lib_list_ids(const lib_list *s, int first, int n, core_id *out);
int       lib_list_letter(library *l, const lib_list *s, uint8_t letter);  /* first row, or -1 */
void      lib_list_free(lib_list *s);

int  lib_get_track(library *l, core_id id, lib_track *out);
int  lib_mark_played(library *l, core_id id);

/* ---- favourites and playlists ---- kept in <dir>, imported from .m3u/.m3u8 on the card. */
int     lib_set_favorite(library *l, core_id track, int on);
core_id lib_playlist_new(library *l, const char *name);           /* 0 on failure */
int     lib_playlist_rename(library *l, core_id playlist, const char *name);
int     lib_playlist_delete(library *l, core_id playlist);
int     lib_playlist_add(library *l, core_id playlist, const core_id *tracks, int n);
int     lib_playlist_remove(library *l, core_id playlist, int index);
int     lib_playlist_move(library *l, core_id playlist, int from, int to);
int     lib_playlist_export(library *l, core_id playlist, const char *m3u_path);

/* ---- forget ---- what the player itself wrote down about the music, in <dir>. Nothing on a card and no music file is
 * touched, and radio.m3u8 stays too: the listener put it there. what: LIB_RESET_ flags.
 * Without the index every list is empty until the next scan, and all ids are new then. CORE_ERR_BUSY: a scan runs.
 * On an error the parts before it are done. Worker thread. */
int     lib_reset(library *l, int what);

/* ---- small covers, ready made ---- 64 x 64 pictures in <dir>/thumbs.bin, at most 1022 of them (8 MB). get: any thread,
 * well under 1 ms. The rest: one worker thread. sync after lib_open and after every scan, then step while it says 1. */
typedef struct lib_thumbs lib_thumbs;
lib_thumbs *lib_thumbs_open(const char *dir);                                     /* NULL: no room or no right to write */
void lib_thumbs_close(lib_thumbs *t);
int  lib_thumbs_sync(lib_thumbs *t, library *l, int again);                       /* how many are missing. again: make all anew */
int  lib_thumbs_step(lib_thumbs *t, library *l);
int  lib_thumbs_get(lib_thumbs *t, core_id art, uint16_t out[64 * 64]);           /* CORE_ERR_NOENT: not made yet */
int  lib_thumbs_put(lib_thumbs *t, core_id art, const uint16_t pix[64 * 64]);

/* ---- tags, art, lyrics ---- these read files: worker thread only ---- */
int lib_read_tags(const char *path, core_tags *out);
/* Decodes, crops to a square and scales cover art to px by px RGB565 (host byte order).
 * out holds px * px values. Images over 4096 on a side or 8 MB are refused. */
int lib_art(library *l, core_id art, int px, uint16_t *out);

/* From the .lrc next to the file, or the tag. Untimed lines have ms -1. text is an offset in buf.
 * Returns the number of lines, 0 when there are none. */
int lib_lyrics(library *l, core_id track, lib_lyric *lines, int max, char *buf, size_t buf_size);

#ifdef __cplusplus
}
#endif
#endif

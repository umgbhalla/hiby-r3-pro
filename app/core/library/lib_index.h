/* lib_index.h - the index in RAM and on flash. Private to core/library. */
#ifndef LIB_INDEX_H
#define LIB_INDEX_H

#include "lib_int.h"

#include <pthread.h>
#include <stdatomic.h>

#define LIB_MAX_TRACKS 30000u
#define LIB_DIR_ENTRIES 40000u       /* looked at in one folder: a card may have all its songs in one */
#define LIB_MAX_DIRS   8000u
#define LIB_MAX_POOL   (4u << 20)
#define LIB_NONE       UINT32_MAX

enum { TF_EMBED = 1, TF_LYRICS = 2, TF_MISSING = 4, TF_RADIO = 8, TF_CUE = 16, TF_LRC = 32 };

typedef struct lib_trk {
    uint32_t id, folder;
    uint32_t name, title, artist, album, album_artist, genre, composer;   /* pool offsets */
    uint32_t size_lo, stamp, mtime, dur_ms, rate, gen, rank, art_id;
    int32_t  start75, len75;
    uint16_t kbps, year, track_no, disc_no;
    int16_t  rg_t, rg_a;
    uint16_t pk_t, pk_a;
    uint8_t  channels, bits, codec, flags, size_hi, pad[3];
} lib_trk;

typedef struct lib_dir { uint32_t path, parent, art, id; } lib_dir;  /* art: file name in the pool, 0 none */
typedef struct lib_pl  { uint32_t folder, name; } lib_pl;            /* an .m3u found on a card */
typedef struct lib_key { uint64_t key; uint32_t idx; } lib_key;

typedef struct lib_index {
    lib_trk *t;  uint32_t n, cap;
    lib_dir *d;  uint32_t nd, dcap;
    lib_pl  *pl; uint32_t npl, plcap;
    char    *s;  uint32_t slen, scap;
    uint32_t *hash; uint32_t hcap, hn;   /* string interning, only while building */
    uint32_t gen;
    bool     full;                       /* something was left out because of the limits above */
    bool     nomem;                      /* ... or because there was no memory: never replace a good index by this one */
    uint32_t salt;                       /* start of the hash behind album and artist ids: no two may share one */
    /* derived */
    uint32_t *by_id;
    lib_key  *by_path;                   /* hash of the path, sorted */
} lib_index;

typedef struct lib_user { uint64_t key; uint32_t plays, last_seq; uint8_t fav, pad[7]; } lib_user;
typedef struct lib_own  { uint32_t id; char name[CORE_TEXT]; } lib_own;

struct library {
    char             dir[CORE_PATH];
    lib_hooks        hooks;
    pthread_rwlock_t lock;               /* the index, user data and playlists */
    pthread_mutex_t  io;                 /* one writer of our files at a time; taken before lock.
                                            Readers never wait for the flash */
    lib_index       *ix;
    uint32_t         next_id;
    lib_user        *user; uint32_t nuser, ucap, seq;
    lib_own         *own;  uint32_t nown, owncap, next_pl;
    atomic_int       cancel, scanning;
};

lib_index *lib_ix_new(void);
void       lib_ix_free(lib_index *x);
uint32_t   lib_ix_str(lib_index *x, const char *s);                  /* 0 for "" or when full */
uint32_t   lib_ix_dir(lib_index *x, const char *path, uint32_t art); /* found or added; LIB_NONE */
lib_trk   *lib_ix_add(lib_index *x);                                 /* zeroed, or NULL when full */
bool       lib_ix_add_pl(lib_index *x, uint32_t folder, const char *name);
/* rank, art ids, lookups. ranked: rank is already set (a loaded file), do not sort again */
int        lib_ix_finish(lib_index *x, bool ranked);   /* < 0: x is as it was before */
void       lib_group_salt(lib_index *x);              /* lib_query.c */
bool       lib_ix_path(const lib_index *x, const lib_trk *t, char out[CORE_PATH]);
const lib_trk *lib_ix_by_id(const lib_index *x, core_id id);
/* first track with this path; *count gets how many follow (CUE) */
uint32_t   lib_ix_find_path(const lib_index *x, const char *path, uint32_t *count);
int        lib_ix_save(const lib_index *x, uint32_t next_id, const char *dir);
lib_index *lib_ix_load(const char *dir, uint32_t *next_id);
void       lib_load_radio(library *l, lib_index *x);

uint64_t   lib_user_key(const char *path, int32_t start75);
const lib_user *lib_user_find(const library *l, uint64_t key);
void       lib_user_load(library *l);
void       lib_own_load(library *l);
uint32_t   lib_card_pl_id(const char *path);
/* entries of a playlist as track ids; returns the count, or < 0 */
int        lib_pl_tracks(library *l, core_id pl, core_id **out);
const char *lib_trk_title(const lib_index *x, const lib_trk *t);

#endif

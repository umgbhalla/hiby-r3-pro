# p34 — SQLite media database (`/data/usrlocal_media.db`)

Role: `p34-media-db`. Date: 2027-01-01. Static analysis only; no device/adb/USB,
nothing executed. Primary input: stock firmware 2.2 `hiby_player`
(`firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`, stripped
MIPS32r2 LE ELF, SHA256/MD5 per `docs/research/firmware.md`). No personal
contents from `mtd5` were inspected.

Address convention: virtual addresses in `hiby_player` (ELF base `0x400000`;
file offset = VA - `0x400000`). The binary has no local symbol table; names
below are either **embedded `__func__`/log strings** (quoted) or descriptive
labels assigned from behavior. Labels are marked `[observed]` when a string,
SQL literal, table-pointer array, or instruction was read directly, and
`[inferred]` when recovered from call patterns/control flow.

## 0. Bottom line

1. **The local media library is one SQLite 3.12.2 database at
   `/data/usrlocal_media.db`** (`[observed]`: string `0x92a9ec`, SQLite version
   string `3.12.2` at `0x56e128`; wrapper code in `../src/music_db.c`, file
   string `0x9a9d5c`). SQLite is statically linked into `hiby_player`; no
   `libsqlite*.so` exists in the rootfs.
2. Schema is created by **28 `CREATE TABLE IF NOT EXISTS` statements** from a
   pointer array at `0x9a9520`..`0x9a958c` executed by `create_table`
   (`0x6e5220`). Current schema version written to `VERSION_TABLE` is
   **`0x0133f017` (20,148,247)** (`[observed]`: `0x6e52fc`..`0x6e5308`,
   `0x6fa57c`..`0x6fa580`).
3. The library is populated by a recursive scanner in `music_db.c`:
   `0x6f7940` (full scan + rebuild) / `0x6f7840` (light scan) → `0x6f7800`
   (depth guard, max 10) → `0x6f6e60` (opendir/readdir, UTF-16 path, extension
   filter, metadata parse) → `insert_into_media2_table` (`0x6ea660` via
   `0x6eaf20`) and `insert_into_format_table` (`0x6ec57c` via `0x6ec560`).
4. Two update paths exist: **full rebuild** `0x6fa0c0` (called from worker
   `0x4dea20`; deletes 21 tables' rows, recreates schema, scans, rebuilds final
   `MEDIA_TABLE`/`ALBUM_TABLE`/... and list tables) and **light path**
   `0x6fa260` (clears book tables, sets mode 2, runs `0x6f7840` only).
5. `usrlocal_media.db` is also (a) pre-migrated by `system_set.c` function
   `0x4229a0` before `lg_music_db_init`, (b) deleted and recreated if its
   `VERSION_TABLE` is not `0x0133f017` (`0x6efda0`), (c) copied to
   `/mnt/sd_0/` by the About-screen test-mode handler (`0x4ff220`, command
   string `0x959fac`), and (d) preserved by `/usr/bin/recovery_all.sh` on
   factory reset mode 1 (`[observed]` script contents).

## 1. Open/init, PRAGMAs, versioning, migrations

### 1.1 Main init order

`[observed]` Main UI/player init function starts at `0x476e20`:

| VA | Evidence | Meaning |
|---|---|---|
| `0x476fa8` | `jal 0x4229a0` | Pre-migration of `/data/usrlocal_media.db` (system_set.c) |
| `0x476fb8`..`0x476fc4` | `addiu a2,0x92a9ec`; `a1=0x400`; `a0="MEMORY"` (`0x938aac`); `jal 0x6efe60` | `lg_music_db_init("MEMORY", 0x400, "/data/usrlocal_media.db")` |
| `0x476fcc` | `jal 0x511b40` with `0x92b71c` | Opens separate `/data/radio.db` |
| `0x47708c` | `a0=0x17; jal 0x6eb3a0` | Database prep/operation hook (index 23) |

### 1.2 Pre-migration (`system_set.c`, `0x4229a0`)

`[observed]` `0x4229a0`:

1. `sqlite3_open("/data/usrlocal_media.db", &db)` (`0x4229a8` string
   `0x92a9ec`; open wrapper `0x5c7740`).
2. `ver = get_db_version(db)` (`0x4229cc`/`0x4229e4` → `0x6fa3c0`, SQL
   `SELECT version_id FROM VERSION_TABLE`, string `0x9abb58`).
3. If `ver == 0x0133ed5b` (20,147,547): migrate `COLLECT_TABLE` and
   `HISTORY_TABLE` by table-rebuild (`0x4223c0` twice: strings `0x9b4868`
   `COLLECT_TABLE`, `0x9b4904` `HISTORY_TABLE`), then `0x422460` (m3u table
   migration pass), then `0x6fa540` (set version to `0x0133f017`).
4. Else if `ver < 0x0133f017`: `0x4226a0(db)` then `0x6fa540(db)`.
5. `sqlite3_close` (`0x5c43e0`).

`0x4223c0` (`[observed]`): `%s_TEMP` (`0x92a920`) → create temp schema
(`0x6fa2e0`) → copy rows (`0x6fa420`, `SELECT * FROM %s` + 29-column
`INSERT INTO %s VALUES(...)`) → drop old (`0x6fa5c0`) → `ALTER TABLE %s RENAME
TO %s` (`0x6fa340`, string `0x9b0d08`).

`0x4226a0` (`[observed]`): `SELECT name FROM sqlite_master` (`0x92a928`), keep
`m3u_` names (`0x92a948`), build `m3u_%d` (`0x9b0ad8`) and run
`alter table %s add column ctime INT` (`0x92a990`) and `mtime INT`
(`0x92a9b4`) via `sys_sqlite3_exec` (`0x422620`).

`0x6fa540` (`[observed]`): `DELETE FROM VERSION_TABLE` (`0x9b0d8c`) then
`INSERT INTO VERSION_TABLE (version_id) VALUES (20148247)` (`0x9b0da8`,
constant `0x0133f017`).

### 1.3 `lg_music_db_init` (`0x6efe60`)

`[observed]` Arguments from main: `a0="MEMORY"` (log/tag / cache mode),
`a1=0x400` (page-size selector; default 1024), `a2` DB path.

Steps read in `0x6efe60`:

- Allocates global DB context (`0x560` bytes) at `0x11b68f0`; copies path
  (`strncpy` size `0x104`) into `0x11b68f8`; also converts it to a 2-byte-wide
  string in `0x11b69fc` (used by scanner `opendir`/path code).
- Calls `0x6efda0`: opens DB with `sqlite3_open` and checks
  `SELECT version_id FROM VERSION_TABLE`; **if version != `0x0133f017` (or
  table absent), it closes the DB and calls `0x46f920` on the wide path**
  (`lfremove` path; `[observed]` at `0x6efe20`..`0x6efe2c`) — i.e. a stale
  DB file is removed before re-init.
- Calls `0x6e7b20("table_create",0)` (`0x6eff1c`, string `0x9aa404`) — creates
  the separate book DB tables (see §5).
- `sqlite3_open(path, &db)` (`0x6eff28`, wrapper `0x5c7740`).
- PRAGMAs (`[observed]` strings and call sites):
  - `PRAGMA synchronous = OFF; ` (`0x92c788`)
  - `PRAGMA journal_mode = OFF; ` (`0x92c800`)
  - `PRAGMA temp_store = MEMORY; ` (`0x9abbf0`)
  - `PRAGMA cache_size = 8000; ` (`0x9abc38`)
  - page size selected by `a1` (`0x6f0004`..`0x6f04cc`):
    `0x100`→`PRAGMA page_size = 256;` (`0x9abb80`), `0x200`→512 (`0x9abb9c`),
    `0x400`→default 1024 (`0x92c89c`), `0x800`→2048 (`0x9abbb8`),
    `0x1000`→4096 (`0x9abbd4`).
  - `PRAGMA encoding = "UTF-8";` (`0x92c8b8`) is present in the same module
    (observed string; exact call-site not traced).
- Calls `create_table(0x11b68f0->db)` (`0x6f0080`, `0x6e5220`).
- Executes the schema-migration `ALTER TABLE` pointer array at `0x9a9594`..
  `0x9a9658` (50 statements: add `ctime`, `mtime`, `mqa`,
  `pinyin_charater`, `album_artist` to the affected tables), tolerating
  `duplicate column` errors; then prepares statement slots used by the
  API wrappers (`0x6f0204`..`0x6f02b8`). Note spelling is always
  `pinyin_charater` (typo preserved).
- Creates a DB mutex (`create db mutex error.` `0x92d284`; mutex ops
  `0x468280`/`0x4682e0`).

SQLite wrappers (identified by call patterns `[inferred]`):
`sqlite3_open` `0x5c7740`, `sqlite3_close` `0x5c43e0`, `sqlite3_exec`
`0x5e1080`, `sqlite3_prepare_v2` `0x5c4ac0`, `sqlite3_step` `0x5e0320`,
`sqlite3_finalize` `0x5c3a60`, `sqlite3_reset` `0x5c3980`,
`sqlite3_bind_text` `0x5a3440`, `sqlite3_bind_int` `0x5a35a0`,
`sqlite3_column_int` `0x5916e0`, `sqlite3_column_text` `0x5aa1c0`.

### 1.4 `create_table` (`0x6e5220`)

`[observed]`:
- Loops pointer array `0x9a9520` up to `0x9a9590` (28 entries) and
  `sqlite3_exec`es each SQL string (table definitions below).
- Prepares/executes `INSERT INTO VERSION_TABLE (version_id) VALUES (?)`
  (`0x9a9e1c`), binds `0x0133f017` (`0x6e5304`), steps. If `sqlite3_step`
  returns `0xb` it sets flag `ctx+0x4e4 = 1` (`0x6e5314`..`0x6e5324`).
- Logs errors via `error!!! func:%s line = %d error code = %s` with
  `__func__="create_table"` (`0x9a99e4`) and `../src/music_db.c` line 0xa05.

## 2. Schema (`/data/usrlocal_media.db`)

All 28 tables are created in order from `0x9a9520` onward:
`[observed]` SQL strings at the listed addresses. Common track-table column
set (`MEDIA_TABLE`, `MEDIA2_TABLE`, `MEDIA3_TABLE`, `COLLECT_TABLE`,
`COLLECT_OPERATE_TABLE`, `HISTORY_TABLE`, `SEARCH_TABLE`):

```
id INT, path TEXT COLLATE NOCASE, name TEXT COLLATE NOCASE,
album TEXT COLLATE NOCASE, artist TEXT COLLATE NOCASE,
genre TEXT COLLATE NOCASE, year INT, dis_id INT, ck_id INT,
has_child_file INT, begin_time INT, end_time INT, cue_id INT,
character TEXT COLLATE NOCASE, size INT, sample_rate INT, bit_rate INT,
bit INT, channel INT, format INT, quality TEXT COLLATE NOCASE,
album_pic_path TEXT COLLATE NOCASE, lrc_path TEXT COLLATE NOCASE,
track_gain REAL, track_peak REAL,
PRIMARY KEY(id, path, cue_id)
```
`[observed]` `MEDIA_TABLE` `0x9b0ddc`, `MEDIA2_TABLE` `0x9b0fe4`,
`MEDIA3_TABLE` `0x9b11ec`, `COLLECT_TABLE` `0x9b1650`,
`COLLECT_OPERATE_TABLE` `0x9b1858`, `HISTORY_TABLE` `0x9b1a68`,
`SEARCH_TABLE` `0x9b1f54`. `RECENT_TABLE` (`0x9b2578`) adds `ctime INT,mtime
INT` before its PK.

| Table | SQL string VA | Columns / role (`[observed]` schema) |
|---|---|---|
| MEDIA_TABLE | `0x9b0ddc` | Final UI track table (copied from MEDIA2/MEDIA3, pinyin-sorted) |
| MEDIA2_TABLE | `0x9b0fe4` | Staging/scanner output table |
| MEDIA3_TABLE | `0x9b11ec` | Second staging table (e.g. ISO/DSD/other source) |
| ALBUM_TABLE | `0x9b13f4` | `id,album,character,cn`, PK album; later +`ctime,mtime,mqa,pinyin_charater` |
| ARTIST_TABLE | `0x9b1478` | `id,artist,character,cn`, PK artist; later +`ctime,mtime,pinyin_charater` |
| ALBUM_ARTIST_TABLE | `0x9b1500` | `id,album_artist,character,cn,ctime,mtime,mqa,pinyin_charater`, PK album_artist |
| GENRE_TABLE | `0x9b15cc` | `id,genre,character,cn`, PK genre; later +`ctime,mtime,pinyin_charater` |
| COLLECT_TABLE | `0x9b1650` | Favorites; track schema; later +`ctime,mtime,pinyin_charater,album_artist` |
| COLLECT_OPERATE_TABLE | `0x9b1858` | Staging for favorite operations; finally bulk-copied into COLLECT_TABLE |
| HISTORY_TABLE | `0x9b1a68` | Play history; track schema; later +`ctime,mtime,pinyin_charater,album_artist` |
| VERSION_TABLE | `0x9b1c70` | `version_id INT PK` (current `0x0133f017`) |
| COUNT_TABLE | `0x9b1cc4` | `cn INT` (list/record counters; `INSERT INTO COUNT_TABLE (cn) VALUES (?)`, `UPDATE COUNT_TABLE SET cn=? WHERE rowid=?`) |
| ALBUM2_TABLE | `0x9b1cf4` | Staging album table (later +ctime,mtime,mqa,pinyin) |
| ARTIST2_TABLE | `0x9b1d7c` | Staging artist table |
| ALBUM_ARTIST2_TABLE | `0x9b1e04` | Staging album-artist table |
| GENRE2_TABLE | `0x9b1ed0` | Staging genre table |
| SEARCH_TABLE | `0x9b1f54` | Temporary search results; populated by `INSERT INTO SEARCH_TABLE SELECT ... WHERE character like ?` |
| M3U_TABLE | `0x9b215c` | `id,path,name,character`, PK path (M3U playlist file entries) |
| PLAYLIST_TABLE | `0x9b21ec` | `id,path,name,character,cn`, PK path (user playlists) |
| MANAGER_TABLE | `0x9b2288` | `id,path,count,music_count,dir_count,m3u_count`, PK path (folder/manager counts) |
| STEP_TABLE | `0x9b231c` | `date_col TEXT PK, step INT` (daily step/usage counter; use `[inferred]`) |
| CTIME_TABLE | `0x9b2384` | `media_id INT PK` (ordered by ctime) |
| MTIME_TABLE | `0x9b23d0` | `media_id INT PK` (ordered by mtime) |
| SORT_TABLE | `0x9b241c` | `s_id INT PK` (generic sorted ID list) |
| FORMAT_TABLE | `0x9b2460` | `id,format,character,cn`, PK format |
| FORMAT2_TABLE | `0x9b24ec` | Staging format table |
| RECENT_TABLE | `0x9b2578` | Recently added/played tracks with ctime/mtime |
| INFO_TABLE | `0x9b2794` | `id INT PK, released_at INT, artists TEXT, album_id TEXT, album_description TEXT` |

Notes (`[observed]`):
- `CREATE TABLE IF NOT EXISTS %s%d(...)` (`0x9aad60`, with `list_tb_%d`
  `0x9aaf74`) creates ephemeral per-list tables (`list_tb_<n>`) with the track
  columns plus `ctime/mtime`; these are query result caches, not core schema.
- `%s_TEMP` (`0x92a920`) and `CREATE TABLE IF NOT EXISTS %s` (`0x9b0ae0`,
  29-column migration shape with `pinyin_charater`) are migration helpers.
- No `CREATE INDEX` SQL appears anywhere for the media DB (only primary keys
  and implicit autoindexes); ordering is maintained by resorting staging → final
  tables with `COLLATE pinyin` (custom SQLite collation; see below).

### 2.1 Migrations applied by `lg_music_db_init`

`[observed]` pointer array `0x9a9594`..`0x9a9658` (50 statements):
- add `ctime`, `mtime` to MEDIA/MEDIA2/MEDIA3/COLLECT/ALBUM/ALBUM2/ARTIST/
  ARTIST2/GENRE/GENRE2/COLLECT_OPERATE/HISTORY/SEARCH
- add `mqa` to ALBUM/ALBUM2 (ALBUM_ARTIST/ALBUM_ARTIST2 already contain it)
- add `pinyin_charater` to MEDIA/MEDIA2/MEDIA3/ALBUM/ALBUM2/ARTIST/ARTIST2/
  GENRE/GENRE2/COLLECT/HISTORY/COLLECT_OPERATE/SEARCH/RECENT
- add `album_artist` to MEDIA/MEDIA2/MEDIA3/COLLECT/HISTORY/
  COLLECT_OPERATE/SEARCH/RECENT
`[observed]` `0x4226a0` additionally adds `ctime`/`mtime` to old `m3u_%d`
tables. `0x4223c0` rebuilds `COLLECT_TABLE`/`HISTORY_TABLE` on version
`0x0133ed5b`.

### 2.2 Custom collations

`[observed]`: SQL uses `COLLATE NOCASE` on text columns and `COLLATE pinyin` /
`collate pinyin` in ordering and lookups (`0x9b3d54`,
`0x9b4e04`, etc.; `pinyin` string at `0x9a8b98`). The implementation of the
`pinyin` collation is outside `music_db.c` (pinyin char field
`pinyin_charater` and `character` are populated for index/character grouping).

## 3. Query/organization map

All SQL is stored as literals in `.rodata` and referenced via pointer arrays
(`0x9a9520`, `0x9a9660`, `0x9a96cc`, `0x9a...`) plus direct string refs.

### 3.1 Track tables / staging / final rebuild

`[observed]` SQL strings:
- Scanner insert: `INSERT INTO MEDIA2_TABLE(id,path,name,...,album_artist) VALUES
  (?,...,?)` (`0x9b354c`), `INSERT INTO MEDIA3_TABLE(...)` (`0x9b369c`),
  `INSERT INTO COLLECT_TABLE(...)` (`0x9b399c`),
  `INSERT INTO COLLECT_OPERATE_TABLE(...)` (`0x9b3af0`),
  `INSERT INTO HISTORY_TABLE(...)` (`0x9b407c`), `INSERT INTO RECENT_TABLE(...)`
  (`0x9b4260`).
- Final `MEDIA_TABLE` build (`0x9b3d54`..`0x9b3ea0`):
  - `INSERT INTO MEDIA_TABLE SELECT * FROM MEDIA2_TABLE WHERE has_child_file = 0 ORDER BY name COLLATE pinyin`
  - `... has_child_file = 1 ORDER BY path COLLATE pinyin,cue_id`
  - `... has_child_file = 2 ORDER BY path COLLATE pinyin,ck_id`
  - `... FROM MEDIA2_TABLE ORDER BY name COLLATE pinyin`
  `[inferred]` `has_child_file`: 0 = standalone track, 1 = CUE container or
  virtual child, 2 = ISO/DSD image child (SQL orders 1 by `cue_id`, 2 by
  `ck_id`; list views also filter 3,4,5 in stage tables). Exact enum map is
  open (§8).
- Final metadata tables (`0x9b3f18`..`0x9b4028`):
  `INSERT INTO ALBUM_TABLE SELECT * FROM ALBUM2_TABLE ORDER BY album COLLATE
  pinyin`; same for ARTIST, ALBUM_ARTIST, GENRE.
- Deletes (`0x9b329c`..`0x9b3534`): `DELETE FROM MEDIA2_TABLE`, `MEDIA_TABLE`,
  `MEDIA3_TABLE`, `ALBUM_TABLE`, `ARTIST_TABLE`, `ALBUM_ARTIST_TABLE`,
  `GENRE_TABLE`, `COUNT_TABLE`, `ALBUM2/ARTIST2/ALBUM_ARTIST2/GENRE2_TABLE`,
  `COLLECT_OPERATE_TABLE`, `SEARCH_TABLE`, `M3U_TABLE`, `FORMAT_TABLE`,
  `FORMAT2_TABLE`, `CTIME_TABLE`, `MTIME_TABLE`, `SORT_TABLE`.
- Delete singular/group ops (`0x9b43b0`..`0x9b4a24`): by path/cue_id; orphan
  cleanup `DELETE FROM ARTIST_TABLE where(artist=? AND (select count(id) from
  MEDIA_TABLE WHERE artist=? ) = 1)` etc.; `DELETE FROM HISTORY_TABLE` etc.;
  `DELETE FROM RECENT_TABLE`.
- `MEDIA2_TABLE` update/delete helpers: `DELETE FROM MEDIA2_TABLE WHERE path = ?
  AND has_child_file = 0` (`0x9b43b0`), `UPDATE MEDIA2_TABLE SET genre=?, size=?,
  sample_rate=?, bit_rate=?, bit=?, channel=?, format=?, quality=? WHERE path = ?`
  (`0x9b50ec`), `SELECT id,genre,artist,album FROM MEDIA2_TABLE WHERE path like
  ? AND has_child_file = 0` (`0x9b4b28`), `SELECT path FROM MEDIA2_TABLE WHERE
  path like ? AND has_child_file = 0` (`0x9b4f94`).

### 3.2 Album / artist / genre / album-artist

`[observed]`:
- Staging inserts: `INSERT INTO ALBUM2_TABLE(album,id,character,cn,ctime,mtime,
  mqa,pinyin_charater) VALUES (?,?,?,1,?,?,?,?)` (`0x9b37ec`); analogous
  `ARTIST2_TABLE` (`0x9b3858`), `ALBUM_ARTIST2_TABLE` (`0x9b38c0`),
  `GENRE2_TABLE` (`0x9b3934`).
- Sorting/count queries: `insert into SORT_TABLE select id from %s order by
  %s ctime asc|desc` and `mtime asc|desc` (`0x9b080`..`0x9b140`); `SELECT cn
  FROM ALBUM_TABLE WHERE album like ?` (`0x9b5d80`) etc.; `UPDATE ... SET cn = ?
  WHERE album = ?` (`0x9b5cf0`..`0x9b5d50`); `SELECT mqa FROM ALBUM2_TABLE WHERE
  album = ?` (`0x9b6ed8`); updates for `mqa` (`0x9b6f38`, `0x9b6fa8`).
- UI list queries sort by `mtime`/`ctime` (`0x9b00a4`..`0x9b0484`); `SELECT id
  FROM ALBUM_TABLE WHERE album = ?` (`0x9b6990`), etc.
- Pinyin search: `SELECT * FROM ALBUM_TABLE/ARTIST_TABLE/... WHERE
  pinyin_charater like ?` (`0x9b7088`, `0x9b70c0`).

### 3.3 Favorites, history, recent, search, formats

`[observed]`:
- `COLLECT_TABLE`: `SELECT COUNT(id) FROM COLLECT_TABLE` (`0x9abef8`? see
  strings at `0x9b4eb8`), `SELECT * FROM COLLECT_OPERATE_TABLE` (`0x9b4d3c`),
  `INSERT INTO COLLECT_TABLE SELECT * FROM COLLECT_OPERATE_TABLE` (`0x9b3c4c`);
  delete by path/cue_id (`0x9b4878`, `0x9b48b4`).
- `HISTORY_TABLE`: insert (`0x9b407c`), query
  `SELECT * FROM HISTORY_TABLE ORDER BY rowid DESC limit ? offset ?`
  (`0x9b4edc`), count (`0x9b4f20`), `SELECT id FROM HISTORY_TABLE where path
  like ? AND cue_id = ? COLLATE NOCASE` (`0x9b4f44`), delete oldest via
  `DELETE FROM HISTORY_TABLE WHERE rowid in (SELECT min(rowid) FROM HISTORY_TABLE)`
  (`0x9b4950`), delete by path (`0x9b4914`).
- `RECENT_TABLE`: `SELECT * FROM RECENT_TABLE ORDER BY ctime desc limit ?
  offset ?` (`0x9b6d10`), prune
  `DELETE FROM RECENT_TABLE WHERE id in (SELECT id FROM RECENT_TABLE limit ?
  offset ?)` (`0x9b6d50`), delete by path/cue_id (`0x9b6dc8`).
- `SEARCH_TABLE`: inserts by `character like ?` from MEDIA/MEDIA2/COLLECT/
  HISTORY plus album/artist/genre rows (`0x9b5174`..`0x9b5788`), pinyin/name
  search variants (`0x9b64ec`..`0x9b6628`), `SELECT * FROM SEARCH_TABLE WHERE
  rowid IN (SELECT rowid FROM SEARCH_TABLE limit ? offset ?)` (`0x9b58f8`).
- `FORMAT_TABLE`: `INSERT INTO FORMAT_TABLE SELECT * FROM FORMAT2_TABLE ORDER
  BY format` (`0x9b0a10`), `SELECT * FROM FORMAT_TABLE` (`0x9b6bac`), count /
  delete by format (`0x9b6c40`, `0x9b6c64`), `INSERT INTO FORMAT2_TABLE` via
  staging function `0x6ec57c`.

### 3.4 Lists (`list_tb_<n>`), playlists, M3U, manager

`[observed]`:
- Dynamic list table name `list_tb_%d` (`0x9aaf74`), `CREATE TABLE IF NOT EXISTS
  %s%d(...)` (`0x9aad60`), `DROP TABLE IF EXISTS %s%d` (`0x9aaf80`), list drop
  loops (`0x6e9fe0`, `0x6ea1e0`, `0x6f0908`, `0x6f0d44`, `0x6f11e4`).
- List population: many `INSERT INTO %s%d SELECT id,path,... FROM MEDIA_TABLE
  WHERE rowid in (select rowid from MEDIA_TABLE WHERE <filter>) ORDER BY ...`
  (`0x9abe64`..`0x9afb2c`, ~40 variants: artist, album, album_artist, genre,
  path, format/quality, MQA `cast(quality as int) > 16`, DSD/ISO
  `path like '%.iso' or path like '%.dsd' or path like '%.dsf'`
  (`0x9afb2c`), `has_child_file` 1/2/3/4/5 variants).
- PLAYLIST/M3U: `INSERT INTO PLAYLIST_TABLE(id,path,name,character,cn) VALUES
  (?,?,?,?,0)` (`0x9b3cd0`), `INSERT INTO M3U_TABLE(id,path,name,character)
  VALUES (?,?,?,?)` (`0x9b3c8c`), `SELECT id FROM PLAYLIST_TABLE WHERE path
  like ?` (`0x9a9d70`), `SELECT path FROM PLAYLIST_TABLE WHERE id = ?`
  (`0x9aad30`), `UPDATE PLAYLIST_TABLE SET path=?, name=? WHERE id=?`
  (`0x9abdb4`), `SELECT * FROM M3U_TABLE limit ? offset ?` (`0x9b4d60`),
  `SELECT * FROM PLAYLIST_TABLE limit ? offset ?` (`0x9b4dac`), delete
  `m3u_%d` tables (`0x9b0acc`), `SELECT path, name FROM M3U_TABLE` (`0x9b0a58`),
  `DELETE FROM m3u_%d` (`0x9b0acc`), `SELECT * FROM %s%d WHERE path = ? and
  cue_id = ?` (`0x9aba6c`).
- `MANAGER_TABLE`: lookup by path (`0x9b61d0`, `0x9b6260`, `0x9b62e4`), insert
  `INSERT INTO MANAGER_TABLE(id,path,count,music_count,dir_count,m3u_count)
  VALUES (?,?,?,?,?,?)` (`0x9b61fc`), count updates
  (`UPDATE MANAGER_TABLE SET count=?, music_count=? WHERE id=?` etc.
  `0x9b6378`..`0x9b63fc`), max id/count (`0x9b630c`, `0x9b6330`).
- `STEP_TABLE`: insert/update/select by day (`0x9b6a18`..`0x9b6b74`).
- `INFO_TABLE`: `DELETE FROM INFO_TABLE` (`0x9b6e04`), `INSERT INTO INFO_TABLE
  (id, released_at, artists, album_id, album_description) VALUES (?,?,?,?,?)`
  (`0x9b6e1c`), `SELECT * FROM INFO_TABLE WHERE id = ?` (`0x9b6e80`).
- `COUNT_TABLE`: `INSERT INTO COUNT_TABLE (cn) VALUES (?)` (`0x9b3ef0`),
  `SELECT cn FROM COUNT_TABLE limit ? offset ?` (`0x9b4cb4`), update
  (`0x9b50bc`).

### 3.5 Character/initial bucketing and misc

`[observed]` count queries used for alphabetic index:
`SELECT count(id) FROM MEDIA_TABLE WHERE character >= ? AND character < ?`
(`0x9b668c`), same for ARTIST/ALBUM/ALBUM_ARTIST (`0x9b66d8`..`0x9b6770`),
`character > ?` (`0x9b67c0`..`0x9b6868`), `character = ?`
(`0x9b68a8`..`0x9b6950`). Search-by-rowid/count helpers use the subquery pattern
`SELECT count(id) FROM %s WHERE rowid < (SELECT rowid FROM ...)`.

## 4. Scanner / import / update flow

### 4.1 Entry and worker threads

`[observed]`:
- UI activity named `"music_update"` (`0x956f14`) is constructed by `0x4df624`
  (callback table: `0x4df420` create, `0x4df320` finish, `0x4def40` refresh).
  `0x4df420` reads `update.ini` (`0x94f3a4`) key `updating_file`
  (`0x956f04`) and references `tv_music_update` (`0x956e8c`) /
  `vg_update_cancel` (`0x956ef0`); `0x4def40` reads keys `update_handle`,
  `update_done_file`, `update_done_msg`, `tv_music_update_count` and
  `update_finish`.
- `0x4df420` calls `lg_music_update` `0x4deb00` (`0x4df4a8`).
- `0x4deb00`:
  - reads `exception.ini` fallback names `unknow_artist` (`0x92b6d8`),
    `unknow_album` (`0x92b6e8`), `unknow_genre` (`0x92b6f8`),
    `unknow_text` (`0x92a43c`) via `0x421260`.
  - initializes scanner context via `0x6f9cc0` (global `0x11b68f4`), registering
    callbacks (`0x4de9c0`/`0x4de9e0` no-ops, `0x4dea00` state getter) and
    taking root-path provider methods (`+0x2c` = get root path by index,
    `+0x30` = root count) from the object returned by `0x421c80`.
  - `0x6f9cc0` allocates context, clears temporary list tables via `0x6f15a0`
    and `0x6e9fe0`, and stores root path count.
  - starts worker `0x4dea20` through `lg_begin_thread` `0x4681a0` (stack size
    set with `pthread_attr_setstacksize`, 0xa6f270; `pthread_create` wrapper
    `0xa6f680`; log `lg_begin_thread status:%d` at `0x935348`).
- Worker `0x4dea20` (`__func__`/log tag `lg_music_update` `0x956e64`):
  - locks mutex, sends message `0x42aa20(0x15,...)`, signals `0x42c280`.
  - if global update mode `+0x28 == 2` → `0x6fa260`; else
    `0x6fa0c0(0)` (`[observed]` branches at `0x4dea90`..`0x4dead8`).
  - sets completion flags, unlocks.

### 4.2 Full rebuild (`delete_music_db_table`, `0x6fa0c0`)

`[observed]`:
- Wait/semaphore (`0x468420(0x1f4)`), callback `ctx+0x9c(0)`.
- If no scanner context (`ctx+0x98 == 0`): close/finalize DB `0x6f0620` and
  return error 9 (`0x6fa10c`..`0x6fa1b4`).
- Else loops prepared DELETE statements indexed `0x56`..`0x6a` (21 tables:
  MEDIA2/MEDIA3/MEDIA/ALBUM/ARTIST/ALBUM_ARTIST/GENRE/COUNT/ALBUM2/ARTIST2/
  ALBUM_ARTIST2/GENRE2/COLLECT_OPERATE/SEARCH/M3U/FORMAT/FORMAT2/CTIME/MTIME/
  SORT etc.; `0x6fa130`..`0x6fa1e4`), logs `delete_music_db_table` on error.
- Calls `create_table` `0x6e5220` then **`0x6f7940`** (full scan + rebuild),
  invokes completion callback `ctx+0xa8`, returns 0.

### 4.3 Light path (`0x6fa260`)

`[observed]`:
- Wait/semaphore, callback `ctx+0x9c(0)`.
- Calls `lg_book_op("book_table_delete",0)` `0x6e7b20` (and clears book DB,
  not media DB).
- Sets `ctx+0xcc = 2`; calls **`0x6f7840`** (root scan only, no final-table
  rebuild); callback `ctx+0xa8`; returns 0.
- `[inferred]` This is the quicker update mode selected by UI state; it does
  not delete media rows first and does not rebuild MEDIA_TABLE in the same
  call (open question §8).

### 4.4 Root loop and recursive directory walk

`[observed]`:
- `0x6f7840` (light): `begin_transaction` `0x6e4960`; for `i < ctx->0x68`
  calls root provider `ctx->obj->+0x2c(i)`; copies path to temp, sets
  `ctx+0xc = 2`, calls `0x6f7800(path, ctx)`; sets `ctx+0x90 = 1`; invokes
  callback `ctx+0xa0`; `commit_transaction` `0x6e4a20`.
- `0x6f7940` (full): same root loop then rebuild stage (§4.6).
- `0x6f7800(path, ctx)`: depth guard `ctx+0x50 < 10` (`slti 0xa`,
  `0x6f7804`); increments depth and calls `0x6f6e60`; returns 0 if too deep.
- `0x6f6e60` (`scan_dir`, 0x9e0 bytes) (`[observed]`):
  - input path is 2-byte-wide UTF-16; appends `\*` (`0x5c`,`0x2a`) and calls
    `opendir` (`0x46fc00`); iterates `readdir` (`0x46fb00`) / `closedir`
    (`0x46fd80`).
  - skips `.`/`..`/hidden and directory entries by `d_type` bits; copies
    full child path; for directories recurses via `0x6f7800`.
  - for files, builds uppercase extension key (first up to 4 chars, compare
    against magic values) and extension table bytes at `0x92b320`..`0x92b3e0`
    (UTF-16LE): `.mp3 .mp2 .wav .wave .wma .flac .ape .ogg .m4a .aac .dsf
    .dff .aif .aiff .opus .m3u .m3u8`; also `.iso` (`0x9b7134`) and `.CUE`
    (`0x9b715c`) constants in the same code (`[observed]` strings/refs).
  - on supported audio: fills 0x670-byte media record on stack, calls
    `0x6ec560` (ensure format in FORMAT_TABLE via `0x6ec57c`), then
    `0x6eaf20` → `insert_into_media2_table` `0x6ea660` with prepared statement
    handle from global struct offset `0x1b0`; increments music/dir counters
    (`ctx+0xb4`, `ctx+0xbc`); updates status file when debug flag
    `ctx+0x2e8` is set (opens `a:\debug_info.txt` UTF-16 `0x9b71f0` with "a+"
    and writes debug progress; `[observed]` strings/refs).
  - for CUE/ISO-like multi-track inputs, calls `0x6f6960`, which invokes
    `0x6f6800`/`0x6f6668` per generated row and uses helpers
    `0x63337c`/`0x633a44` (`[inferred]` CUE parser/child-row generation; SQL
    uses `cue_id`, `begin_time`, `end_time`, `ck_id`, `has_child_file`).
- Single-file import/helper `0x6f6668` (`[observed]`):
  - builds record with `has_child_file = 3/4/5` depending on mode; ensures
    `FORMAT_TABLE` (`0x6ec560`), then either inserts into `MEDIA2_TABLE`
    (`0x6eaf20`→`0x6ea660`) or, for M3U entries, into `M3U_TABLE`
    (`0x6e5d80`, stmt at `0x67xx` global offset `0x1d4`).
- `0x6eaf20` wraps `insert_into_media2_table` `0x6ea660` with a time/counter
  throttle check (fields `ctx+0x6c`, `ctx+0x70`, `ctx+0x88`; returns 0xa when
  quota exceeded) `[observed]`.
- `0x6ea660` (`insert_into_media2_table`, 0x920 bytes) binds all columns:
  id/path/name/album/artist/genre/year/dis_id/ck_id/has_child_file/
  begin_time/end_time/cue_id/character/size/sample_rate/bit_rate/bit/
  channel/format/quality/album_pic_path/lrc_path/track_gain/track_peak/
  ctime/mtime/pinyin_charater/album_artist and steps the prepared
  `INSERT INTO MEDIA2_TABLE(...)`; logs bind errors with `__func__`
  `insert_into_media2_table` (`0x9a9b84`/0x9a9c14 area; xref functions
  `0x6e6ec0` etc.).

### 4.5 Playlist/M3U scan/import

`[observed]`:
- `0x6f9400` (called from `0x435968`): scans UTF-16 `a:\playlist_data\` (table
  at `0x9a8ba8`) with `opendir`/`readdir`; matches `.m3u`/`.m3u8`
  (`0x92b3d4`/`0x92b3e0`); creates/clears per-playlist table
  `DELETE FROM m3u_%d` (`0x9b0acc`); inserts/replaces rows, uses
  `0x6e4be0`, `0x6e63c0`/`0x6e5f60`, `0x6e9ea0` for PLAYLIST/M3U bookkeeping;
  reads `M3U_TABLE` (`0x9b0a58`) and calls `0x435300`.
- `0x6f6e60` also recognizes `.m3u`/`.m3u8` files during library scan.
- `0x6f7940` after scanning runs `SELECT path,name FROM M3U_TABLE` (`0x9b0a58`)
  and rebuilds playlist list tables (calls `0x6e4be0`, `0x435300`, `0x6f3960`,
  `0x6e63c0`, `0x6e9ea0`; `0x6f7bf0`..`0x6f7d34`).
- `0x6eb0a0` opens a raw copy of media DB at `a:\playlist.hiby`
  (`0x9ab048`; copy helper `0x6eaf80` copies global DB file `0x11b68f8`, then
  the routine queries `sqlite_master` and prunes `m3u_`/PLAYLIST tables)
  `[observed]`.

### 4.6 Rebuild of final tables and lists (`0x6f7940`)

`[observed]` call sequence after scan:
- `0x6ea5a0` (steps statement at global `0x1ec`; `insert_into_media_table`
  helper, `__func__` at `0x9a9bfc`) on `0x1ec`, then `0x6e4820`
  (`insert_into_at_ab_gn_table_by_sort`, `__func__` `0x9a94bc`) on `0x1f4`,
  `0x1f8`, `0x1fc`, `0x200` (album/artist/genre/album_artist staging → final).
- `0x6ea5a0` on `0x208`, `0x20c` (MEDIA_TABLE rebuild statements).
- SQL `INSERT INTO FORMAT_TABLE SELECT * FROM FORMAT2_TABLE ORDER BY format`
  (`0x9b0a10`).
- Executes list/playlist rebuild loop for 14 list types (`0x6f7a98`..`0x6f7b30`,
  calling `0x6e5380`, `0x6e4ae0`, `0x6e4a20`).
- Processes M3U_TABLE rows to rebuild playlist lists (`0x6f7bf0`..).
- Commits transaction (`0x6e4a20`) and invokes callbacks.

### 4.7 File-finder helpers (`find_songs_files.c`, `file_function`)

`[observed]` separate subsystem used for next/prev file navigation and file
browser/list lookup (called by player next/prev `0x42a380` → `0x4e0ac0`, and
by `0x49a040` etc.):
- Functions `0x4dfac0`, `0x4dfbc0`, `0x4dfce0` open directories with
  `opendir`/`readdir`/`closedir` and filter entries (log tag
  `file_function` `0x956f2c`; `Line:%d can not find` `0x92cb38`).
- `0x4dfe00` / `0x4e0440` implement status-machine traversal ("STATUS_1",
  "STATUS_5", "STATUS_9", "STATUS_13", `one scan` at `0x964d84`; logs
  `system_if_path_is_exist = %d` `0x956f54`).
- `0x4df740` trims path at backslash and inserts `*`; `0x4df9a0`/`0x4dfa60`
  iterate rows from a `list_tb_*` table via `0x6f3f20`; `0x4dfda0` calls
  `0x6f8260` to resolve/import a media record for a file; `0x4df820` counts
  list rows via `0x6f3960`.
- `0x4e0ac0` logs `find_next_dir`/`find_prev_dir` (`0x956fd0`/`0x956fc0`) and
  is called from player next/prev logic (`0x42a380` at `0x42a4c0`).
- String `find_songs_files.c` at `0x92a464` exists in `.rodata` but no direct
  code xref was found (`[observed]` scan of all `lui`/`addiu`/`li` literal
  references; likely `__FILE__` for a logging macro/optimized-out or
  pointer-table use). The `file_function` tag strongly associates these
  helpers with that source file `[inferred]`.

### 4.8 Lazy single-file metadata/import helper (`0x6f8260`)

`[observed]` (called from file-finder `0x4dfda0`/`0x4e0a20`, HibyLink
`0x444d40`, m3u/playlist handlers `0x6f8ba0`/`0x6f8ec4`, UI `0x49af98`):
- Checks path exists in DB via `0x6eef00` (`SELECT ...` prepared statement at
  global offset `0x4ac`; returns id or -1).
- If found: fills caller's result struct from cached DB row and returns 0.
- If not found: allocates metadata structs, calls `0x6f7800`/`0x6f0e80`
  (parse/scan path), invokes operation dispatcher `0x6f32a0(0xa, ...)`, inserts
  manager/list mappings (`0x6e4ca0`, `0x6e5480`), on error calls the
  `delete_from_music_db_table` cleanup path (`0x9a9c9c`, `0x6f8a34`), and
  updates counters.
- This is a secondary implicit import path (e.g. opening/streaming a file not
  yet in library) `[inferred]`.

## 5. Paths and adjacent databases

`[observed]`:

| Path / literal | Address | Usage |
|---|---|---|
| `/data/usrlocal_media.db` | `0x92a9ec` | Main media SQLite DB; refs `0x4229a8`, `0x476fb8`; backup command `0x959fac` |
| `a:\playlist_data\` (UTF-16) | `0x9a8ba8` | Playlist file scan root in `0x6f9400` |
| `a:\debug_info.txt` (UTF-16) | `0x9b71f0` | Scanner debug log output when `ctx+0x2e8` set |
| `a:\playlist.hiby` | `0x9ab048` | Raw DB copy/playlist backup in `0x6eb0a0` |
| `a:\.hiby\...cache...` | `0x9aba88` etc. | Cover/stream cache paths; not DB |
| `book.db` | `0x9aa3fc` | Opened by `0x6e7b20` after replacing filename of media DB path with `book.db` → `/data/book.db`; tables `BOOK_TABLE`, `BOOK_COLLECT_TABLE`, `BOOK_RECENT_TABLE`, `BOOKMARK_TABLE` (`0x9aa36c`..`0x9aa544`) |
| `/data/radio.db` | `0x92b71c` | Separate radio DB opened from main init (`0x476fcc`→`0x511b40`); unrelated table ops at `0x50fe00` |
| `/mnt/sd_0`, `/mnt/sd_1` | `0x92d4f4`, `0x93569c` | Mount points; SD paths used by playlist/cache/OTA; storage roots for scanner come from `0x421c80` provider |
| `/data/usrlocal_media.db` backup | `0x959fac` | `cp /data/usrlocal_media.db /mnt/sd_0/` in function `0x4ff220` (About/test-mode handler, ref `0x4ff30c`) |
| `update.ini`, `updating_file`, `music_update`, `tv_music_update` | `0x94f3a4`, `0x956f04`, `0x956f14`, `0x956e8c` | Music-update UI activity |
| `exception.ini` + `unknow_*` | `0x92a42c`, `0x92b6d8/e8/f8`, `0x92a43c` | Default metadata fallbacks for scanner |
| `PRAGMA page_size = ...` (256/512/1024/2048/4096), `temp_store=MEMORY`, `cache_size=8000`, `journal_mode=OFF`, `synchronous=OFF` | `0x9abb80`, `0x9abb9c`, `0x92c89c`, `0x9abbb8`, `0x9abbd4`, `0x9abbf0`, `0x9abc38`, `0x92c800`, `0x92c788` | DB tuning |
| `create table info (...)` / `insert into info ...` | `0x92c668`, `0x92c8d4` | Separate streaming `lg_play_music_api.c` helper DB/cache table (not in 28-table media schema; `PRAGMA cache_size=2048`/`encoding=UTF-8` nearby) |

Path canonicalisation helpers:
- `0x6f7de0` walks/remaps path components using literals `..`, `disk_`
  (`0x9b0a80`), `sd_0` (`0x9b0a90`), `udisk_` (`0x9b0a98`), `sdacrd`
  (`0x9b0aa0`) `[observed]`.
- `0x6f81a0` builds/parses a display/DB path using `0x6f7dc0`, defaults to
  `/mnt` (`0x9b0aa8`), logs `music_db parsing_path = %s` (`0x9b0ab0`).

Collection/import of `usrlocal_media.db`:
- Rootfs contains no other binary referencing `/data/usrlocal_media.db`
  (`[observed]` grep of extracted rootfs); only `hiby_player` and
  `usr/bin/recovery_all.sh`.
- `recovery_all.sh`: mode `$1 = 1` deletes `/data/*` **except**
  `usrlocal_media.db`; no argument runs `rm -rf /data/*` (`[observed]` script).
- About/test-mode handler `0x4ff220` executes
  `cp /data/usrlocal_media.db /mnt/sd_0/` (`[observed]` string ref
  `0x4ff30c`), matching the recovery role's finding.

## 6. Error handling / concurrency notes

`[observed]`:
- DB context has a mutex (`create db mutex error.` `0x92d284`); scanner
  context has its own mutex in static state (`0xab318+0xc/+0x10`, lock/unlock
  wrappers `0x4683a0`/`0x4683c0`/`0x4683e0`) and event waits
  (`0x468240`→`0x42a...`).
- Most helpers log through `0x468760` with three-part errors and call a
  deinit/abort helper `0x583900`; bind errors include column name.
- Prepared statement slots live in the global DB context (`0x11b68f0`), indices
  around `0x56`..`0x131`; `0x6f04e0` finalizes slots `0x50`..`0x131` and closes
  DB; `0x6f0620` logs `lfremove ret` after removing DB path and re-runs
  `lg_music_db_init`.
- SQLite threading mode/locking is not explicitly identified beyond PRAGMA
  settings and mutexes around scan/DB close.

## 7. Confidence summary

| Area | Confidence | Basis |
|---|---|---|
| DB path, SQLite version, init/migration addresses, PRAGMAs | High | Direct strings + disassembly |
| 28-table schema, columns, version `0x0133f017` | High | SQL literals and pointer array `0x9a9520` |
| ALTER migrations | High | `0x9a9594` pointer array + `0x6efe60`/`0x4226a0` |
| Full vs light update entry/call chain | High | Direct calls `0x4df420`→`0x4deb00`→`0x4dea20`→`0x6fa0c0`/`0x6fa260`→`0x6f7940`/`0x6f7840` |
| Recursive scan + extension filter + insert path | High (behavior), Medium (exact enum meanings) | `0x6f6e60`, `0x6f7800`, `0x6f6668`, SQL strings |
| CUE/ISO child-row generation and `has_child_file` enum | Medium/Inferred | helper calls `0x6f6960`, SQL filters/orders |
| Light path semantics for existing/removed rows | Low/Open | no delete in `0x6fa260`/`0x6f7840` observed |
| `find_songs_files.c` assignment to `0x4df...` | Medium/Inferred | file name string unreferenced; `file_function` tag matches behavior |
| `book.db` derivation | High | `0x6e7b20` copies media path, replaces basename with `book.db` |
| Lazy import via `0x6f8260` | Medium | call sites + lookup/parse/insert calls |

## 8. Open questions

1. Exact `has_child_file` enum (0..5) and `ck_id` vs `cue_id` semantics;
   scanner branch for CUE/ISO could not be fully named without decompiling
   helper `0x6f6960` and CUE library calls `0x63337c`/`0x633a44`.
2. Light update path (`0x6fa260` → `0x6f7840`) does not obviously delete or
   rebuild `MEDIA_TABLE`; how stale/removed files are pruned and whether it is
   used for a different mode (e.g. quick scan/SD rescans) is unresolved.
3. `find_songs_files.c` literal (`0x92a464`) has no direct xref; association
   with the `0x4df...` file-navigation helpers is behavioral, not symbolic.
4. `INFO_TABLE`, `STEP_TABLE`, `COUNT_TABLE` and `LIST_TABLE` naming/roles are
   from schema and query shapes; business meaning (`STEP_TABLE` as pedometer or
   firmware step counter) is inferred only.
5. SQLite connection flags/threading, busy timeout, and whether other
   processes ever open `usrlocal_media.db` were not found; only `hiby_player`
   references it in the stock rootfs.
6. mtd5 contents were intentionally not read beyond no-op; whether a live unit
   DB has extra/legacy tables or indexes cannot be confirmed from static image.

## 9. Key address/string index

- `0x6efe60` `lg_music_db_init`; path copy `0x11b68f8`, wide copy `0x11b69fc`
- `0x6efda0` version check/delete stale DB
- `0x6e5220` `create_table`; SQL pointer table `0x9a9520`..`0x9a958c`
- `0x6fa3c0` get version; `0x6fa540` set version `20148247`; `0x4229a0` pre-migrate
- `0x6e4960` begin_transaction; `0x6e4a20` commit_transaction; `0x6e48e0` `lg_sqlite3_exec`
- `0x6ea660` `insert_into_media2_table`; `0x6eaf20` throttled wrapper
- `0x6ec57c`/`0x6ec560` format insert/ensure
- `0x6f6e60` scan_dir; `0x6f7800` depth-guarded recurse; `0x6f7840` light scan; `0x6f7940` full scan+rebuild
- `0x6fa0c0` full delete+rescan; `0x6fa260` light path; `0x4dea20` update worker; `0x4deb00` `lg_music_update`
- `0x4df420`/`0x4df320`/`0x4def40` music_update UI callbacks; `0x4df624` activity factory
- `0x6f8260` lazy media record resolve/import; `0x6eef00` media id by path lookup
- `0x4223c0` table rebuild migration; `0x422460`/`0x4226a0` m3u migration; `0x6fa2e0`/`0x6fa420`/`0x6fa340`/`0x6fa5c0` rebuild helpers
- `0x6f9400` playlist directory scan; `0x6eb0a0` `a:\playlist.hiby` copy/prune; `0x6eb460` insert_into_music_db step helper
- `0x4ff220` About/test-mode handler with `cp /data/usrlocal_media.db /mnt/sd_0/` (`0x959fac`)
- SQL strings: schema `0x9b0ddc`..`0x9b2794`; inserts `0x9b354c`/`0x9b369c`/`0x9b399c`/`0x9b3af0`/`0x9b407c`/`0x9b4260`; final rebuild `0x9b3d54`..`0x9b4028`; queries `0x9afe1c`+; list templates `0x9abe64`+; playlist `0x9a9d70`/`0x9aad30`/`0x9b3c8c`/`0x9b3cd0`

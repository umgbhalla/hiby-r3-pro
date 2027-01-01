# p45-file-browser: hiby_player file browser + format detection (R3 Pro stock 2.2)

Role: `p45-file-browser` (static RE only). Date: 2027-01-01.
Input: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (7,236,200 B,
MIPS32r2 LE, stripped, glibc 2.16) and the extracted `usr/resource/` tree.
Nothing was executed; no device/USB/adb was touched.

Labels: **observed** = I read it in the binary/resources; **inferred** = my reading
of observed code/data; **unknown** = not established.

Address convention: ELF virtual addresses. In this file the ELF maps `.text`
file offset X to VA X+0x400000, and `.rodata` file offset X to VA X+0x400000
(e.g. string file offset 0x52a808 -> VA 0x92a808). Strings are UTF-16LE
("wide", 2-byte code units) in many places, which plain `strings` misses.
Functions are stripped; the addresses below are entry points or the address
of the instruction that references the cited string.

---

## 0. Bottom line

1. The stock file browser is the "Files" category of the music app. It speaks a
   Windows-like **virtual path namespace** (`a:\`, `b:\`, `c:\`..`f:\`, `y:\`,
   `v:\`) and translates it to Linux mount paths in `0x46ef80`:
   `a:`=SD0 `/mnt/sd_0/`, `b:`=SD1 `/mnt/sd_1/`, `c:`=USB0 `/mnt/udisk_0/`,
   `d:`=SMB `/mnt/samba/`, `e:`=USB1 `/mnt/udisk_1/`, `f:`=USB2
   `/mnt/udisk_2/`, `y:`=`/usr/resource/`. (observed)
2. Directory listing skips dotfiles, `System Volume Information`, and Android
   data paths; it shows directories plus files whose extension is one of
   16 audio names **or** `.m3u/.m3u8` **or** `.txt`. Case-insensitive,
   extension-only after the last `.` — there is no magic-byte sniffing in the
   explorer filter itself. (observed)
3. Supported audio extension names are a fixed wide table at `0x92a8d0`:
   `mp3 wav flac ape wma ogg m4a aac dsf dff iso mp2 aif aiff wave opus`.
   Separately `.m3u`/`.m3u8` and `txt` are accepted in the browser.
   (observed)
4. Playlists are `.m3u` text (`#EXTM3U`, `#EXTINF`) plus a private `.hiby`
   format option, and are also mirrored in SQLite tables
   (`M3U_TABLE`, `PLAYLIST_TABLE`, `list_tb_<id>`, `m3u_<id>`). (observed)
5. Cover art: the local cover finder scans the audio file's folder for
   `front.*`, `cover.*`, `folder.*` with JPG/JPEG/PNG/BMP suffixes; remote /
   Tidal / DLNA / cached covers use `/mnt/sd_0/.hiby/.../cache/[...]` and
   `/data/tidal_*` paths. (observed)
6. The music scanner is in the `music_db`/scanner region: `0x6f6e60` is the
   recursive directory walker (with its own extension switch and type codes),
   `0x6f7800` its depth-limited wrapper (max 10), `0x6f6960` the per-file
   metadata handler, and `0x6f8260` the top-level scan driver. Its dialog
   entry point is `0x4df620` ("music_update" dialog, `update.ini`), invoked by
   an auto-trigger after mount checks and by the manual "Scan" buttons. The DB
   is `/data/usrlocal_media.db` (`music_db.c` at `0x6e4xxx..0x6fxxxx`). The
   source-name string `find_songs_files.c` at `0x92a464` is present but not
   directly referenced. (observed)
   The `0x4df740..0x4e0e60` functions are separate `file_function`
   navigation/predicate helpers (find next/prev directory, has-audio-dir
   checks), not the scanner itself. (observed)
7. Sorting: UI offers Alphabetical / Date added asc / Date added desc
   (`order_by.ini`); DB queries implement `COLLATE pinyin` for names and
   `ctime`/`mtime` asc/desc plus `SORT_TABLE`. The exact comparator for the
   file-browser's own directory list was not located (no `qsort`/`scandir`
   import); see open questions. (observed DB, inferred explorer)

---

## 1. File browser UI and entry points

### 1.1 Views/layouts (observed)

- `usr/resource/str/english/explorer.ini` (UTF-16LE XML):
  `local=Local storage`, `tf=SD-card`, `otg=USB-storage`, `smb=LAN`,
  `search=Search`.
- `layout/theme2/listview/vg_listview_main_explorer.listview`:
  item view `vg_listview_item_main_explorer`;
  `listview_main_explorer_iv_cover` has 3 image variants:
  index 0 `tf.png`, 1 `otg.png`, 2 `list_wlan.png`; title
  `listview_main_explorer_tv_title` defaults to `local`.
- `layout/theme2/listview/vg_listview_explorer.listview`:
  item `vg_listview_item_explorer`; `listview_explorer_iv_cover` variants:
  0 `list_default_cover.png`, 1 `list_folder.png`, 2 `list_m3u.png`,
  3 `book/list_txt.png`. Other fields: `listview_explorer_iv_playing`,
  `iv_select`, `iv_menu`, `iv_aac` (actually MQA/quality badge),
  `tv_title`, `iv_shade_cover`.
- Playlist views: `vg_listview_m3u.listview` (cover variants `add_m3u`,
  `save_list`, `load_list`, `list_radio`, `list_m3u`), `vg_listview_m3ulist`
  (title/artist/quality/DSD/AAC icons), `vg_listview_add_m3u`.
- `dialog/settings_update_type.dlg`: options manual / auto / mqa_decoder;
  `dialog/music_update.dlg`; `hiby_where_songs.view` (empty-state view with
  `where_songs_vg_update` = `exception.ini:update_songs = Scan`).

### 1.2 Code entry points (observed)

- `0x437940` — explorer object constructor (allocates 0x54 bytes, two 0x218
  buffers, views/window objects via `0x467fe0`/`0x468360`; prints
  `../app/explorer/lg_explorer.c` at `0x437a78`, string VA `0x92d050`).
- `0x4373c0`, `0x4374c0`, `0x437500`, `0x437560`, `0x4376c0` —
  helper/predicate/loop functions of `lg_explorer.c`; log tag `lg_explore`
  at `0x92d038` (`path =%s` at `0x92d044`). `0x4377c0` is a clock/standby
  helper, not explorer code.
- `0x49a040` — "Files" category handler. Reads storage state through
  `0x45b000`; state 0 probes `L"a:\"` (`0x952644`) via `0x46fe80` retrying
  with `0x468420(100)`, state 1 probes `L"c:\"` (`0x92cd30`). On success it
  calls `0x493c40(canvas, L"a:\*" or L"c:\*")`; on failure it shows the
  `no_tf` / `no_otg` / `no_song` dialog (`0x92cf04`, `0x94e048`, `0x931524`)
  through `0x47e9a0`.
- `0x492d70` creates `vg_listview_main_explorer` with name `main_explorer`
  (`0x94cb68`); `0x492e24` sprintf uses `vg_listview_explorer##%d`
  (`0x94ca3c`).
- `0x49b180` — explorer listview item/populate callback. It calls
  `0x433180(path,index,out)` and switches on the result:
  - value 3 (directory): calls `0x437560(path)`; if non-zero (empty/no
    supported content) it pops `no_song` (`0x931524`) via `0x47e9a0`;
    otherwise opens `vg_listview_explorer##%d` (`0x94ca3c`) via `0x490d20`.
  - value 4 (`.m3u` playlist): calls `0x435080(...)`; if count > 0 shows
    `vg_listview_m3ulist` (`0x94c080`) via `0x490d20`, else `no_song`.
  - value 5 (book/text): calls `0x52a240(...)`.
  - default: `0x4979c0` + `0x499c80`.
- `0x493c40` is the explorer navigate/open path: calls `0x493940` (collects
  existing `vg_listview_explorer*` views), `0x6eef00` (path validity/DB
  check), `0x493a80` (splits a path on `\` and creates/updates breadcrumb
  listviews `vg_listview_explorer##%d` with child paths, checking each via
  `0x46fe80`), then resets UI state `0x424fe0(0xb, empty)` and, if needed,
  adds `vg_listview_explorer` (`0x490d20`). `0x493940` copies up to 30
  64-byte view names and calls `0x43b7e0` on each.

---

## 2. Directory browsing, path conversion, filtering

### 2.1 Wide string layer (observed)

All browser paths are UTF-16LE (`lhu` code units, NUL = 0x0000):
- `0x41fae0` wide strcpy; `0x41fb20` wide strncpy; `0x41fbc0` wide strcat.
- `0x41fce0` case-insensitive wide compare (ASCII case fold in code).
- `0x41fc20`/`0x41fc80` wide compare/n-compare helpers.
- `0x41fda0` wide strlen; `0x41fde0` wide strchr; `0x41fe20` wide strrchr;
  `0x41fe60` wide substring search (plain compare; no wildcard logic in the
  function itself).
- `0x422040` joins `<dir>\<name>` into a 0x103-unit-wide buffer, converting
  existing `/`? It copies the first string, appends `\` (0x5c), copies name.

### 2.2 Virtual drive map `0x46ef80` (observed)

`0x46ef80(char_source, out_path)` ignores case on the drive letter; inspects
`src[0]` and `src[1] == ':'`, then copies root + `src+3` converting `\` to `/`:
- `a:`/`A:` -> `0x468460(0)` -> global `0xb922d4` (default `/mnt/sd_0/`,
  string `0x92d4f4`).
- `b:`/`B:` -> `0x468460(1)` -> global `0xb923d8` (default `/mnt/sd_1/`,
  `0x93569c`).
- `c:`/`C:` -> `0x4684c0(0)` -> `/mnt/udisk_0/` (`0x9353a0`).
- `d:`/`D:` -> `0x468540(0)` -> `/mnt/samba/` (`0x9353e8`).
- `e:`/`E:` -> `0x4684c0(1)` -> `/mnt/udisk_1/` (`0x9353b0`).
- `f:`/`F:` -> `0x4684c0(2)` -> `/mnt/udisk_2/` (`0x9353c0`).
- `y:`/`Y:` -> literal `/usr/resource/` (`0x93788c`).
- `v:`/`V:` -> hard-coded prefix loaded from `0x9be018` (bytes could not be
  decoded as a valid string; unknown root).
- Other strings are copied directly with `\` -> `/`.
- `0x468460(0/1)` logs `get_sdcard_path fail %d` (`0x935384`) on bad index;
  `0x4684c0` logs `get_udisk_path fail %d` (`0x9353d0`); `0x468540` logs
  `get_smb_path fail %d` (`0x9353f4`).
- `0x468840` initializes the two SD globals from environment variables
  `SDCARD0` (`0x93568c`) and `SDCARD1` (`0x935694`) via `getenv`
  (`0xa6f450`), falling back to `/mnt/sd_0/` and `/mnt/sd_1/`, then calls
  `0x43dc20`, `0x4696e0`, `0x70b720` and logs `lg platform init.`
  (`0x935678`).

`0x46fe80(wide_path, mode)` = wide `access()` wrapper: if the first wide
character is `d` it first calls `0x46cb40()` (returns true if samba state
available); otherwise converts wide to narrow (`0x459680`), maps drive via
`0x46ef80`, then `access`. `0x46ff20` does the same then `mkdir(0x309)`;
`0x46ffa0`/`0x46fda0` are related IO helpers (the latter maps path and calls
`0x702e00`/`0x443f20` for `v:` resources).

### 2.3 Directory iteration primitives (observed)

- `0x46fc00(wide_path, dir_struct, flag)`:
  zeroes buffers; converts path (`0x459680`), strips a trailing `*`
  (`0x46fd40: sb zero`), maps drive (`0x46ef80`), `opendir` (`0xa6f770`);
  if successful `stat`s the entry (`__xstat`, `0xa6faa0`) storing ctime/mtime
  at struct+0x430/0x434, stores the path at +0x1a and +0x222, then reads the
  first entry with `0x46fb00`.
  On failure logs `Line:%d can not find` (`0x92cb38`) at callers and returns -1.
- `0x46fb00(dir_struct)`: `readdir64` (`0xa6f600`); copies `d_name` (dirent
  offset 0x13) into struct+0x1a; sets flag `0x10` at struct+0x10 when
  `d_type & DT_DIR (4)` (observed `lbu 0x12(s1); andi 4`), otherwise 0;
  also supports a `*` pattern path variant.
- `0x46fd80(dir_struct)`: `closedir` (`0xa6f7a0`).

### 2.4 Explorer visibility predicates (observed)

- `0x437560(wide_dir_path)` — "directory has a displayable entry":
  first calls `0x41fe60(path, L":\Android\data\*")` (wide string at
  `0x92d00c`) and returns 1 if found. Then opens with `0x46fc00`; iterates
  entries:
  - skips any name whose first character is `.` (0x2e);
  - skips entries whose type-flag `& 6` is nonzero (the flag is only 0x10/0
    in the reader I saw; exact intent unknown);
  - builds full path via `0x422040`;
  - directories: compares basename against `System Volume Information`
    (`0x92cfc0`) and skips it; other directories are accepted (returns 0);
  - files: accepts if `0x421da0(fullpath)` (audio extension),
    `0x426560(fullpath)` (m3u) or `0x437500(fullpath)` (txt) is true;
    otherwise continues;
  - returns 0 on first accepted entry, 1 if none (or on open failure).
- `0x4376c0(wide_dir_path)` — "directory contains an M3U":
  returns 0 for Android-data match, else opens directory and loops entries
  (skips dot start, flag&6, non-files), builds full path, calls
  `0x426560` (`.m3u`/`.m3u8`), returns 1 on first match, else 0.
  Only caller found: `0x4a4ad4` (used for playlist/explorer actions).
- `0x437500(wide_path)` — checks extension after last `.` equals `txt`
  (`0x9b720c`, UTF-16 `"txt"`), case-insensitively.

---

## 3. Extension / format detection

### 3.1 Extension and format tables (observed, UTF-16LE in `.rodata`)

- **Format names** (pointer array at `0x92a8d0`, 16 entries; strings at
  `0x92a808` etc, NUL-terminated UTF-16):
  `0x92a808 mp3`, `0x92a810 wav`, `0x92a818 flac`, `0x92a824 ape`,
  `0x92a82c wma`, `0x92a834 ogg`, `0x92a83c m4a`, `0x92a844 aac`,
  `0x92a84c dsf`, `0x92a854 dff`, `0x92a85c iso`, `0x92a864 mp2`,
  `0x92a86c aif`, `0x92a874 aiff`, `0x92a880 wave`, `0x92a88c opus`.
  The array is terminated by a pointer to U+0000 at `0x92b304`.
  A second copy of these pointers exists at `.rodata` `0x961b80`.
- **Extension table with leading dots** (pointer array at `0x92b3f0`,
  15 entries; strings at `0x92b320` etc):
  `.mp3` 0x92b320, `.mp2` 0x92b32c, `.wav` 0x92b338, `.wave` 0x92b344,
  `.wma` 0x92b350, `.flac` 0x92b35c, `.ape` 0x92b368, `.ogg` 0x92b374,
  `.m4a` 0x92b380, `.aac` 0x92b38c, `.dsf` 0x92b398, `.dff` 0x92b3a4,
  `.aif` 0x92b3b0, `.aiff` 0x92b3bc, `.opus` 0x92b3c8.
  Not in this array: `.m3u` `0x92b3d4`, `.m3u8` `0x92b3e0`.
- The extension table is referenced by `0x426300` (function at `0x426300`
  copies 15 pointers and compares ascii/wide for rename/conflict or
  classification; exact role not fully traced).
- `0x426e80(wide_path, out, max)` extracts the extension from the last `.`
  (inclusive) up to `max` code units; used for `.m3u`/`.m3u8` checks.

### 3.2 Predicates (observed, disassembly)

- `0x421da0(wide_path)` -> returns 1 iff the suffix after the last `.` equals
  (case-insensitive) one of the 16 format names above. Used by the explorer
  visibility predicate and `file_function` directory checks; the music
  scanner uses a separate extension switch (§8.0). It includes `iso`
  (`mp3..opus`), does not include `m3u/m3u8/txt`.
- `0x426560(wide_path)` -> extracts suffix incl. dot (`0x426e80(...,8)`),
  compares case-insensitively to `.m3u` (`0x92b3d4`) or `.m3u8` (`0x92b3e0`);
  returns 1 for either.
- `0x437500(wide_path)` -> suffix after last `.` equals `txt` (0x9b720c).
- Image suffix detection in the cover finder (0x430f80 block around
  `0x431b14`..`0x431e2c`): builds uppercase characters of the extension and
  compares packed values for `JPG` (0x4a5047), `JPEG` (0x4a504547), `PNG`,
  `BMP` (0x42504d50). `jpg`/`JPG`, `png`, `lrc` also appear as separate
  width-16 strings at `0x92dcdc/0x92dce4/0x92dcf4/0x92dcec`.
- Lyric files: `.lrc` `0x957cc4`, `.LRC` `0x957cd0` (observed strings; lyric
  loader outside this report).
- CUE/ISO/DSD: `.cue` `0x92bc04` (wide), `.CUE` `0x9b715c`, `.iso` `0x9b7134`;
  CUE parser tokens `CATALOG/PERFORMER/TITLE/FILE/TRACK/INDEX`
  (`0x9b7264..0x9b72ac`) and SQL special cases `path like '%.iso' or
  '%.dsd' or '%.dsf'` (`0x9afb2c`) observed; parser walk not traced.

### 3.3 Demuxer/decoder side (observed strings)

The binary statically embeds HiBy Engine (`HiBy Engine 72f8559 Build Nov 8
2022`, `0x575a18`) plus format libraries shipped in rootfs (`libmp3.so` =
mpg123, `libaac.so` = FDK-AAC, `libvorbis.so`, `libopus.so`, `libwma.so`,
`libmad.so.0`, `libdsd2pcm.so`). Engine log/demux names observed:
`MP3 Demux` (0x587380), `M4A Demux` (0x5876f0), `Flac Demux` (0x587780),
`DSF Demux` (0x587950), `DFF Demux` (0x5879e0), `Ape Demux` (0x587fec),
`AIF Demux` (0x588080), `OGG Demux` (0x5872e8), `ASF Demux` (0x587a70),
`SACD Demux` (0x586e30), `AAC Demux` (0x586ec8), `Wav Demux` (0x575714).
Tag strings include ID3/Vorbis/APE/WMA fields and `METADATA_BLOCK_PICTURE`,
`WM/Picture`, `[cover] %s` (`0x92c976`). Whether the scanner uses only the
extension predicate or also opens each file with HiBy Engine was not traced
(inferred: extension gate only in `find_songs_files`; engine handles real
parsing on open).

---

## 4. Sorting

### 4.1 File browser / UI (observed resources + code facts)

- `usr/resource/str/english/order_by.ini` (UTF-16LE):
  `order_by_set=Sort order`, `order_by_name=Alphabetical`,
  `order_by_ctime_asc=Date added (ascending)`,
  `order_by_ctime_desc=Date added (descending)`.
- `layout/theme2/dialog/order_by.dlg`: `vg_dialog_order_by`, clickable
  `order_by_name_vg`, `order_by_ctime_asc_vg`, `order_by_ctime_desc_vg`, and
  confirm `order_by_vg_back`.
- `layout/theme2/vg_listview_a_z.view` exists (A–Z alphabet side index).
- No `qsort`, `scandir`, `alphasort` or `glob` imports exist in
  `hiby_player` (checked dynamic imports: 326 imports; only `opendir`,
  `readdir`, `readdir64`, `__xstat`, etc.). Directory entries are read one
  at a time via `readdir64` (`0x46fb00`). I found no comparator call in the
  explorer module `0x4373c0..0x437b20`; the sort likely happens in the
  list/view framework or items are kept in directory order (**inferred /
  unknown**, see open questions).

### 4.2 Media DB sorting (observed SQL strings)

All SQL strings live at `0x9a9d70..0x9b7xxx` (VA), implemented in
`music_db.c` (`0x9a9d5c`, code around `0x6e4xxx..0x6fxxxx`):

- Rebuild/order at scan commit:
  - `0x9b3d54 INSERT INTO MEDIA_TABLE SELECT * FROM MEDIA2_TABLE WHERE
    has_child_file = 0 ORDER BY name COLLATE pinyin`
  - `0x9b3dc0 ... has_child_file = 1 ORDER BY path COLLATE pinyin,cue_id`
  - `0x9b3e30 ... has_child_file = 2 ORDER BY path COLLATE pinyin,ck_id`
  - `0x9b3ea0 INSERT INTO MEDIA_TABLE SELECT * FROM MEDIA2_TABLE ORDER BY name
    COLLATE pinyin`
  - same for ALBUM_TABLE, ARTIST_TABLE, ALBUM_ARTIST_TABLE, GENRE_TABLE
    (`0x9b3f18..0x9b4028`) with `COLLATE pinyin`.
- Sort index tables:
  - `0x9b080 insert into SORT_TABLE select id from %s order by %s ctime asc`
  - `0x9b0c0 ... ctime desc`
  - `0x9b100 ... mtime asc`
  - `0x9b140 ... mtime desc`
  - plus `CTIME_TABLE`/`MTIME_TABLE` filled at `0x9b41d0`/`0x9b4218`.
- Query variants:
  - `MEDIA_TABLE order by mtime asc/desc`, `ctime asc/desc`, `rowid desc`
    (`0x9afea4`, `0x9afee4`, `0x9b06f8`, `0x9b0738`, `0x9aff80`);
  - `COLLECT_TABLE/ALBUM/ARTIST/ALBUM_ARTIST/GENRE_TABLE order by mtime/ctime
    asc/desc` (`0x9afff0..0x9b0484`);
  - composite lists `order by has_child_file desc,mtime/ctime asc/desc`
    (`0x9b04c4..0x9b05a8`) and `has_child_file desc` prefix at `0x9b07a4`;
  - `SORT_TABLE` lookups `select * from ALBUM_TABLE where id = (select s_id
    from SORT_TABLE limit ? offset ?)` (`0x9b07bc..0x9b08c4`);
  - `BOOK_TABLE ORDER BY name collate pinyin limit ? offset ?` (`0x9aa69c`)
    and `HISTORY_TABLE/COLLECT_TABLE ORDER BY rowid DESC` etc.
- `npinyin` string at `0x9a8b96`; columns `character` and
  `pinyin_charater` (typo in schema) are populated via bound parameters
  (`0x9a9f5c` error string). Custom `COLLATE pinyin` implementation
  registration was not located.
- `order_by.dlg` option mapping to numeric setting and which SQL branch it
  selects is not decoded (unknown; code references to `order_by` strings are
  via layout name tables, not direct immediates).

---

## 5. Playlists (M3U / private lists / DB)

### 5.1 UI/resources (observed)

- `str/english/m3u.ini`: `create`, `playlist=Playlists`,
  `collect=My Favorites`, `common_list=.m3u`, `private_list=.hiby`,
  `select_type=Select save type`, `load_list`, `save_list`, `name_input`,
  conflict options `ignore/cover/reserve`, `msg_repeat`,
  `msg_not_found_file`, `msg_not_found_music`, `check_name1 = Do not include
  \ / * : symbols`.
- Views: `vg_listview_m3u`, `vg_listview_m3ulist`, `vg_listview_add_m3u`;
  layout listview files present.
- `m3u.ini` / log tag `lg_helper_m3ulist` (`0x92cae4`).

### 5.2 File parser/writer strings and code (observed)

- UTF-16LE constants: `#EXTM3U` `0x92b2f0`, `#EXTINF` `0x92b308`, `:`
  `0x92b318`, `,` `0x92b31c`; ASCII `#EXTINF` `0x92b240`; `.m3u` `0x92db34`.
- Error strings: `open file fail` `0x92b298` (ref `0x426cf8`), `read file
  fail` `0x92b2a8` (ref `0x426c44`), `write data to m3u file occur error`
  `0x92b2b8`, `open m3u file fail` `0x92b2dc`.
- Playlist helper module code `0x434da0..0x436xxx`:
  - `0x434da0(in_wide, out_wide)` maps mount prefix path strings containing
    `TF1` -> `a:`, `TF2` -> `b:`, `OTG` -> `c:` (compares with wide strings
    at `0x92ccd8`, `0x92cce0`, `0x92cce8`; prepends `a:/b:/c:` wide char and
    copies remainder after first `:`).
  - `0x435080` / `0x4351a0` / `0x435300` iterate a list object, call
    `0x434da0` to virtualize each path, extract basename after last `\`
    (`0x41fe20`), fill a media record, and call `0x6ef820` / `0x6efc00`
    (music_db insert/add helpers); returns item count.
  - `0x434f20` checks/inserts a path into playlist list using `0x449280` /
    `0x448ea0`; uses literal `1#0@[02]` `0x92caf8` (action/broadcast id).
    `0x435d04`/`0x435d28` also reference `1#0@[02]` and view creation.
  - `0x435ce8`..`0x436xxx`: playlist dialogs (`m3u_save_type`, conflict
    `repeat_name_op` at `0x92ce50`, log tags `dialog_iv_loading`,
    `loadlist_success`, `savelist_success`); save type views
    `m3u_save_type_vg_public` / `_private` (`0x92ceb8`/`0x92ced0`);
    path snippets `data\playlist\` `0x92ccf0`, `a:\playlist\` `0x94fe1c`,
    `a:\playlist.hiby` `0x9ab048`, `m3u_max_id` `0x92cd10`.
- DB tables for playlists (observed SQL):
  - `M3U_TABLE(id INT,path TEXT COLLATE NOCASE,name TEXT COLLATE NOCASE,
    character TEXT COLLATE NOCASE,PRIMARY KEY(path))` at `0x9b215c`;
  - `PLAYLIST_TABLE(id INT,path TEXT COLLATE NOCASE,name TEXT COLLATE NOCASE,
    character TEXT COLLATE NOCASE,cn INT, PRIMARY KEY(path))` at `0x9b21ec`;
  - temp list tables `CREATE TABLE IF NOT EXISTS %s%d(...)` (`list_tb_%d` /
    `m3u_%d`, e.g. `0x9aad60`, `0x9b0ae0`), `DELETE FROM m3u_%d` `0x9b0acc`,
    `SELECT path,name FROM M3U_TABLE` `0x9b0a58`,
    `SELECT id FROM PLAYLIST_TABLE WHERE path like ?` `0x9a9d70`,
    `INSERT INTO M3U_TABLE...` `0x9b3c8c`, `INSERT INTO PLAYLIST_TABLE...`
    `0x9b3cd0`, `UPDATE PLAYLIST_TABLE SET path=?,name=? WHERE id=?`
    `0x9abdb4`, `SELECT path FROM PLAYLIST_TABLE WHERE id=?` `0x9aad30`.
  - `MANAGER_TABLE(id,path,count,music_count,dir_count,m3u_count)` (0x9b2288)
    tracks per-folder counts; update statements at `0x9b6378`/`0x9b63bc`/
    `0x9b63fc`.

---

## 6. Cover art

### 6.1 Local folder cover finder (observed)

Function `0x430f80` (size 4568; log tag `album_cover_parser` `0x92bfc0`,
`save http album cover fail` `0x92bfd4` around `0x431c00`) contains the
folder-scan cover block:
- At entry it reads a source/protocol string via `0x42ac60(0x15,..)` and only
  takes the folder-scan path when it equals `L"dlna"` (`0x444120` has other
  branches for other sources). The path comes from `param_1+0x120`.
- It builds `<album_dir>\*` wide path and opens the directory with `0x46fc00`.
- Reads entries with `0x46fb00`; ignores directories (`flag & 0x10`).
- Uppercases the extension and tests packed values for `JPG`/`JPEG`/`PNG`/
  `BMP` (see §3.2).
- Candidate basenames (wide strings, pointer array built at stack+0x1930):
  `front` `0x92c01c`, `cover` `0x92c010`, `folder` `0x92c054`, empty
  sentinel. It records a match per candidate index and then selects the first
  non-empty of front, cover, folder. The matched path is copied to the result.
- Decoders: libjpeg / libpng / BMP code are statically linked in
  `hiby_player`; strings `Not a JPEG file`, `Not a PNG file`, `not bmp file
  or not support bmp type` (0x5631ac), `only support the i1 header`
  (0x563190).

### 6.2 Cache / remote cover paths (observed strings + refs)

- Cache filename builder `0x4305e0` (contains refs at `0x4306a8`/`0x4306f8`):
  formats either
  `/mnt/sd_0/.hiby/%s/cache/[%s][%s]%s.jpg` (`0x92bf60`)
  or `/mnt/sd_0/.hiby/%s/cache/[%s][%s][%s]%s.jpg` (`0x92bf34`)
  using 3 or 4 string fields from struct offsets 0x20c/0x52c/0x42c/0x62c.
- Related cache strings (observed; some via `.rodata` UTF-16):
  `a:\.hiby\%s\cache\__%s%d.flac` `0x92ba88`,
  `a:\.hiby\%s\cache\_%s%d.flac` `0x92baa8`,
  `a:\.hiby\%s\cache\[%s][%s][%s]%s.flac` `0x92c720`,
  `a:\.hiby\%s\cache\[%s][%s]%s.flac` `0x92c748`,
  `a:\.hiby\realname` `0x92bac8` (refs at `0x42e0dc`, `0x42e508`, `0x433454`,
  `0x4336e8`). These look like cached copies of remote tracks/cover images
  (HiByLink/DLNA) written under the SD card; exact consumer not fully traced
  (inferred).
- Tidal covers: `/mnt/sd_0/.tidal` `0x92bf88`,
  `/data/tidal_player_album_cover.jpg` `0x92bf9c`,
  `/data/tidal_player_album_cover` `0x92bff0` (`0x4315d8`, `0x43174c`,
  `0x431c68`, `0x431cb8`, `0x4317d4`); list covers:
  `cover_parser` `0x9532b8`, `line =%d,cover parse exit` `0x9532d8`,
  `/mnt/sd_0/list_cover/` `0x9532f4`,
  `/data/tidal_listview_album_cover.jpg` `0x95330c`,
  `/data/tidal_listview_album_cover` `0x95336c` (refs around `0x4b90c4`).
- DLNA: `\data\dlna_album.jpg` `0x92c028` (ref `0x44368c`), `albumarturi`
  `0x92d7cc` (DLNA control parsing), `lg_album_cover_set_param2` `0x92d8d0`.
- HiByLink: `hibylink_cover_parser` `0x92ca0c` (refs `0x4341bc`, `0x43451c`,
  `0x434850`), `HIBYLINK_COVER_ERR_SAME_PATH` `0x92ca88`.
- Screensaver/custom cover: `custom_cover_help` text says store cover in
  `/screensavers` on SD; wide paths `a:\screensavers\` `0x954fb2` /
  `a:\screensavers\*` `0x95d00c`; views `screensaver_set_*_cover`.
- Startup feature switches: `/mnt/sd_0/get_cover_switch` `0x938a0c`
  (accessed at `0x476eb0`), `/mnt/sd_0/list_cover` `0x938a28`,
  `/mnt/sd_0/plane_cover` `0x938a40` (used from app init around `0x476e70`).
  Presence likely toggles list/playing-plane cover loading (inferred).
- Embedded art: HiBy Engine tag strings (ID3 `APIC`/Vorbis
  `METADATA_BLOCK_PICTURE`/WMA `WM/Picture`; `[cover] %s`) and `image/jpeg`,
  `image/png`, `image/bmp` (`0x589000..0x589024`) show embedded-art support;
  exact extraction routine is in the statically linked engine (not traced
  line by line).

---

## 7. SD / USB / SMB paths and events

### 7.1 Paths (observed)

- Defaults: `/mnt/sd_0/` (`0x92d4f4`), `/mnt/sd_1/` (`0x93569c`),
  `/mnt/udisk_0/` (`0x9353a0`), `/mnt/udisk_1/` (`0x9353b0`),
  `/mnt/udisk_2/` (`0x9353c0`), `/mnt/samba/` (`0x9353e8`),
  `/mnt/udisk` (`0x938d98`).
- Virtual roots: `TF:\` `0x95260c`, `TF2:\` `0x952624`, `OTG:\` `0x952630`,
  `samba:\` `0x95263c`; wildcard roots `a:\*` `0x94e43c`, `b:\*` `0x952618`,
  `c:\*` `0x94e448`.
- `0x468840` env override for `SDCARD0`/`SDCARD1` as in §2.2.
- `0x46fc00`/`0x46ef80`/`0x46fe80` implement directory open, stat and
  access across these roots.
- Mass-storage LUN sysfs paths: `/sys/class/android_usb/android0/f_mass_storage/lun/file`
  `0x9b7c8c`, `.../lun1/file` `0x9b7ce0` (strings at 0x9b7... per `strings`).
- sys_server mount manager (inside/beside the binary, log tag `(SYS:...)`,
  `/var/run/sys_server` `0x9b74a0`, `/var/run/sys_client` `0x9b74b4`):
  `/mnt/udisk_%d/disk_%d` `0x9b7b54`,
  `MOUNT:MOUNT:%s %s` `0x9b8140`, `MOUNT:UMOUNT:%s` `0x9b8154`,
  `MOUNT:SETLUN:%s %s` `0x9b8164`, `MOUNT:FORMAT:%s %s %s` `0x9b81ac`,
  `samba:GET_SHARE|...`, `samba:MOUNT|...`, `samba:UMOUNT|...`,
  `samba:ALL_UMOUNT` (`0x9b81f8..0x9b8248`), `/dev/mmcblk0p1` -> `/mnt/sd_0`,
  `/dev/mmcblk1p1` -> `/mnt/sd_1`, `/dev/sd%c` / `/dev/sd%c%d` for USB,
  `blkid` invocation (`0x9b7b48`).

### 7.2 Insert/remove events and handlers (observed)

- Event names in `lg_gui_message_instance` area around `0x9312e4..0x9313a8`:
  `usb insert` `0x9312e4`, `usb_insert` `0x9312f4`, `usb_remove` `0x931300`,
  `power_low` `0x93130c`, `power_low_off` `0x931318`, `tf_insert` `0x931348`,
  `sdcard mount` `0x931360`, `tf_remove` `0x931370`, `otg_insert` `0x93137c`,
  `otg_remove` `0x931388`, `usb_audio_insert` `0x931394`,
  `usb_audio_remove` `0x9313a8`.
- Broadcast/message strings: `SD_MOUNT_MSG` `0x938da4`, `MOUNT` `0x938db4`,
  `SD_UNMOUNT_MSG` `0x938dc8`, `USB_INSERT_MSG` `0x938dd8`,
  `UDISK_INSERT_MSG` `0x938df8`, `UDISK_REMOVE_MSG` `0x938e0c`,
  `SMB_MOUNT_MSG` `0x939110`, `SMB_UNMOUNT_MSG` `0x939120`,
  `MOUNT:MOUNT` `0x93919c`, `MOUNT:UMOUNT` `0x9391a8`,
  `UDISK:INSERT` `0x9391d0`, `UDISK:REMOVE` `0x9391e0`,
  `USB:INSERT` `0x9391b8`, `USB:REMOVE` `0x9391c4`,
  `samba:MOUNT` `0x939374`, `samba:UMOUNT` `0x939380`,
  `WIFI:SCAN` `0x939224`, `BT:SCAN` `0x9392b4`, `SMB_SCAN_MSG` `0x9390c8`.
- Handler code around `0x47a7dc..0x47a910` references `UDISK_REMOVE_MSG`,
  `UDISK_INSERT_MSG`, `USB_INSERT_MSG`, `/mnt/udisk`; `0x47ac28`/`0x47ac40`
  log `Discard sdcard insert message` / `Discard sdcard remove message`
  (`0x938d38`/`0x938d68`). `0x4533c4` references `usb_insert`,
  `0x453604`/`0x4535f0` reference `tf_insert`/`sdcard mount`.

---

## 8. Import / scanner triggers and media database

### 8.0 Scanner extension switch (observed, decompiled)

`0x6f6e60` packs the uppercased extension after the last `.` into an integer
(`s6 = (s6<<8)|char`) and runs a binary-search switch. Result stored at
scan-context+0x58:
- type 0 (audio): `AAC` 0x414143, `AIF` 0x414946, `AIFF` 0x41494646,
  `APE` 0x415045, `DFF` 0x444646, `DSF` 0x445346, `FLAC` 0x464c4143,
  `M4A` 0x4d3441, `MP1/MP2/MP3` 0x4d5031..0x4d5033, `OGA` 0x4f4741,
  `OGG` 0x4f4747, `OPUS` 0x4f505553, `WAV` 0x574156, `WMA` 0x574d41.
- type 1: `CUE` 0x435545.
- type 2: `ISO` 0x49534f.
- type 4: `M3U` 0x4d3355 and `M3U8` 0x4d335538.
- type 5: `TXT` 0x545854.
- anything else (including `WAVE`, `DSD`, `MP4`, `ALAC`, `WAV`? WAVE is 4-char
  0x57415645 and is not one of the equality constants): -1 (ignored).
Note this is a *different* list from the explorer predicate `0x421da0`:
the scanner has CUE/ISO/M3U/TXT types and does not match the 4-character
extension `WAVE` nor `DSD` (despite those appearing in the explorer/format
tables); `ISO` is accepted as type 2. (observed disassembly / decompiled switch)
- Per-file handling: `0x6f6960(path, ctx)` opens the file through
  `0x63337c("file", path, flags)` (HiBy Engine file open), pulls tags via
  `0x6e9a40(handle, 0x201)` for title (trimming spaces, fallback to filename
  without extension), falls back to derived title, and writes the media row
  via `0x6f6800`. Type 4 M3U rows are inserted without metadata
  (`0x6f6800(0, path, ctx)`); CUE/TXT also take direct-insert paths in
  non-zero scan modes. (observed decompile)
- Directories: `0x6f6e60` opens `<dir>\*` with `0x46fc00/0x46fb00`, skips
  `.`/`..` and `System Volume Information`, skips a directory named `book`
  when scan mode (`ctx+0x34`) == 1 (music scan), then recurses via
  `0x6f7800` (depth counter at ctx+0x50, limit 10) or queues through
  `0x6eaf20`. With debug flag `ctx+0x2e8` it appends every path to
  `L"a:\debug_info.txt"` (`0x9b71f0`). (observed decompile)

### 8.1 Database (observed)

- DB file `/data/usrlocal_media.db` `0x92a9ec` (refs `0x4229a8`,
  `0x476fb8`); source path string `../src/music_db.c` `0x9a9d5c`.
- `music_db parsing_path = %s` `0x9b0ab0` (ref `0x6f8218`).
- Media tables (schema strings at `0x9a9d60..0x9b2xxx`, code `0x6e4xxx..0x6fxxxx`):
  `MEDIA_TABLE`, `MEDIA2_TABLE`, `MEDIA3_TABLE`, `ALBUM_TABLE`,
  `ARTIST_TABLE`, `ALBUM_ARTIST_TABLE`, `GENRE_TABLE`, `COLLECT_TABLE`,
  `COLLECT_OPERATE_TABLE`, `HISTORY_TABLE`, `SEARCH_TABLE`, `M3U_TABLE`,
  `PLAYLIST_TABLE`, `MANAGER_TABLE`, `CTIME_TABLE`, `MTIME_TABLE`,
  `SORT_TABLE`, `FORMAT_TABLE`, `RECENT_TABLE`, `INFO_TABLE`,
  `BOOK_*`/`BOOKMARK_TABLE`.
  `MEDIA_TABLE` columns include `id,path,name,album,artist,genre,year,dis_id,
  ck_id,has_child_file,begin_time,end_time,cue_id,character,size,sample_rate,
  bit_rate,bit,channel,format,quality,album_pic_path,lrc_path,track_gain,
  track_peak,ctime,mtime,pinyin_charater,album_artist` (0x9b0ddc etc).
- Scan path is logged/processed near `0x6f7dxx..0x6f82xx`; bind errors
  `err!!! sqlite3_bind ... fail errcode:%d` at `0x9a9f30..0x9aa284`;
  transaction helpers `begin transaction`/`commit transaction`
  (`0x92a450`/`0x92a494`, refs in music_db at `0x6e4980`/`0x6e4a40`).
- Media DB export: `cp /data/usrlocal_media.db /mnt/sd_0/` `0x959fac`
  (ref `0x4ff30c`, About-screen easter egg handler; documented on bus #24).

### 8.2 Scanner module (observed)

- Scanner/DB code region `0x6f6e60..0x6f9xxx` (inside/adjacent to
  `music_db.c`); log tags/strings near it: `music_db parsing_path = %s`
  `0x9b0ab0`, `find_songs_files.c` `0x92a464` (present, no direct xref),
  `ret = %d   __LINE__ = %d` `0x92a478`, `delete_from_music_db_table` /
  `delete_cue_songs_from_media_table` names near `0x9a9c9c`/`0x9a9cb8`;
  `file_function` `0x956f2c` is a different module (see below).
- `0x6f6e60(wide_dir_path, ctx)` — recursive directory walk (see §8.0).
  Uses `0x46fc00/0x46fb00/0x46fd80` for dir entries and `0x422040`-style
  path joins in wide chars.
- `0x6f7800(wide_dir_path, ctx)` — small wrapper: increments `ctx+0x50`
  entry depth, returns 0 if `depth >= 10`, else tail-jumps `0x6f6e60`.
- `0x6f6960(path, ctx)` — per-file tag reader / row builder; uses
  `0x63337c("file", ...)` + `0x6e9a40` + `0x6f6800`.
- `0x6f8260(scan_request*)` — top-level scan driver:
  - `if (*req == 0) return 1`; checks DB state via `0x6eef00`; initializes
    DB (`0x6f0e80`) / returns early if scan already running.
  - allocates 0x300-byte scan context, buffers, sets `ctx+0x34` from
    `req[5]`: 2 -> mode 2; 4 -> mode 4; else mode 1 (`ctx+0x94=2`).
  - copies path (`req[0]`) into ctx, calls `0x6f7800` (the folder walk).
  - post-scan: if `ctx+0x60==1` cleans stale CUE child rows using
    `delete_cue_songs_from_media_table`; iterates ctx list
    (`ctx+0xac` vtable-style list) reading tags via `0x63337c`/`0x6e9a40`
    for non-music scan modes; commits via `0x6f32a0(10, ...)`; updates
    counters (`ctx+0xb4`, `ctx+0xc8`, etc), updates DB via `0x6e5480`,
    frees buffers, calls a final callback `DAT_011b68f0[0x157]`.
  - callers of `0x6f8260` include `0x4dfdd8` (scanner dialog callback glue),
    `0x4451cc`, `0x49b03c` (book/list UI), `0x4e0a80`, `0x6f8cdc`,
    `0x6f9110` (playlist opening paths). (observed decompile)
- `0x6f7940` (decompile failed) is a 956-byte scan/status routine: calls
  `0x6e4960` (DB transaction helpers), iterates list items and invokes
  `0x6f7800` on given paths, sets `DAT_011b68f0->...` counter fields and
  sleeps 200 ms while updating progress; likely the progress/pump called
  around scanning (inferred from code shape and calls to `0x6f7800`).
- `0x6f7dc0`/`0x6f81a0` — path resolution for the DB: `0x6f7dc0` recursively
  scans a directory (`opendir/readdir`) for subdirectories whose names match
  `disk_`, `udisk`, `sd_0`, `sdacrd`, `mmc...` (different tests for
  param_3 0/1); `0x6f81a0` converts a wide path via `0x459680` and prints
  `music_db parsing_path = %s` before storing it. (observed decompile)
- `0x6f9400`/`0x6f9a00`/`0x6f8ec0` etc handle playlist/M3U file import/DB
  tables (`a:\playlist_data\` `0x9a8ba8`, `m3u_%d` `0x9b0acc`, `.m3u` etc);
  e.g. `0x6f94bc` opens `a:\playlist_data\*` and scans `.m3u` entries,
  `0x6f999c` deletes `m3u_%d`. (observed refs/decompile)
- `0x4df740..0x4e0e60` (`file_function` log tag `0x956f2c`) is the
  **navigation/predicate helper** module used by playback/list UIs, not the
  scanner:
  - `0x4dfac0(path)` true(1) iff directory has an audio file (ext predicate
    `0x421da0`); `0x4dfbc0` checks any visible file/dir; `0x4dfce0` checks
    subdirectories; `0x4df740` trims to parent + `\*`;
  - `0x4df820`/`0x4df9a0`/`0x4dfa60` query the SQLite list tables
    (`0x6f3960` count, `0x6f3f20` get record) for next/prev directory;
  - `0x4dfe00`/`0x4e0440` find next/prev dir; both compare roots
    `a:\*`, `b:\*`, `c:\*` (`0x94e43c`, `0x952618`, `0x94e448`) and set
    `DAT_011949c8`; `0x4e0ac0` logs `find_next_dir`/`find_prev_dir` on
    error; `0x4e0ce0` steps list selection and broadcasts `6` event via
    `0x47d3a0`; `0x4e0e60` queries `0x6f6380` and posts `1#1@[01]`,
    `2#0@[06]`.
  - `0x4377c0` is a clock/standby helper (uses setting id `0x5a`), not
    explorer code.
- Callers of `0x4df620` (all observed):
  1. `0x452a20` handler (function registered via data pointer) — if
     `0x423920(7)==1`, checks `0x452060`, then probes `L"a:\"` via
     `0x46fe80` up to 15 times with `0x468420(100)` sleeps, then calls
     `0x4df620(0, ctx, 1)`; looks like **auto-scan after SD/mount event**
     (inferred).
  2. `0x453a60` — registered handler (pointer at VA `0x931958`), checks
     `0x452060` then calls `0x4df620(0, ctx, 1)`; likely second storage/event
     trigger (inferred).
  3. `0x4d79a0` — settings entry: checks `a:\` exists; if yes
     `0x4df620(canvas, ctx, 1)`; else `no_tf` dialog `0x47e9a0(0x92cf04, ...,
     timeout)`.
  4. `0x4fdb40` — the `where_songs` empty-state "Scan" button: same
     `a:\` check then `0x4df620(canvas, ctx, 1)`; else `no_tf` dialog.
  5. `0x52af80` — book/ebook module (near `vg_listview_book`,
     `a:\book` strings at `0x52ae64`/`0x52b018`): calls
     `0x4df620(canvas, ctx, 2)`. Mode 2 likely scans ebooks/books
     (inferred; dialog strings mention both "tracks found" and "files
     found").
- Update mode setting: `str/english/sys_set.ini` `update_type = Music
  database update mode`; dialog `settings_update_type.dlg` options:
  `manual` (`settings_update_type_vg_manual` `0x9545c0`), `auto`
  (`..._auto` `0x9545e0`), `mqa_decoder` (`..._mqa_decoder` `0x954600`).
  Code around `0x4c4660..0x4c4bb0` binds the dialog views; callbacks at
  `0x4c48c0`/`0x4c49e0`/`0x4c4ae0` call `0x422b80(7, 0/1)` and update the
  UI. Numeric values of the three modes were not recovered (unknown).
- Empty-state and progress resources: `exception.ini`:
  `where_songs=Awaiting music scan`, `update_songs=Scan`,
  `if_update=Update music database?`, `nomusic=No music found`;
  `update.ini`: `updating_file`, `update_done_file=0 files found`,
  `update_done_msg=0 tracks found`, `update_finish`, `update_fail`,
  `update_handle`, `update_cancel`.
- Book import uses separate DB (`book.db` `0x9aa3fc`) and tables
  (`BOOK_TABLE`, `BOOK_COLLECT_TABLE`, `BOOK_RECENT_TABLE`,
  `BOOKMARK_TABLE`); source path `a:\book\` (`0x95d420`) / `a:\book\*`
  (`0x94ca58`), and `0x437560` is also used by book list code at
  `0x52ae7c`/`0x52c38c`.

### 8.3 Other import hints (observed strings, untraced)

- WiFi music import: `wifi_rev_song = Import Music via Wi-Fi`
  (`sys_set.ini`), view `hiby_wifi_song`, `wifi_song_tv_url`,
  `http://%s:4399` (`0x95a764`), `/data/music_search_record`. Not traced in
  detail; may be streaming/download rather than local scan.
- HiByLink / SMB / DLNA lists use the same path/cover caches (see §6).

---

## 9. Confidence summary

| Topic | Confidence | Basis |
|---|---|---|
| Virtual path map a..f, y | High, observed | `0x46ef80` disassembly + literal roots |
| `a:`=SD0/`b:`=SD1 defaults + env override | High, observed | `0x468840`, `0x468460`, strings |
| Wide-string helper layer | High, observed | `0x41fa..` functions disassembled |
| Audio extension list (16 names) & `.m3u/.m3u8/txt` checks | High, observed | tables `0x92a8d0`/`0x92b3f0`, predicates `0x421da0`/`0x426560`/`0x437500` |
| Hidden/system filter (`.` names, `System Volume Information`, Android data) | Medium-high, observed code; exact flag&6/Android pattern intent inferred | `0x437560`, `0x4376c0`, `0x46fc00` |
| Local cover folder search (front/cover/folder, jpg/jpeg/png/bmp) | Medium-high, observed | `0x430f80` block + strings |
| Cover cache/tidal/DLNA path strings | High for paths; medium for semantics | literals + refs |
| Playlist M3U format + DB tables | Medium-high | strings, SQL, code `0x434da0..0x436xxx` |
| DB sort (`COLLATE pinyin`, ctime/mtime, SORT_TABLE) | High, observed SQL | `0x9a9d70..` strings |
| Explorer's own directory sort order | Low/unknown | no comparator/qsort found |
| Scanner triggers (`0x4df620` callers) | Medium-high for manual buttons; medium for auto | disassembly at call sites |
| Scanner extension switch + type codes | High, observed | decompiled `0x6f6e60`, exact constants in switch |
| Format sniffing/magic vs extension in scanner | High for extension gate; engine parses tags later | `0x6f6e60` switch + `0x6f6960` engine calls |
| Auto-scan triggers `0x452a20`/`0x453a60` | Medium (code observed; handler registration inferred) | disassembly at call sites |
| update_type mode numeric values / auto rule | Low/unknown | UI options only |

## 10. Open questions / gaps

1. **Explorer sort comparator**: no `qsort`/`scandir` import and no comparator
   in `0x4373c0..0x437b20`; likely handled by `lg_list_thread`/`lg_list_instance`
   or readdir order. Where `order_by.dlg` stores its choice and how it selects
   SQL sort branches is not traced.
2. **`:\Android\data\*` check** (`0x92d00c`): `0x41fe60` is a plain wide
   substring search, yet the pattern ends in `*`; caller semantics need
   runtime follow-up (probably a path-pattern exclusion but unproven).
3. **`v:` root** at `0x46f3c4`: constant at `0x9be018` did not decode as a
   readable string in my extraction; identify its bytes/target.
4. **Cover cache key fields** `[%s][%s]([%s])%s` and `a:\.hiby\...` cache
   writers not mapped field-by-field; whether `.hiby/<x>/cache` is HiByLink,
   DLNA or mass-storage cache is inferred.
5. **Scanner mode values** (1 vs 2) and update_type numeric mapping
   (manual/auto/mqa_decoder); whether auto trigger `0x452a20`/`0x453a60`
   runs unconditionally or only when update_type==auto is unverified (the
   registered handler table for `0x452a20` was not found statically; for
   `0x453a60` a pointer exists at VA `0x931958`).
6. **CUE/ISO/DFF/DSD parsing** and embedded cover extraction live mostly in
   the statically linked HiBy Engine; only format/tag strings and
   `.cue`/`.iso` references were mapped here.
7. **Book/ebook scanning** shares `0x4df620` and `0x437560`; the exact mode-2
   vs mode-1 code path split inside the dialog callbacks (`0x4df420`/
   `0x4df320`) was not fully disassembled.
8. The `find_songs_files.c` source string at `0x92a464` has no direct code
   reference; the scanner is in `0x6f6e60..0x6f9xxx`, so this string is
   likely dead/debug or referenced indirectly.
9. `0x6f7940` could not be decompiled by Ghidra (jump-table issue); its
   role as the progress/pump around `0x6f7800` is inferred from call sites
   and constants.

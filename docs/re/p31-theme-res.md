# p31 — hiby_player theme / resource loader (static RE)

Scope: static inspection only. Inputs: stock fw 2.2 rootfs `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (7,236,200 B, MIPS32r2 LE, stripped) and `firmware/firmware/v2.2-mirror-extracted/usr/resource/` (2399 files, 27,692,499 B). No device, adb, USB, network, emulator, or execution of firmware.

Addresses below are ELF **virtual addresses**. For this binary the file offset is `vaddr - 0x400000` for `.text`/`.rodata`/`.data` (e.g. string `0x92a6ec` = file offset `0x52a6ec`). PLT names were recovered from `.rel.plt`/`.dynsym`. Findings were obtained from raw MIPS disassembly/string/data inspection and then cross-checked against a completed Ghidra 12.2 analysis in the private scratch project `scratchpad/re-swarm/p31-theme-res/ghidra` (see §7).
Labels: **observed** = read from the artifact; **inferred** = reasoning from evidence; **open** = needs dynamic test or further work.

Related reports: `docs/re/p44-i18n.md` (string tables/fonts, overlaps §2/§6), `docs/re/p29-mainloop.md` (startup/main loop), `docs/re/p32-fb-backend.md` (framebuffer), `docs/research/firmware.md` (rootfs layout). This report covers the loader and `/usr/resource` layout itself.

## 1. Short answer

- `/usr/resource` is the whole resource store: two built-in themes (`theme1` warm/orange, `theme2` cyan/current), `layout/themeN` JSON screen definitions (`.view`/`.dlg`/`.listview`/`.json`), `litegui/themeN` images, `str/<12 languages>` XML-ish UTF-16 string tables, `fonts/`, `unicode/`, `hl_json/`, `eula/`, `coordinate/`, plus root data files (`ot_devices_*.json`, `song_genre.ini`, `province.txt`, `radio.txt`, `region`, `hostname`, `bt_name`, `audio_back.conf`, `diff_layout.txt`).
- `hiby_player` uses an internal virtual-path scheme, **not** direct POSIX paths, for resource access. The path translator at `0x46ef80` maps drive prefixes (case-insensitive): `z:`→`/usr/resource/` (0x93788c), `a:`→`$SDCARD0` else `/mnt/sd_0/` (0xb922d4), `b:`→`$SDCARD1` else `/mnt/sd_1/` (0xb923d8), `c:`/`e:`/`f:`→`/mnt/udisk_0..2/` (0x9353a0/`b0`/`c0`), `d:`→`/mnt/samba/` (0x9353e8), and `vN:`→a registered **VFS** root. `\` is converted to `/`; buffers are 0x300/0x104 bytes.
- The file-open wrapper `0x46f4e0` converts the virtual path and either calls `fopen64` (`z:`, `a:`, …) or dispatches a `vN:` path through the VFS table `0x46ef00`/`0x4bdbc0`. VFS names are registered by `0x46eda0` with a path/archive and unregistered by `0x46ee40`.
- **Current theme override** is stored in the system-settings blob (getter `0x423920`, setter `0x422b80`):
  - setting ID **4** = theme selector: `0` = built-in `theme1`, `1` = built-in `theme2`, `>=2` = custom theme (`2` used by the UI).
  - setting ID **0x51** = custom theme archive path as a wide/UTF-16 string (first `lhu` is compared to `'a'`), typically an `a:\theme\...` ZIP archive on the SD card.
- Built-in paths use `z:\layout\theme%d\%s` (0x92aae4), `z:\litegui\theme%d\%s` (0x943bbc), `z:\fonts\...`; custom-theme paths use `v0:\layout\...` (0x943bd4), `v0:\theme\...` (0x943dcc/0x92d718), `v0:\font\...` (0x938714). A custom theme is a **ZIP archive** (parser at `0x4bd2a0` searches for `PK\x05\x06`; archive reader `0x4bd440`/`0x4bdbc0`) with a manifest `version.txt` containing `product:`, `version:`, `info:` (0x92ab14..0x92ab48) and internal paths `layout/…`, `theme/…`, `font/…`.
- Theme lifecycle code: `0x424660` register saved custom VFS at startup, `0x424720` unregister, `0x424760` select built-in theme / clear custom path, `0x4247e0(path, index)` select custom theme (register VFS `v0`, store ID 4 = 2, reload UI). Validation of a custom archive is `0x4249e0` (expects return `0x11`); failure shows `error_theme.dlg`; missing archive shows `no_theme.dlg`.
- `.view`, `.dlg`, `.listview` are **JSON** (not a binary format), parsed through `layout` code (`0x48b000` ctor, `0x48ac20` JSON object walk, `0x48ae60` load-by-name, `0x4845c0` file-open-with-fallback). `main.json` is the root layout descriptor and names `category_edit_icon.view` for `layout_main` (360×480). Custom themes are consulted first for `layout/` files, then fall back to built-in theme2, then theme1 (`0x4845c0`).

## 2. `/usr/resource` tree (observed)

Counts/sizes by top-level directory:

| dir/file | files | bytes | contents |
|---|---:|---:|---|
| `layout/` | 595 | 1,076,019 | `theme1`: 70 `.view`, 165 `.dlg`, 63 `.listview`, 3 `.json` (301); `theme2`: 68 `.view`, 162 `.dlg`, 63 `.listview`, 1 `.json` (`main.json`) (294) |
| `litegui/` | 1266 | 9,591,723 | `theme1`: 627 png + 26 jpg + `config.ini` + `no_skin_list.txt`; `theme2`: 575 png + 26 jpg + same 2 text files; `boot_animation/{ch,en}/` and `shutdown_animation/{ch,en}/` (0.png, config.ini) |
| `str/` | 492 | 677,760 | 12 languages × 41 UTF-16LE `.ini` files (see §6 and p44-i18n) |
| `fonts/` | 4 | 15,457,104 | `default.otf` 8,344,000 B; `Korean.ttf` 4,293,344 B; `msyh.ttf` 2,789,428 B; `Thai.ttf` 30,332 B |
| `unicode/` | 12 | 804,928 | codepage tables (`gb18030`, `big5`, `ksc`, `cp932`, `cp949`, `iso_8859_2/5`, `windows_1258`) |
| `hl_json/` | 13 | 13,268 | HiByLink JSON menu definitions (`create.json`, `hl_*.json`, `ui_main.json`) |
| `eula/` | 3 | 10,189 | `en`, `sc`, `status` (plain text; `status` is `lang:1` lines) |
| `coordinate/` | 4 | 8,462 | `de_vol.ini`, `dialog.ini`, `list.ini`, `topbar.ini` (UTF-16LE XML-ish key/ints; no reference found in binary — likely legacy/unused, see §6) |
| top-level files | 9 | — | `audio_back.conf` (1646), `bt_name` (10: `HiBy R3PRO`), `hostname` (10: `HiBy_R3PRO`), `region` (16: `lang=zh-cmn-Hans`), `diff_layout.txt` (56), `province.txt` (892), `radio.txt` (37,519), `song_genre.ini` (898), `ot_devices_0.json` (6000), `ot_devices_1.json` (5999) |

Total 2399 files, 27,692,499 B. (Some counts differ from `du` because of directory entries.)

Timestamps: the tree is dated 2022-07-29 except 124 files with mtime 2023-01-10/2023-02-03 (mostly `layout/theme2` updates plus `str` `tidal.ini`, `tidal_error.ini`, `sys_set.ini` in all languages, and `layout/theme1` `hiby_settings2.view`, `set_user.view`). **Observed** `stat`/`find -newermt`.

Built-in theme differences:
- `layout/theme1` has 7 files not in `theme2`: `dialog/settings_default_vol_type.dlg`, `dialog/settings_language.dlg`, `dialog/tune_set2.dlg`, `example.json`, `hiby_settings2.view`, `main_only_topbar.json`, `set_user.view`. All 294 common layout files differ (JSON content), except 7 identical.
- `litegui/theme1` vs `theme2`: 313 common files (98 identical, 215 differ), 342 only in theme1, 290 only in theme2; `litegui/theme2/no_skin_list.txt` differs from theme1 by one line (`touch_playing_plane\default_cover.png` → `touch_playing_plane\menu_cover.png`). `config.ini` differs only in `lrc_focus_color` (`0xff9024` theme1 vs `0x2bcbd5` theme2).
- `str` directories all have the same 41 filenames; language name mapping in binary: `z:\str\english\` etc (0x92a4a8..0x92a620); see `docs/re/p44-i18n.md` for exact table and parser.

## 3. Virtual filesystem and path resolution (observed)

### 3.1 Drive prefixes (`0x46ef80`)

`0x46ef80(a0=virtual_path, a1=out_buf)` writes a converted NUL-terminated path to `out_buf`. Evidence from disassembly (function body 0x46ef80–0x46f4dc) and referenced string/data:

| first char(s) | mapping | evidence (address / string / data) |
|---|---|---|
| `z:`/`Z:` | `/usr/resource/` | 0x46f468: copies `strlen(0x93788c="/usr/resource/")`, then path+3; 0x93788c |
| `a:`/`A:` | `getenv("SDCARD0")` else `/mnt/sd_0/` | 0x46f0a4 calls 0x468460(0); 0x468460 returns `0xb922d4`; init at 0x468840 stores `getenv(0x93568c="SDCARD0")` or `0x92d4f4="/mnt/sd_0/"` |
| `b:`/`B:` | `getenv("SDCARD1")` else `/mnt/sd_1/` | 0x46f1ac calls 0x468460(1) → `0xb923d8`; init stores `getenv(0x935694="SDCARD1")` or `0x93569c="/mnt/sd_1/"` |
| `c:`/`C:` | `/mnt/udisk_0/` | 0x46f230 calls 0x4684c0(0) → 0x9353a0 |
| `e:`/`E:` | `/mnt/udisk_1/` | 0x46f2b4 calls 0x4684c0(1) → 0x9353b0 |
| `f:`/`F:` | `/mnt/udisk_2/` | 0x46f338 calls 0x4684c0(2) → 0x9353c0 |
| `d:`/`D:` | `/mnt/samba/` | 0x46f128 calls 0x468540(0) → 0x9353e8 |
| `v<N>:`/`V<N>:` | VFS root registered under `v0`/`v1`… | 0x46f3c4: copies constant prefix `0x9be018` (empty string), finds `:` (0x46f3e4), skips `/`/`\`, copies rest; VFS dispatch happens in 0x46f4e0 (below) |
| other | verbatim copy of input to out | 0x46f034 path: level; backslashes converted |

All branches (0x46f0e4–0x46f124 and equivalents) convert remaining `\` (0x5c) to `/` (0x2f); `0x46f390`/`0x46f3b4` handle default/unknown and also normalize `\`→`/`. Path length is limited by caller buffers: 0x104 bytes in layout/theme code, 0x300 bytes in `0x46f4e0`.

### 3.2 File-open wrapper and VFS (`0x46f4e0`, `0x46eda0`, …)

- `0x46f4e0(path, mode)`:
  - zeroes a 0x300 stack buffer; allocates a 0xc-byte **file handle struct** (`0x467fe0(12)`); calls `0x46ef80(path, buf)` (virtual→real).
  - if original path begins with `v`/`V` (0x46f538–0x46f548): takes first 2 chars (e.g. `"v0"`), calls `0x46ef00` to find a VFS slot, calls the slot's open through `0x4bdbc0(slot_handle, buf, mode)`; stores returned stream at struct+0 and VFS slot at +4. If no handler, logs and returns NULL.
  - otherwise calls `fopen64` (`PLT 0xa6ef80`) on the converted path and mode, stores FILE* at struct+8.
  - `0x46f860`/`0x46f7e0`/`0x46f6e0`/`0x46f660` are seek/tell/read/close wrappers over this struct, dispatching to VFS callbacks when struct+0/4 are non-NULL.
- VFS registry:
  - fixed table of 8 slots × 0x14 bytes allocated at 0x46ed20 (`malloc(0xa0)`, global at `0xb92620` or similar runtime .bss); slot layout: handle at +0, 16-byte name at +4. `0x46eda0(path, name)` creates an archive/VFS handle via `0x4bd440(path)` and stores it + copies `name` (`strncpy(...,0x10)`); returns -1 if full. `0x46ef00(name)` returns slot; `0x46ee40(name)` frees/closes slot.
  - At `0x46eda0` caller sites: `0x4246c0`/`0x42484c`/`0x424a58` register `"v0"` (0x92a4c8) or `"v1"` (0x9c917c, temporary for theme validation). Only names longer than 15 chars cannot be stored; both fit.
- ZIP-backed custom theme: `0x4bd440(path)` opens the file (via 0x46ef80 + fopen), parses it with `0x4bd2a0` (scans backward from size-0x115 for little-endian `0x504b0506` = `PK\x05\x06`, then reads central-directory entries) and fills handle fields. `0x4bdbc0(handle, name, mode)` (called from 0x46f5ac) calls `0x4bd6a0` to find an entry whose name matches (`0xa6f740` strcasecmp) and returns an extracted/decoded file stream; `0x4bd800` walks entries (`s1 < lhu(handle+0xa)` etc.). This is a read-only ZIP reader over the SD-card theme archive; it has no relation to the rootfs UBIFS.
- **Direct absolute paths** bypass `z:` (observed strings): `/usr/resource/region` (0x92aa10), `/usr/resource/bt_name` (0x936130), `/usr/resource/hostname` (0x9364c0), `/usr/resource/ot_devices_0.json`/`ot_devices.json`/`ot_devices_1.json` (0x936ccc/94/74), `/usr/resource/filter/%s` (0x9370b8); shell commands copy `usr/resource/audio_back.conf` into `etc/bluetooth/audio.conf` (0x94eea4), `cp /usr/resource/radio.txt %s` (0x95b2d0), and EULA md5/mv paths (0x93219c/0x932248). These rely on process cwd `/` and `/usr/resource` being the mounted rootfs path.

## 4. Theme model and current-theme override

### 4.1 Settings slots (observed)

`0x423920(id)` is the giant settings getter (jump table at 0x92ae44, 0x6f cases; global settings pointer at `0xae6470`); `0x422b80(id, value)` is the setter. Relevant IDs:

| ID | meaning | evidence |
|---|---|---|
| **4** | theme selector (`0`→`theme1`, `1`→`theme2`, `2`→custom) | 0x423920(4) results feed `theme%d` with `+1` (0x42460c, 0x4257d8, 0x442844, 0x4e1fd4); 0x48ae60 checks `< 2` to decide built-in vs custom; 0x4247e0(_, 2) sets custom; 0x4533b4/0x4c6358 call 0x424760(1) etc. |
| **0x51** | custom theme path (wide/UTF-16 string; first `uint16` compared `0x61`='a') | 0x423920(0x51) used at 0x424660, 0x424720, 0x424760, 0x4247e0, 0x44282c, 0x4752c4, 0x4767a8, 0x48ae8c, 0x4c21ac; stored/cleared via `0x422b80(0x51, ...)` (0x4246e8/0x424814/0x4248ac) |
| 0x38 | gate for image skinning/no_skin lookup | 0x4427c8; when 1, 0x4427a0 looks up relative path in no_skin hash set |
| 0x36,0x37 | parameters passed to image post-process `0x441a80` | 0x442908/0x44291c |
| 0x55 | numeric theme/version value (written from a custom theme archive `version.txt`; used by diff_layout compatibility check) | 0x484354 / 0x4842e0; written by 0x4249e0 |
| 5 | language ID (see p44-i18n) | **cross-ref** `docs/re/p44-i18n.md` |

The settings getter/setter and persistence semantics belong to the settings agent; this report only records the theme keys and their consumers.

### 4.2 Built-in theme path construction

- Resource path builder `0x4215a0(id, out)` (disassembly was also entered at 0x4215c0): if id ≥ 0x91 or out NULL returns; gets custom path (0x51) and theme index (4). Chooses base `v0:\` when custom path non-empty and index >= 2, else `z:\litegui\`; chooses theme dir from 5-pointer table at 0x92a6d0 (`theme2\`..`theme6\`, 0x92a690..0x92a6b0) indexed by `index-1`, defaulting to `theme1\` (0x92a688); and copies component from **resource descriptor table** at `0xa73ca0`, stride `0x108`, 145 entries (`id 0..0x90`), component string at `+4` (e.g. id 0 `touch_set\bg.png`, 1..10 `eq\hz\*.png`, 41.. `keyboard\...`, 144 `certificate\japan.png`). Format `"%s%s%s"` (0x9bc3d0). Thus built-in = `z:\litegui\themeN\<component>`, custom = `v0:\theme\<component>`. Observed quirk in `0x4215a0`: the custom base is selected only when custom path non-empty **and** index >= 2, but the middle component `theme\` is overwritten whenever custom path is non-empty even if index < 2, producing a nonexistent `z:\litegui\theme\<component>` path in that inconsistent state (normal switching clears the custom path in `0x424760`).
- Layout path builder `0x4245c0(dst, name)` also formats `z:\layout\theme%d\%s` (0x92aae4) with `settings[4]+1` and `name`; callers include dialog/view loaders (0x47f684, 0x4b38fc, …). `0x4257c0` builds the same layout path and then calls `0x48ae60(ctx, path, 0)` to parse a view.
- `0x4427a0` (image load helper) builds `v0:\theme\` (0x92d718, no format args) or `z:\litegui\theme%d\%s` (0x92d724) to derive the current theme prefix length, then hashes/compares the relative image suffix against the no_skin hash table (see §6).
- Hard-coded built-in references exist: `z:\fonts\default.otf` etc., `z:\layout\theme%d\main.json` (0x4e1fc0, 0x51fa68), `z:\layout\theme1\listview\...` (several, e.g. 0x6a68e8+), `z:\litegui\theme2\topbar\bt_uat.png` (0x956654, used at 0x4da598/0x4da5ec), `z:\litegui\theme2\play_plane\default_cover_radio.png` (0x957c4c/0x4e92b4), `z:\litegui\theme2/...` in radio/darwin paths. Note these paths are fixed to theme1/theme2 regardless of selected theme (observed).

### 4.3 Theme load path and fallback (`0x4845c0`, `0x48ae60`, `0x48b000`)

- `0x48ae60(ctx, a1=path, a2=mode)` is the view/layout load entry (Ghidra `FUN_0048ae60`):
  - gets `settings[4]` (into s1/iVar1) and `settings[0x51]`; if pointer NULL or `settings[4] < 2` → built-in.
  - custom branch (requires `settings[0x51]` non-NULL, `settings[4] >= 2`, and first UTF-16 code unit `0x61` = `'a'`, i.e. an `a:` path): sets ctx flag `+0xc310 = 1`, template `v0:\theme\%s` (0x943dcc); calls `0x4842e0(ctx, path)` (diff_layout compatibility check, §4.4). If that returns nonzero, reverts ctx flag=0/template to `z:\litegui\theme%d\%s`. (If the first wide char is not `'a'`, the decompiled code falls through without setting the built-in template; paths are always stored from `a:\theme\...`, so this edge is not normally reached.)
  - built-in branch: flag=0, template `z:\litegui\theme%d\%s` (0x943bbc), stores `settings[4]` at ctx+0xc1ec.
  - then calls `0x4845c0(ctx, path)` to open the file, parses via `0x48ac20` (JSON object walk), frees buffer.
- `0x4845c0(ctx, path)`:
  - if ctx flag `+0xc310 != 0` and `strstr(path,"theme")` (0x92a6f0): builds `"%s%s"` with `v0:\layout` (0x943bd4) + suffix **after the character following `"theme"`** (0x484620 `strlen("theme")+1`). E.g. `z:\layout\theme3\x.view` → `v0:\layout\x.view` (skips the theme digit), which matches custom ZIP layout root.
  - opens path via `0x46f4e0(path,"rb")` (mode string 0x92a4cc `"rb"`).
  - on failure logs `no find theme 3 %s` (0x943be0), copies original path, finds `"theme"` via strstr, sets the char after `"theme"` to `'2'` (0x484740 `sb 0x32`) and retries; on failure sets `'1'` (0x48475c `sb 0x31`), logs `no find theme 2/1`. Thus custom theme files fall back to built-in **theme2 then theme1**; missing all returns NULL.
  - on success reads whole file into malloc'd buffer and returns it.
- `0x48b000` is the layout context constructor (`FUN_0048b000`): `memset(ctx,0,0xc324)`, allocates ten `0x468360()` objects at offsets 0x6c..0x90, initialises list sentinels and a pool, sets image callbacks `ctx+0xc314 = 0x4427a0` and `ctx+0xc318 = 0x4429a0`, stores its third argument (theme index) at `ctx+0xc1ec`, default template `z:\litegui\theme%d\%s`, checks settings 0x51 / `ctx[0xc1ec] > 1` / first char `'a'` to set custom flag `ctx+0xc310=1` and template `v0:\theme\%s`; copies `param_2` to `ctx+0xc200`, opens via `0x4845c0(ctx,param_2)` into `ctx+0xc1f4`, then parses `0x48ac20` and `0x48ace0` (errors `layout parse fail` / `view parse fail`, source `../litegui/layout/layout.c` 0xb6d/0xb73). `ctx+0xc1ec` holds theme index, `ctx+0xc200` copies the requested filename (0x104 bytes), `ctx+0xc310` = custom flag, `ctx+0xc30c` = layout template string pointer (`z:\litegui\theme%d\%s` or `v0:\theme\%s`), `ctx+0xc1f0` = a failure/try index (-1..), `ctx+0xc1f8` 8-byte mode string.

### 4.4 Theme switching / custom themes

- Lifecycle functions:
  - `0x424660()` (called at 0x476adc): if `settings[0x51]` non-empty, converts wide path with `0x45a940(3, ptr, buf, 0x104)` and registers VFS `"v0"` (0x46eda0); if that fails, logs an error via `0x468580` and clears `settings[0x51]` with `0x422b80(0x51, 0x92b304="")` (0x4246e4–0x4246ec), and if `settings[4]==2` sets `settings[4]=1` (0x4246f0–0x42470c). Returns 0/ -1.
  - `0x424720()`: if `settings[0x51]` non-empty, unregisters VFS `"v0"` via 0x46ee40.
  - `0x424760(a0=theme_index)` (callers 0x4533b4, 0x453874, 0x4c6358, 0x4cbcc4, 0x4ce6c8): unregisters VFS `"v0"`, sets `settings[0x51]=""` (0x92b304) and `settings[4]=a0`, calls `0x441660`, `0x441360`, `0x4217c0`, `0x476cc0` (theme/no_skin reload + screen refresh).
  - `0x4247e0(a0=path, a1=theme_index)` (callers 0x45376c, 0x4537ac, 0x4c2210): unregisters old VFS, sets `settings[0x51]=path` (wide via 0x422b80), sets `settings[4]=a1`, converts path with `0x45a940(3, path, buf, 0x104)`, registers VFS `"v0"` with `buf` (0x46eda0), then calls the same four reload/refresh functions (0x441660, 0x441360, 0x4217c0, 0x476cc0). On register failure logs at 0x424898 and reverts if index==2 (0x4248b8–0x4248c8).
- Custom-theme discovery / validation:
  - `0x4c1da0` scans `a:\theme\*` (`sprintf("%s%s","a:\\theme\\", "*")` 0x92ab50/0x9683dc; uses `0x45a9e0(3, path, buf, 0x104)`, `0x46fc00`, `0x46fb00`/`0x46fd80` directory iteration). It skips `d_type & 0x10` (directories), dotfiles and entries whose extension is not wide `L"t"` (0x957348; compares last-dot suffix with `0x41fe20`/`0x41fc20`). For each accepted file it builds the `a:\theme\<entry>` path and calls a callback (0x4c1f40/…). The extension filter is at 0x4c1e64–0x4c1e80: **observed** comparison to wide `"t"`; intended extension probably `.t` (ZIP theme pack) — **open** to confirm naming convention.
  - `0x4cc600` is another handler that builds `a:\theme\*` (`0x92ab50`, wildcard `*` 0x9683dc), calls `0x45a9e0(3, pattern, buf, 0x104)`, filters same way, and if no match shows `no_theme.dlg` (`0x955144` "no_theme", call `0x47e9a0(0x955144, parent, ctx, 0x7d0)` at 0x4cc764/0x4cc830); if a matching item is found it looks up list item `"vg_listview_theme"` (0x94c750) and calls `0x490d20(s2,"vg_listview_theme",...)`. This appears to be the theme-list refresh/click path (inferred).
  - `0x4249e0(path, outbuf, max)` (`FUN_004249e0`): temporary validation of a theme archive. Converts the wide path, registers temp VFS `"v1"` (`0x9c917c`) on that archive, opens `"v1:\\version.txt"` (0x92ab14), reads lines up to 0x1000 (`0x46ffa0`), and builds a status bitmask: `product:` (0x92ab24) must match prefix `"HiBy R3PRO"` (after `0x427120` normalisation) → sets bit 1; `version:` (0x92ab3c) is parsed by `0x4248e0`, written to **settings ID 0x55**, and sets bit 0x10 if value <= parse("2"); `info:` (0x92ab48) is recognized but not required. Returns `0x11` on success (caller 0x4c21d8 checks `== 0x11`), always unregisters `"v1"` and frees buffers. `0x4c2040` (`FUN_004c2040`) checks list-item name `vg_listview_theme` (0x94c750), extracts selection path, compares against current custom path with wide strcmp `0x41fc20`, validates via `0x4249e0`, then calls `0x4247e0(path,2)` and `0x43d540("lg_activity_main")`; on validation failure it shows `error_theme.dlg` (`0x954174`) via `0x47e9a0(...,2000,0)`.
  - `0x4c220c` (inside 0x4c2040, success path) calls `0x4247e0(path, 2)` to activate the selected custom archive, then `0x43d540` with `0x92d530?` (0x930000-0x2ad0=0x92d530) to refresh screen.
- Theme settings UI:
  - `settings_theme.dlg` (layout) contains `settings_theme_iv_detail`, `settings_theme_iv_1_select`, `settings_theme_iv_2_select`, `settings_theme_iv_self`, `settings_theme_vg_self`, `settings_theme_tv_attr_self`, `settings_theme_vg_1`, `settings_theme_vg_2`, `settings_theme_vg_back`, text `sys_set.ini:theme`, images `settings\theme_detail_1/2.png` (0x955048.., 0x95516c, 0x955150). Strings at 0x95516c `settings_theme`, 0x955188 `find_theme_file`.
  - creation/dialog callbacks: `0x4ccac0` builds dialog `settings_theme` (0x95516c) with callbacks `0x4d3bc0`/`0x4d43c0`; `0x4cbd00`/`0x4cbde0` handle widget events (`settings_theme_iv_detail` 0x955048, `iv_1_select` 0x955064, `iv_2_select` 0x955080, `iv_self` 0x95509c, `vg_self` 0x9550b4, `tv_attr_self` 0x9550cc, `vg_1` 0x9550e8, `vg_2` 0x9550fc, `vg_back` 0x955110). `0x4cbc40` restores the saved original theme (via `0x424760(settings[4])`) if the dialog is destroyed without confirming; `0x4cbcc4` calls `0x424760(saved_index)`.
  - `settings_theme` dialog selects theme1/theme2/custom; values are stored in settings IDs above. Actual UI label/persistence behavior beyond these call sites is open (settings agent owns persistence).
- `diff_layout.txt` compatibility (`0x4842e0`, Ghidra `FUN_004842e0`):
  - `0x4842e0(ctx, path)` only runs when `ctx+0xc310 != 0` (custom mode). It gets `settings[0x55]` (theme version written by the archive validator, see §4.4), converts the constant `"2"` (0x92ac80) and calls `0x4248e0`; if `settings[0x55] == 0` or `parse("2") <= settings[0x55]`, returns 0 (no override). Otherwise it opens `z:\diff_layout.txt` (0x943ba8), reads lines (0x46ffa0), splits each at `,` into `version` / `filename`, parses row version with `0x4248e0`, and returns 1 when a row satisfies `settings[0x55] < row_version <= parse("2")` and `strstr(path, filename) != NULL`. 0x48ae60 then reverts that layout file to built-in theme paths. File content: `1.2,hiby_module_label.view` and `1.2,hiby_module_label_c.view`; intent is 1.2 layout compatibility for those two views (**inferred**, high-ish confidence).
  - `0x4248e0` itself keeps only decimal digits from the string, appends `"0"` if fewer than 3 digits, then `strtol(...,base 10)` (so `"2"`→`20`, `"1.2"`→`120`); exact numeric comparison is therefore as coded and somewhat quirky — **observed**, semantics open.

## 5. Layout JSON: `.view`, `.dlg`, `.listview`, `main.json`

### 5.1 File layout and loading (observed)

- All 595 files under `/usr/resource/layout/theme1|theme2` are valid UTF-8 JSON (Python `json.load` succeeds for all 595). Extensions: 138 `.view`, 327 `.dlg`, 126 `.listview`, 4 `.json` (3 in theme1: `main.json`, `main_only_topbar.json`, `example.json`; 1 in theme2: `main.json`).
- `main.json` (byte-identical theme1/theme2, 178 B): `{"layout":{"name":"layout_main","hgl_view":[{"hglview":"category_edit_icon.view"}],"x":0,"y":0,"w":360,"h":480,"layout":true}}`.
  - loaded via `sprintf("z:\\layout\\theme%d\\main.json", settings[4]+1)` at `0x4e1fc0` (0x4e1f60 ctor) and again at `0x51fa68`; parsed by `0x43ab40` (layout loader; passes result to `0x48ae60`).
- Other `.json`:
  - `layout/theme1/main_only_topbar.json` — same shape with `hglview:"topbar.view"`.
  - `layout/theme1/example.json` — documentation/old-format example using `viewgroup` widget tree, `"path"`/`"focus_path"`, `"world_x/world_y/world_w/world_h"`, `"extern_json":[{"json_path":"top_category.json"},…]`; not referenced by loader (likely sample/legacy; `theme1/set_user.view` is the new-format equivalent).
- No separate binary parser: `.view`, `.dlg`, `.listview` all pass through the same JSON layout loader (`0x48b000`/`0x48ac20`/`0x48ae60`); `.dlg` is opened through dialog code (`0x4cc600`/`0x4cc860` etc. around 0x5439a4 source string `../litegui/dialog/lg_dialog_create.c`, `.dlg` string 0x543a00) and `.listview` through list view code (`0x54e8dc` `z:\layout\theme%d\listview\%s.listview`, source `../litegui/layout/layout.c` at 0x543df8). All use the same JSON schema.

### 5.2 JSON schema (observed by scanning all 595 files)

Top-level object is either `{"viewgroup": {…}}` (widget tree; also used by dialogs/listviews) or `{"layout": {…}}` (`main.json`). Widgets are nested objects; the type is indicated both by a keyed wrapper and a boolean tag:

- container: `"viewgroup": {…}, "viewgroup": true` (also `"type":"hgl_view"` or `"type":"lg_view"`; 592 `hgl_view` tags in layout files)
- text: `"textview": {…}, "textview": true` (674 occurrences; options `ini`, `text`, `size`, `color`, `focus_color`, `type` align `static|left`, `static|h_center`, `static|h_right`, `roll|h_center`, `roll|left`, `roll|h_left`, `roll|center`, `roll|h_right`, `center`, `measure`)
- image: `"imageview": {…}, "imageview": true` (242; `img_path`, `img_focus_path`, `img_path0..7`, `img_path_0..7`, `img_focus_path_0..3`, `background_path`, `visible`)
- number: `"numview": true` (2; `img_path_00..07` etc.)
- layout reference in `layout`: `"layout": true`, `"layout": {...}` (4)
- common geometry/scroll keys: `x,y,w,h`, `hglview_x/y/w/h`, `add_layout`, `content_x/y/w/h`, `scroll_min_x/max_x/min_y/max_y`, `zorder`, `flag` (`dirty` 321, `v_scroll` 137, `scroll` 83, `static` 24, `v_scroll|h_scroll` 10), `touch_x/y/w/h`, `bg_focus_color`, `progress_bar`, `style`, `move_cb`, `visible` (`hide` 25, `true` 4), `name` (widget ID; 1085 occurrences).
- Text binding: `"ini":"<file>.ini","text":"<key>"` (293 ini refs; most common `exception.ini` 147, `wifi.ini` 20, `firmware_update.ini` 20, `m3u.ini` 14, `sys_set.ini` 12, `mseb.ini` 12, `keyborad.ini` 10). The `ini` file is resolved under `str/<selected-language>/` by `lg_get_text_from_ini`/`0x4213e0`; see `docs/re/p44-i18n.md` for parser and missing-key audit.
- Image references are backslash-separated relative paths under the theme root (`"touch_set\\msg_bg.png"`, `"side_menu\\scan.png"`). Common ones: `touch_set\msg_bg.png` (116), `msg\msg_bg.png` (113), `settings\noselect.png`, `keyboard\cursor.png`, `module_label\category_label_bg.png`.
- `"hglview":"<name>.view"` appears in `main.json` (`category_edit_icon.view`) and `main_only_topbar.json` (`topbar.view`); primitive `"hgl_view"` array in layout definitions lists child view files.
- Feature-specific keys observed in layout JSON: `"img_focus_path"`, `"img_repeater_path_left/right"`, `"json_path"` (5 refs; only in example.json?), `"bg_color"`, `"numview"`.
- `settings_theme.dlg` example: dialog root `hgl_view` 300×348 with `hglview_x=30,hglview_y=70`, `flag:"dirty"`, `color:"0x5b4d5c"`; its text binds `sys_set.ini:theme`, and imageview uses `img_path0/1` = `settings\theme_detail_1.png`/`theme_detail_2.png`.
- `listview` files (63/theme) are tile templates: root `viewgroup` 360×624 etc. with `type:"lg_view"`, `part`, `x`, `y`, `w/h`, `content_x/y/w/h`, `scroll_*`, `img_path` per item; examples `vg_listview_album.listview`, `vg_listview_theme.listview`, `vg_listview_all.listview`.
- `dlg` files (162/theme) are modal roots with `name:"vg_dialog_*"`, `type:"hgl_view"`, `flag:"dirty"`, `hglview_x/y` offsets for popup placement, `img_path` background (`touch_set\msg_bg.png` or `msg\msg_bg.png`), and `add_layout:true`.

### 5.3 Layout file path resolution

- Layout views requested by name go through `0x4245c0` (`z:\layout\theme%d\%s`) then `0x4257c0` → `0x48ae60` (`ctx = some_object+0x24`) → `0x4845c0`:
  - custom selected (`settings[4]>=2` + valid custom path + custom flag): path is rewritten from `z:\layout\theme3\foo` to `v0:\layout\foo` (custom ZIP entry `layout/foo`), falling back to `z:\layout\theme2\foo` then `z:\layout\theme1\foo`.
  - built-in selected: opens `z:\layout\theme%d\...` directly; on failure `0x4845c0` still tries the other digit (`2` then `1`).
- `listview` path builder literal `z:\layout\theme%d\listview\%s.listview` at 0x54e8dc; a fixed `z:\layout\theme1\listview\` at 0x54e904; dialog default `.dlg` at 0x543a00. `layout/theme1/hiby_settings2.view`, `set_user.view` and `theme1`/`theme2` update files are newer (2023-02-03) than the rest.

## 6. Images, fonts, strings and other resources

### 6.1 Images and `no_skin_list`

- 1206 PNG + 52 JPG under `litegui/`; PNGs are 8-bit RGBA/RGB/palette (e.g. `topbar/cursor.png` 40×20 RGBA; `settings/color_0.png` 30×30 RGB); common dimensions 24×24 (146), 66×40/66×42 (98 each), 60×60 (56), 30×30 (45), 70×70 (41), 360×480 full-screen backgrounds (18), etc. 360×480 assets are full-screen wallpapers/backgrounds. `radio/center/*.jpg` are station logos (Chinese filenames).
- Image loader `0x4427a0` (called with path/type):
  - reads `settings[0x38]`; calls `0x4410c0(path, 0, type)` (PNG/JPEG decode, likely libpng/JPEG via bundled code; function uses callbacks 0x546f20 etc.).
  - if `settings[0x38]==1`, builds the current theme prefix (`v0:\theme\` or `z:\litegui\theme%d\` via sprintf), takes the suffix of the supplied path after that prefix length (it assumes the path already starts with the current prefix), computes a djb2-like hash (`h = h*33 + c`, starting 0x1505, masked `& 0xf`), and looks up the **no_skin hash table** at `0xb91804`/`0xb914e4`; if the relative path is found (strcmp == 0) returns the decoded image unchanged; otherwise calls `0x441a80(image, settings[0x36], settings[0x37])`, a pixel post-process (inferred theme-colour/skin transform). If `0x4410c0` fails (returns NULL), `0x4427a0` returns NULL; no placeholder is created in this function.
  - Evidence: hash table build/load `0x441360`; path selection strings `v0:\theme\no_skin_list.txt` (0x92d6d8) and `z:\litegui\theme%d\no_skin_list.txt` (0x92d6f4); custom chosen when `settings[0x51]` non-empty and `settings[4]+1 >= 3` (0x4413ac–0x4413b4). Loader reads file into malloc buffer, splits lines, stores paths in 16 buckets (0xb914e4 entries, 0xb91804 buckets) with hashes using 0x1505; strings `lfindfirstW`/`sa_thread_begin` unrelated nearby.
  - `no_skin_list.txt` (159 lines, last without newline; 158 per `wc -l`) lists relative image paths (e.g. `bt\bt.png`, `dac\dac.png`, `number\0.png`, `touch_set\msg_bg.png`). In `theme1` 153/159 listed files exist; in `theme2` only 63/159 exist (list copied from theme1 with one line changed). **Inferred** semantics: paths listed here are excluded from the skin/colour post-process; missing entries are tolerated by the fallback. Exact meaning of `settings[0x38]`/`0x36`/`0x37` and whether the fallback draws a blank image is **open**.
- `litegui/themeN/config.ini` (UTF-16LE BOM, XML-ish; `lrc_color`, `lrc_focus_color`, `lrc_size`, `lrc_focus_size`, `book_bg_color_0..3`, `book_font_color_0..3`) and `litegui/boot_animation|shutdown_animation/*/config.ini` are present but **no literal `config.ini` / `lrc_color` string exists in the binary** (searched strings; only `custom_font_config.ini` matches). Likely legacy/consumed only by another component or not used by 2.2 (`open`).
- Image references vs files: 223 unique `img*`/`background_path` paths are referenced by layout JSON; theme1 missing 92, theme2 missing 104 from that referenced set (many are legacy/optional/hide-only or placeholders; e.g. theme2 lacks `touch_set\set_user_bg.png`, `menu\cursor.png`, `touch_list\loading_*.png`). This can matter if rebuilding a UI from stock layouts: do not assume every JSON-referenced PNG exists in that theme.

### 6.2 Fonts

- Built-in files under `z:\fonts\`: `default.otf` (0x9386fc), `Korean.ttf` (0x93872c), `Thai.ttf` (0x938754), `msyh.ttf` (0x938828). Custom-theme overrides: `v0:\font\default.ttf` (0x938714), `v0:\font\Korean.ttf` (0x938740), `v0:\font\Thai.ttf` (0x938768). SD-card custom font directory: `a:\font\custom_font_config.ini` (0x93877c), `a:\font\ft_error_into.ini` (0x9387a8), `a:\font\%s` (0x9387c4); extra `a:\msyh.ttf` (0x95d13c, code around 0x529700).
- Font selection: `0x475240(font_obj, index)` (`FUN_00475240`) switches on index 0..12 via jump table at 0x938910. Indices 0,1,2 and 12 use the default font, 4 = Korean, 11 = Thai; for each, custom `v0:\font\*.ttf` is checked with `0x46fda0(path,0)` (returns -1 if missing) and falls back to `z:\fonts\*.otf/ttf`; other indices mark a slot at `0x11938c0` and return -1. Paths are copied into per-index buffers at `0x1192b8c + index*0x104` and passed to the face-loader callback at font_obj+0x30. Initializer `0x476600` loads `custom_font_config.ini` via `0x475460` (`FUN_00475460`), which loops the 13 key names at `0x938998`: `simplified_ch, traditional_ch, english, russian, korean, japan, germany, italy, spain, poland, french, thai, default_ft`; it calls `0x420f60("a:\\font\\custom_font_config.ini",0)` and `0x4210a0(0, key, buf, 0x104)`. **Observed bug/quirk:** `0x4210a0` is passed `0` as its first (file-buffer) argument at 0x475524 instead of the buffer returned by 0x420f60 — p44-i18n flagged this too; SD-card font config likely crashes/fails as written (cross-ref `docs/re/p44-i18n.md`). `0x4755e0` logs FreeType open failure text to `a:\font\ft_error_into.ini`.
- Font names/content (from p44-i18n / FreeType): default.otf = Noto Sans S Chinese DemiLight; Korean.ttf = NanumGothic Bold; Thai.ttf = CS ChatThaiUI; msyh.ttf = `.HeitiUI GB18030PUA Light`.

### 6.3 Strings, unicode, EULA and misc root files

- `str/<lang>/<name>.ini`: UTF-16LE BOM, XML-like `<resources><key>value</key></resources>` (not real XML; parser at 0x420e40/0x4210a0/0x4213e0); paths `z:\str\<language>\` strings at 0x92a4a8..0x92a620; details in `docs/re/p44-i18n.md`.
- `unicode/*.bin`: codepage conversion tables loaded by `../litegui/unicode/converts.c` (0x5328b8); paths 0x932aac..0x932c34 for `gb18030`, `big5`, `ksc`, `cp932`, `cp949`, `iso_8859_2/5`, `windows_1258`; missing-table errors `res error: id_* @(%d:%s)` at 0x53288c–0x532a18.
- `eula/`: plain files `en`, `sc`, `status`; code builds `z:\eula\<code>` for 12 codes (0x951c68..0x951cec: en,sc,tc,eg,rs,jp,gm,tl,sp,pl,fr,ti), marks acceptance by shell: `md5sum /usr/resource/eula/%s > %s` (0x93219c), `z:\eula\%s.eula` (0x9321d0), `z:\eula\status` (0x932208), `mv -f /usr/resource/eula/%s.eula /usr/resource/eula/%s` (0x932248). `eula/status` format is `sc:1`, `tc:1`, … (observed).
- `hl_json/`: 13 JSON files (`create.json` 1071 B; `ui_main.json` 428; `hl_*.json` 521–2782). Format: `{"item":[{name,type:"Self"|"Menu",title:"<1000>",width,height,flags,left,top,data:[{title,link,value,other,enable}]}]}`; `create.json` is the string table (`"<1000>":"Play settings"` etc.), `title`/`value` are `<id>`/text tokens; loaded from `z:\hl_json\` (0x92e1cc) and `z:\hl_json\create.json` (0x92e278) for HiByLink remote UI (`hiby_control.c`, `hl_*` names).
- `ot_devices_0.json` / `ot_devices_1.json` (literal `/usr/resource/ot_devices_*.json` paths 0x936ccc/74; also `/usr/resource/ot_devices.json` 0x936c94): audio output-device config (DEVICES/PORTS, volume curves, delays); `_0` for ES9218/9219, `_1` for CS43131 (per audio/synth reports).
- `province.txt` and `radio.txt`: `z:\province.txt` (0x95b2f0), `z:\radio.txt` (0x95b324); station list is parsed into `/data/radio.db` SQLite (0x55af1c–0x55b25c); `/data/radio.txt` copy via shell at 0x55b2d0; `province.txt` rows `name code table`; `radio.txt` rows `code, name, url...`.
- `song_genre.ini` (UTF-16LE XML-ish): `z:\song_genre.ini` (0x94ddcc), keys `rock_sc/classic_sc/...` and `*_en` for genre translation; loaded by 0x496a50.
- `audio_back.conf`: `cp usr/resource/audio_back.conf etc/bluetooth/audio.conf` (0x94eea4) — BlueZ audio.conf template (A2DP/LDAC/SBC config).
- `region`: literal `/usr/resource/region` (0x92aa10), content `lang=zh-cmn-Hans`; owned by i18n (see p44-i18n).
- `hostname` (`HiBy_R3PRO`), `bt_name` (`HiBy R3PRO`): literal `/usr/resource/hostname` (0x9364c0), `/usr/resource/bt_name` (0x936130) used for system/Bluetooth naming.
- `coordinate/{de_vol,dialog,list,topbar}.ini` (UTF-16LE key/value coordinates) and `litegui/themeN/config.ini`: no matching strings in `hiby_player` (`strings` search for `coordinate`, `de_vol`, `config.ini`, `lrc_color` found none except crypto/other contexts). Treat as **not referenced by this build** (unused/legacy) — **inferred**, does not prove another binary/script never reads them.
- `filter/%s`: `/usr/resource/filter/%s` (0x9370b8) and `/mnt/sd_0/filter/%s` (0x937070) for digital-filter coefficients (DAC/filter logic, see audio reports).
- `*.json` / config parsing: layout JSON is handled by the layout loader (`0x48ac20` walks JSON objects via 0x486b40/0x41bd90); EULA/ini text uses custom wide-string parser; `hl_json` uses a JSON parser in the HiByLink code (cJSON symbols present in binary e.g. `cJSON_ParseWithOpts`). No JSON schema/version field is enforced in layout files beyond keys parsed by `lg_view`/`hgl_view`.

## 7. Confidence, verification and open questions

### High-confidence static findings (observed)
- `/usr/resource` inventory, encodings and all paths listed in §2, §3, §4, §5, §6 (direct file inspection + binary string/data analysis).
- Virtual drive mapping and backslash normalization in `0x46ef80` (fully traced branches; constants visible in disassembly).
- VFS registration/dispatch and ZIP custom-theme parser (`PK\x05\x06` signature scan at 0x4bd2e0; 0x4bdbc0 entry lookup).
- Theme settings IDs 4/0x51, path templates, custom rewrite and theme2→theme1 fallback at `0x4845c0`; theme switch APIs `0x424660/0x424720/0x424760/0x4247e0`; custom archive validation `0x4249e0` expecting 0x11; UI dialog strings/callbacks.
- JSON schema of `.view/.dlg/.listview` and `main.json`; loading path builders; resource descriptor table at 0xa73ca0 (145 entries); `no_skin_list.txt` loader and image-loader hash lookup.
- No `coordinate`/`config.ini`/`lrc_color` string references in `hiby_player` (observed absence; likely legacy).

### Lower confidence / inferred
- Exact meaning of `no_skin_list` transformation (`settings[0x38]/0x36/0x37`) and whether missing images produce blank placeholders (0x441a80/0x441cxx path not fully decompiled).
- Exact custom theme file extension: scanner compares extension against wide `L"t"`, likely `.t` ZIP files; whether it accepts `.zip`/other names is not evident from the literal comparison — **open**.
- `diff_layout.txt` version comparison details (`settings[0x55]` meaning, `0x4248e0` returns) and whether it is 1.2-only compatibility; intent inferred from the two listed files.
- Default theme index out of box (code handles 0/1; failure path sets 1); not traced to default initializer.
- Whether `config.ini`, `coordinate/*.ini`, `boot_animation/*/config.ini` are consumed by another binary (e.g. updater/recovery) or simply unused in 2.2.
- Full `layout` custom-theme contents (`theme/`, `layout/`, `font/` inside ZIP) are inferred from path strings and ZIP entry lookup; no custom ZIP sample exists in the rootfs.
- Ghidra 12.2 analysis of `hiby_player` completed in the private project `scratchpad/re-swarm/p31-theme-res/ghidra` (1166 s wall under swarm load). Decompilation confirmed the path/theme logic in `0x4845c0`, `0x4842e0`, `0x48ae60`, `0x48b000`, `0x4427a0`, `0x441360`, `0x4215a0`, `0x4245c0`, `0x424760`, `0x4247e0`, `0x4249e0`, `0x475240`, `0x475460`, and `0x4c2040`; the report above matches those decompiled functions.

### Suggested dynamic checks (do not run on this device from this role)
1. Create a test ZIP `a:\theme\test.t` containing `version.txt` (`product:HiBy R3PRO`, `version:`, `info:`), `layout/main.json`, etc.; select it via Settings→UI themes and observe whether the ZIP loads and what path layout it expects.
2. Toggle SD font `a:\font\custom_font_config.ini` and inspect `a:\font\ft_error_into.ini` (watch for the suspected NULL-buffer bug at 0x475524).
3. Confirm the exact `no_skin_list` effect by comparing an image whose path is in the list vs not, with theme colour settings changed.
4. Inspect a custom-theme archive acceptance flow to confirm accepted extension and `version.txt` required fields.

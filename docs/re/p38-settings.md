# p38-settings — HiBy R3 Pro 2.2 `hiby_player` settings store

Role: p38-settings. Date: 2027-01-01. Static RE only; no device, emulator or binary execution.
Inputs: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (ELF32 MIPS32r2 LE, stripped, main `0x400000`, file offset = vaddr − `0x400000`), stock rootfs scripts/resources. All addresses below are **virtual addresses in the stock 2.2 `hiby_player`** unless a path is given. Evidence is from capstone/rizin-level disassembly, Ghidra 12.2 decompilation of the stock binary, and raw rodata/rootfs reads. Confidence: H=high (direct disasm/decomp + matching string/script), M=medium (inference from UI call sites/defaults), L=low/unresolved.

## 1. Bottom line

1. **`/data/user.ini` is the main settings store, but it is not a text INI file.** It is a fixed **0x738 (1848)-byte little-endian binary struct** written with `fopen(...,"wb")`/`fwrite(0x738)`, loaded with `"rb"`. Word 0 is `0x000000ff`; word 1 is magic `0x0133f022`; offset `0x284` holds the build-date string `"Feb  7 2023 14:17:15"` (H). The path is stored as a UTF-16LE literal at `0x92ac54` and opened through a wide-path wrapper (`0x46f600`, mode `"rb"`/`"wb"` at `0x92a4cc`/`0x92a9d8`).
2. **The store is one flat 0x738-byte struct, not key/value text.** A 111-entry setter table (`0x422b80`, jump table `0x92ac88`) and 111-entry getter table (`0x423920`, jump table `0x92ae44`) map enum IDs `0..110` (with 1,25,28,65,79 invalid/undefined in one or both tables) to fields. Every setter call rewrites the entire 1848-byte file (H).
3. **`user.ini` in resource layouts is a different thing.** `usr/resource/layout/theme1/set_user.view` and `example.json` use `"ini":"user.ini"` as a **localized string-file key** (same role as `settings.ini`, `music.ini`, etc. in `usr/resource/str/<lang>/`). There is no `usr/resource/str/*/user.ini` in 2.2; this is stale/legacy UI metadata, not the settings store.
4. **Other settings/state files:** `/data/eq.ini` (1-byte `0xff` + 400-byte float/derived EQ table), `/usr/resource/region` (text `lang=<locale>`, written by the language setter), `/data/mseb_list` (4-byte count + N × 0xac-byte records), and the media DB `/data/usrlocal_media.db` (migrated at startup by the same `system_set.c` module). `/data/radio.txt`, `/data/radio.db`, `/data/step`, `/data/harmonic.json` etc. are separate app data.
5. **Factory reset is two-stage via `/data/recovery_all` + `S39_recovery`.** The UI writes either `recovery_all` or `recovery_data` to `/data/recovery_all` and immediately calls `reboot`; S39 runs `recovery_all.sh` on the next boot and reboots again. Both modes delete `/data/user.ini`, `/data/eq.ini`, `/data/mseb_list`, and every other `/data` file except `usrlocal_media.db`, which survives only in `recovery_data` mode ("Also delete playlist data" checkbox unchecked). Settings therefore return to compiled-in defaults after factory reset (H).
6. **Writes are non-atomic and frequent.** `0x422900` truncates/opens `/data/user.ini` `"wb"`, writes 0x738 bytes and `fclose`s; there is no temp file, rename, fsync or checksum. Every accepted or rejected setter call still falls through to `0x422900` (H). The rootfs is mounted rw and `/data` is UBIFS on NAND; power loss during a setting change can corrupt/zero the file, in which case load falls back to defaults.

## 2. Files, paths and formats

### 2.1 `/data/user.ini` — main settings blob (H)

- Path literal: UTF-16LE `/data/user.ini` at `0x92ac54` (file `0x52ac54`); wide-path open helper `0x46f600` (calls conversion `0x459680`, then `0x46f4e0`), modes `"rb"` `0x92a4cc`, `"wb"` `0x92a9d8`.
- Size: `0x738` = 1848 bytes. All fields are host-endian 32-bit LE ints unless noted; no pointers are serialized.
- Header:
  - offset `0x000`: marker `0x000000ff` (written in defaults `0x423da0`; load requires word 0 == `0xff`).
  - offset `0x004`: magic `0x0133f022` (set after migration/default creation in `0x423fe0`; old files shorter than 0x738 with wrong magic are upgraded by default-fill + old-byte copy).
  - offset `0x284`: build/version string, 20 bytes incl. NUL, currently `"Feb  7 2023" + "14:17:15"` (concatenated at `0x423fe0` from `0x92aab0`/`0x92aabc`). On load, a mismatch overwrites it; if the old string contains `"Oct 18 2019"` (`0x92aac8`), field ID67 (`0x454`, Bluetooth connect/codec type) is forced to `2` (H).
- Unsigned/other unexposed regions: `0x12c..0x22f` (260 bytes) appears to be a second 260-byte string-sized slot (zeroed by defaults; no getter/setter ID references it; purpose unknown); `0x284` date string; `0x484` custom-theme-active flag (set by theme setter when ID4==2); `0x6c2` halfword cleared when setting ID80/81. These are **observed layout facts, purpose inferred** (M/L).
- No textual keys/sections exist in the file; enum IDs/fields below are the effective "keys".

### 2.2 `/data/eq.ini` — derived EQ table (H for format; M for semantics)

- Path UTF-16LE at `0x956a50`; open wrapper `0x46f600`.
- Format: **1 header byte `0xff` + 400 bytes payload** (`0x190`) = 401 bytes total.
  - Load `0x4db5c0` (called from end of `0x423fe0`): `fread` 1 marker byte, `fread` 400 bytes into BSS `0xaaffc4`; if marker != `0xff`, call `0x4db520`.
  - Save `0x4db680` (called from clean shutdown `0x422b20`): writes byte `0xff`, then 400 bytes from `0xaaffc4`.
  - Defaults `0x4db520`: copies 100 32-bit words from rodata `0x9568c0..0x956a50` (these are IEEE-754 floats: observed values include `0, ±1, ±2, 3, 4, 8, …`), then calls `0x4db220(get(24))`.
  - `0x4db220(i)` (i<10) reads 10 floats at `0xaaffc4 + i*0x28`, adds `get(0x18=24)` offset, and applies to DSP (via `0x432a80/0x432ae0`); `0x4db3e0(ptr,i)` copies the i-th 40-byte float block. The 400 bytes therefore look like 10 EQ preset/band blocks of 10 floats each, linked to user.ini IDs 24/57/58 (M).

### 2.3 `/usr/resource/region` (H)

- Stock text file: `lang=zh-cmn-Hans` (rootfs).
- Written by user.ini setter **ID5** (`0x422b80` case 5): opens `/usr/resource/region` (`0x92aa10`) mode `"w+"` (`0x92aa28`), formats `lang=%s` (`0x92aa2c`): value `<2` writes `"zh-cmn-Hans"` (`0x92aa04`), otherwise `"en"` (`0x951c70`). This is a rootfs file write (rootfs is remounted rw by rcS).
- Language list mapping helper `0x4244a0` uses table `0x92b014` (`[0,1,2,5,4,10,6,8,7,11,9,3]`); UI language selection (`0x4af740`, `0x4b03a0`) sets ID5, ID98 and clears ID3.

### 2.4 `/data/mseb_list` (H format)

- Path ASCII `0x92aad4`.
- `0x424240` saves: opens `"wb"`, writes a 4-byte count header, then up to count × **0xac (172)-byte records** via callbacks.
- `0x424360` loads: reads 4-byte count, then count × 0xac records and feeds each to a callback.
- `0x424428` opens a file (`param_1 - 0x552c` → effectively `/data/mseb_list` with mode passed in `param_2`) and reads one 4-byte count.
- Likely custom MSEB/tuning preset list; individual record layout is owned by `p37-eq-dsp` / MSEB UI (not decoded here).

### 2.5 Other `/data` paths relevant to settings/media linkage

| Path (string address) | Use / evidence | Confidence |
|---|---|---|
| `/data/usrlocal_media.db` `0x92a9ec` | Media database. Opened/migrated at startup by `0x4229a0` (called from `main` `0x476fa8`, immediately after settings init `0x476f88`). Also copied to SD by About/test-mode easter egg: `system("cp /data/usrlocal_media.db /mnt/sd_0/")`, string `0x959fac` at `0x4ff304` in `0x4ff220`. | H |
| `/data/radio.db` `0x92b71c` | Created by radio module (`lg_play_music_api.c`, schema `create table info …`), separate from settings. | H |
| `/data/radio.txt` `0x95b390` (UTF-16LE) | Radio station list data. | M |
| `/data/step` `0x9369a4` | Pedometer/step data; linked to ID89 (`/sys/class/input/input%s/stepcnt_enable`) and ID73 date stamp (YYYYMMDD) in `0x4775xx`. | M |
| `/data/mseb_list` `0x92aad4` | MSEB preset list (above). | H |
| `/data/harmonic.json` `0x93233c` | Darwin/harmonic tuning data (not decoded here). | M |
| `/data/recovery_all` | Factory-reset request marker read by `S39_recovery`. | H |

## 3. Load / defaults / save / migration flow (all H unless noted)

Functions in `../app/system_set.c` (source path string `0x92a950`; log helper uses strings at `0x92a964`, `0x92aa64` etc.):

- **`0x423fe0` `system_set_init()`** (called by main at `0x476f88`):
  1. `malloc(0x738)` → global `DAT_00ae6470` (0xae6470), `memset(0)`. On malloc fail logs line `0x1ac` and returns.
  2. Open `/data/user.ini` `"rb"`. On open fail logs `open %s fail` (`0x92a9dc`), then falls to defaults path.
  3. Read 4 bytes. If word0 == `0xff`: `fseek(0,SEEK_SET)`, read 0x738 bytes, close. Save read count. If `word1 != 0x0133f022 && count < 0x738`: copy old bytes to stack, call `0x423da0` defaults, copy old bytes back over the first `count` bytes, set magic, call save `0x422900`, reload pointer.
     - If magic is wrong **and** count == 0x738, the code does **not** reset (it accepts the full-size blob). (observed)
  4. If word0 != 0xff, or open failed: close if open, call `0x423da0` defaults, call `0x422900` save, set magic.
  5. Always: build `"Feb  7 202314:17:15"` string; compare with struct `+0x284`; if different, and old string contains `"Oct 18 2019"`, set ID67 (`+0x454`)=2; overwrite date string.
  6. Call `0x4db5c0` to load `/data/eq.ini`.
- **`0x423da0` defaults**: `memset(0x738)`, word0=0xff, fills values listed in §4 (also 10×100 at `0x428`, zeros at `0x488`, float 1.0 at `0x480`).
- **`0x422900` save**: open `/data/user.ini` `"wb"`; if fail logs and returns -1; `fwrite(DAT,1,0x738,f)`; `fclose`; return 0. No temp/rename/fsync.
- **Startup apply `0x422a60`** (main `0x476ffc`): sends values to the system/audio timer object via `0x478940`: command 2 = bkl seconds (`+0x10`), 1 = bkl switch (`+0x3d4`), 4 = powersave minutes×60 (`+0x14`), 6 = powersave switch (`+0x26c`), 7 = sleep minutes×60 (`+0xc`), 10 = sleep switch. **It also writes `+0x270` (ID9 sleep switch) to 0 in RAM** (without saving), so the sleep timer is off after every boot until enabled again. (observed)
  - `0x478940` jumps to `0x4787c0` (22-entry jump table `0x938c30`), which stores commands into fields of object `0x1193900`.
- **Clean shutdown `0x422b20`** (called from main cleanup at `0x476de4`): if global exists, writes `+0x414` (ID60) = 1, calls `0x422900` save, frees struct, nulls global; then calls `0x4db680` to save `/data/eq.ini`.
- **Getter/setter behavior**:
  - Getter `0x423920(id)`: returns 0 if global null or invalid id (logs `undefine case enum %d`); getter table `0x92ae44`. Special: ID95 logs `sys->dac_charge_disable=%d` (`0x92aa7c`); ID99/ID101 clamp out-of-range (`not 50..200`) by writing 100 to their field and returning 100; ID24/32/58/65/78/80/81/90 return pointers into the struct.
  - Setter `0x422b80(id,val)`: if global null returns without writing; validates each case; **then unconditionally calls `0x422900` save even when validation rejected the value or value is unchanged** (except early null return). This is a NAND/UBIFS write on every UI adjustment, despite no change. (observed)
- **`0x46f600` file wrapper**: converts a wide (`wchar_t*`) path via `0x459680` to a stack buffer and calls `0x46f4e0` (fopen-like); all cached-store paths are wide literals. Why wide is unknown (probably shared code for Chinese SD paths).

## 4. Setting ID map (`user.ini` struct fields)

`id` = argument to getter `0x423920` / setter `0x422b80`. "invalid" means that table entry points at the error logger (`0x422bb0`/`0x423944`) or has no write case. "default" is from `0x423da0`; `fields` are byte offsets in the 0x738 blob. Names are **observed** where a UI string/function identifies them, otherwise **inferred/unknown**. All setter calls save (see §3).

| ID | Off | Type | Default | Meaning / verification | Setter behavior, side effects | Conf. |
|---:|---:|---|---|---|---|---|
| 0 | 0x000 | u32 | (default path sets 0xff; table earlier says 0) | header marker | writes word0; no validation | H |
| 1 | — | — | — | invalid | error log | H |
| 2 | 0x278 | u32 | 1 | unknown flag | if val<2 write | L |
| 3 | 0x260 | u32 | 1 | language/layout flag; cleared to 0 by language-change UI (`0x4af740`/`0x4afef0`); read during layout/theme init `0x4e1ed8` | any value | M |
| 4 | 0x01c | u32 | 1 | UI theme id (`settings_theme` get/set); value 2 sets custom-theme flag 0x484=1 | any; sets `+0x484=(val==2)` | H name, M enum |
| 5 | 0x008 | u32 | 2 | UI language code (`settings_language`); setter also writes `/usr/resource/region` `lang=<zh-cmn-Hans|en>` | writes region file | H |
| 6 | 0x264 | u32 | 1 | **lock_key** ("Button operation when screen off"; refresh item `sys_settings_iv_lock_key` reads ID6) | val<4 | H name, M |
| 7 | 0x020 | u32 | 0 | **update_type** (`settings_update_type`): 0 manual / 1 auto | val<2 | H |
| 8 | 0x274 | u32 | 1 | **usb_mode**: dialog values show 0=DAC/Audio (`dac_select`), 1=Storage (`usb_select`), 2=Dock/adb (`adb_select`) | changed only → `0x46dda0(val)` configures Android USB gadget | H |
| 9 | 0x270 | u32 | 0 | **sleep_time switch**; UI toggles 0/1 (`settings_sleep_time`) | val<2; `0x478940(10,val)`; startup `0x422a60` resets to 0 in RAM | H |
| 10 | 0x00c | u32 | 5 | **sleep_time minutes** (`settings_sleep_time_tv_val`) | `0x478940(7,val*60)` | H |
| 11 | 0x26c | u32 | 1 | **powersave/idle switch** (`settings_powersave_time`) | val<2; `0x478940(6,val)` | H |
| 12 | 0x014 | u32 | 5 | **powersave/idle minutes** | `0x478940(4,val*60)` | H |
| 13 | 0x018 | u32 | 50 | **brightness** (1..100%, `settings_brightness`) | clamps: invalid →50; if changed writes and calls `0x469d80` (tail jump `0x4536c4`, brightness apply) | H |
| 14 | 0x3d4 | u32 | 1 | **bkl_time switch/type** (`settings_bkl_time_iv_type`) | val<2; `0x478940(1,val)` | H |
| 15 | 0x010 | u32 | 30 | **backlight timeout seconds** | `0x478940(2,val)` | H |
| 16 | 0x238 | u32 | 100 | **max_vol** (maximum volume limit; `settings_max_vol`) | val≥0; sets max, pulls `+0x23c`/`+0x240` into range, calls `0x469d20`/`0x8a4e44` | H name, M exact clamp |
| 17 | 0x23c | u32 | 50 | **current volume** (volume dialog, `set_volume@%d`) | 0≤val≤max_vol(`+0x238`); calls `0x449020(val)` to apply | H |
| 18 | 0x240 | u32 | 0 | **default_vol fixed value** (`settings_default_vol`) | 0≤val≤max_vol; no side effect | H |
| 19 | 0x244 | u32 | 0 | **default_vol mode** (memory vs fixed) | val<2 | H |
| 20 | 0x254 | u32 | 0 | **balance** (-10..10 UI range) | any value | H |
| 21 | 0x24c | u32 | 0 | **gain** (`pull_down_menu_iv_gain`, play settings gain icon) | val<2; calls `0x469cc0(val)` (module command `"HDB"`/`"MDB"` via `0x70afa0`; `0x70aee0` for 0) | H name, M effect |
| 22 | 0x25c | u32 | 0 | unknown | any | L |
| 23 | 0x258 | u32 | 0 | unknown | any | L |
| 24 | 0x268 | u32 | 0 | EQ selector index 0..9 (indexes 10-int table at 0x3e8 via `0x423d60/0x423d80`; UI `lg_get_equalizer*`) | val<10 | M |
| 25 | — | — | — | invalid | error log | H |
| 26 | 0x250 | u32 | 0 | **play_mode** (order/single/random/loop; `settings_play_mode_*`, 0..3) | writes; calls `0x42aa20(10,val,0)` to apply | H |
| 27 | 0x234 | u32 | 0 | **gapless_play** (`play_settings_iv_seamless`; log `av_set_gapless = %d` at `0x92c630`) | val<2; calls `0x432b20(val)` (old_avapi msg 524); if enabling and fade ID50==1, clears fade (`+0x3c4=0`) and calls `0x432b80(0,0)` | H |
| 28 | — | — | — | invalid | error log | H |
| 29 | 0x248 | u32 | 0 | unknown | any | L |
| 30 | 0x024 | u32 | 0 | **break_point mode** (0 off / 1 track / 2 position; `settings_break_play_*`) | val<3 | H |
| 31 | 0x230 | u32 | 0 | **break_point resume position** (saved seek/track position; set from playback at `0x42bba4/0x42bbc4`, read with path at `0x4e1db4..`) | any | M |
| 32 | 0x028 | char[260] | `""` | **break_point play path**; setter logs `SYS_DATA_BREAKPOINT_PLAY_PATH fail` (`0x92aa34`) on NULL, else `memcpy(0x104)`; getter returns pointer | ptr/string | H |
| 33 | 0x3c0 | u32 | 2 | **digital_filter** (4 options; `settings_digital_filter`, `hl_digital_filter_d`) | writes; calls `0x46c8c0(val)` (logs `system_if_set_digital_filter`, display `"Digital Filter"`; rejects outside 0..3) | H |
| 34 | 0x390 | u32 | 1 | **file_skip** (`play_settings` item 14; play-settings click index 14 toggles ID34) | val<2 | H |
| 35 | 0x394 | u32 | 0 | **Bluetooth on/off** (`net_settings` BT toggle; `system_if_bluetooth_turn_on/off`) | val<2; reentrancy guard `0xae646c`; `0x46a5a0` on / `0x46a5e0` off | H |
| 36 | 0x398 | u32 | 0 | Bluetooth-related enable (uses `"bluetooth"` string `0x92aa58`, calls `0x42be60/0x42c080/0x42c020/0x706da0`; exact feature unclear, possibly BT input/link) | val<2; guard; branches on val | M/L |
| 37 | 0x39c | u32 | 0 | Bluetooth-related enable (guard; calls `0x42c020`/`0x42c080`/`0x706da0`; unclear feature) | val<2; guard | M/L |
| 38 | 0x27c | u32 | 0 | unknown (UI `settings_theme`? no direct const; 0..4) | val<5 | L |
| 39 | 0x388 | u32 | 0 | **line_control** ("In-line remote"; `sys_settings_iv_line_control`) | val<2; `0x46dae0(val)` writes `earpods_adc_sw` sysfs and logs `system_if_set_line_control` | H |
| 40 | 0x38c | u32 | 0 | unknown | any | L |
| 41 | 0x3a0 | u32 | 1 | **clock format** 12h/24h (`settings_clock_iv_12h/24h_select`) | any | H |
| 42 | 0x3a4 | u32 | 15 | unknown timer/count (0..60) | val<61 | L |
| 43 | 0x3a8 | u32 | 0 | unknown boolean | val<2 | L |
| 44 | 0x3ac | u32 | 0 | **dsd_output** (PCM/d2p, DoP, Native; `settings_dsd_output_*`) | writes; calls `0x46c880(val)` (module enable) | H |
| 45 | 0x280 | u32 | 0 | **output selection / line-out ("LO")** (`play_settings_tv_lo`, `play_settings_iv_lo`; toggled in play-settings handler `0x4d2340/0x4d2374`) | writes; calls `0x46a3e0(val)` → `0x70b500(val==1)` | M/H name |
| 46 | 0x3b0 | u32 | 0 | **Bluetooth aptX enable** | val<2; `0x46aa80(val)` runs `bt_aptx off` (`0x936024`) / on (`0x936008` etc.) | H |
| 47 | 0x3b4 | u32 | 0 | **HiByLink** (`net_settings_iv_hibylink`) | val<2; `0x449ba0(val)`; when 1 calls `0x46c6e0(1)` (hcitool scan-enable cmds) + `0x478d00`; else `0x46c6e0(0)` + `0x4499e0` | M/H |
| 48 | 0x3b8 | u32 | 0 | **replaygain_type** (off/track/album; `settings_replaygain_*`) | any | H |
| 49 | 0x3bc | u32 | 1 | unknown boolean | any | L |
| 50 | 0x3c4 | u32 | 0 | **fade / crossfade** (play-settings item 9; log `seek_fade = %d track_fade = %d` `0x92c648`) | val<2; if 1 `0x432b80(3000,3000)` and clears gapless if set; if 0 `0x432b80(0,0)` | H |
| 51 | 0x3c8 | u32 | 0 | **WiFi on/off** (`pull_down_menu_iv_wifi`) | val<2; 1→`0x46b280` (wifi turn on), 0→`0x46b300` (turn off) | H |
| 52 | 0x3cc | u32 | 0 | **AirPlay enable** (`pull_down_menu_iv_airplay`; UI also calls `0x4759a0(304/305)`) | val<2 | H |
| 53 | 0x3d0 | u32 | 0 | **DLNA enable** (`pull_down_menu_iv_dlna`; UI calls `0x4759a0(302/303)`) | val<2; when 0 builds string via `0x42ac60(21)`, `memcmp` with wide `dlna` at `0x92ac74`, calls `0x42e9a0` if equal | M/H |
| 54 | 0x3d8 | u32 | 119 | theme color slider/parameter (`settings_color`) | any | M |
| 55 | 0x3dc | u32 | 120 | theme color brightness parameter | any | M |
| 56 | 0x3e0 | u32 | 0 | theme color preset/index | any | M |
| 57 | 0x3e4 | u32 | 0 | **equalizer switch** (`eq_title_iv_switch`; get/set in EQ title `0x4daa58/0x4dac24`) | writes; calls `0x4db220(get(24))` to recalc EQ; also cleared by speed change (`0x4edf20`) | H/M |
| 58 | 0x3e8 | s32[10] | 0 | **EQ 10-element table** (`memcpy 40`; also read/written through `0x423d60/0x423d80`) | setter takes pointer copy 40 bytes | M |
| 59 | 0x410 | u32 | 0 | **album_skip** (`play_settings` item 15 toggles ID59) | any (UI toggles 0/1) | H |
| 60 | 0x414 | u32 | 1 | **break-point/resume valid flag** (gate read at `0x4e1d20`; set 0 on resume failure paths `0x4e1d88/0x4e2174`; set 1 by clean shutdown `0x422b20` and OTA-recovery path `0x46c5a4`) | any (UI uses 0/1) | M |
| 61 | 0x418 | u32 | 1 | **battery_percent** display toggle (`sys_settings_iv_battery_percent`) | any (toggle 0/1) | H |
| 62 | 0x41c | u32 | 0 | **SPDIF output** (`play_settings_iv_spdif`; setter calls `0x46d0c0`, logs `"SPDIF Output"`) | writes; `0x46d0c0(val)`; click handler also `0x469cc0(val)` | H |
| 63 | 0x420 | u32 | 0 | **MSEB enable/switch** (`tune_title_iv_switch`; `0x524d00` toggles ID63; also disabled by speed change `0x4edf34`) | writes; `0x46d0e0(val)` → `0x4712a0` module "enable" | M/H |
| 64 | 0x424 | u32 | 200 | **MSEB adjustment range** (`tune_set_iv_small/middle/big`, values 40/80/200) | allowed only 40,80,200; otherwise forces 200 | H |
| 65 | 0x428 | s32[10] | 100 each | **MSEB 10 parameter values** (defaults all 100; UI `get65` in tune screen) | getter returns pointer; **setter ID65 invalid** (written via pointer) | H |
| 66 | 0x450 | u32 | 0 | MSEB/tune preset parameter (UI `tune_preset_tuning_iv_*`, setter `0x5262ec` also triggers `0x46d1a0/get66`) | any | M/L |
| 67 | 0x454 | u32 | 2 | **Bluetooth codec/connect type** (`bt_connect_type_*` options; values auto/sbc/aac/aptx/ldac/uat_*; default2 auto) | writes; `0x46ab00(val)` logs/applies codec via `0x47b6c0/0x6fdd60/0x70a360`; old-build migration sets 2 | H |
| 68 | 0x458 | u32 | 1 | **LED status** toggle (`sys_settings_iv_led`; refresh uses ID68) | any (UI toggles 0/1) | H |
| 69 | 0x45c | u32 | 0 | **standby** toggle (`sys_settings_iv_standby`) | writes; `0x478940(0x12=18,val)` | H |
| 70 | 0x460 | u32 | 0 | refresh item `sys_settings_iv_usb_current_limit` reads ID70; exact relation to ID95 unresolved | any | L |
| 71 | 0x464 | u32 | 0 | **font_size** (small/middle/big; `settings_font_size`) | any (UI 0..2) | H |
| 72 | 0x468 | u32 | 80000 | **radio frequency** (kHz? UI `radio_tv_frequency`, `0x50c1xx/0x50cexx`) | any | M |
| 73 | 0x46c | u32 | 0 | pedometer date stamp (formatted `%d%02d%02d` in `0x4775xx`, compared/stored with `0x46d620`; linked to ID89 step) | any | M |
| 74 | 0x470 | u32 | 0 | **screensaver** setting (`screensaver_set_*` get/set74) | any | H |
| 75 | 0x474 | u32 | 0 | **dsd_gain** (`settings_dsd_gain_tv_val` 0..6) | writes; `0x46c8a0(val)` → `0x70af00` | H |
| 76 | 0x478 | u32 | 1 | **radio sensitivity** (`radio_settings_iv_sensitivity` get/set76) | writes; `0x46e260(val)` → `0x706020/0x706060` | H name, M |
| 77 | 0x47c | u32 | 0 | unknown module enable | writes; `0x471220(val)` ("enable" attr on module 5) | L |
| 78 | 0x480 | float | 1.0f | unknown float (getter pointer; setter reads float from `a1` pointer; `0x471280` after write) | ptr to float | L |
| 79 | — | — | — | invalid | error log | H |
| 80 | 0x488 | s32[13] | 0 | 52-byte table (`memcpy 0x34`); listview color helper `0x48f7e0/0x48f8a0` reads/writes indices 0..12, values 0..6 | **fall-through** into case 81: also copies 0x104-byte string from `param_2` to `0x4bc` and clears `0x6c2` (observed quirk) | M/L |
| 81 | 0x4bc | char[260] | `""` | **custom/self theme path** (`v0`/`theme`; `get81` builds `z:\litegui\` or `v0:\` + theme path; `0x4246e8/0x424784/0x424820/0x4248b0/0x4ce394` set it; setter copies 260 bytes, clears 0x6c2) | ptr/string | H |
| 82 | 0x6c4 | u32 | 1 | book reader setting (book_setting dialog row; paired with ID83) | any | M/L |
| 83 | 0x6c8 | u32 | 0xFFFFFF | book background/font color (24-bit white default) | any | M |
| 84 | 0x6cc | u32 | 20 | **book font size** (`book_setting` small/middle/big; big value 24 seen at `0x52b71c`) | any | H/M |
| 85 | 0x6d0 | u32 | 0 | unknown (system_set.c `0x424dc8`; getter `0x484358`) | any | L |
| 86 | 0x6d4 | u32 | 0 | **screen rotation** (`screen_rotation_iv_close/180c/auto_select`) | any (UI 0/1/2) | H |
| 87 | 0x6d8 | u32 | 0 | **book key** option (`book_setting_iv_key`; toggle at `0x52bac8`) | any | M/H |
| 88 | 0x6dc | u32 | 1 | **online service/module selection** (0=Radio, 3=Sony; set by `online_module_iv_*` handlers; used in `0x4eed20` module label refresh) | any | M |
| 89 | 0x6e0 | u32 | 0 | **step counter enable** | writes; `0x46d3e0(val)` writes `/sys/class/input/input%s/stepcnt_enable` | H |
| 90 | 0x6e4 | float | 0.0f | unknown float (`0x4377c0` called from Tidal/search code `0x4fc0ec`; setter reads float ptr at `0x43784c/0x4378e8`) | ptr to float | L |
| 91 | 0x6e8 | u32 | 0 | unknown; getter at `0x43c9b0` in volume-key/lock path (`volkey_locked` nearby) | any | L |
| 92 | 0x6ec | u32 | 0 | unknown boolean; getter `0x42d198/0x455aa0`; setter `0x455b30` parses JSON string byte `'0'`/`'1'` (near `"code":` `0x9320dc`) | any | L |
| 93 | 0x6f0 | u32 | 0 | **digital_volume_max** (play-settings item 6 toggles ID93; getter used in `0x4222e0` "locked_digital_vol" check) | any (toggle 0/1) | H/M |
| 94 | 0x6f4 | u32 | 0 | unknown; setter calls `0x469d60` → `0x70aec0` | any | L |
| 95 | 0x6f8 | u32 | 0 | **dac_charge_disable / USB current limit** (getter logs `sys->dac_charge_disable=%d`; used in charge-limit logic `0x46e4a0/0x46e8a0`); also toggled by system-settings click index 8 (extra item before lock_key) | any (toggle 0/1) | H |
| 96 | 0x6fc | u32 | 0 | **list-view cover enable flag** (checked by many `listview_*` builders; get96 at `0x4c1cac`, `0x54364c`, `0x49feac` etc.) | any | M |
| 97 | 0x700 | u32 | 0 | unknown | any | L |
| 98 | 0x704 | u32 | 0 | **region/locale group** 0..3; language UI sets 0/1 from selected language code; launcher `0x507ed8..` branches on 1/3 (Sony module) | val<4 | M |
| 99 | 0x708 | u32 | 100 | **play speed value** (50..200%; UI play_speed_menu `0x4edec0` sets ID99; sends old_avapi msg 532; setter also writes `+0x710` = val) | clamps 50..200 else 100; also sets ID101 field | H/M |
| 100 | 0x70c | u32 | 0 | **speed_play switch** (play-settings item 17 toggles ID100) | when val==0 resets ID99 to 100 and sends msg 532=100 | H |
| 101 | 0x710 | u32 | 100 | **active/mirror play speed** (50..200; read by MSEB tune gate `0x524d00` and play-speed menu `0x4e55e0`; setter `0x42d458/0x42d898/0x4e56e0`) | clamps 50..200 else100 | M |
| 102 | 0x714 | u32 | 0 | **repeater** (play-settings item 16 toggles ID102) | any | H |
| 103 | 0x718 | u32 | 0 | unknown; setter `0x4ead00`, getter `0x4e7a38` | any | L |
| 104 | 0x71c | u32 | 0 | unknown; setter `0x43d60c/0x4e20ec`, getter `0x4f55d8` | any | L |
| 105 | 0x720 | u32 | 0 | **Darwin digital filter** (`lg_darwin_digital_filter_listview`) | writes; `0x46e900(val)` loads `/mnt/sd_0/filter/<name>` or `/usr/resource/filter/<name>` | M/H |
| 106 | 0x724 | u32 | 0 | **Darwin/hm100 filter bypass** (`darwin.ini` UI) | writes; `0x46eb60(val)` writes `/sys/devices/platform/hm100/osr_bypass` (other-model/hm100 path) | M |
| 107 | 0x728 | u32 | 0 | Darwin tuning parameter (`darwin.ini`/`settings_max_vol` reused UI name) | writes; `0x46ebc0(val)` range check <256 | M/L |
| 108 | 0x72c | u32 | 0 | Darwin joint tuning parameter | any | M/L |
| 109 | 0x730 | u32 | 0xffffffff | Darwin joint tuning parameter (-1 default) | writes; re-applies 0x46eb60(106), `0x46e900(105)`, `0x46ebc0(107)` | M/L |
| 110 | 0x734 | u32 | 0 | **MQA decoder detection** toggle (update_type dialog; `settings_update_type_iv_mqa_decoder`) | any (UI toggles 0/1) | H |

Constants/defaults observed from `0x423da0` also include: `+0x23c=50`, `+0x238=100`, `+0x3d8=119`, `+0x3dc=120`, `+0x3e8..` zeros, `+0x428..0x44f` all `100` (10×int), `+0x488..0x4bb` all 0 (13×int), `+0x480=0x3f800000` (1.0f). The default init zeroes everything via `memset` first.

## 5. Factory reset and media DB linkage

### 5.1 UI path (H)

- Restore dialog layout `usr/resource/layout/theme2/dialog/restore.dlg` (`restore.ini` strings `restore_if`, `rm_data`; resource text in `usr/resource/str/english/restore.ini`).
- UI setup `0x4c5cc0` binds textviews and the checkbox; checkbox toggle `0x4c6058` flips a byte at view `+400` (`0`/`1` for "Also delete playlist data").
- Confirm handler `0x4c5de0`: sets "reboot" text (`0x935e44`), reads the checkbox bit into `uVar4`, and calls **`0x46c7c0(uVar4)`**.
- `0x46c7c0(bool rm_data)`:
  - calls `0x46aa80(0)` (turns Bluetooth aptX off via `bt_aptx off`);
  - if `rm_data == 0`: `system("echo recovery_data > /data/recovery_all")` (`0x936678`);
  - if `rm_data != 0`: `system("echo recovery_all > /data/recovery_all")` (`0x936650`);
  - `system("reboot")` (`0x935e44`).
- Note the boolean polarity is inverted relative to the script names: checkbox **unchecked (0)** → `recovery_data` (preserve media DB); checked (1) → `recovery_all` (delete everything).

### 5.2 Boot/wipe path (H)

- `etc/init.d/S39_recovery` reads `/data/recovery_all`:
  - if present: `recovery_mode=$(cat /data/recovery_all)`; if equal to `recovery_all` runs `/usr/bin/recovery_all.sh` (no arg), else runs `/usr/bin/recovery_all.sh 1`.
  - then `echo clear > /proc/jz/reset/reset`, `reboot`, `exit 1` (so the device reboots again immediately after the wipe).
- `/usr/bin/recovery_all.sh`:
  - always removes `/var/lib/bluetooth`, `/var/lib/dbus`, `/usr/var`.
  - copies `/data/factory_mode_c2|c3` to `/usr/resource/` if present (special other project).
  - if arg `$1 = 1`: loops every `/data` entry and runs `rm -rf` on all **except `usrlocal_media.db`**.
  - else (`recovery_all`): `rm -rf /data/*`.
  - restores `/usr/resource/factory_mode_c2|c3` to `/data/` if present.
- Consequences:
  - `/data/user.ini`, `/data/eq.ini`, `/data/mseb_list`, `/data/step`, `/data/radio.txt`, `/data/radio.db`, `/data/harmonic.json`, wifi/bt files, etc. are deleted in **both** modes. Next boot finds no `/data/user.ini` → `0x423fe0` creates defaults from `0x423da0` (same for `eq.ini`).
  - `/data/usrlocal_media.db` is the only survivor in `recovery_data` mode; playlist/media DB survives only when "Also delete playlist data" is not checked.
  - `/data/recovery_all` itself is deleted by the script (it is in `/data`); wipe runs once, then S39 reboots to normal boot.

### 5.3 Media DB / settings startup order (H)

- In `main`: `0x476f88` call `0x423fe0` (load user.ini + eq.ini) → `0x476fa8` call `0x4229a0` (open/migrate `/data/usrlocal_media.db`) → `0x476fb0` passes DB path string to `0x6efe60` (logging/registry) → later `0x476ffc` call `0x422a60` (apply timers) → cleanup `0x476de4` call `0x422b20` (save + free).
- `0x4229a0` opens `/data/usrlocal_media.db` via `0x5c7740` (sqlite3_open), reads a version via `0x6fa3c0`:
  - if version == `0x0133ed5b`: runs `0x4223c0(db, "…")` on two table names at rodata `0x9b4868`/`0x9b4904`, then `0x422460(db)` (enumerates `sqlite_master` names starting `"m3u_"` from `0x92a948` and rebuilds `%s_TEMP` tables via `0x4223c0`), then closes? calls `0x6fa540`.
  - if version < `0x0133f017`: runs `0x4226a0(db)` (enumerates `m3u_*` tables, generates `alter table <name>_TEMP add column ctime INT` / `mtime INT` at strings `0x92a990`/`0x92a9b4`, executes `0x422620`), closes via `0x6fa540`.
  - closes DB via `0x5c43e0`.
  - Source logger path is `../app/system_set.c`; so media DB schema migration lives in the same translation unit as the settings store though it is not part of `user.ini`. (H observed; schema details should be cross-checked with `p34-media-db`.)
- About/test-mode easter egg `0x4ff220` (near `"Test mode turn on/off"` strings at `0x959fdc`/`0x95a000`): after an event counter reaches 10, optionally runs `system("cp /data/usrlocal_media.db /mnt/sd_0/")` (`0x4ff304`). This is the only observed copy of the media DB to SD.

### 5.4 Other write paths / reset triggers

- **Firmware-update / recovery reboot**: `0x46c580` does `system("sync")`, sleep 1000 ms via `0x468420`, then `system("echo recovery > /proc/jz/reset/reset")` (`0x936594`). Before that it calls setter **ID60(1)** (`0x46c5a4`) so the break-point-resume flag is set while rebooting into recovery/update. (H)
- **Clean exit**: `0x422b20` sets ID60 = 1 directly, saves `/data/user.ini`, frees it, and saves `/data/eq.ini` (H). `hiby_player.sh` runs `hiby_player` then `sleep 1; reboot`; the wrapper's reboot means a killed player may not run the clean-exit save path (all setter changes are already saved synchronously, but `/data/eq.ini` only updates on this clean-exit path).
- **No other writers to `/data/user.ini`** were found (only `0x422900`; callers are setters, migration, init, shutdown). `/data/eq.ini` writers are `0x4db680` only (called from `0x422b20`). `/usr/resource/region` writer is setter ID5 only.
- **Language file path**: language UI writes `/usr/resource/region` on rootfs (remounted rw by rcS per `docs/research/firmware.md`), so changing language writes rootfs, not only `/data`.

## 6. Observed / inferred / open questions

**Observed (H)**
- Binary path `/data/user.ini`, size 0x738, magic 0x0133f022, marker 0xff, build-date field `0x284`, default table `0x423da0`, synchronous full save on every setter, non-atomic `wb` write, load fallback.
- Getter/setter jump tables `0x92ae44`/`0x92ac88` 111 entries; invalid IDs 1,25,28,65(getter has ptr, setter invalid),79; setter ID80 falls through into 81.
- `/data/eq.ini` 0xff+400 bytes, `/data/mseb_list` count+0xac records, `/usr/resource/region` text write.
- Factory reset writes via `system("echo recovery_all|recovery_data > /data/recovery_all")` + `reboot`; S39/recovery_all.sh wipe rules and `usrlocal_media.db` exception.
- DB migrate `0x4229a0` + main order 0x476f88/0x476fa8/0x476ffc/0x476de4; OTA recovery reboot `0x46c580`.

**Inferred / medium confidence**
- Names for ID3 (language/layout flag), ID24/57/58/63/64/65/66 (EQ/MSEB mapping), ID36/37 (Bluetooth subfeatures), ID45 (output/line-out selection), ID47 (HiByLink), ID60 (breakpoint valid/resume gate), ID68/69/61/95 (system toggles), ID73/89 (pedometer), ID88 (online module), ID96 (list-cover flag), ID99/101 (speed pair), ID105-109 (Darwin/hm100 leftovers).
- `eq.ini` payload is 10 blocks ×10 floats tied to user.ini ID24/58; block semantics not fully decoded.
- `/data/user.ini` offset `0x12c..0x22f` (second 260-byte slot) purpose unknown.

**Open questions / not proven**
1. Exact user-visible names and enum values for IDs 2,22,23,29,36,37,38,40,42,43,49,54-56,66,70,77,78,82,85,90,91,92,94,97,103,104,107-109. Many have no constant-ID UI call; they may be legacy/other-model fields or reached through dynamic IDs/wrappers.
2. Conflict at ID70 vs ID95: refresh function for `sys_settings_iv_usb_current_limit` reads ID70 (`0x4bf104` for that branch), while the system-settings toggle handler at index8 toggles ID95 and ID95's getter logs `sys->dac_charge_disable`. Whether these are two different charge/USB-current flags or a UI miswire requires tracing the actual menu list order (likely an extra `dac_charge_disable` item inserted before `lock_key`).
3. ID80 setter has an apparent fall-through copying also the 260-byte custom-theme string (`case 0x50` into `0x51`); verify whether the source had an intentional packed struct or missing `break`.
4. Whether `/data/eq.ini` is written anywhere else (e.g., crash path) — only `0x4db680` from `0x422b20` found.
5. Exact language code table/semantics: ID5 setter writes only `zh-cmn-Hans` vs `en` to `/usr/resource/region`, while UI language table `0x92b014` has 12 entries; some language state may also rely on resource folders/defaults. Verify on device by changing language and inspecting `/usr/resource/region` + `/data/user.ini`.
6. `recovery_all.sh` deletes `/data/user.ini` in both reset modes; any hidden recovery/backup copy of settings (none found in rootfs) was not observed.

# ui2-r11-fake — round 11 fake provider: iPod sort order + 312 cover art

Owner: `ui2-r11-fake`. Files written (only these + this report):

- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data.h` (one comment update + inline fake test hook)
- `app/halo/port/ui/halo_ui_data_core.cpp` (one authorized S6 line:
  `kOptBtCodec[0]` `"Auto"` -> `"Automatic"`; audit safe fix S6)
- `app/halo/port/reports/ui2-r11-fake.md`

No edits to `app/core`, other UI modules (`ui2_app/widgets/screens*/now`),
hosttest, Halo/vendor, build.sh, assets/ui2 or docs/ui2. The only core-adapter
edit is the authorized one-line S6 option text change in section 4 below. No
commits, pushes, device or adb.

Labels: **verified** = ran on this host; **observed** = read in source; **not
run** = not tested on the player.

## 1. Sort order and letter rows (core parity)

**Observed** in `app/core/library/lib_text.c` and `lib_index.c` (HEAD `aa6199e`)
and ported into the fake anonymous namespace:

- `lib_utf8_next` -> `utf8_next_cp`
- `lib_fold` -> `fold_cp` (same U+00C0..U+017F accent table with the two
  embedded NULs, Greek/Cyrillic folding incl. `ё` as `е`, full-width forms,
  U+3000)
- `lib_natcmp` -> `natcmp_folded` (leading zeros skipped, digit count first,
  folded codepoint compare, raw `strcmp` tie-break for names that fold alike)
- `lib_letter` -> `letter_for` (first UTF-8 codepoint folded; `a..z` -> `A..Z`,
  everything else -> `'#'`)
- `cmp_title` / `cmp_names`: `la = letter == '#'`, `lb = letter == '#'`; if
  they differ return `la - lb`, otherwise `lib_natcmp` (then idx/id tie-break).
  So A-Z blocks come first, the `'#'` block (digits, Cyrillic, CJK, punctuation)
  comes last.
- `HUI_SORT_NAME_DOWN` keeps the old exact-reverse comparator (`-c`), matching
  core's descending path (`CMP(b->rank, a->rank)` / `-d` in `cmp_group`): `'#'`
  block first, then Z..A.
- `HUI_SORT_ADDED` / `HUI_SORT_ADDED_DOWN` untouched.

`row_for_track` / `row_for_entry` (songs, albums, artists, album artists,
genres, folders, playlists) already call `letter_for`; now accented Latin rows
get the folded letter (e.g. `Éclair` -> `'E'`, `Ångström` -> `'A'`) and
digits/Cyrillic/CJK/punctuation rows get `'#'`.

`hui_list_letter` now compares the folded row title letter directly, matching
core `lib_list_letter` (`lib_letter(t) == letter`): only exact `'A'..'Z'` and
`'#'` match; lowercase or other bytes return `-1` (the old fake lowercased and
mapped all non-letters to `'#'`, which diverged from core).

## 2. Fake-only sort test library hook

Declared in `halo_ui_data.h` as a header-only inline wrapper (no new exported
symbol, so fake/core object symbol parity stays exact; core adapter is a no-op
through existing `hui_fake_set_large_library`):

```c
static inline void hui_fake_set_sort_test_tracks(int on) {
  hui_fake_set_large_library(on ? -1 : 0, 0);
}
```

Implementation: `hui_fake_set_large_library(-1, 0)` sets fake `g_lib_mode = 3`;
`build_sort_test_library()` fills 18 fixed tracks whose title = artist = album,
so Songs, Artists and Albums all exercise the same sort/letter checks. `on=0`
(or `hui_fake_set_large_library(0, 0)`) restores the default seeded 56-track
library and counts exactly. The mode persists across `hui_init()` like the
other fake library controls. Default 56-track library/counts/tests are
unchanged unless the hook is called.

Fixed titles (`kN = 18`) and ascending order (checked identical to a reference
built from core `lib_text.c` `lib_letter`/`lib_natcmp`):

```text
 0 A Aerial
 1 A Ångström
 2 A APPLE
 3 A Apple
 4 A apple
 5 E eclair
 6 E Éclair
 7 Z Zebra
 8 # !Bang
 9 # (Intro)
10 # 1 One
11 # 01 Zero
12 # 2 Track
13 # 10 Track
14 # 100 Hundred
15 # Дом
16 # Яблоко
17 # 月光
```

Expected checks: top row letter `'A'`; bottom row letter `'#'`;
`hui_list_letter(list, 'A') == 0`, `'E' == 5`, `'Z' == 7`, `'#' == 8`,
`'B' == -1`, lowercase `'a' == -1`; descending reverse order with row 0
`月光` (`'#'`), `hui_list_letter('#') == 0`, `hui_list_letter('A') == 13`, last
row `Aerial` (`'A'`). After reset: 56 tracks, top `Aerial Lines` (`'A'`), last
`Zebra Skies` (`'Z'`), `hui_list_letter('#') == -1`.

## 3. Cover art 312 in the fake

- `art_px_valid` accepts `64, 120, 240, 312, 360`.
- Added fake-only cache `g_art312_buf[1][312*312]` (1 slot, matching 360),
  `g_art312_id[1]`, `g_art312_hint`; wired into `art_cache_lookup`,
  `art_cache_get`, `fake_art` immediate switch, `reset_art_cache`, and
  `hui_fake_set_art_unavailable(1)` clearing of cached ids.
- Pending/event path is generic by `px`: delayed `hui_art(art, 312)` returns
  NULL and schedules; repeat requests keep one pending entry; on the due
  `hui_tick` `process_due` clears pending before filling cache and pushing
  `HUI_EV_ART id=art value=312`. Immediate delay-0 returns pixels at once with
  no pending and no event. Unavailable returns NULL, pending 0, no event.
- `hui_fake_art_requests()` keeps existing semantics and counts valid 312
  `hui_art(art, 312)` calls like every other size (including cached/pending/
  unavailable calls); invalid art or px are not counted. `hui_fake_reset_stats`
  and `hui_init` reset to 0.
- Memory is fake-only (`#if !HALO_UI_DATA_CORE_ADAPTER`): host object `__DATA`
  grows by **194,848 B** (2,171,267 vs 1,976,419 B at HEAD) for the 194,688 B
  312 buffer plus ids/hint/alignment. Core adapter has no pixel cache and was
  not edited (`art_px_valid` already allowed 312 from commit `5a85876`).

## 4. Round 11 audit safe fix S6: Bluetooth Sound Quality option 0

**Observed** in audit `app/halo/port/reports/ui2-r11-audit.md` section 6 S6:
both providers declared `kOptBtCodec[5] = {"Auto", "SBC", "AAC", "LDAC",
"UAT"}`, while UI2-SPEC §10 says `Automatic, SBC, AAC, LDAC, UAT`. Changed
option 0 in **both** providers to `"Automatic"`:

- `halo_ui_data_fake.cpp` `kOptBtCodec`
- `halo_ui_data_core.cpp` `kOptBtCodec` (authorized one-line core-adapter edit)

Parity/count/lengths unchanged (5 options, same order, same indices/default
0, key `bt_codec`, label `Bluetooth codec`). `bt_codec_quality()` in
`ui2_screens_settings.cpp` remains valid for stored values/keys: its
`strcmp(o, "Auto")` branch simply no longer matches option 0 and it falls to
`copy_str(out, n, o)` which yields `"Automatic"`; the explicit fallback also
returns `"Automatic"`, and LDAC/other option handling is unchanged. Verified
with the bold20 row font used by choice rows (`UI2_TS_ROW`) that `"Automatic"`
is **101 px** wide (old `"Auto"` 47 px; widest codec option 101 px), fitting
the 292 px choice-page `END_CHECK` title width (title x=20 + 292 px).

## 5. Verification

**Verified on this host (strict `-Wall -Wextra -Wpedantic -Wno-unknown-pragmas`):**

```text
c++ -std=gnu++17 -O2 ... -c halo_ui_data_fake.cpp       -> rc=0, 0 warnings (131,936 B)
c++ ... -DHALO_UI_DATA_CORE_ADAPTER -I app/core/include
  -c halo_ui_data_core.cpp                              -> rc=0, 0 warnings (36,864 B)
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static ...
  fake -> rc=0, 0 warnings (329,100 B); core -> rc=0, 0 warnings (127,184 B)
cc -std=gnu11 -Wall -Wextra -Wpedantic -c (header include) -> rc=0 (inline C hook OK)
```

S6 option-text/parity harness: **17 checks, 0 fails** on fake (exact five
option strings, option_count 5, key/label/kind/range/default, stored value
set/get at index 3 and back to 0, bold20 widths `Automatic`=101 px /
`Auto`=47 px / widest option=101 px <= 292 px). Core dead-strip harness also
confirmed `option0='Automatic'`, `option_count=5`, 0 fails; host `hui_*`
symbol parity still **93 = 93**.

- Temp host harness linked only with `halo_ui_data_fake.o`: **143 checks, 0
  fails**, covering exact ascending/descending order (Songs, Artists, Albums),
  row letters at both ends, `hui_list_letter` A/E/Z/#/-1/lowercase/invalid,
  persistence across `hui_init`, restore to default 56 tracks, empty/large
  library controls still working, 312 immediate/cached/pending/delayed/tick
  event value 312/unavailable clear+regenerate, other sizes still working,
  invalid px not counted, and art request counts.
- Reference order comparison: small C program compiled with core `lib_text.c` +
  `lib_tables.c` produced the identical 18-title ascending order/letters.
- Symbol parity: host `hui_*` exports **93 = 93**, `diff` empty (new header hook
  is inline and emits no extra exported symbol; core adapter no-op works).
- `HIBY_BUILD_DIR=<tmp> app/halo/port/build.sh host --compile-only` -> rc=0,
  29 sources (only pre-existing vendor `HALO_INLINE` macro warning).
- `HIBY_BUILD_DIR=<tmp> HIBY_CORE=1 app/halo/port/build.sh host --compile-only`
  -> rc=0, 28 sources (same pre-existing vendor warning).

**Gaps / not run:**

- Not tested on the device or with the full hosttest/UI render (hosttest owner
  is adding round 11 checks; UI files `ui2_app.cpp` / `ui2_screens_now.cpp` were
  being edited concurrently by other agents and were not modified here).
- The sort test hook is a fixed built-in 18-title set (covers the requested
  digits/Cyrillic/CJK/accented Latin/duplicate case/punctuation/natural numbers),
  not a caller-supplied arbitrary title array. It is implemented through the
  existing `hui_fake_set_large_library(-1, 0)` sentinel to keep fake/core
  symbol parity without editing the core adapter.
- Fake 312 cache has one slot (same as 360): requesting a second 312 art
  overwrites the previous fake buffer pointer; `ui2_cover_get` copies pixels
  into the app cache, so UI use is unaffected. Two simultaneous 312 pending
  events can both be emitted but the fake buffer holds the last due art.
- Core mode was compile-checked only, not linked/run with `libcore.a`.

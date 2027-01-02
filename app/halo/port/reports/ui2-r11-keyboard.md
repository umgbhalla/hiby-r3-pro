# ui2-r11-keyboard — round 11 keyboard addendum (claude #889/#890)

Owner: `ui2-r11-keyboard` (subagent). Files changed (only these + this report):

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_app.h`
- `app/halo/port/reports/ui2-r11-keyboard.md` (this report)

Existing uncommitted round-11 work in `ui2_app.cpp`/`ui2_app.h` from
`ui2-r11-app` (80 ms blank-page wait, 2 s toast, speed-based back swipe) is
untouched. No edits to `ui2_screens_settings.cpp`, library, data/core/vendor,
hosttest, build.sh, assets-ui2 or docs-ui2. The settings addendum is owned by
`ui2-r11-keyboard-settings`; API contract was coordinated on trochia #893/#896
and their report is `ui2-r11-keyboard-settings.md`. No commit/push, no
device/adb, no real network names or passwords. Labels below: **measured** = ran
host harness/build; **observed** = read in source; **not run** = not exercised.

## 1. What changed

### (a) Lowercase labels, SHIFT lit while latched, one-shot semantics

- `g_kb` (`ui2_app.cpp:79`) is now `{ int page; bool shift; }`; page 0 letters,
  1 digits/symbols (123), 2 symbols (#+=). `shift` only exists on page 0.
- On page 0 letter keys draw lowercase (`a`–`z`) while Shift is off and
  uppercase (`A`–`Z`) only while Shift is on (`draw_keyboard` KB_KIND_KEY).
- SHIFT uses `key_slate` normally and `key_slate_down` (blue) while pressed or
  while `g_kb.shift` is latched, so it stays lit after the finger lifts and
  only turns off after typing a letter or changing page.
- `kb_activate` keeps one-shot shift: letter typed with shift is uppercase, then
  `g_kb.shift=false`; without shift it is lowercase. Shift key toggle (code 200)
  and hit geometry are unchanged. Only letters clear shift; symbols/space/
  erase do not.

### (b) Canonical 3-page layout, no key overlaps

One table function `kb_layout_page(page, out, max)` (`ui2_app.cpp:2327`) is used
by drawing, touch hit testing (`kb_hit_page`), and all test hooks. There is no
second geometry copy.

| Page | Bottom-left label | Rows (y=280, 330, 380, 430; h=46) |
|---|---|---|
| 0 letters | `123` (tap -> 1) | 280 x1 `QWERTYUIOP` (10, pitch36 w34); 330 x19 `ASDFGHJKL` (9); 380 x55 `ZXCVBNM` (7) + Shift x1 w50 + Erase x309 w50; 430 page x1 w70, space x73 w192, Done x267 w92 |
| 1 123 | `#+=` (tap -> 2) | 280 x1 `1234567890` (10); 330 x1 `!@#$%^&*()` (10); 380 x1 `-_+=.,:;` (8, ends x287) + Erase x309 w50; 430/header same |
| 2 #+= | `ABC` (tap -> 0) | 280 x1 `?/\'"<>[]{` (10); 330 x1 ``}|~`-_+=.,`` (10); 380 x1 `:;@#!$%&` (8, ends x287) + Erase x309 w50; 430/header same |

- Every page also has Cancel x262 y39 w92 h40 (code 205), no overlap with field
  x6 y37 w250 h42 or the top bar; all rows leave 4 px vertical gaps; letters row
  380 ends x305 with 4 px to Shift/Erase gaps; symbol row 380 ends x287 with
  21 px clear of Erase x309. All 10 digits, A–Z and all 32 ASCII punctuation
  marks are reachable (page 1 has `!@#$%^&*()_-+=.,:;` including `@ . :`).
- `kb_activate` code 202 cycles pages 0->1->2->0 and clears `shift`. Erase 201,
  space 203, Done 204, Cancel 205 unchanged semantics.
- Labels measured on host: `123` 29 px, `#+=` 34 px, `ABC` 37 px (all inside the
  62 px page-key text width), `space` 52 px (inside 180 px).

### (c)/(d) Non-search icon, heading, hint; Search unchanged

- New `Ui2App` fields `kb_icon[24]`, `kb_heading[64]`, `kb_hint[128]`
  (`ui2_app.h:118-120`), reset on `ui2_keyboard_open` and `ui2_keyboard_close`
  and in `reset_home_state`.
- New public APIs (`ui2_app.h:271-272`, `ui2_app.cpp:781-803`), callable after
  `ui2_keyboard_open`:
  - `void ui2_keyboard_set_icon(Ui2App &app, const char *icon_name);` (`""`/NULL
    clears; settings passes `"sign_lock"`).
  - `void ui2_keyboard_set_heading(Ui2App &app, const char *heading, const char *hint);`
    (`""`/NULL clears each; empty heading falls back to `app.kb_title`).
  - Setters only mark dirty when the value changes.
- `draw_keyboard` header (`ui2_app.cpp:2439`):
  - Search page (`top->screen == UI2_SCR_SEARCH`): always `sign_find` at (16,45),
    field text x46 max196, live results/white behavior untouched; icon/heading/
    hint setters are ignored pixel-for-pixel.
  - Non-search: field icon is `app.kb_icon` when set (`sign_lock` renders at
    16,45), otherwise NO icon (playlist rename no longer shows a magnifier).
    Field text/placeholder starts x18 max224 with no icon and x46 max196 with
    icon; cursor clamp unchanged. Placeholder still uses `app.kb_title`.
  - Non-search white area y84..275: if heading or hint is present, heading is
    `UI2_TS_ROW` bold20 centered x180 max_w 320 baseline 172 and hint is
    `UI2_TS_SUB` regular17 centered x180 max_w 320 baseline 204; a single line
    (heading only or hint only) is baseline 190. Band-guarded for y84..275
    before the `by1 < 276` keyboard early-out. Long text ellipsizes inside the
    320 px column (20..339), no clipping.
- Top bar still comes from `draw_page_bar` using `page.title` (settings sets it
  to the network name while the password keyboard is open); app does not
  overwrite it.

## 2. Test hooks (documented in `ui2_app.h:354-374`)

```c
int ui2_app_test_keyboard_page_count(void);                 // 3
int ui2_app_test_keyboard_page(void);                       // current 0..2
int ui2_app_test_keyboard_rects(int page, int *x, int *y,
                                int *w, int *h, int *code, int max);
int ui2_app_test_keyboard_key_at(int page, float x, float y);
```

- `rects()` returns total keys on page (0 invalid page; page 0 = 32 keys,
  pages 1/2 = 33 keys, including Cancel, Shift, Erase, page key, space, Done),
  filling up to `max` entries (use max >= 40). Rectangles are drawn clickable
  key bounds (x..x+w-1, y..y+h-1), same values hit testing uses.
- `key_at()` returns the key code at (x,y) using that page's layout (same
  function as touch testing), or -1.
- Codes: 0..127 raw ASCII key (`A`–`Z` uppercase codes; typed lowercase unless
  Shift is latched), 200 SHIFT, 201 erase, 202 page cycle, 203 space, 204 Done,
  205 Cancel. Codes are unique within each page.

## 3. Verification (measured unless stated)

- **Strict host compile** (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic
  -Wno-unknown-pragmas -Wno-ignored-pragmas -DHALO_BOARD_HIBY -DHALO_R3PRO`
  on `ui2_app.cpp`): rc=0, 0 warnings (object 189,640 B).
- **Strict MIPS compile** (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same strict flags): rc=0, 0 warnings (object
  473,728 B).
- **Local compile-only all sources** (`build.sh host --compile-only` and
  `mips --compile-only`): 29+29 rc=0, only pre-existing vendor `HALO_INLINE`
  macro warning.
- **Temporary host harness** (outside repo, linked staged host objects +
  `halo_hiby` without main): **1112 checks, 0 fails**, 843 frames:
  - Geometry all 3 pages: counts 32/33/33; every key in 0..359 x 0..479; no
    pairwise overlaps; no key in header/white area except Cancel; Cancel clear
    of field; all row-380 symbol keys end <=287 and erase/shift exact; center,
    top-left and bottom-right of every rect hit same code via `key_at`;
    every code unique per page; all 32 punctuation + digits + letters present.
  - Labels/typing: shift-off key A ink x31..39 y348..358 n=45 vs shift-on
    x30..41 y344..358 n=71; shift key lit diff=1702 px, sample RGB565
    on=0x0b19 off=0x4acd; shift stays lit over idle, turns off after letter,
    next letter lowercase (`harAb`); page cycle 0->1->2->0 clears shift; every
    of the 32 punctuation chars typed on its page matched exact string;
    `@ . : - _ + =` on page 123; erase/space/Done callback correct; Cancel
    closes without callback.
  - Page-key label ink bbox on page0/1/2: x23..49, x19..50, x18..53 (all
    inside key x1..70).
  - Search: `sign_find` ink 42 px; set_icon/set_heading changed 0 px; live
    typing 'h' changed results region >400 px; Cancel closed.
  - Non-search: no-icon field dark pixels 0, placeholder ink starts x17..18;
    `sign_lock` ink 88 px, placeholder starts x47; heading+hint ink 930 px,
    bbox x119..241 y156..206; long heading/hint stayed inside x20..339; empty
    heading falls back to `kb_title`.
  - Damage/idle: each keyboard page and Search after settle -> 12 idle frames
    0 dirty bands and 0 pixel change; `halo_damage_all()` full redraw parity
    diff 0 on all pages and Search.
- **Settings integration** (observed in `ui2-r11-keyboard-settings` report):
  settings calls the APIs exactly as above; its measured Wi-Fi password state
  shows lock icon, heading "Attic" and hint "Enter the Wi-Fi password" with
  full-redraw parity 0 and idle 0, and restores Wi-Fi title/icon/heading/hint on
  Done/Cancel/back/leave.
- **Not run**: full `hosttest` suite (hosttest owner updating concurrently),
  `HIBY_CORE=1`, full MIPS link, smoke, device/adb, on-device timing.

## 4. Hosttest contract / notes (sent trochia #895)

- Existing check `check_search_and_keyboard` (~hosttest.cpp:4336-4345) taps the
  bottom-left key twice then Shift, assuming 2-state toggle. With the required
  3-page cycle two taps from letters land on page 2 (#+=) and `tap(25,403)` at
  x25,y403 is the row-380 `:` key, not Shift. Update it to tap page key a
  third time (or tap once to 123 then cycle 2 more) before Shift; or use the new
  rect/key_at hooks. All old key-tap centers (letters rows y305/355/405, shift
  25,403, erase 334,403, page 36,453, space 169,453, Done 313,443, Cancel
  308,59) still hit the same keys. The old check `search results query "har "`
  stays valid once cycle taps are fixed.
- Suggested addendum checks using `ui2_app_test_keyboard_rects`: overlap-free
  page0/1/2, key-at centers, bounds, page cycle, lowercase/uppercase label inks,
  shift lit blue while latched, search magnifier present, non-search no
  magnifier / lock with `sign_lock`, heading/hint in y84..275, damage/idle.
- Docs not edited per ownership: UI2-SPEC/NANO7-SCREENS old uppercase keyboard
  template text is now stale for our keyboard; spec owner can update section 16
  / template 'keyboard' if desired. No real network names/passwords used
  (fixtures use existing fake seed name "Attic" only).

# Proposal notes — halo-lists-nav-roll (proposal, unbuilt)

Companion to `docs/halo-port/lists-nav-roll.md` (item 4). Static notes only, not compiled or
tested. Nothing here modifies `~/hub/PopkaStudio` or existing repo code.

## Files to compile for HiBy (360x480 portrait rect, no HALO_ROUND)

From `~/hub/PopkaStudio/lib/Halo/src` (read-only reference):
- `halo_list.cpp` — HaloList (Wear-OS card list)
- `halo_roll.cpp` — HaloRoll (rolling digits/text)
- `halo_nav.cpp` — HaloNav (screen stack, rect shared-axis transitions, optional face sheet)
- plus the rest of Halo core: `halo_draw.cpp`, `halo_ui.cpp`, assets, and the board/port file.
- `halo_ui.cpp` also implements the legacy `HaloPager` (`halo_ui.cpp:594-642`) — available on rect,
  but un-used by PopkaWatch firmware; optional minimal page dots if needed.

Do **not** compile:
- `firmware/PopkaWatch/ui.h`, `upager.h` — whole files inside `#ifdef HALO_ROUND` and depend on
  PopkaWatch sketch globals/fonts (`GL_ITEM_W`, `GL_HEAD_H`, `nav_scr`/`nav_stub`/`NAV_LEVELS`,
  `fc_time`, `gl_*`, `DP`).
- round-only screens (`shade_round.h`, `muapp.h`, `sysset.h`, `radioapp.h`, ...).

## Suggested HiBy board/passport (to be confirmed by synthesis item 11)

```c
// board.h shape only
#define HALO_W 360
#define HALO_H 480
#define HALO_PX(c) ...          // RGB565 stored as uint16; port draws 565 and converts to XRGB8888 fb
#define HALO_COMPACT 1          // small rectangle constants (gallery_rect.h:43-65)
// HALO_ROUND intentionally undefined
```
`HALO_ROWS 16`, `HALO_BANDS 30`, `HALO_HOT`, `HALO_TLS` come from `halo_board.h:24-32`.

## Port-side symbols the kit needs (beyond core Halo)

- `hb` (`HaloBand`) set per band by frame loop; `halo_row(y)`; `halo_hits(...)`.
- `halo_damage(int/float/all)`, `halo_subpixel`, `halo_heavy`.
- `halo_finger_update` (in `halo_ui.cpp`) needs:
  - `halo_touch_samples(out, max)` — real evdev GT9XX samples, last 8 newest-first, x/y in Halo
    logical 360x480 coordinates, `t_us` monotonic. Flips `x'=360-x, y'=480-y` as stock player does
    (verify against the port's 180° fb rotation; `docs/re/p33-touch-input.md`).
  - `hf_finger_t` — engine's time at which finger position is sampled for the upcoming frame.
  - `halo_display_is_on()`, `halo_ms()`, `halo_us()`.
  - `halo_command` (at least `back`, `face`, `upcheck`, artificial finger commands can be stubs).
- `xPortGetCoreID()` / `esp_cpu_get_cycle_count()` used in `halo_ui.cpp` for item clip/profiler;
  shim to a TLS core id (0/1) and a cycle counter or compile-time stubs.
- `HALO_HOT`/`IRAM_ATTR` (no-op on Linux), `HALO_TLS` (`__thread`), `min/max/constrain/strlcpy`
  shims.

## Minimal music-player UI wiring (unbuilt sketch)

- `setup()`: `halo_nav_begin({nullptr, home_update, home_layout, home_draw})` (no face needed for
  a pure player; or `halo_nav_face(face, ...)` if a clock is wanted).
- Home = root screen (library/queue). Use `HaloList`:
  - Option A (rect-proven, cheapest): one tall page item
    `halo_list_init(l, &page_h, 1, 0, HALO_H, false)`; draw rows at `row_y + l.scroll`;
    hit-test against `row_y + l.scroll`; `parse_progress/visible` for a right-edge scrollbar
    (matches `gallery_rect.h:248-274,373-388`).
  - Option B (per-item fx): heights array; draw each row from `l.fx[i]` (`top`, `s`, `a_bg`,
    `a_c`); use `halo_list_hit`; radius/pill per row. Rows shrink/fade near top/bottom unless
    `l.edge` raised; on rect set `l.width = 0` to avoid circle-chord clamp.
- Open now-playing / settings over the home with `halo_nav_open({...})` (rect shared axis X,
  0.30 s / 30 px). Avoid `halo_nav_open_from` unless its per-frame `halo_damage_all()` full-screen
  cost is measured acceptable on HiBy (full-screen ~11 fps measured).
- Swipe-back = left-edge drag (default 60 px zone, 280 px travel, 1/3 or 700 px/s). Optionally
  enable bottom-edge dismissal via `HaloScreen.home = HALO_HOME_UP/BOTH` and
  `halo_nav_bottom_back(true)`; left edge is already the default back.
- Time/track clock: `HaloRoll` (`halo_roll_init`, `halo_roll_set`, `halo_roll_update`,
  `halo_roll_layout` in layout with `HaloView`, `halo_roll_draw`).

## Performance watch list (must be measured on device)

1. Full-page/row scroll damage: list rows move every frame → item old+new boxes ≈ whole viewport;
   compare fps against measured fullscreen 11.2 fps vs partial 40.5 fps
   (`docs/design/MEASURED-DISPLAY.md`). Consider single-tall-item list, smaller row height/margins,
   or a port-side optimization if needed.
2. Shared-axis nav open/back + settle frame (`halo_damage_all` at end, `halo_nav.cpp:839`).
3. `halo_nav_open_from` grow: `halo_damage_all()` every frame (`halo_nav.cpp:804`).
4. `halo_subpixel` fractional-y text during motion/roll (`halo_nav.cpp:819`, `halo_roll.cpp:178`).
5. Touch feel with GT9XX ~30 ms debounce vs Halo's 60 ms velocity window / `hf_finger_t`
   interpolation (see `docs/halo-port/lists-nav-roll.md` §8.5).

## If a rect page/rows kit is wanted

The round `ui.h`/`upager.h` designs are useful as *patterns*, not code:
- `UiRow`/`UiPage` builders and `ui_update` tap dispatch can be re-expressed against `HaloList`
  and `HaloItem` on 360×480 using rect margins, normal pills (no `HI_EDGE` circle-bottom button),
  right-edge scrollbar instead of rim arcs, and no page dots on the rim (or simple horizontal dots
  at bottom). This should be a separate proposal, not a core change.

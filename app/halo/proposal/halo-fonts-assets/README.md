# Proposal notes — Halo fonts/assets for HiBy R3 Pro (unbuilt)

Status: **proposal, not built, not run on device.** Static analysis result is in
`docs/halo-port/fonts-assets.md`. Work item 10 (`halo-fonts-assets`).

## What this directory contains

- `halo.conf` — proposed compact-rectangle font manifest for 360×480 HiBy, using the same
  `gl_*` extern names and compact sizes produced by `studio.py`/`tools/halo_assets.py`
  (see `build/PopkaStudio/engine-wt32sc01p/rect/assets/halo.conf`).

No generated `halo_assets.cpp/.h` are committed: the proposal is unbuilt and PopkaStudio is
read-only.

## Generating assets for the HiBy build (when claude implements the port)

`tools/halo_assets.py` is host-side Python (numpy + Pillow; optional fontTools) that compiles
`assets/halo.conf` → `src/halo_assets.h` + `src/halo_assets.cpp`. It does **not** run on device.

Important: running the PopkaStudio copy unmodified writes previews into
`~/hub/PopkaStudio/build/halo_assets/<sketch>/` (`halo_assets.py:391-392`) and may download fonts
into `~/hub/PopkaStudio/tools/fonts/` (`halo_assets.py:122-131`). For HiBy, copy `halo_assets.py`
(and `tools/fonts/` needed: `GoogleSansFlex.ttf`, `fa-solid-900.ttf`, `Nunito.ttf` + their OFL
texts) into a tools dir we own, or patch `ROOT`/preview path, then run from there:

```sh
# in our repo / private temp copy, NEVER writing into ~/hub/PopkaStudio
python3 -I tools/halo_assets.py <sketch_dir>       # <sketch_dir>/assets/halo.conf
```

Put the proposed `halo.conf` at `<sketch_dir>/assets/halo.conf` and copy the generated
`halo_assets.{h,cpp}` into the HiBy port source tree. (If the HiBy build uses a shell/Python-less
rootfs, these files are compiled into the static binary; no runtime parsing.)

## Byte order contract

Choose one pair and keep it consistent:

- Recommended for HiBy (XRGB8888 fb): `board.h` `HALO_PX(c) ((uint16_t)(c))` (identity) and run
  `halo_assets.py` with `HALO_PX_LE=1` (same as `s3_lcd4b` + `boards/lcd4b/board.json "px":"le"`).
- Alternative: `HALO_PX(c) __builtin_bswap16(c)` (WT32/AMOLED style) and do **not** set
  `HALO_PX_LE`.

Masks/fonts are byte arrays and need no swap. Images (`image` lines, e.g. weather icons) do.
For a music-only HiBy build there are no `image` lines in this proposal's conf, so no PNG assets
are needed; add `image` lines only if weather/illustrations are kept.

## Size notes (measured from WT32 compact generated assets)

- Full compact engine font block (all rect apps incl. Video/Pomodoro/Shade): **672 KiB** data.
- Always-emitted `GALLERY_FONTS` in a studio `write_sketch` sketch: **706 KiB** (42 fonts).
- Proposed pruned set here: ~**508 KiB** with Radio (20 fonts incl. `gl_t24`) or ~**244 KiB**
  without Radio; `gl_row_lab`+`gl_row_sub` (+~100 KiB) only if the non-square Battery screen is kept.
- Generated C++ source text is ~2.3× the data bytes (decimal array literals); only `.rodata`
  matters on target.

## Caveats / open items

- `player_rect.h` has no `HALO_COMPACT` branch (only `HALO_SQUARE` and `HALO_P4_TALL` special
  cases; else 1024×600 coordinates). The Music screen layout must be added for 360×480; fonts
  in this proposal are the same ones `player.h`/`player_rect.h` reference (`gl_r_t56`,
  `gl_r_t32`, `gl_r_n24`, `gl_r_ic36`).
- `settings_rect.h` compact/non-square hint uses `gl_t24` (fixed 24 px from `GALLERY_FONTS`); kept
  here. Swap to a compact size if a HiBy fork changes it.
- Missing glyphs silently render nothing. Add characters to the relevant `font` lines, or a
  `+else=...ttf` fallback, if localized strings are needed. Google Sans Flex has no Cyrillic;
  Radio's `gl_rr_*` lines use `+else=Nunito.ttf:700` for Cyrillic. CJK needs a new fallback font
  baked in (large; deferred).
- Font OCR/rendering is done on the build host only; PopkaStudio's `gen_icons.py` weather icons
  are not needed for the music player unless weather/live cards are added.

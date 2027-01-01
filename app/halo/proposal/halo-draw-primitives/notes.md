# Proposal notes — draw-primitives (UNBUILT, proposal only)

Companion to `docs/halo-port/draw-primitives.md`. Nothing here is compiled or built.

## For the HiBy `board.h` / asset build

```cpp
// ports/hiby_r3pro/board.h (proposal)
#pragma once
#define HALO_W 360
#define HALO_H 480
#define HALO_PX(c) ((uint16_t)(c))  // little-endian RGB565 in cached band scratch, like lcd4b/p4
#define HALO_COMPACT 1
// HALO_ROWS/HALO_BANDS come from halo_board.h (16 rows, 30 bands)
// HiBy is single-core: HaloConfig.two_cores=false; xPortGetCoreID() -> 0
```

* Build image/font assets with `HALO_PX_LE=1` (studio board passport `"px": "le"`).
  Otherwise `HaloImage.px` is byte-swapped while `HALO_PX` is identity.
* Do not define `HALO_FAST_VEIL` initially: the generic 32-bit lane `fill()` path needs no
  port code and keeps the exact dither behavior of the generic Halo core. Add a MIPS
  per-channel fast veil later only if profiling shows it matters.

## Band draw + flush shape (proposal, unbuilt)

See `hiby_565_to_fb.h` for the 565→XRGB8888 + 180° rotation flush helper.

Suggested frame task per damaged band/span (rendering contract is owned by the
render-model / port-contract agents):

1. `uint16_t band_buf[HALO_ROWS * HALO_W];` (cached RAM, 4-byte aligned)
2. For each damaged band b and each span `x0..x1`:
   - `hb = { band_buf, y, rows, x0, x1, 0, HALO_W };`
   - `memset` damaged columns `x0..x1` of each row to 0 (black 565)
   - `draw()`
   - `hiby_flush_band_xrgb(band_buf, fb_words, stride_words, y, rows, x0, x1, 0x00000000 or 0xFF000000)`
3. Present via `GET_EMPTY_BUF` → write → `START_DMA` (never `SET_SLEEP`).

On first frame (and whenever the fb buffer index changes / display re-enabled), clear the
target fb buffer or redraw full screen (`halo_damage_all()`), because Halo only paints
damaged regions and relies on previous pixels elsewhere in the framebuffer.

## Performance reminder

Measured fb write bandwidth is ~8 MB/s uncached: a 40x40 span ≈ 6.4 KB ≈ 0.8 ms, full
frame 691,200 B ≈ 86 ms. Render into cached 565 scratch and flush only damaged spans.

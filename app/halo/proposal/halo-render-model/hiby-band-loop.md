# Proposal (unbuilt) — HiBy R3 Pro band/frame loop for Halo

Read-only analysis notes for work item 1 (`docs/halo-port/render-model.md`). This file is a **proposal, not built or tested**; it sketches how the observed Halo damage→band→draw→band_out contract can sit on the measured HiBy R3 Pro fb/ioctl facts.

Source contract: `docs/halo-port/render-model.md` §4, §9, §10.
Measured facts (do not re-derive here): `docs/design/MEASURED-DISPLAY.md`, `docs/design/RE-FINDINGS.md`, `docs/design/ARCHITECTURE.md`.

## Proposed single-thread frame loop

```cpp
// proposal, unbuilt. Logical Halo coordinates: 360x480, rectangle (no HALO_ROUND).
// Screen shadow: uint32_t shadow[480*360] held in fb orientation:
//   fb_index(x,y) = (H-1-y)*stride/4 + (W-1-x)   // 180 deg mapping, ARCHITECTURE.md:64/70
// Pending damage per kernel buffer index (0,1), in fb-space rects:
//   Rect pending[2][MAX_PENDING]; int pending_n[2];

static void band_out_hiby(int y, int rows, int x0, int x1, const uint16_t *buf,
                          int bx, int w) {
  // only the span rectangle is converted and written
  for (int r = 0; r < rows; r++) {
    const uint16_t *src = buf + r * w + (x0 - bx);
    for (int x = x0; x <= x1; x++) {
      uint16_t c = src[x - x0];      // memory-order 565 pixel (HALO_PX)
      // decode per item-2 convention -> R8G8B8 -> 0x00RRGGBB / XRGB8888 packing
      uint32_t px = convert_565_to_xrgb8888(c);
      shadow[fb_index(x, y + r)] = px;
    }
    union_fb_rect(pending[0], x0, y + r, x1, y + r); // or union whole band once
    union_fb_rect(pending[1], x0, y + r, x1, y + r);
  }
}

static void present_hiby(bool any_drawn) {
  if (!any_drawn) return;                 // clean frame: no GET/START_DMA
  // Block signals (and arm a timeout/alarm for leaked-index hazard, RE-FINDINGS.md:22).
  int idx = ioctl(fb, 0x80044660);        // GET_EMPTY_BUF; returns lowest free 0/1
  // Copy only pending rects from shadow into kernel buffer idx (32bpp XRGB8888).
  // Then clear pending[idx].
  copy_pending_to_fb(idx);
  ioctl(fb, 0x80044661);                  // START_DMA; arg ignored
  // Never call 0x80044620 (SET_SLEEP trap).
}

// One frame opportunity, board-style ordering (render then update) or web-style
// (update then render) — consume dmg exactly once either way.
void halo_hiby_frame_once(uint32_t now_us) {
  // 1. Apply pending brightness/power requests between frames (out-of-band, no fake damage).
  // 2. Snapshot + clear + sort:
  HaloSpans fd[HALO_BANDS];
  memcpy(fd, dmg, sizeof(fd));
  for (int b = 0; b < HALO_BANDS; b++) dmg[b].n = 0;
  for (int b = 0; b < HALO_BANDS; b++) halo_spans_sort(fd[b]);

  int bands_drawn = 0;
  static uint16_t band_buf[HALO_ROWS * HALO_W]; // scratch, 565 memory order
  for (int b = 0; b < HALO_BANDS; b++) {
    for (int sp = 0; sp < fd[b].n; sp++) {
      int x0 = max(fd[b].x0[sp] & ~1, 0);
      int x1 = min(fd[b].x1[sp] | 1, HALO_W - 1);
      if (x0 > x1) continue;
      int y = b * HALO_ROWS;
      int rows = min(HALO_ROWS, HALO_H - y);
      // web-style full-width scratch; bx=0, w=HALO_W
      hb = { band_buf, y, rows, x0, x1, 0, HALO_W };
      for (int r = 0; r < rows; r++)
        memset(band_buf + r * HALO_W + x0, 0, (x1 - x0 + 1) * 2);
      m_draw();                            // sketch draw, clipped to hb
      band_out_hiby(y, rows, x0, x1, band_buf, 0, HALO_W);
      bands_drawn++;
    }
  }
  present_hiby(bands_drawn > 0);

  // 3. Next frame state: update clock/finger/subpixel, run update(dt).
  //    Damage raised here belongs to the NEXT frame.
  halo_subpixel = false;
  m_update(dt);
}
```

## Notes / decisions left for synthesis and device tests

- **Scratch buffer layout:** web-style full-width `band_buf` is simplest and matches `halo_web.cpp:171` (`bx=0,w=HALO_W`). Packed span buffer (`bx=x0,w=width`) is smaller but must set `bx`/`w` correctly; `halo_row()` already handles both (`Halo.h:194–196`).
- **Conversion + rotation** must match the existing HiBy backend (`ARCHITECTURE.md:12,64,70–71`); `convert_565_to_xrgb8888` is a placeholder — exact byte packing is item 2/11.
- **Pending rects per kernel buffer index:** measured GET returns index 0 only (`MEASURED-DISPLAY.md:16`), but the kernel API can return 1 (`RE-FINDINGS.md:11`). Maintaining `pending[2]` (or an fb-oriented shadow + per-index rect list) keeps correctness if index 1 ever appears; otherwise a stale index-1 buffer would miss all damage written while it was not in use.
- **Single GET/START per frame**, not per band, to avoid leaking indices or exceeding one-in-flight pacing; signals blocked between GET and START, timeout guard for leaked index (`RE-FINDINGS.md:22`).
- **`dt` and cadence:** derive from actual presented frame timestamps (blocking GET ~40 Hz ceiling, `MEASURED-DISPLAY.md:9–13`), or use fixed 1/60 during bring-up. Do not assume 60 Hz. Clean frames present nothing; schedule updates via a timer or tick at the chosen rate.
- **Brightness/display on:** between frames, out-of-band (sysfs backlight per synth); never `SET_SLEEP`; no fake damage.
- **`halo_heavy()`:** initial no-op (web parity).
- **`HALO_SPANS`:** default 4 (web parity); revisit if per-span `draw()` cost on MIPS dominates.
- **Threading:** single-thread sketch loop matches web; no two-core split. If a separate frame thread is used later, preserve the `hb`/damage snapshot invariants and protect `dmg[]` like `halo_frame_common.h:17–24`.

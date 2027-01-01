# MEASURED — display, on device (fbtest, 2027-01-01)

Measured with `app/test/fbtest.c` (static mipsel, run from /tmp with the stock player SIGSTOP'd, triple-guaranteed restore; device never left asleep). Raw: device `/tmp/fbtest.json`. These REPLACE the "60 fps plausible" estimate in `docs/research/display.md` / the display design — they are measured, not inferred.

## Numbers
| metric | value | meaning |
|---|---|---|
| fb geometry | 360x480, 32bpp, stride 1440, smem 1384448 | confirmed (2 buffers of 691200) |
| **fps_dma_ceiling** | **~40.6** | present loop with NO copy (pure GET_EMPTY_BUF/START_DMA). The panel's hard refresh ceiling. |
| **fps_partial** | **~40.5** | small (40x40) damage rect per frame — keeps up with the DMA ceiling |
| **fps_fullscreen** | **~11.2** | full 360x480 redraw every frame |
| copy_full (present latency, full) | ~86 ms | dominated by the uncached fb memcpy of 691200 B => ~8 MB/s |
| present latency, partial | ~25 ms | ~= 1/40; the blocking GET wait, copy negligible |
| te_active_hz | ~30-40 | slcd_vsync (IRQ 123, "GPIO B slcd_vsync") fires once per DMA |
| **te_idle_hz** | **~0.2** | **TE does NOT free-run**; no vsync when nothing is presented |
| get_index_hist | {0: all, 1: 0} | always index 0 — single-in-flight; panel takes one DMA at a time |
| present_fails | 0 | GET/START never failed with player stopped |

## Design consequences (hard)
1. **Target 40 fps, not 60.** The SLCD->panel DMA caps ~40 Hz; no amount of buffering beats it (the panel accepts one full transfer at a time).
2. **Never full-frame redraw in an animation loop** — 11 fps. LVGL MUST run in partial/damage mode; flush only dirty rectangles. Typical UI (lists, now-playing, small widgets) reaches the 40 Hz ceiling.
3. **The enemy is fb write bandwidth (~8 MB/s, uncached).** Minimise bytes copied per frame = minimise damage area. A full 691 KB copy is 86 ms; a 40x40 rect is negligible. Full-screen transitions (slide/fade) will run ~11 fps — do them briefly, in strips, or avoid.
4. Double-buffering (using index 1) only hides copy latency behind DMA; it does not raise the 40 Hz ceiling. Worth it only if per-frame copy approaches the 25 ms DMA period.
5. TE is event-driven per DMA, so a UI that presents nothing costs nothing (panel holds its own GRAM) — idle draw cost is zero. Good for battery.

## Still open
- Is ~40 Hz the SLCD bus clock limit or a kernel pacing choice? (Could a faster SLCD clock or RGB565 fb — half the bytes — raise it? fb is XRGB8888; panel link is RGB565 per research, kernel converts.)
- Copy cost under concurrent audio+DSP load (fbtest alone can't play audio; the M3 player measures the loaded case).
- Touch protocol/rate/mapping — fbtest's input + touch-mark modes not yet exercised (next fbtest run).

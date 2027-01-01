# damage-present: flicker, tearing and the present path on the R3 Pro

Agent ui-damage-present. Static only: no device, nothing built or run. Labels: **read** = seen in source, **measured** = taken from the project's device measurements (not re-measured here), **infer** = my reasoning.

## 0. Sources and licences

| Source | Commit | Licence | Use |
|---|---|---|---|
| wlroots/wlroots (gitlab.freedesktop.org) | cfca0b33 | MIT | may copy |
| slint-ui/slint | 7fe9d64d | GPL-3.0 OR royalty-free OR commercial | ideas only |
| lvgl/lvgl | fa683383 | MIT | technique only, not a base |
| YuanhuanLiang/X1000 (Ingenic jz_fb_v13) | d0001592 | GPL-2.0 | ideas only |
| torvalds/linux drm_damage_helper.c (header glanced at only, no claim rests on it) | 4282ca89 | GPL-2.0 OR MIT | none |
| this repo: app/, docs/, vendored Halo | local | own | |

GitHub repository search hit a rate limit early; code search for the ioctl number returned only unrelated address hits. I found no public user of GET_EMPTY_BUF / START_DMA.

## 1. What the kernel does (read: docs/re/k03-te-vsync.md, static disassembly of the stock kernel)

- Two buffers; states free, held (GET), queued (START), active. phys1 = phys0 + 0xa9000 (k03 §4.1; third_party/hw/rockbox/boot_log.txt:192-194 prints size 1384448, phys0 02200000, phys1 022a9000).
- GET returns the **lowest** free index, not the other one, and sleeps while none is free (k03 §4.4).
- START ignores its argument and queues the last GET index (§4.5).
- The TE handler picks **buffer 0 first** if both are queued (§2.2). This is not a FIFO.
- If the SLCD controller is still busy at a TE edge, the handler has already marked the queued buffer active but does not start it (§2.2 step 10, §5 item 3).
- EOF frees whatever index is "active" at interrupt time (§3.4).
- FBIOPAN_DISPLAY re-queues the current buffer and ignores yoffset (§4.6). The public driver of the same family has a different pan path and no GET/START queue (https://github.com/YuanhuanLiang/X1000/blob/d0001592ba8555c8e24736eccf354108a056c4d7/kernel/drivers/video/jz_fb_v13/jz_fb.c#L1226), so the queue is vendor code and only the disassembly describes it.
- mmap sets _CACHE_CACHABLE_WA (same file, line 1765; project disassembly agrees).

## 2. Flicker / tearing bug list

| # | Bug | Where | Symptom | Status |
|---|---|---|---|---|
| B1 | Buffer 1 mapped at +691200 bytes; hardware scans it at +692224 | app/player/port/disp.c:61, app/test/fbtest.c:103, app/test/rdbg.c:140 | whenever GET returns 1, the image is displaced 1024 bytes = 256 px sideways with a row wrap, alternating with correct frames | read; not seen on device |
| B2 | Queued 1 (older) then queued 0 (newer): TE sends 0 first, then 1 | kernel; any app that STARTs again within one frame time | screen steps back to the older frame and stays there until the next present | infer from k03 §2.2 |
| B3 | TE edge while a transfer is running marks the next queued buffer active without starting it | kernel; same trigger | a frame, possibly the last one, is never shown | infer from k03 §5.3; depends on TE period vs transfer time, unmeasured |
| B4 | Two presents for one logical change (erase, present, draw, present) | earlier rdbg.c (reported on trochia #381); the version read at 22:50 composites once | visible blank frame | read; fixed in rdbg.c |
| B5 | Proposed band converter writes bands straight into an fb buffer | app/halo/proposal/halo-draw-primitives/hiby_565_to_fb.h | the other buffer never gets the change; old content reappears on alternate frames. The render-model note (hiby-band-loop.md:12-39) correctly uses a shadow plus pending[2] | read; infer |
| B6 | GET/START per band or per span (Halo's ESP32 ports send each span: halo_s3_frame.h hd_send) | any naive port | frame assembled on screen piece by piece, and B2/B3 | infer |
| B7 | Damage kept as one bounding box per buffer | disp.c:28-32, rdbg.c grow() | clock at top + progress bar at bottom = whole screen, about 86 ms (measured full copy) | read; not flicker by itself, causes stutter. rdbg's mirror compare limits the writes |
| B8 | On wake, backlight goes on before the new frame is in the panel | rdbg.c:168 | black screen lit for up to one full present | read; minor |
| B9 | Generic fbdev "vsync wait" is SET_SLEEP on this MIPS kernel | lvgl lv_linux_fbdev.c:442 (https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/drivers/display/fb/lv_linux_fbdev.c#L442) | panel suspend/resume | read; already documented in RE-FINDINGS.md |
| B10 | Panel watchdog: no TE for 500 ms resets the panel (k03 §2.5) | kernel | full blink | read; whether it ever fires here is unknown |

Tearing proper: CPU writes cannot tear while one only writes a buffer returned free by GET, because the panel has its own memory and the buffer is not being transferred. Whether the TE-started transfer itself tears against the panel scan is **unknown**.

## 3. What other systems do

- **wlroots damage ring** (MIT): repaint = current damage plus damage of every frame since this buffer was last used; unknown buffer means full repaint; more than 20 rects collapses to the extents. https://gitlab.freedesktop.org/wlroots/wlroots/-/blob/cfca0b334a9fb099f68cb9196cef082ad01e2c8d/types/wlr_damage_ring.c#L78-115
- **Slint** (GPL/commercial, idea only): buffer age 1 = reused, 2 = swapped (redraw this frame ∪ previous), anything else = full. https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/backends/linuxkms/renderer/sw.rs#L143-L147 and internal/renderers/software/lib.rs:735-743. Its software-display trait says renderers that read destination pixels should draw in normal memory and copy into write-combined/uncached mappings: .../display/swdisplay.rs:21-26.
- Slint's KMS dumb buffers get age from page-flip completion (display/swdisplay/dumbbuffer.rs:121-130). We have no completion event.
- **LVGL** direct double-buffer mode copies the previous frame's areas into the new back buffer, minus what is redrawn anyway (src/core/lv_refr.c:576 onward). That reads the front buffer; with a RAM shadow we do not need it.

"Previous ∪ current" is valid only with strict alternation. Our GET is lowest-free, so buffer 1 may sit unused for thousands of frames: keep an accumulator per index, which is a damage ring with unbounded age.

## 4. Correct algorithm for this hardware

State: cached shadow (composited frame), owed[2] (one HaloSpans per band, 30 bands), valid[2], mirror[2] (cached copy of what each fb buffer holds, optional, 691,200 B each), t_start.

```
init / wake / after suspend or suspected panel reset:  valid[0]=valid[1]=false; halo_damage_all()
fb1 = (uint8_t*)map + smem_len/2;          // 692224, from FBIOGET_FSCREENINFO; map smem_len

frame:
  update(dt); draw damaged spans into the band; convert (565->XRGB, rotate 180) into shadow
  for each drawn span: span_add(owed[0]); span_add(owed[1])
  if nothing drawn: return                   // displayed frame is already current
  // one frame in flight (v1): avoids B2 and B3
  sleep until now >= t_start + T_frame       // T_frame >= 25 ms to start; confirm on device
  block signals
  GET(idx) (idx preset to -1, alarm guard); on failure keep owed, unblock, retry later
  rows = valid[idx] ? owed[idx] : full
  for each span: compare with mirror[idx], memcpy only changed run into fb[idx], update mirror
  owed[idx] = empty; valid[idx] = true
  START(); t_start = now; unblock
  backlight on only after the first START following wake (allow one T_frame)
```

Notes.
- Every GET must be followed by START: a held buffer is lost across processes, two lost buffers hang GET (k03 §5.1).
- With v1, GET should always return 0. Buffer 1 handling stays in as a safety net.
- A timer is a heuristic. Better, if it proves out: poll the LCDC EOF interrupt count in /proc/interrupts as a completion signal.
- v2, only if copy plus DMA limits frame rate: let copy overlap the previous transfer (GET returns 1), but never START a buffer while the other is still queued or transferring.
- Rejected: permanently holding buffer 1 (GET without START) to force single-buffer blocking. It leaks a kernel buffer for the life of the boot and one more kill hangs the display.
- Do not use WAIT_IDLE (0x80044630) as completion: it only tests "controller busy", so a queued, not yet started frame looks idle (k03 §4.3).

## 5. Scroll: blit or redraw

- No hardware scroll: pan ignores yoffset (k03 §4.6). Every changed pixel must be written to the fb.
- Measured: full copy about 86 ms, about 8 MB/s (MEASURED-DISPLAY.md). Infer: a 360x400 list area is 576,000 B, about 72 ms, so at most about 14 fps if every pixel changes. A 360x16 band is 23,040 B, about 3 ms.
- memmove inside the RAM shadow only saves rendering; the fb write cost is unchanged. Never blit fb to fb.
- What reduces writes: the mirror compare plus a flat list design (text on a plain background, gaps between rows, no full-width gradients or image backgrounds under moving content). rdbg's version trims only the ends of each row (rdbg.c:93-94); splitting a row at long unchanged runs would do more for text.

## 6. Doubts about the measurements

- fbtest's interrupt counter takes the first /proc/interrupts line containing "slcd", "vsync" or "lcd" (fbtest.c:79). The LCDC EOF interrupt is named "lcdc%d" (k03 §3.1) and matches "lcd". If it is listed first, te_active_hz and te_idle_hz count DMA completions, not TE edges. That would explain "TE does not free-run", which otherwise conflicts with the 500 ms watchdog. MEASURED-DISPLAY.md names IRQ 123, so check the raw file.
- get_index_hist {0: all}: by the static queue model, a GET issued right after START should return 1 at least once. idx is preset to 0 and the hist cannot separate cases (trochia #381). Re-run with idx=-1 and log the sequence. Until then B1-B3 are code-derived, not observed.
- The mapping is cacheable write-through by name (_CACHE_CACHABLE_WA), not uncached. The 8 MB/s figure is measured, the reason is not. Test 32-byte aligned unrolled or MXU stores against memcpy.

## 7. Adopt / avoid

Adopt: smem_len/2 for buffer 1; one composite and one present per loop; per-index HaloSpans accumulators; full repaint on unknown contents; mirror compare; one frame in flight; skip present when nothing changed.

Avoid: age-2 "previous ∪ current" assumption; bounding boxes; present per band; writing Halo bands directly to fb; FBIOPAN_DISPLAY; SET_SLEEP; fb-to-fb blits; LVGL's or any generic fbdev backend.

## 8. Open questions (need the device)

1. Real TE period and transfer duration (count the two IRQs separately).
2. GET index sequence with a sentinel; does buffer 1 show correctly at +692224?
3. Does a forced back-to-back START pair reproduce B2/B3? (two solid colours, film the panel)
4. Does the transfer tear against the scan? (full-screen colour flip, high frame rate video)
5. Does dmesg ever print "reset mcu"?
6. Fastest store pattern for the fb mapping.

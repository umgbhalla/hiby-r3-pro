# MEASURED: display, on device (2027-01-01)

Measured with the FPS test in `app/test/rdbg.c` (send SIGUSR2, or start with `--bench`), running as the installed app.
This replaces the first version of this file, whose numbers (40 fps ceiling, 11 fps full screen, "uncached fb, 8 MB/s", "TE does not free-run") were wrong. See "What was wrong" below.

## Numbers
| What | Value |
|---|---|
| Panel refresh (slcd_vsync interrupts) | 59.3 Hz in the test, 61 Hz over a 3 s count; runs all the time while the panel is on |
| Transfer of one frame, refresh edge to lcdc interrupt | 8.73 ms average, 8.44 to 9.24 |
| Sending only, one frame in flight | 59.2 fps |
| Full-screen framebuffer write, musl memcpy | 58.1 ms |
| Full-screen framebuffer write, 8-word grouped stores | 8.6 ms |
| Full-screen copy in normal RAM | 4.5 ms |
| Buffer 0 / buffer 1 offset | 0 / 692224 (smem_len / 2, page aligned), NOT 691200 |

## Frame rate against area (every pixel in the area redrawn, full width)
| Area | fps before | fps now | draw | framebuffer write now |
|---|---|---|---|---|
| 6% | 59.8 | 59.9 | 0.17 ms | 0.80 ms |
| 12% | 30.1 | 59.9 | 0.35 ms | 1.41 ms |
| 25% | 30.0 | 59.9 | 0.71 ms | 2.86 ms |
| 50% | 20.0 | 59.2 | 1.42 ms | 5.83 ms |
| 71% | 15.0 | 59.3 | 2.03 ms | 8.47 ms |

"Before" = musl memcpy and no overlap between copy and transfer. "Draw" is a plain row copy, so real UI drawing costs more. Not measured with audio decoding running.

## Display module for the Halo port (`app/halo/port/hiby_display.c`, checked with `app/test/displaytest.c`)
- 400 random updates, both buffers used 200 times each, 40 frames compared with an independent reference: 0 wrong pixels.
- Worst case, all 172,800 pixels changing every frame: 59.3 fps including the test pattern (compare 2.3 ms, convert + rotate + write 7.9 ms). The first version converted every pixel before comparing and reached 47.4.

## Halo on this device (`app/test/halobench.cpp`, vendored Halo, Inter fonts, no audio running)
| Screen | fps | draw | compare | convert + write | of the 16.9 ms frame |
|---|---|---|---|---|---|
| Song list scrolling 240 px/s, whole screen redrawn | 59.2 | 2.79 ms | 1.89 ms | 3.18 ms | 47% |
| Now playing, only bar and time | 59.2 | 0.37 ms | 0.22 ms | 0.09 ms | 4% |
| Now playing with 240 px cover, whole screen redrawn | 59.5 | 3.26 ms | 2.10 ms | 0.05 ms | 32% |
| Slide from list to now playing | refresh rate while moving | 3.48 ms | 2.04 ms | 3.87 ms | 56% |

The port's four Halo patches (arc edge, UTF-8, light text gamma, damage gaps) change these by at most 0.15 ms. "Slide" averages frames where nothing moved, so its raw rate is not a frame rate.

## Rules for any code that presents
1. Map smem_len bytes. Buffer 1 is at smem_len / 2. With 691200 every buffer-1 frame shows shifted by 256 pixels: that was the visible flicker.
2. Write the framebuffer in whole 32-byte groups (8 loads, then 8 stores). Do not use memcpy on it.
3. Copy the next frame while the previous one is being sent, but call START_DMA only after that transfer has finished (lcdc interrupt count). The kernel queue is not a FIFO.
4. Keep owed damage per buffer: GET_EMPTY_BUF returns the lowest free buffer, not the other one.
5. One composited present per frame.
6. One program owns the screen. If another one may have drawn (after SIGCONT), treat both buffers as unknown and redraw everything.
7. Never die between GET_EMPTY_BUF and START_DMA: that buffer is lost. Call START_DMA once at start-up, before the first GET: it returns a buffer lost by the program before. It only works for the last buffer taken, so do it first.

## What was wrong in the first version
- The full-screen cost was musl memcpy, not the memory itself.
- The 40 fps figure is what this device gives with one of its two buffers lost. Measured with `displaytest`: 62.6 fps healthy, 41.2 fps after losing one buffer on purpose, 64.4 fps after the start-up START. That an earlier killed test program had lost one is the likely reason for the old number.
- The refresh counter matched the first "lcd" line in /proc/interrupts, which counts finished transfers, not refreshes.

## Touch direction
Raw GT9XX coordinates are upright: use them as they are and rotate only the pixels. With the 180 degree flip from `docs/re/p33-touch-input.md` switched on, the owner saw touch inverted on the device. Injected events cannot show this, because they go through the same mapping as the test expects.

The stock driver queues every touch read with a fixed 30 ms wait (`goodix_ts_irq_handler`), so it reports at most about 33 times a second. `app/test/touchfast.c` sets that constant to 0 in RAM at boot, after comparing the kernel code; a reboot undoes it. Applied on the device and stable. The report rate with a real finger is not measured yet: the tool logs it with `touchfast log FILE`.

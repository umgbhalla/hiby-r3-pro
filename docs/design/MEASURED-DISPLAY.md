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

## Rules for any code that presents
1. Map smem_len bytes. Buffer 1 is at smem_len / 2. With 691200 every buffer-1 frame shows shifted by 256 pixels: that was the visible flicker.
2. Write the framebuffer in whole 32-byte groups (8 loads, then 8 stores). Do not use memcpy on it.
3. Copy the next frame while the previous one is being sent, but call START_DMA only after that transfer has finished (lcdc interrupt count). The kernel queue is not a FIFO.
4. Keep owed damage per buffer: GET_EMPTY_BUF returns the lowest free buffer, not the other one.
5. One composited present per frame.
6. One program owns the screen. If another one may have drawn (after SIGCONT), treat both buffers as unknown and redraw everything.
7. Never die between GET_EMPTY_BUF and START_DMA: that buffer is lost until reboot.

## What was wrong in the first version
- The full-screen cost was musl memcpy, not the memory itself.
- The 40 fps figure is reproduced by a queue model in which one of the two buffers had been leaked by an earlier killed program. That explanation is a model result, not observed.
- The refresh counter matched the first "lcd" line in /proc/interrupts, which counts finished transfers, not refreshes.

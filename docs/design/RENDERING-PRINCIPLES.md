# Rendering principles: Halo on the HiBy R3 Pro

Date 2027-01-01. Scope: how Halo draws and how frames reach the panel. Layout and motion are in `UI-DESIGN-PRINCIPLES.md`.

Evidence labels:
- **device**: measured on the player by the device owner and reported on trochia #396 and #397. The raw log was not seen here.
- **host**: run on the development Mac, from scratch copies. It shows that the logic and pixels are right, not how fast they are.
- **read**: seen in source or disassembly.
- **unverified**: inferred or proposed. Check it before relying on it.

Halo paths are under `app/halo/vendor/Halo/src/`. Bracketed tags such as [FT] are listed in section 11.

## 0. Decisions

1. **No MSAA.** Halo's distance coverage is already more accurate than 8x MSAA. One primitive is jagged, the thick arc, and it has a two-line fix.
2. **Light text on dark is blended in linear light**, through a small table. Start at gamma 1.8 and let the owner pick on the panel.
3. **One cached shadow, two lists of owed pixels, one present per frame.** Never draw into the framebuffer and never read it.
4. **One transfer in flight.** START only after the previous transfer's end-of-frame interrupt.
5. **Write the framebuffer in whole aligned 32-byte groups.** Never use `memcpy` on it.
6. **Aim for 60 fps, and fall back to a steady 30.** Uneven pacing looks worse than 30.
7. **When nothing moves, do nothing**: no timer, no GET, no START.

### Numbers that replace MEASURED-DISPLAY.md

| | Old | Now | Evidence |
|---|---|---|---|
| Panel refresh | 40 Hz ceiling | 59-61 Hz | device |
| Transfer to panel | 25 ms | 8.7 ms | device |
| Send-only rate | 40.6 fps | 59 fps | device |
| Full-screen write, musl `memcpy` | 86 ms (timed the whole present) | 58 ms | device |
| Full-screen write, 8-word groups | not tried | 8.8 ms | device |
| Start of buffer 1 | 691200 | 692224 (`smem_len / 2`) | device, read |

The old 40 fps and "always index 0" results are what a queue model gives when one buffer has been leaked (host model; not confirmed on the device). The mapping is write-accelerated, not uncached [JZFB].

**The new unknown is Halo's drawing time on this CPU. Nobody has measured it.**

## 1. Anti-aliasing

Coverage is the share of a pixel that a shape covers. Halo computes it from the distance to the edge, once per edge pixel, and fills the inside without blending:

```
circle:        cov = clamp01((r² - d²) / 2r + 0.5)          no square root needed near the edge
rounded rect:  q = |p - centre| - (half - r);  cov = clamp01(0.5 - (length(max(q,0)) + min(max(q.x,q.y),0) - r))
ring, arc:     cov = max(0, clamp01(outer) + clamp01(inner) - 1)
```

Error at circle edges, out of 255 (host, radius 3 to 80 px, two independent tests):

| Method | rms error |
|---|---|
| Halo, distance | 4.5-5.8 |
| 16 samples per pixel (4x4) | 6.9-8.5 |
| 8x MSAA | 14.5-15.5 |
| 4x MSAA | 21.5-24.9 |
| No anti-aliasing | 63-69 |

4x MSAA would also need 46 KB per band, against a 16 KB data cache. tiny-skia, a CPU renderer, uses the 4x4 grid [SKIA]. Halo is better than that already.

**Fix 1: thick arcs.** `halo_arc` (`halo_draw.cpp:437`) uses one radius for both edges, which is wrong away from the centre line. For radius 30 and width 10, the mean error falls from 0.228 to 0.016 and the worst from 0.500 to 0.044 (host, three runs by different agents). The steps are plain to see before the fix and gone after it.

```cpp
// replaces "r2 = r * r, inv2r = 0.5f / r" above the loop
const float Ro = r + hw, Ri = fmaxf(r - hw, 0.01f), ko = 0.5f / Ro, ki = 0.5f / Ri;
// replaces line 437
cov = fminf((Ro * Ro - d2) * ko, (d2 - Ri * Ri) * ki) + 0.5f;
```

**Fix 2: lines under 1 px.** `halo_ring` takes the smaller of two coverages (`:363`), so a 0.5 px ring draws at 0.74. With the formula below it draws at 0.50 (host). `halo_rrect` has the same flaw. Simplest rule: draw hairlines as whole pixels with a lower alpha.

```cpp
const float cov = fmaxf(0, halo_clamp01(c_in) + halo_clamp01(c_out) - 1);
```

**Rules for sharp edges**
- Put straight edges on whole pixels. Use fractions only for curves and motion.
- Clip regions are hard pixel edges. Never clip along a curve; draw the curve, or bake it into an image's alpha.
- Bake icons on the host from supersampled outlines. No outline rasterizer is needed at run time for shapes.

## 2. Blending, gamma and dither

**The problem.** Halo mixes stored colour codes, not light (`Halo.h:211`, `halo_draw.cpp:612`). Half coverage of white on black should be code 188, not 128. White text on black gives off about 77-81% of the light it should, if the panel's gamma is 2.2 (host, two tests). FreeType's own notes say this makes light text on dark look frail, and suggest about 1.8 [FT].

**The rule.** With gamma g, from background B to text T at coverage a:

```
out = ( B^g + (T^g - B^g) * a ) ^ (1/g)          on black this is simply T * a^(1/g)
```

Decisions, where reports disagreed:
- **Start at g = 1.8, not 2.2.** One report copied 2.2 from a player for the older R3 [TIERCE]. FreeType cites 1.8, and 2.2 looked too thin for small dark text. The panel's gamma is unmeasured, so the owner chooses from 1.0, 1.4, 1.8 and 2.2.
- **Lighten light-on-dark only.** Dark-on-light stays as it is today.
- **Choose by comparing text with its background, not by "is the text bright".** Grey secondary text on black needs the lift too.
- **Text only, for now.** Shape edges pass 257 alpha levels through `put()`, which does not know the background. Revisit after seeing text on the panel.
- **No stem darkening.** Linear blending already makes light text fuller.

```cpp
static uint16_t lin5[32], lin6[64], lift[16];      // level -> light 0..4095; mask value -> coverage 0..256
static uint8_t  enc5[4096], enc6[4096];            // light -> nearest level

void halo_text_gamma(float g) {                    // at start, and when the setting changes
  for (int i = 0; i < 32; i++) lin5[i] = lroundf(4095 * powf(i / 31.0f, g));
  for (int i = 0; i < 64; i++) lin6[i] = lroundf(4095 * powf(i / 63.0f, g));
  for (int i = 0; i < 4096; i++) enc5[i] = lroundf(31 * powf(i / 4095.0f, 1 / g)),
                                 enc6[i] = lroundf(63 * powf(i / 4095.0f, 1 / g));
  for (int v = 0; v < 16; v++) lift[v] = lroundf(256 * powf(v / 15.0f, 1 / g));
}
// make_lut, one channel, v = 0..15, when the text is lighter than bg.
// "to" already includes the call's alpha in code space, so text fades together with its card.
level = enc6[lin6[from] + ((lin6[to] - lin6[from]) * v + 7) / 15];
// pix() and halo_paint(), when no bg was given: assume the dark page
a = v == 15 ? P.A : ((text_is_light ? lift[v] : v * 17) * P.A) >> 8;
```

Cost: about 8.4 KB of tables and no extra work per pixel. On black, the paths with and without `bg` agree within 2 levels of 63 (host). On an assumed gamma 2.2 panel, light given off rises from 0.81 to 0.93 of ideal at 1.8, and to 0.97 at 2.2; most of what is left is Halo's white being level 62 of 63. **Change all three functions together**, or one string will change weight between paths. Always pass `bg` when it is a solid colour.

**Do not replace `halo_blend`** with the two-multiply 5-bit blend. It is off by up to 1.48 green levels, against 0.50 now (host), and saves 7 instructions.

**Dither**
- Keep the 4x4 pattern fixed to the screen. A partial redraw then repeats exactly. Random dither would flicker.
- Prefer surface colours that are exact panel levels: greys in multiples of 8. They need no dither and change fewer pixels when they move.
- Dither gradients and cover art once, when the image is converted.
- Fully covered edge pixels use the nearest level while the fill is dithered (`:61`). The difference is about 2 of 255, so this is low priority and not the cause of the jagged look.

## 3. Text

| Topic | Rule |
|---|---|
| Size | Bake every resting size. Scaled text is resampled and goes soft, so scale only in motion. |
| Depth | Keep 4-bit masks. 8-bit doubles the bytes for about one level of accuracy. |
| Hinting | Light mode, vertical only, greyscale. No LCD subpixel rendering: the panel is rotated and its stripe order is unknown. |
| Vertical position | Whole pixels at rest and in lists. At half a pixel, text keeps only 58% of its vertical sharpness (host). |
| Times and counters | Digits of equal width. Map digits to the font's `tnum` glyphs in the baker, or use `HaloRoll`. |
| Strings from tags | Treat as untrusted. See below. |

**Spacing.** Halo rounds every advance and has no kerning, so titles come out from 0.8 px too narrow to 5 px too wide (host). The fix has three parts that must ship together: advances in 1/64 px, kerning pairs from the font's GPOS table, and 4 horizontal versions of each Latin glyph. Fractional advances alone make gaps uneven. Slint uses 4 positions for this reason [SLINT, ideas only]. This costs about 4 times the glyph bytes, so do it after the gamma change.

**Bad UTF-8 (memory safety).** `utf8_next` (`:795`) reads past the end of a cut-off tag. AddressSanitizer caught it in every truncated case tried, by two agents. This version passed all eight of mine:

```cpp
static uint32_t utf8_next(const char *&s) {
  const uint8_t c = *s++;
  if (c < 0x80) return c;
  const int n = (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : 0;
  if (!n) return 0xFFFD;
  uint32_t v = c & (0x3F >> n);
  for (int i = 0; i < n; i++) {
    if (((uint8_t)*s & 0xC0) != 0x80) return 0xFFFD;      // also stops at the terminator
    v = v << 6 | (*s++ & 63);
  }
  return v;
}
```

Also draw a box for a missing glyph instead of skipping it, and note the limit of 64 glyphs per string (`:871`).

**Titles in other scripts (second phase).** Baking Chinese costs about 4.3 MB per size, so rasterise at run time. Use FreeType under its FTL licence, since the player's own `default.otf` is a CFF font. Fill a cache of Halo-format masks when a row or track changes, never inside `draw()`. Devanagari also needs a shaper: `kb_text_shape.h` [KB, zlib] is about 159 KB of code and 404 KB of tables for this CPU. Raster time on the device is unmeasured.

## 4. Damage

- Halo marks each changed item's old and new box, in bands of 16 rows with up to 4 column spans. Keep that: it limits how often `draw()` runs.
- Marked is not the same as changed. Compare each drawn pixel with the shadow, and owe only what differs.
- Each kernel buffer has its own owed list. GET returns the **lowest free** buffer, not the other one. "This frame plus the last one", as in the P4 port, left 393 of 400 frames stale when the order was irregular; one list per buffer left none (host).

**One shadow and no mirrors.** The reports offered a 565 shadow, a 32-bit shadow, or a 32-bit shadow plus a copy of each buffer. Use one 32-bit shadow (691,200 bytes) and compare while converting. The comparison needs nothing else, this saves 1.38 MB, and pixels are converted and rotated only once. **Owe one run per row**, not spans: writing a whole row costs about 0.02 ms, which is less than the bookkeeping is worth.

Pixels written while a list scrolls (host, buffers alternating; times scaled from the device's 8.8 ms):

| List style | 1 px a frame | 4 px a frame | 12 px a frame |
|---|---|---|---|
| Two-line rows on black | 1.3 ms | 2.0 ms | 2.8 ms |
| Cards, `#181818` | 4.1 ms | 5.6 ms | 7.1 ms |

**Three gaps in Halo's damage** (host):
- Moves under 1/16 px change pixels but not the hash. Snap x and y to 1/16 px in `halo_item_commit`.
- Italic letters stick out of their box. Compute text bounds from the ink.
- Turning `halo_subpixel` off redraws nothing. Include it in a text item's hash.

## 5. Present

Kernel facts (read, `docs/re/k03-te-vsync.md`):
- GET marks the lowest free buffer as held. START ignores its argument and queues the last one held.
- If both buffers are queued, buffer 0 goes first even when it is older, so the screen steps back.
- A buffer held by a process that dies stays lost. One lost buffer forces about 40 fps. Two hang GET until reboot.
- GET waits in an uninterruptible sleep, so `alarm()` cannot rescue it.

The code below fits the `hiby_display.h` calls announced on trochia #396. It assumes `px` points at column 0 of row y. Over 8,000 random frames with a model of the kernel queue, the panel never differed from the intended picture (host).

```c
static uint32_t shadow[360 * 480] __attribute__((aligned(32)));  /* framebuffer orientation */
static int16_t lo[2][480], hi[2][480];                           /* run owed to each buffer, per row; lo > hi: none */
static uint32_t HI[256], LO[256];                                /* 565 -> XRGB8888 = HI[c >> 8] + LO[c & 255] */
static int dirty;
/* k = 0..255, once:  HI[k] = (k>>3<<3 | k>>5) << 16 | ((k&7)<<5 | (k&7)>>1) << 8;
                      LO[k] = (k>>5) << 10 | (k&31)<<3 | (k&31)>>2; */
static void owe(int i, int y, int a, int b) { if (a < lo[i][y]) lo[i][y] = a; if (b > hi[i][y]) hi[i][y] = b; }

void hiby_display_band(int y, int rows, int x0, int x1, const uint16_t *px, int stride) {
  for (int r = 0; r < rows; r++, px += stride) {
    const int fy = 479 - (y + r);
    uint32_t *d = shadow + fy * 360 + 359;                       /* rotated 180 degrees: column x is d[-x] */
    int a = 360, b = -1;
    for (int x = x0; x <= x1; x++) {
      const uint32_t c = HI[px[x] >> 8] + LO[px[x] & 255];
      if (d[-x] == c) continue;
      d[-x] = c;
      if (a > x) a = x;
      b = x;
    }
    if (b < 0) continue;
    owe(0, fy, 359 - b, 359 - a), owe(1, fy, 359 - b, 359 - a);  /* widen that row's run */
    dirty = 1;
  }
}

static void copy8(volatile uint32_t *d, const uint32_t *s, int n) {   /* n % 8 == 0, d aligned to 32 bytes */
  for (; n > 0; n -= 8, d += 8, s += 8) {
    const uint32_t a = s[0], b = s[1], c = s[2], e = s[3], f = s[4], g = s[5], h = s[6], i = s[7];
    d[0] = a; d[1] = b; d[2] = c; d[3] = e; d[4] = f; d[5] = g; d[6] = h; d[7] = i;
  }
}

void hiby_display_present(void) {
  if (!dirty) return;                                            /* the panel is already right */
  sigset_t all, old;
  sigfillset(&all); sigprocmask(SIG_BLOCK, &all, &old);
  int i = -1;
  if (ioctl(fd, GET_EMPTY_BUF, &i) == 0) {                       /* from here START must happen */
    for (int y = 0; y < 480; y++) {
      if (lo[i][y] > hi[i][y]) continue;
      const int a = lo[i][y] & ~7, b = hi[i][y] | 7;             /* whole 32-byte groups; 360 = 45 * 8 */
      copy8(fb[i] + y * 360 + a, shadow + y * 360 + a, b - a + 1);
      lo[i][y] = 360, hi[i][y] = -1;
    }
    wait_eof();                                                  /* the previous transfer has ended */
    __sync_synchronize();                                        /* empty the CPU's write buffer */
    int z = 0; ioctl(fd, START_DMA, &z);
    dirty = 0;
  }
  sigprocmask(SIG_SETMASK, &old, 0);
}
```

Notes
- `fb[1] = map + smem_len / 2`. Map all of `smem_len` (1384448).
- **Copy before waiting.** The copy goes to the free buffer while the other is still being sent. Done one after the other, a full-screen copy and transfer take 17.5 ms and miss 60 fps.
- `wait_eof()` watches the `lcdc` line in `/proc/interrupts`, as `app/test/rdbg.c` does, and gives up after 100 ms. Match `lcdc` exactly; `lcd` can match another line. A fixed delay of 25 ms between STARTs, suggested in one report, would cap the rate at 40 fps.
- **Use `dirty`, not "anything owed".** After every present the other buffer is still owed pixels, and that is normal. Presenting for it would never end.
- At start-up and after wake, owe both buffers everything.
- At start-up, issue one START before the first GET. It should free a buffer lost by a crashed predecessor. **Unverified**; test it with one deliberate loss and a reboot ready.
- Log how often each index comes back. If only one appears during constant motion, a buffer has been lost.
- Never use `FBIO_WAITFORVSYNC` (here it is SET_SLEEP), `FBIOPAN_DISPLAY`, or any generic fbdev backend [LVFB].

## 6. Flicker: causes and cures

| Cause | What you see | Cure |
|---|---|---|
| Buffer 1 at the wrong offset | Every other frame shifted 256 px | `smem_len / 2`. This was the flicker on the device (device) |
| START while a transfer runs | Steps back to an old frame | Wait for end of frame |
| One owed list, or "previous frame" repair | Old pieces reappear | One list per buffer |
| Erase and redraw as two presents | Blank flash | One present per loop |
| Drawing bands straight into the framebuffer | Picture assembles on screen | Shadow |
| Backlight on before the first frame | Flash of old or black picture | Section 9 |
| Random dither | Shimmer on redraw | Fixed 4x4 pattern |

The jagged, flickering screens seen so far came from `app/test/rdbg.c` or the earlier player. **Halo has never run on this device.**

## 7. Frame loop

```c
for (;;) {
  /* idle: sleep until input, an audio event or the next deadline. moving: no sleep, the panel sets the pace */
  epoll_wait(ep, ev, 8, moving ? ms_to_next_tick_if_last_frame_was_clean() : ms_to_next_deadline());
  drain_input();                                      /* every event, in order: a fast tap must survive */
  const int64_t now = us();
  int k = lround((now - last) / 16667.0);             /* refreshes since the last update */
  k = k < 1 ? 1 : k > 4 ? 4 : k;
  last = now;
  update(k / 60.0f);
  draw_damaged_spans();                               /* band -> hiby_display_band */
  hiby_display_present();                             /* waits for end of frame, which paces the loop */
  moving = presented || finger_down || grace-- > 0;
}
```

- **Time step: round to whole refreshes and drop the remainder.** `PORT-SPEC.md` rounds down and carries the remainder. On a 59 Hz panel that gives a double step about once a second; rounding gave none in 6,000 frames (host). Halo's springs work in whole 1/60 s steps, so this also makes them exact, with no change to the spring code. Animations then run up to 2% off real time, which nobody will see. Track position must come from the audio clock, never from `dt`.
- **If 60 fps does not hold, run that motion at a steady 30** (k = 2). Halo's springs are within 0.4% there. When to switch is a tuning question.
- **Deadlines**: clock minute, progress bar pixel, marquee start, dim, screen off. This needs a small new call such as `halo_wake_at(ms)`. Without it an idle screen keeps waking the CPU.
- There is no inotify and no swap in this kernel. Rescan the library on SD card events.

**Touch.** The driver reports at most about 33 times a second (read; the real rate is unmeasured). Halo assumes 100 and looks ahead at most 8 ms, so a drag would stop and jump. Model of a finger moving at up to 565 px/s, with one report every 30 ms (the driver's own delay comes on top):

| Finger time | Look-ahead limit | Added delay | Uneven step (rms) |
|---|---|---|---|
| 8 ms back (now) | 8 ms | 11 ms | 3.2 px |
| **15 ms back** | **15 ms** | **15 ms** | **0.6 px** |
| 30 ms back | 8 ms | 30 ms | 0.2 px |

Use 15 and 15: half a report period each way. Set `hf_finger_t = now - 15000` in the port and raise the 0.008 limit at `halo_ui.cpp:191`. Then adjust to the real rate. Take the kernel's time stamps (`EVIOCSCLOCKID`, monotonic). Do **not** add a stuck-finger timeout until a still finger is known to keep reporting, or long press will break.

## 8. CPU budget

One refresh is 16.7 ms, or about 16.8 million cycles for everything, audio included.

| Work | Full screen | Evidence |
|---|---|---|
| Copy to framebuffer | 8.8 ms | device |
| Convert and compare | at least 2.9 ms (17 instructions per unchanged pixel, 24 per changed) | instruction count; real time unmeasured |
| Clear, `update()`, `draw()` | unknown | **measure first** |
| Audio decoding | unknown | **measure first** |

What follows from this:
- A list scroll needs about 2 ms of copying (rows on black). 60 fps looks possible if drawing stays under about 8 ms. Unverified.
- Full-screen motion at 60 fps leaves at most 5 ms for drawing and audio. Plan for 30.
- Count `draw()` calls: it runs the whole scene once per damaged span. Try `HALO_SPANS` at 1, 2 and 4, since writes are now cheap and repeated passes are not.
- Coverage costs about 25 instructions, on edge pixels only. Quality is nearly free; area is not.
- Keep compositing in RGB565 bands. A band is 11.5 KB and fits the data cache; a 32-bit band does not.
- Not worth doing now: MXU SIMD, `pref 30`, an integer rewrite of Halo, a command-list renderer. This chip has no DSP extension, so pixman's fast MIPS paths will not run.
- Audio gets its own real-time thread with a deep buffer and no lock shared with the UI. Set priority with `pthread_setschedparam` and check the result: in musl, `sched_setscheduler` always fails [MUSL].

## 9. Sleep and wake

1. **Dim**: lower the backlight; stop the marquee and animations.
2. **Off**: backlight 0, stop presenting, disarm timers. Music continues.
3. **Wake**: swallow the waking touch (`hu_swallow_touch`), owe both buffers everything, draw, START, wait for end of frame, **then** turn the backlight on.

Never call SET_SLEEP or `FBIOBLANK`. Leave real suspend out of version 1: reverse engineering suggests the audio clock chip may not come back after resume, and that is untested. It is now built but off: [SLEEP.md](SLEEP.md). There is no CPU frequency control, so saving power means fewer wake-ups and less backlight.

Supervisor: `/ui_data/player` should be a small parent that restarts the UI and returns to the stock player after 5 quick crashes [KOR, ideas only]. It must not kill the UI between GET and START. A UI stuck in GET cannot be killed; only a reboot helps.

## 10. Ranked changes, and how to check each on the device

First add counters, printed once a second: frames, double steps, pixels marked and written, index 0 and 1 counts, and milliseconds in update, draw, convert, copy and wait. Most checks below read them.

| # | Change | Where | Check on the device |
|---|---|---|---|
| 1 | Present path of section 5 | port, `hiby_display.c` | Flip two full-screen colours for 60 s and film at 240 fps: no shifted or repeated frame. Both indices appear. Full copy near 8.8 ms |
| 2 | UTF-8 fix | `halo_draw.cpp:795` | Play a file whose title is cut in the middle of a character: a box is shown, no crash |
| 3 | Frame counters, then the loop and time step of section 7 | port | 60 s of scrolling: double steps near 0. Idle for 60 s: no presents, and the `lcdc` count stands still |
| 4 | Arc fix | `halo_draw.cpp:437` | Draw radius 30, width 10, old beside new, and take a close-up photo |
| 5 | Gamma tables for light text | `pix`, `make_lut`, `halo_paint` | One screen with the same title at 1.0, 1.4, 1.8 and 2.2. The owner picks one, indoors and in daylight |
| 6 | Touch timing 15/15 | port and `halo_ui.cpp:191` | Log report times for 10 s of dragging and of holding still. Then drag slowly: the row stays under the finger, without jumps |
| 7 | Flat list: whole-pixel offset, no edge shrink or fade, any length | new file using `HaloList` physics | Fling through 5,000 rows. The title does not move against its row; log fps and draw time |
| 8 | Inter with equal-width digits, light hinting, resting sizes only | asset tool | Watch a track time for 20 s: nothing shifts. Compare fonts at arm's length |
| 9 | Damage gaps: 1/16 px snap, ink bounds, subpixel flag in the hash | `halo_ui.cpp:310, 447` | Let a slow fling stop, dump the shadow, force a full redraw, dump again: identical |
| 10 | Covers: area-filter once per size, dither, rounded corners in alpha | image loader | Show a cover with fine lines and one with a smooth sky: no shimmer, no bands |
| 11 | Span count and "covered" hint | `HALO_SPANS`, `halo_covers()` | Compare draw time at 1, 2 and 4. Skip the hint if drawing is not the limit |
| 12 | Kerning, 1/64 px advances and 4 glyph positions, together | asset tool, `halo_text` | "AVATAR Wave To You" at 20 px measures about 215 px, not 224 |
| 13 | Thin rings; dithered edge pixels; one white for all shapes | `halo_draw.cpp:363, 61` | Close-up photo of a `#1C1C1E` card corner. Lowest priority |

Beside these, for the whole player: the START at start-up (test one deliberate loss), the supervisor (`kill -SEGV` five times and see the stock player return), and the audio thread (loop full-screen redraws during playback and count underruns).

**Corrections needed in other files** (not edited here):
- `MEASURED-DISPLAY.md`: see the table in section 0.
- `PORT-SPEC.md` section 3.3: replace `memcpy` to the framebuffer, the alarm guard, the missing end-of-frame wait, the round-down time step, and presenting until both lists are empty.
- `PORT-SPEC.md` section 3.4 says musl's `input_event` is 24 bytes. Two agents measured 16 with this toolchain.

## 11. Sources

Use marks what we may take: *code* (with its notice) or *ideas* only.

| Tag | Source | Licence, use |
|---|---|---|
| SKIA | [linebender/tiny-skia src/scan/path_aa.rs:21](https://github.com/linebender/tiny-skia/blob/3f723f61b2553fef01a515086a013369c5e2661b/src/scan/path_aa.rs#L21) | BSD-3, code |
| FT | [freetype/freetype include/freetype/freetype.h:3849-3897](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/include/freetype/freetype.h#L3849-L3897); [stem darkening, ftdriver.h:423-456](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/include/freetype/ftdriver.h#L423-L456); [light hinting, freetype.h:3548-3575](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/include/freetype/freetype.h#L3548-L3575) | FTL (chosen over GPLv2), code |
| TIERCE | [kjostuff/tierce-cf app/patches/lvgl-texte-clair.patch:15-45](https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/patches/lvgl-texte-clair.patch#L15-L45); [backlight after first frame, app/main.c:1202-1205](https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L1202-L1205) | MIT, code |
| SLINT | [slint-ui/slint internal/renderers/software/fonts/vectorfont.rs:25-31](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/fonts/vectorfont.rs#L25-L31) | GPL-3 or commercial, ideas |
| KERN | [lvgl/lv_font_conv lib/collect_font_data.js:126-146](https://github.com/lvgl/lv_font_conv/blob/24b94aefc751539f5c476b6f22e357500d1ab2c7/lib/collect_font_data.js#L126-L146), kerning pairs at bake time | MIT, code |
| KB | [JimmyLefevre/kb README.md](https://github.com/JimmyLefevre/kb/blob/bb4b226e3343f13e3043f3291193f180d54c5c76/README.md) | zlib, code |
| DIFF | [juj/fbcp-ili9341 diff.cpp:361](https://github.com/juj/fbcp-ili9341/blob/d0ebacf7c1f30b19b50997ebb67ba4f70ab95368/diff.cpp#L361), comparing before writing; line 391 has a precedence bug | MIT, code |
| RING | [wlroots types/wlr_damage_ring.c:78-115](https://gitlab.freedesktop.org/wlroots/wlroots/-/blob/cfca0b334a9fb099f68cb9196cef082ad01e2c8d/types/wlr_damage_ring.c#L78-115), damage per buffer | MIT, code |
| ZIG | [ziglang/zig lib/compiler_rt/memcpy.zig:113-118](https://github.com/ziglang/zig/blob/18ce961fca33704095d3d09ddbc34703164812d0/lib/compiler_rt/memcpy.zig#L113-L118), why `memcpy` is slow here: it stores each word in two parts | MIT |
| JZFB | [YuanhuanLiang/X1000 kernel/drivers/video/jz_fb_v13/jz_fb.c:1764](https://github.com/YuanhuanLiang/X1000/blob/d0001592ba8555c8e24736eccf354108a056c4d7/kernel/drivers/video/jz_fb_v13/jz_fb.c#L1764); stock kernel `jzfb_mmap` agrees | GPL-2, ideas |
| LVFB | [lvgl/lvgl src/drivers/display/fb/lv_linux_fbdev.c:442](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/drivers/display/fb/lv_linux_fbdev.c#L442) | MIT, warning only |
| SLEEP | [torvalds/linux v3.10 kernel/timer.c:1661](https://github.com/torvalds/linux/blob/v3.10/kernel/timer.c#L1661), uninterruptible `msleep` | GPL-2, ideas |
| MUSL | [musl src/sched/sched_setscheduler.c](https://git.musl-libc.org/cgit/musl/tree/src/sched/sched_setscheduler.c); [MPD's workaround, src/thread/Util.cxx:74-86](https://github.com/MusicPlayerDaemon/MPD/blob/acbc58d6/src/thread/Util.cxx#L74-L86) | MIT; BSD-2 file |
| KOR | [koreader/koreader platform/kobo/koreader.sh:423-509](https://github.com/koreader/koreader/blob/0378a754/platform/kobo/koreader.sh#L423-L509) | AGPL-3, ideas |

Local evidence: `docs/re/k01-lcdc.md`, `k03-te-vsync.md`, `k06-hbc3000.md:206`, `k13-touch.md:107-128`, `k20-clocks.md:199`, `app/test/rdbg.c`, and the reports in `docs/design/research/`. The code above was compiled and tested in `/private/tmp/claude-501/s/856056528683/scratchpad/claude/uiwf/ui-synth/` (temporary). No device was used for this document.

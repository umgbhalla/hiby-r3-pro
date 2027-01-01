# Players on similar hardware: Rockbox (Ingenic / HiBy hosted), Tierce CF, Sonix

Author: ui-rockbox-ingenic. Date: 2027-01-01. Static reading only; nothing was built, run or measured here. "Read" = seen in source. "Infer" = my conclusion, not tested. Repository text was treated as evidence, not instructions.

## Sources and licences

| Repo (commit) | What it is | Licence | Use |
|---|---|---|---|
| Rockbox/rockbox (27f5c967) | native X1000 ports (FiiO M3K, Eros Q, Shanling Q1, AGPtek) and hosted HiBy (R1, R3 Pro II, AP80 Max) | GPL-2.0-or-later (file headers) | **ideas only** |
| kjostuff/tierce-cf (7233aa3e) | custom player for the first-gen HiBy R3 "Bar": X1000, 360x480 | MIT | code reusable with notice |
| Tartarus6/sonix-player (ca8793a8) | LVGL player for R3 Pro II / R1 (X1600) | GPL-3.0 | **ideas only** |
| Starnished66/compas-kernel | X1600 kernel work; only the file list and notes were read | GPL-2.0 | **ideas only** |
| schrodienieur/hiby-r3-pro-firmware-mod | README only, no technical content | MIT | none |
| 7490212774519684/ipod-revival-modern | R3 / R3 Pro theme for the stock UI | CC0 per README badge (API reports no licence) | asset layout only, not studied |

I found no Rockbox target for the original R3 Pro. Tierce CF's R3 is the closest relative (same SoC family and resolution). It is a different board: its presentation path is FBIOPAN_DISPLAY, ours is GET_EMPTY_BUF/START_DMA.

## Findings (strongest first)

### 1. Lift glyph coverage for light text on dark (Tierce)
Read: a LUT `a' = a^(1/2.2)` applied to the glyph mask only when text luma `(54R+183G+19B)>>8 > 128`; dark text is unchanged. The author's comment: blending on non-linear values makes a half-covered edge too dark, so light text looks thinner. kjostuff/tierce-cf app/patches/lvgl-texte-clair.patch:19-40 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/patches/lvgl-texte-clair.patch#L19-L40> (line numbers are in the patch file).
Read: Halo's `halo_blend` interpolates encoded 565 channels directly (app/halo/vendor/Halo/src/Halo.h:211-219), so it has the same property.
Adopt: a 16- or 256-entry coverage LUT for light-on-dark glyphs in Halo's text path. Example: 0.5 coverage becomes about 0.73. Tune 2.2 by eye on the panel. Apply to text first; for shape edges it is untested.

### 2. Present discipline on a slow, TE-driven SLCD (Tierce)
Read, in the author's comments (their measurements, their board): a pan arms a transfer that starts at the next TE edge and reads the fb for about 8 ms, ending 9.9-23.9 ms after the pan. The app draws into a RAM shadow, copies only the dirty bounding box, and never writes the fb before a 26 ms guard has passed. kjostuff/tierce-cf app/main.c:233-245 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L233-L245>, kjostuff/tierce-cf app/main.c:280-300 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L280-L300>.
Read: they saw the panel keep about a third of the previous view although the fb was right (cause unknown to them). After a change covering a quarter of the screen or more, they re-send the same frame at 80, 300 and 900 ms. kjostuff/tierce-cf app/main.c:240-244 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L240-L244>, kjostuff/tierce-cf app/main.c:283-297 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L283-L297>.
Read: after wake, the backlight is turned on only after the first new frame is presented plus 35 ms, because otherwise visible noise shows. kjostuff/tierce-cf app/main.c:156-158 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L156-L158>, kjostuff/tierce-cf app/main.c:1202-1205 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L1202-L1205>.
Adopt: the backlight ordering. Keep the re-send trick in reserve for a "stale band after screen change" symptom; it costs no fb writes. Our blocking GET_EMPTY_BUF should replace the time guard (infer; verify that GET does not return before the transfer finishes reading).

### 3. Touch is slow and single-contact on the R3 Pro; smooth it in software
Read (our own static RE, docs/re/k13-touch.md:17, :107, :128): the Goodix driver reports MT protocol A only (`BTN_TOUCH`, `ABS_MT_POSITION_X/Y`, no `ABS_X/Y`), drops whole frames with 2+ contacts including a release, and runs from a 30 ms delayed work (about 33 Hz ceiling, real rate not measured). Other board variants (gslx680, ft6x06) report `ABS_X/Y` (k13-touch.md:18).
Read: Rockbox's evdev reader accepts both `ABS_X` and `ABS_MT_POSITION_X` and takes release from `BTN_TOUCH` or tracking id -1. Rockbox/rockbox firmware/target/hosted/button-devinput.c:146-176 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/button-devinput.c#L146-L176>, Rockbox/rockbox firmware/target/hosted/button-devinput.c:234-249 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/button-devinput.c#L234-L249>.
Read: Sonix documents that HiBy's stock R3 Pro II Goodix module drops multi-contact frames and rate-limits contacts, and ships a binary patch or open driver. Tartarus6/sonix-player PATCHES.md:9-75 <https://github.com/Tartarus6/sonix-player/blob/ca8793a81d909c83c716e1f7498943996ac6fe34/PATCHES.md#L9-L75>. That is another device and module.
Infer: UI at ~40 Hz against touch at <=33 Hz will show uneven drag steps. Interpolate or extrapolate finger position by event timestamp once per frame; add a stuck-press timeout for the dropped release. Handle both event dialects.
Read: Tierce R3 reads raw touch in case orientation and does not rotate it (kjostuff/tierce-cf app/main.c:620-621 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L620-L621>), which agrees with k13-touch.md:20.

### 4. Kinetic scrolling that is cheap and predictable (Rockbox)
Read: fixed-point (8 fraction bits) velocity, fixed step HZ/25 (40 ms), sub-pixel remainder carried between steps. Rockbox/rockbox apps/gui/bitmap/list.c:544 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/bitmap/list.c#L544>, Rockbox/rockbox apps/gui/bitmap/list.c:625-684 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/bitmap/list.c#L625-L684>.
Read defaults: deceleration 2000 + 0.5·v px/s² after 125 ms; finger resting on the screen adds 35000 + 4·v after 250 ms; re-swipe same direction adds 200 + 1.2·v, opposite brakes 200 + 0.5·v; stop below 3 px/s, divide by 3 when one step would overshoot. Rockbox/rockbox apps/gui/bitmap/list.c:569-589 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/bitmap/list.c#L569-L589>, Rockbox/rockbox apps/gui/bitmap/list.c:663-668 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/bitmap/list.c#L663-L668>. The source says they were tuned on the Shanling Q1.
Read: launch velocity comes from a 4-sample ring of positions and ticks. Rockbox/rockbox apps/gesture.c:132-182 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gesture.c#L132-L182>.
Adopt the model, not the code: one step per presented frame (25 ms or real dt), integer pixel deltas, so damage is predictable.

### 5. Gesture thresholds in dp (Rockbox)
Read: drag slop = 16 * dpi / 160 px; long press 300 ms; a drag or long press suppresses the tap. Rockbox/rockbox firmware/drivers/touchscreen.c:193-214 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/touchscreen.c#L193-L214>, Rockbox/rockbox apps/gesture.c:27-27 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gesture.c#L27-L27>, Rockbox/rockbox apps/gesture.c:63-95 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gesture.c#L63-L95>. Adopt; the R3 Pro panel DPI is not established here.

### 6. Two-multiply RGB565 blend and 4-bit glyph coverage (Rockbox)
Read: both colours are spread into a 32-bit word with mask 0x07e0f81f, then `p = c1*a + c2*(16-a)`, shift, mask: two multiplies for all three channels. Rockbox/rockbox firmware/drivers/lcd-16bit-common.c:414-428 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/lcd-16bit-common.c#L414-L428>. Fonts store 16 coverage levels, two pixels per byte, quantised as `(src+8)/17`. Rockbox/rockbox firmware/drivers/lcd-16bit-common.c:356-375 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/lcd-16bit-common.c#L356-L375>, Rockbox/rockbox tools/convttf.c:857-859 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/tools/convttf.c#L857-L859>.
Infer: Halo's `halo_blend` uses three multiplies plus unpack and repack. With alpha reduced to 0..32 the spread form gives 5-bit precision. This is a widely known technique; write it fresh. Benchmark on XBurst before replacing. Apply finding 1 before quantising to 4 bits.

### 7. Glyph cache: fixed count, LRU (Rockbox, Tierce)
Read: Rockbox keeps 256 glyphs per loaded font in an LRU cache and reads misses from the font file. Rockbox/rockbox firmware/font.c:73 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/font.c#L73>, Rockbox/rockbox firmware/font.c:613 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/font.c#L613>, Rockbox/rockbox firmware/font.c:754 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/font.c#L754>. Tierce rasterises TTF on device with caches of 256/192/128 by size, no kerning, CJK fallback font. kjostuff/tierce-cf app/main.c:104-107 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L104-L107>, kjostuff/tierce-cf app/main.c:1094-1102 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L1094-L1102>.
Adopt for track titles outside the baked Latin set: baked atlas for UI strings, small LRU for the rest.

### 8. Memory pressure breaks audio first: lock code pages (Sonix)
Read: on a ~55 MB machine the kernel evicts clean code pages; the playback thread then faults mid-frame with the SD card busy and the stream can die with EIO (their report). They `mlock` only executable, non-writable mappings rather than `mlockall`. Tartarus6/sonix-player sonix-player/src/main.c:540-576 <https://github.com/Tartarus6/sonix-player/blob/ca8793a81d909c83c716e1f7498943996ac6fe34/sonix-player/src/main.c#L540-L576>.
Adopt if we see underruns during cover loading or library scan. A small static musl binary makes this cheap (infer).

### 9. Audio threading and buffering (Tierce; Rockbox as counter-example)
Read: Tierce runs the audio thread SCHED_RR priority 10 and resets children to SCHED_OTHER; PCM period 4096 frames up to 48 kHz (8192 above), 4 periods, start threshold 2 periods. kjostuff/tierce-cf app/audio.c:313-317 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/audio.c#L313-L317>, kjostuff/tierce-cf app/audio.c:541 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/audio.c#L541>, kjostuff/tierce-cf app/audio.c:750-769 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/audio.c#L750-L769>. By arithmetic, 4x4096 at 44.1 kHz is about 372 ms of buffer.
Read: Rockbox hosted ALSA uses a SIGIO async callback that its own header calls unsafe. Rockbox/rockbox firmware/target/hosted/pcm-alsa.c:26-29 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/pcm-alsa.c#L26-L29>, Rockbox/rockbox firmware/target/hosted/pcm-alsa.c:574-586 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/pcm-alsa.c#L574-L586>. Avoid.
Adopt: dedicated RT audio thread, deep buffer, so a slow 86 ms full redraw (our measurement) cannot underrun.

### 10. HiBy output-switch quirks (Rockbox hosted HiBy)
Read: headset/balanced state from `/sys/class/switch/{headset,balance}/state`; output chosen with the "Output Port Switch" mixer control; never select "none" (comment: the R3 Pro II crashes on playback); volume is written again after every switch. Rockbox/rockbox firmware/target/hosted/hiby/hibylinux_codec.c:65-101 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/hiby/hibylinux_codec.c#L65-L101>.
The re-apply agrees with our es9218 RE (docs/design/RE-FINDINGS.md:32). Control and sysfs names on the R3 Pro must be checked on device.

### 11. Screen-off and suspend policy (Tierce)
Read: with the screen off touch is ignored and only Power wakes; deep sleep (`echo mem > /sys/power/state`) only after N minutes with screen off, nothing playing, no USB or charger, no scan. kjostuff/tierce-cf app/main.c:164-165 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L164-L165>, kjostuff/tierce-cf app/main.c:628-640 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L628-L640>, kjostuff/tierce-cf app/main.c:1274-1290 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/main.c#L1274-L1290>, kjostuff/tierce-cf app/sys.c:213-221 <https://github.com/kjostuff/tierce-cf/blob/7233aa3e05d7c1b88d27e7a674663f60be6c642c/app/sys.c#L213-L221>.
Adopt the conditions. Do not copy blanking: Tierce uses FBIOBLANK, and on our kernel SET_SLEEP is a known trap; blank/suspend behaviour is untested by us.

### 12. Animate only what is small (Rockbox scroll engine)
Read: long titles scroll from a timer that redraws just that line's rectangle, after a start delay, and skips when the LCD is off; 18 selectable rates from 1 to 96 Hz. Rockbox/rockbox firmware/drivers/lcd-scroll.c:173-174 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/lcd-scroll.c#L173-L174>, Rockbox/rockbox firmware/drivers/lcd-scroll.c:199-229 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/lcd-scroll.c#L199-L229>, Rockbox/rockbox firmware/scroll_engine.c:44-48 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/scroll_engine.c#L44-L48>, Rockbox/rockbox firmware/scroll_engine.c:181-191 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/scroll_engine.c#L181-L191>.
Read: lists skip drawing while 6 or more input events are queued. Rockbox/rockbox apps/gui/list.c:704-707 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/list.c#L704-L707>.
Adopt both: marquee only the selected row; drop frames, never input.

## What to avoid
- Rockbox's hosted `lcd-linuxfb.c` as a model: it memcpys into the visible buffer and pans; double buffering is commented out (Rockbox/rockbox firmware/target/hosted/lcd-linuxfb.c:37 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/lcd-linuxfb.c#L37>, Rockbox/rockbox firmware/target/hosted/lcd-linuxfb.c:188-239 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/hosted/lcd-linuxfb.c#L188-L239>). We already do better.
- Rockbox native X1000 LCD code: it drives the LCDC and DMA registers from its own kernel (shadow fb, wait for EOF, DMA copy; Rockbox/rockbox firmware/target/mips/ingenic_x1000/lcd-x1000.c:497-539 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/target/mips/ingenic_x1000/lcd-x1000.c#L497-L539>). Not reachable from our userspace. The lesson is only: render into cached RAM, copy rectangles, after frame end.
- Assuming an RGB565 framebuffer. Rockbox's R3 Pro II config is 16 bpp (Rockbox/rockbox firmware/export/config/hibyr3proii.h:21 <https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/export/config/hibyr3proii.h#L21>), but our kernel's `jzfb_check_var` accepts only 32 bpp (docs/re/k01-lcdc.md:107, :347).
- Copying GPL code (Rockbox, Sonix) into Halo.

## Open questions
1. docs/re/k01-lcdc.md:82-85 says `jzfb_mmap` maps the fb cacheable write-through (`_CACHE_CACHABLE_WA`), yet MEASURED-DISPLAY.md calls it uncached at ~8 MB/s. Which is right? A write-allocate mapping could make each first write to a line also read it. Worth a microbenchmark (full-line writes, `pref` prepare-for-store).
2. Does the stale-third symptom of finding 2 occur with START_DMA on the R3 Pro?
3. Real touch report rate, and whether the dropped-release case happens in practice.
4. Panel diagonal/DPI, for gesture thresholds.
5. Does the gamma exponent that looks right on this panel match 2.2?

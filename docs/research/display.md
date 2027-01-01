# Display, input, renderer and toolchain (role: display)

Date: 2027-01-01. Research only: no device was connected and nothing was run on hardware.

Labels: **observed** = I inspected the artifact; **documented** = a source states it; **inferred** = my reasoning from evidence; **unknown**.
Revisions: "original" = first R3 Pro (CS43131); "Saber" = 2020; "Saber 2022" = ES9219C. The user's variant is unknown. "fw 2.2" is the R3 Pro firmware 2.2 image; its kernel and rootfs serve all three variants (single image, DAC chosen by a GPIO strap; see the hw role). The first-generation R3, R3 II, R1 and R3 Pro II are different devices and are always named here.

## 1. Answer

1. **The display path can probably carry 60 fps.** The stock kernel already does tear-free double buffering latched to the panel's TE signal, and one full-frame transfer is about 8 ms (inferred). It fits in a 16.7 ms period.
2. **60 fps is not proven.** I found no measurement of the R3 Pro TE rate. The driver declares `refresh = 0`. This is the first thing to measure on the device.
3. **The CPU and memory side is the real limit.** One 1 GHz core, no usable 2D engine found, 32 bpp framebuffer, and a 180-degree software rotation. Lists, text and sliding cached content should reach 60; full-screen alpha blending, blur or scaling every frame probably will not (inferred).
4. **Use LVGL 9 for the UI, with our own display backend and a dedicated scroll-blit path.** Do not use LVGL's stock fbdev driver unchanged.
5. **Two traps:** ioctl `0x80044620`, which Linux calls `FBIO_WAITFORVSYNC`, *suspends the LCD* here; and the two framebuffers are 692,224 bytes apart, not 691,200.

## 2. Hardware and pixel path

```
app (XRGB8888, 360x480) -> fb0 buffer 0/1 -> LCDC SLCD DMA (converts to RGB565)
  -> 16-bit MCU bus -> SSD2805C bridge -> MIPI DSI command mode -> panel GRAM (LH320H04)
                         ^ TE on GPIO 51 starts each queued transfer
```

| Item | Finding | Label, revision | Source |
|---|---|---|---|
| SoC, RAM, panel size, kernel | X1000E, 64 MB, 360x480, Linux 3.10.14 | documented, Saber spec page | guide.hiby.com R3 Pro Saber spec |
| CPU and memory | up to 1.0 GHz, 16 KB I + 16 KB D L1, 128 KB L2, FPU, 16-bit DDR | documented, SoC | third_party/hw/datasheets/X1000_DS.pdf |
| CPU clock in use | apll 1008 MHz, 1001.88 BogoMIPS; 57,212 kB available at boot | observed in a posted log, Saber 2022 | third_party/hw/rockbox/boot_log.txt |
| LCD mode | SLCD (smart/command), 360x480, pixclock 23809 ps = 42 MHz, 16-bit bus, refresh field 0 | observed, fw 2.2 | kernel platform data 0x8069c888, mode 0x8069c91c |
| Bridge | SSD2805; mode is named "ssd2805" and the init table programs its registers | observed, fw 2.2 | init table 0x8069c984 (73 entries) |
| Panel | LH320H04 datasheet fits; physical panel ID not confirmed by me | inferred | third_party/hw/datasheets/LH320H04.pdf |
| App pixel format | 32 bpp XRGB8888 | observed: stock player logs `fb_bpp=32`; fb size matches | hiby_player, boot log |
| Panel pixel format | **RGB565**: DCS 0x3A = 0x55, transmit count 345,600 = 360x480x2, format converter on | observed, fw 2.2 | init table, platform data |
| TE | DCS 0x35 on; rising-edge IRQ on GPIO 51 ("lcd vsync") | observed, fw 2.2; GPIO also in Saber 2022 log | init_vsync; boot_log.txt |

Consequences:

- Colours are 16-bit at the glass whatever the app draws. Smooth gradients will band; pre-dither covers and avoid large soft gradients.
- The panel has its own memory. A static screen needs no transfers, so idle UI can cost almost nothing (inferred).
- A 32 bpp framebuffer doubles CPU writes against RGB565. The driver has a 16 bpp branch in `jzfb_check_var`, but it only accepts the bpp in platform data (24/32). Going to 565 needs a kernel change; not for phase 1.

### Real refresh rate

- LH320H04 specifies power with a "full white pattern at 60Hz" and has a frame-rate register (B1h). **Documented, panel**; the kernel init table never writes B1h (**observed, fw 2.2**), so the panel default applies.
- Transfer time: 172,800 px x 2 bus clocks / 42 MHz = **8.23 ms** (**inferred**; it would be 4.1 ms at one clock per pixel). Tierce independently reports about 8 ms on the original first-generation R3, which also uses a 360x480 SLCD panel (**documented, R3 not R3 Pro**: third_party/display/kjostuff__tierce-cf/app/main.c:229-263).
- Tierce also saw transfers finish 9.9 to 23.9 ms after the request. Subtracting the 8 ms transfer leaves about a 14 ms spread, consistent with TE near 60-70 Hz (**inferred, R3 only**).
- Starting at TE and writing in 8 ms keeps the writer ahead of a 16.7 ms scan, so tearing should be absent if TE is about 60 Hz (**inferred**).
- DSI lane rate is **unknown**: the bridge reference clock was not found. At the bridge maximum of 350 Mbps per lane, a 565 frame is about 7.9 ms (inferred).
- Online "60 Hz" or "15-30 fps UI" remarks that I found concern the R3 Pro II. They are not evidence here.

## 3. Framebuffer driver contract (fw 2.2, observed by disassembly)

Kernel: audio role's symbolised image of `uimage.bin`; `jzfb_ioctl` at 0x8022fb18. Cross-checked against the stock player's own calls and log strings in `usr/bin/hiby_player`.

| Request | Name | Behaviour |
|---|---|---|
| 0x80044660 | GET_EMPTY_BUF (int*) | Waits (2 ms sleep polling) for a free buffer; returns its index. Player call site 0x47422c |
| 0x80044661 | START_DMA (int*) | Queues that buffer; the next TE edge starts its DMA. Player 0x474264 |
| 0x80044620 | SET_SLEEP | 0 resumes, **non-zero suspends the LCD**. Same number as `FBIO_WAITFORVSYNC` on MIPS. Player 0x4749a4, 0x474aa4 |
| 0x80044630 | wait for idle | Busy-waits in the kernel; avoid |
| FBIOPAN_DISPLAY | | Ignores `yoffset`; re-queues the current buffer |
| FBIOBLANK | | Supported |

- Two buffers. `smem_len` is 1,384,448; buffer N starts at `N * smem_len / 2` = **692,224** (page aligned). Stride is 1440 bytes. `yres_virtual` stays 480.
- Flow: GET_EMPTY_BUF, draw, START_DMA, TE edge starts DMA, end-of-frame IRQ frees the buffer.
- There is no user-space vsync event. Pacing comes from GET_EMPTY_BUF blocking, with up to about 2 ms of sleep granularity (more if HZ is low; not checked).
- A watchdog checks every 500 ms and resets the panel when TE stops.
- mmap clears the cache bits and sets CCA 1. The related public driver labels that mode "Write-Acceleration" (github.com/YuanhuanLiang/X1000, jz_fb_v13 `jzfb_mmap`). Exact cost is **unknown**; write sequentially and never read back from the framebuffer.
- Orientation: the stock player maps (x, y) to (w-1-x, h-1-y) while touch is not flipped. The panel is therefore upside down relative to touch, and we need a **180-degree rotated copy**. Tierce does the same on the R3.

Tierce did not know about these ioctls: it uses FBIOPAN_DISPLAY with a 26 ms guard (at most about 38 fps) and re-sends large changes at 80, 300 and 900 ms because its panel sometimes kept part of the old image. Keep a re-send option in case the R3 Pro shows the same fault.

## 4. Bandwidth and hardware help

- No 2D blitter, rotator or IPU appears in the X1000 datasheet feature text, the programming manual search, or the kernel symbols (**observed absence, not proof**). The JPEG block is an encoder only. The general DMA controller exists, but I did not find or check a user-space interface.
- The CPU has Ingenic MXU SIMD, and the stock player uses it in its blitter (observed). Mainline compilers do not generate it, so hand-written assembly is a later optimisation.
- One frame is 691,200 bytes. Scanout at 60 fps reads 41.5 MB/s. Drawing a full frame in cached RAM and then copying it out adds roughly 83-124 MB/s (arithmetic, **inferred**).
- No trustworthy X1000 memcpy figure was found: **unknown, must be measured**.
- Nearest performance evidence: erosq-ui, an LVGL UI on another X1000 player, notes artist scrolling at 59-66 fps and a transport ceiling of 65-130 fps (**documented, different device**: third_party/display/erosq-cfw__erosq-ui, lv_conf.h). That panel is 320x240; ours has 2.25 times the pixels, and a different driver.

## 5. Renderer

### Options

| Option | For | Against |
|---|---|---|
| LVGL 9 + stock fbdev driver | Quick | Ignores GET_EMPTY_BUF/START_DMA; any vsync ioctl would hit SET_SLEEP; no rotation that suits us |
| Fully custom dirty-rectangle UI | Lowest cost per pixel | Text shaping, layout, input and widgets all become our work |
| **LVGL 9 + custom backend + scroll blit** | Widgets and fonts for free; fast path where it matters | Must keep LVGL and the blit path in agreement |

### Recommended design

1. Keep one cached 360x480 shadow in normal RAM, upright. LVGL renders into it (partial or direct mode, XRGB8888).
2. Per frame: GET_EMPTY_BUF; copy, rotated 180 degrees, the **union of this frame's and the previous frame's dirty areas** (each kernel buffer is one frame stale); START_DMA.
3. Scrolling: shift the list area inside the cached shadow, then have LVGL draw only the exposed strip. Virtualise long lists.
4. Transitions: snapshot both screens once and only blit while moving.
5. Pre-scale covers to exact size at scan time. No runtime blur, large shadows or full-screen alpha.
6. Audio runs in a separate higher-priority thread and is never blocked by the UI. Drop to 30 fps if audio buffering falls.
7. Stop presenting when nothing changes.

The shadow copies full-screen changes twice, but it avoids reading the framebuffer and hides the stale-buffer problem. Double buffering can add up to one frame of latency.

### Frame budget at 60 Hz (proposal, inferred; replace with measurements)

| Stage | Target |
|---|---|
| Input, animation, layout | 1 ms |
| Shift plus exposed strip, or LVGL dirty areas | 4 ms |
| Rotated copy to framebuffer, worst case full screen | 4 ms (needs about 173 MB/s) |
| Audio and system headroom | 6 ms |
| Spare | 1.7 ms |
| LCD DMA (parallel, shares memory bus) | about 8.2 ms |

Decision rule after measurement: if the full-screen rotated copy takes over 6 ms, limit 60 fps to partial updates and run full-screen transitions at 30.

## 6. Input

| Device (Saber 2022 log) | Codes |
|---|---|
| event6 "GT9XX-TS" (GT911, I2C 0x5d, 360x480) | BTN_TOUCH, ABS_MT_POSITION_X/Y, TOUCH_MAJOR, WIDTH_MAJOR, TRACKING_ID |
| event1 adc_key | VOLUMEDOWN 114, VOLUMEUP 115, NEXTSONG 163, PLAYPAUSE 164 |
| event5 gpio-keys | POWER 116, PREVIOUSSONG 165 |
| event0 earpods_adc; event2-4 kx126 motion sensor | headset remote; motion |

Sources: third_party/hw/rockbox/topic54867.txt and boot_log.txt (observed in posted logs, Saber 2022); `goodix_ts_work_func` at 0x803852ac (observed, fw 2.2).

- **Touch is single-finger in practice:** the driver drops frames with two or more contacts. Do not design pinch gestures.
- **The volume wheel** is a "knob" in the specification but reaches Linux as volume key events. I saw no rotary device. Whether one detent gives one clean press is unknown.
- Event numbers differ by variant (Tierce lists touch as event2 on the R3). Open devices by name with EVIOCGNAME.
- The kernel also contains gslx680 and ft6x06 touch drivers, so other batches may use another controller. Accept both ABS_MT_* and ABS_X/ABS_Y.
- Touch report rate is unknown.
- Backlight on the R3 is /sys/class/backlight/pwm-backlight.0/brightness (documented, R3; inferred for R3 Pro).

## 7. Toolchain and ABI

### Target (fw 2.2 rootfs, observed)

- ELF32 little-endian, MIPS32r2, o32, flags 0x70001005; loader /lib/ld.so.1; glibc 2.16 (Ingenic 2015.02, gcc 4.7.2).
- Hardware FPU, hard-float. Tierce ships a working static `-mhard-float` binary on the R3 (documented), and the X1000E has an FPU. I did not read a float-ABI attribute from the device's own libraries.
- Use legacy NaN encoding. Avoid syscalls newer than 3.10; `getrandom()` is missing (documented by Tierce).
- **XBurst FPU hazard:** Buildroot warns that fused multiply-add sequences can give wrong results on XBurst (documented, arch/Config.in.mips). Disable them.

### Build results on this Mac (observed; compiled, never run)

| Test with zig 0.17.1 | Result |
|---|---|
| mipsel-linux-musleabihf, static | MIPS32r2, o32, double-precision hard float, flags 0x70001005: matches the device |
| mipsel-linux-gnueabihf.2.16, dynamic | Links; same ABI, flags 0x70001007 |
| mipsel-linux-gnueabihf.2.16, static | Refused: zig's glibc needs dynamic linking |
| LVGL 9.2.2 label test, static, stripped | 544 KB, whole library compiled in 15 s |
| Multiply-add | `-mno-madd4` and `-ffp-contract=off` **did not** remove madd. `-mcpu=mips32r2+nomadd4` did |

### Options

| Route | Verdict |
|---|---|
| **zig cc, static musl** | Recommended for the app. Nothing to install. Use `-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static` |
| **Debian container, gcc-mipsel-linux-gnu** | Recommended second opinion; packaged in bookworm (12.2) and trixie (14.2). Same route as Tierce. Needs Colima started. Add `-march=mips32r2 -mhard-float` and disable multiply-add |
| Bootlin | Toolchains are built for x86-64 Linux hosts only (documented, its FAQ), so emulated on Apple Silicon |
| crosstool-NG | Use only if we must reproduce glibc 2.16 or kernel-matched builds; not installed |
| zig, dynamic glibc 2.16 | Use if we must link the device's libasound |

Static musl cannot load the device's ALSA plugins. Either build alsa-lib statically, use a small direct PCM layer, or link dynamically to glibc 2.16; the audio role should decide. musl 1.2 uses 64-bit time, so check `struct input_event` handling against the 3.10 kernel (read 16-byte records explicitly).

### Testing

- User-mode `qemu-mipsel` is Linux-only and absent from this Mac's Homebrew QEMU; only qemu-system-mipsel is present (observed). Run user-mode QEMU inside Colima.
- QEMU proves ABI and logic only. It does not model X1000 speed, MXU, the FPU fault, the LCD or HiBy's ioctls.
- Simulator: build the same UI natively with LVGL's SDL driver at exactly 360x480. SDL2 compatibility and CMake are installed. Add RGB565 quantisation, a 60 Hz present limit, a two-stale-buffer model, single touch and the real key codes.

## 8. Reuse from the user's earlier projects

Read only; nothing was changed. No licence file was found at the top of ipod-readalong; the user owns it, but bundled parts need a check. NanoApps-platform is MIT.

### ipod-readalong

| Piece | Reuse |
|---|---|
| core/ read-along engine and tests (plain C) | Direct |
| core/readalong_player.h backend boundary | Direct; the player must supply true media position |
| Package format v1 (manifest, text, cues, MP3 segments) and host packer | Direct; RGB565 images need conversion to XRGB8888 |
| ui/ra_scroll gesture and inertia model | Direct, retune constants |
| ui/ra_present (shift within an XRGB8888 surface, rotated publish) | Strong fit for the scroll blit; adapt to our two buffers |
| ui/ra_transition snapshot transitions | Adapt; the technique matches section 5 |
| ui/ screens and ra_layout | Re-layout: fixed at 240x432, ours is 360x480 |
| mock/ SDL simulator and scripted self-test | Adapt size, keys and audio |
| app/ iPod audio output | Not reusable |

### NanoApps-platform

- **hb_vlist** (recycled-row list) is the most useful: its header reports 1-4 fps for a plain 200-label LVGL column against 57 fps for a roller of the same count on that iPod. It supports the "virtualise lists" rule.
- Other small widgets are good references. The GPU compositor, loader and firmware pieces are ARM/iPod specific and not reusable.

## 9. First measurements on the device

1. TE rate: change in the "lcd vsync" count in /proc/interrupts over 10 s while the UI runs.
2. GET_EMPTY_BUF/START_DMA loop: rate, jitter and missed periods.
3. Copy speed: RAM to RAM, RAM to framebuffer, and rotated, at full and partial size, idle and with audio playing.
4. Test card: orientation, colour order, banding, tearing bar, stale regions.
5. LVGL list scroll and full-screen transition times.
6. evdev names, touch report rate, wheel events per detent.

Only one process should own fb0. The stock hiby_player.sh reboots when the player exits (observed, fw 2.2), so stop it safely; see the recovery role.

## 10. Gaps

- The seed repository Jepl4r/sonix-player was not found. Tartarus6/sonix-player exists, for the R3 Pro II; any relation is unverified.
- The forums.rockbox.org mobile page showed only a login; the hw role read the same topic through www.rockbox.org.
- hiby-modding/hiby_os_crack was downloaded but not examined.
- All fw 2.2 driver facts come from static disassembly. Other firmware versions were not compared.

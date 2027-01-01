# MIPS/XBurst1 CPU efficiency for 2D on the R3 Pro (ui-mips-efficiency, 2027-01-01)

Labels: **read** = seen in source, datasheet or disassembly. **measured** = from docs/design/MEASURED-DISPLAY.md or a host-side compile/check. **inferred** = my reasoning. Nothing here was run on the device.

## Short answer
1. The framebuffer mapping is **not plain uncached**. The kernel maps it with CCA 1 (write-accelerate).
2. The present copy probably wastes that: Zig's `memcpy` stores every word with `swl`+`swr`. Fix and measure this before anything else.
3. The X1000E has MIPS32r2, FPU and MXU release 1 (32-bit SIMD). It has **no DSP ASE**, so pixman DSPr2 code will not run. MXU2 128-bit code does not apply.
4. Halo's RGB565 SWAR blend is already the right shape. The gains are in conversion and present.

## 1. Framebuffer mapping
- **read** R3 Pro kernel `jzfb_mmap` @0x8022dea8: `li -0xe01; and; ori 0x200` on `vm_page_prot` (0x8022def4-0x8022df20), then `remap_pfn_range`. Also docs/re/k01-lcdc.md §1.7 and §7.
- **read** Same in the public driver: YuanhuanLiang/X1000 `kernel/drivers/video/jz_fb_v13/jz_fb.c:1764-1765` (comment "Write-Acceleration", `_CACHE_CACHABLE_WA`), GPL-2.0 kernel, ideas only. https://github.com/YuanhuanLiang/X1000/blob/d0001592ba8555c8e24736eccf354108a056c4d7/kernel/drivers/video/jz_fb_v13/jz_fb.c#L1764
- **read** torvalds/linux `arch/mips/kernel/cpu-probe.c:1826-1827`: "Ingenic uses the WA bit to achieve write-combine memory writes". `arch/mips/include/asm/pgtable-bits.h:258`: WA = 1<<_CACHE_SHIFT. GPL-2.0. https://github.com/torvalds/linux/blob/4282ca8931bb8199f569bb2bb46752b22b6b31f4/arch/mips/kernel/cpu-probe.c#L1826
- **read** XBurst1 CPU Core Programming Manual Table 6.2 (p.100): CCA 1 = "UCA (uncacheable accelerate)". The same manual's EntryLo table calls 001 "write through, no write-allocate". The manual contradicts itself; either way it is not CCA 2 (uncached). Local copy: third_party/community/hiby-modding__hiby_os_crack/docs/third_party/soc/XBurst1_CPU_core-programming_manual.pdf (vendor document, no licence grant).
- **read** §6.4: 16-word write buffer on the D-cache. §6.6.2: PREF does nothing on uncacheable addresses. §6.6.3: `SYNC` flushes the write buffer.
- Consequence (**inferred**): write fb sequentially in ascending order with aligned word stores, never read it, and execute `__sync_synchronize()` before START_DMA. The sync is a cheap guard; I did not establish that the ioctl path drains the buffer.
- The "uncached" wording in MEASURED-DISPLAY.md should be changed.
- For comparison only: hiby-modding/hiby-custom-kernel `modules/soc_fb/soc_fb.c:1352` (X1600, GPL-2.0) maps frames write-through cached (`_CACHE_CACHABLE_WT_WA`). Not usable here: our jzfb is built in.

## 2. The memcpy problem
- **read** ziglang/zig `lib/compiler_rt/memcpy.zig:113-118` (installed 0.17.1): source is aligned, destination is declared `align(1)`. MIT. https://github.com/ziglang/zig/blob/18ce961fca33704095d3d09ddbc34703164812d0/lib/compiler_rt/memcpy.zig (line numbers from the installed 0.17.1 copy)
- **read** app/test/fbtest disassembly, `memcpy` @0x2e2dc, word loop at 0x2e380: `lw; swl 3(d); swr 0(d)`. With an aligned destination each of `swl` and `swr` writes the whole word, so the fb receives every word twice as partial-word stores. app/test/rdbg links the same routine.
- **read** app/test/fbtest.c `present()` and mode 2: the 86 ms "copy_full" timer covers GET_EMPTY_BUF + memcpy + START_DMA, not memcpy alone. So 8 MB/s is a rough figure.
- **inferred, not measured**: the doubled partial stores may defeat write acceleration and explain part of the low rate. I have no number for the speed-up.
- **measured (host compile)**: an 8-word unrolled `uint32_t` loop through a `volatile` destination, built with `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2`, emits only `lw`/`sw` and no memcpy call.
- Next test (for whoever owns the device): time only the copy, four ways: current memcpy; aligned `sw` loop; aligned loop + `sync`; MXU `S32LDI`/`S32SDI`. This decides the transition and scroll budget.

## 3. What the chip has
| Item | Evidence |
|---|---|
| MIPS32 release 2, FPU | read: X1000/E Programming Manual §2, §2.2 |
| PRId 0x2ed1024f | read: same §2.2; qemu/qemu target/mips/cpu-defs.c.inc "XBurstR2" = CPU_MIPS32R2 + ASE_MXU (GPL-2.0, ideas only) |
| MXU release 1 (the manual says "release I and II" of the 32-bit set) | read: manual §2; torvalds/linux asm/cpu.h:51,190 (X1000 = company D1; imp 0x0200 = "MXU1.0/MXU1.1") |
| No MIPS DSP / DSPr2 | read: XBurst1 core manual, Config3 DSPP and DSP2P "always read as zero" |
| L1 16 KB I + 16 KB D, 4-way, 32-byte lines; L2 128 KB | read: core manual §6.3; X1000 DS §1.2 |
| 16 x 32-bit XR registers, control XR16 (bit0 MXU_EN, bit1 RD_EN) | read: XBurst ISA MXU manual §2.2-2.3 |
| Integer MUL latency 4; load latency 4 | read: X1000 PM §2.3 table |

CCLK is 1008 MHz as set by the SPL (read: docs/re/k20-clocks.md).

## 4. MXU from our toolchain
- **Usable, via `.word`.** LLVM/zig has no MXU mnemonics; `.word 0x7008042f` assembles with zig cc (**measured**, host compile; it is `S32I2M xr16,$t0`).
- **read** The kernel saves and restores XR state per thread: `__save_mxu` @0x80011800 / `__restore_mxu` @0x80011884 in our vmlinux, called from `__schedule`, `copy_thread`, `finish_task_switch`. XR16 is the first register saved, so the enable bit is per thread. Vendor source form: third_party/audio/kernel-hx/arch/mips/xburst/common/mxu.c (GPL).
- **read** Stock `hiby_player` uses MXU in its blitter. Decoding against qemu `target/mips/tcg/mxu_translate.c` (LGPL-2.1+) and the ISA manual: `0x70600454` = `S32LDI xr1,$3,4`; `0x70800455` = `S32SDI xr1,$4,4`; `0x708ffc55` = `S32SDI xr1,$4,-4`. This answers open question 5 of docs/re/p32-fb-backend.md (field layout: rs bits 21-25, signed s10 bits 10-19 in words, XRa bits 6-9).
- Set MXU_EN in each thread that uses it, followed by three non-MXU instructions (ISA manual §2.3). Do not rely on inheritance.
- Where it could pay: `Q8MUL` does four 8x8 multiplies at once (ISA manual §3.5.15), useful for XRGB8888 alpha blends. Halo blends in 565, so I would not start there.
- Encodings and macros: tobunto/ingenic-toolchain-v5.2 `jzmedia.h` (licence not stated at repo level); MIPS/CI20_mplayer `mxu_as` translates mnemonics to words and `libavcodec/*` uses them (GPL-2.0, ideas only, JZ4780); Rockbox `firmware/export/jz_mxu.h` (GPL-2.0+, ideas only); Tencent/ncnn `src/layer/mips/gemm_int8.h` uses `q8mulsu` mnemonics and needs Ingenic GCC.
- Avoid: gtxaspec/ingenic-mxu and OpenIPC/openingenic `mxu2.h` are MXU2 128-bit for T-series parts. Not this chip.
- Mainline FFmpeg `libavcodec/mips` listing had no file matching "mxu" (read via API). The Ingenic MXU code lives in vendor forks such as CI20_mplayer.

## 5. pixman
fujii/pixman mirror @7331d2b4.
- `pixman-mips-dspr2-asm.S` needs DSPr2 (`replv.ph` etc.) and `pixman-mips.c:85-86` enables it only for "MIPS 74K". Unusable.
- `pixman-mips-memcpy-asm.S:84-130` is plain MIPS32 technique: `pref 0` on source ahead, `pref 30` on destination lines, with an explicit guard so `pref 30` never passes the end of the buffer. The file header is a MIPS Technologies BSD-3 licence. https://github.com/fujii/pixman/blob/7331d2b4e3f0ccd7413bfb8f20a4cec3724c641f/pixman/pixman-mips-memcpy-asm.S#L84
- `pixman-combine32.h:90-97` `UN8_rb_MUL_UN8` (MIT): two channels per multiply with exact /255. Use it if anything ever blends in 8888.

## 6. PREF
- **read** Core manual Table 6.6: hints 0-31 except 30 are prefetch; **30 allocates a line without filling it**. Use hint 30 only on a cached line that will be overwritten completely (32-byte aligned, all 32 bytes), for example clearing a band buffer. Partial lines would hold garbage (**inferred** from "without filling").
- **measured (host compile)**: `__builtin_prefetch` emitted no instruction under zig cc -O2. Use inline asm `pref hint, off(reg)`.
- Neither hint does anything on the fb mapping.

## 7. Blending, bands, conversion
- **read** Halo `halo_draw.cpp:113-122, 455-456, 1010` already blends RGB565 with the spread mask 0x07E0F81F and a 5-bit alpha: one multiply per destination pixel. Keep it. 32 alpha levels are enough for coverage AA on 565.
- **inferred** A 360x16 565 band is 11,520 B and fits the 16 KB D-cache; a 32-bit band is 23,040 B and does not. Keep compositing in 565 and convert only at present.
- 565 to XRGB8888 with 180 degree rotation (**inferred** design):
  - Convert straight into the fb; no second cached 32-bit shadow.
  - Iterate **destination** ascending: process screen rows bottom-up and read each row right-to-left. The proposal `app/halo/proposal/halo-draw-primitives/hiby_565_to_fb.h` writes each row descending; whether UCA gathers descending stores is unknown.
  - Read two source pixels per `lw` when aligned; store with `sw`.
  - Table option: `xrgb = hi[c>>8] + lo[c&255]`, two 256-entry u32 tables (2 KB), with exact bit replication. **measured**: exhaustively equal to the shift/OR formula for all 65,536 inputs (checked in JavaScript). Whether it beats shifts on XBurst1 is unmeasured; the shift version compiled to roughly two dozen instructions per pixel.
- Damage stays the main lever: 40 fps partial vs about 11 fps full (**measured**, MEASURED-DISPLAY.md).

## Adopt
1. Own present/convert routine with aligned `sw`, ascending, then `sync`, then START_DMA. No `memcpy` to fb.
2. A/B timing on device before any MXU work.
3. 565 bands as now; prefetch via inline asm where a profile shows source-read stalls (large art, font atlas).

## Avoid
- pixman DSPr2, any `.ph/.qb` DSP instruction, MXU2 headers.
- `pref 30` on partially written lines.
- Remapping the fb cached through /dev/mem (**inferred** risk: cache attribute aliasing).
- `madd.s`-style fused ops: the build already uses `+nomadd4` (ARCHITECTURE.md).

## Open questions
1. Real fb write bandwidth for each store pattern (section 2).
2. Does UCA gather descending or strided stores?
3. Is MXU_EN already set in a fresh process? Not needed if we always set it.
4. Does START_DMA's path issue its own barrier?
5. GET_EMPTY_BUF returned index 0 every time in fbtest although two buffers exist. Out of my angle; worth a look by the present/flicker owner.

## Licences
MIT: zig, pixman core, OpenIPC/openingenic. BSD-3: pixman MIPS asm files, ncnn. LGPL-2.1+ (ideas only): qemu mxu_translate.c. GPL (ideas only): Linux kernel sources, YuanhuanLiang/X1000, Rockbox, CI20_mplayer, gtxaspec/ingenic-mxu, hiby-custom-kernel. Vendor PDFs: reference only.

# k01-lcdc — X1000 LCDC/jzfb display controller, buffers and private ioctls

Role: `k01-lcdc`. Date: 2027-01-01. Static analysis only: no device, adb, USB,
network, emulation or firmware execution. Only this file and the role scratchpad
were written.

Inputs (read-only):
- Kernel ELF: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (ELF32 MIPS, not stripped; `.kernel` VMA `0x80010000`, `.bss` VMA `0x8072c004`).
- Player: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`.
- Existing findings: `docs/research/display.md`, `verify-a.md`, `synth.md`,
  `docs/re/k02-ssd2805.md`, `docs/re/k03-te-vsync.md`, `docs/re/p32-fb-backend.md`.
- Public X1000 reference driver files under `third_party/display/x1000_src/`
  (`jz_fb_v13__regs.h`, `jz_fb_v13__jz_fb.h`, `jz_fb_v13__jz_fb.c`,
  `mach__jzfb.h`), used only to name register/struct bits that match the compiled
  instructions. The vendor sources are not proof of the shipped kernel.

Method: `llvm-objdump` MIPS disassembly of the kernel and player, symbol table from
`llvm-nm`, direct reads of `.kernel` data/rodata, and independent instruction-level
tracing of `jzfb_*`. Labels below: **observed** = directly read in the ELF/player;
**inferred** = reasoned from observed code/data (including public-header bit names);
**documented** = datasheet/manual; **unknown**.

---

## 1. Short answer / highest-value findings

1. `jzfb` is a built-in platform framebuffer driver (`jzfb_probe` `0x8022f1ac`,
   `platform_driver` at `0x806b68c0`, `fb_ops` at `0x806b6924`, `jzfb_init`
   `0x806f8ddc`). It registers `/dev/fb0` with `fix.id = "jzfb"`, one 360x480
   mode named `"ssd2805"`, XRGB8888 32 bpp, 1440-byte line stride and a
   **1,384,448-byte coherent allocation split into two 692,224-byte (0xA9000)
   buffers**. (**observed**, high; geometry arithmetic **observed** in
   `jzfb_probe` `0x8022f542-0x8022f5c4` and `jzfb_set_par` `0x8022e7d0-0x8022e8b8`.)
2. The private ioctl numbers are not generic fbdev. **observed**, high:
   - `0x80044660` `GET_EMPTY_BUF` — returns lowest-index free buffer, else sleeps
     2 ms in a loop while holding `par+0x144` mutex.
   - `0x80044661` `START_DMA` — queues the index last returned by GET; **ignores
     its argument**.
   - `0x80044620` `SET_SLEEP` — **TRAP**: arg 0 resumes, any non-zero value calls
     `jzfb_suspend()`; this is the MIPS value of `FBIO_WAITFORVSYNC` (`_IOW('F',
     0x20,4)`, MIPS `_IOC_WRITE=4<<29`). Never use it to wait for vsync.
   - `0x80044630` wait for SLCDC idle (busy-wait, no timeout); `0x80044640`
     "switch buf" flag (`switch buf err` on bad pointer; no reader found);
     `0x80044650` 36-byte info callback (absent on this board → returns `-EFAULT`);
     `0x80044651` writes `par+0x70` (`vidmem_phys`, public `JZFB_SET_VIDMEM`
     behavior); `0x40044700/701` get mode count/list; `0x80044703` set mode by
     id; `0x80044704` enable/disable. **Unhandled ioctls return 0, not `-ENOTTY`**
     (`0x8023009c` epilogue with `v0=0`). (**observed**, high.)
3. The buffer queue is a fixed 32-byte state block at `0x80778598`:
   `dma[0] @+0x0`, `dma[1] @+0x4`, `half_size @+0x8`, `state[0] @+0xc`,
   `state[1] @+0x10`, `front @+0x14`, `last_get @+0x18`, `last_queued @+0x1c`.
   States are **0=free, 1=held by GET, 2=queued by START/pan, 3=active in DMA**.
   `GET_EMPTY_BUF` always scans 0→1 for state 0 (lowest free, not alternating);
   TE `vsync_handler` starts the buffer and clears the previous front; LCDC EOF
   IRQ (`jzfb_irq_handler`, `LCDC_STATE` bit 0x20) frees the active buffer.
   (**observed**, high; details §5–§6.)
4. The critical safety/hazard rules are real: one `GET` without `START` leaks the
   buffer; two leaks make the next `GET` sleep forever in kernel context
   (`jzfb_release` is empty); a process dying between GET/START leaks; slow
   callers can keep getting index 0 because both buffers become free after EOF;
   `GET` while `par+0x1a4` (suspended) set does not block and returns
   `last_queued` normalized to 0/1 instead. (**observed** code; hang/leak effects
   **inferred**, high for single process, not tested on hardware.)
5. Mode setup (`jzfb_set_par` `0x8022e348`) writes, on this board's observed
   pdata/mode: `LCDC_CFG=0x92f0000d`, `LCDC_VAT=0x016801e0`,
   `LCDC_DAH=0x168`, `LCDC_DAV=0x1e0`, `LCDC_HSYNC=0`, `LCDC_VSYNC=0`,
   `SLCDC_CFG=0x1400`, `SLCDC_CTRL=0x134` then `0x135`,
   `SLCDC_CFG_NEW=0x4000` then `0x4001`, `SLCDC_WTIME=0`, `SLCDC_TAS=0`,
   `LCDC_PCFG=0xc7ff2100`, `LCDC_RGBC=0x80`, `LCDC_CTRL |= 0x40002800`
   (BST_64|EOFM|OFUM; `ENA` bit3 is toggled by enable/disable), and
   `LCDC_DA0 = physical address of framedesc[2]` (`framedesc_dma + 0x40`).
   (**observed writes + arithmetic inferred from data**, high.)
6. Clock/refresh quirk: `jzfb_videomode_to_var` computes
   `var.pixclock = max(mode->pixclock, KHZ2PICOS(60Hz_total))` = **96,450 ps
   (0x178c2)** for this mode, while `jzfb_set_par` computes the clock from
   `mode->pixclock=23809 ps`: `PICOS2KHZ(23809)=42000 kHz`, i.e.
   **42,000,000 Hz** to the `cgu_lcd` clock, and overwrites
   `mode->refresh = 42,000,000/480/360 = 243`. `cgu_lcd` is momentarily set to
   1,000,000 Hz around the SLCD init sequence. (**observed** formula/instructions;
   arithmetic **inferred**, high; actual panel TE rate remains unmeasured.)
7. `jzfb_mmap` checks the requested window against
   `PAGE_ALIGN((fix.smem_start & 0xfff) + fix.smem_len)`, sets `VM_IO`, changes
   `vm_page_prot` with `& 0xFFFFF1FF | 0x200` (public names: clear `_CACHE_MASK`,
   set `_CACHE_CACHABLE_WA`), adjusts `vm_pgoff`, and calls `remap_pfn_range`.
   The stock player maps the whole 1,384,448-byte `smem_len` and derives two
   buffers as `smem_len / (line_length * yres)`. (**observed** `jzfb_mmap`
   `0x8022dea8`; player `0x474680-0x474870`.)

---

## 2. Kernel object and data map

### 2.1 Key symbols and globals (kernel ELF)

| Address | Symbol / object | Evidence / role | Label, confidence |
|---|---|---|---|
| `0x8022f1ac` | `jzfb_probe` | platform_driver probe; allocates fb_info+0x288, DMA memory, registers IRQ/sysfs/fbdev | observed, high |
| `0x8022de08` | `jzfb_remove` | frees DMA/descriptors, sysfs, ioremap, clocks, fbdev | observed, high |
| `0x8022fa94` | `jzfb_open` | increments `par+0x8`; if `par+0x1a4` set, calls `jzfb_resume` and clears it | observed, high |
| `0x8022c6f0` | `jzfb_release` | empty `return 0` | observed, high |
| `0x8022fb18` | `jzfb_ioctl` | private ioctls; full dispatch §5 | observed, high |
| `0x8022dea8` | `jzfb_mmap` | mmap of fix.smem_start/smem_len; cache WA | observed, high |
| `0x8022c80c` | `jzfb_get_mode` | matches `var` to `pdata->modes[]` | observed, high |
| `0x8022c6f8` | `jzfb_videomode_to_var` | fills var; SLCD pixclock formula above | observed, high |
| `0x8022c7d8` | `jzfb_get_controller_bpp` | pdata bpp 18/24 → 32, 15 → 16 | observed, high |
| `0x8022cae0` | `jzfb_check_var` | accepts bpp 32 (or pdata 24), sets XRGB8888 bitfields | observed, high |
| `0x8022e348` | `jzfb_set_par` | mode/LCDC/SLCDC register setup; descriptor build; init table | observed, high |
| `0x8022d030` | `jzfb_enable` | waits SLCDC busy clear, clears `LCDC_STATE`, sets `LCDC_CTRL.ENA` (bit3), `par+0=1` | observed, high |
| `0x8022c9c0` | `jzfb_disable` | if enabled clears `LCDC_CTRL.ENA`, `par+0=0`, clears global `0x806b6914` | observed, high |
| `0x8022ca34` | `jzfb_blank` | FBIOBLANK handler (§8.4) | observed, high |
| `0x8022d0c8` | `jzfb_suspend` | cancel monitor, uninit TE, wait SLCDC busy, disable, clocks off, `pdata+0x6c` power off | observed, high |
| `0x8022eef4` | `jzfb_resume` | clocks on, `pdata+0x68` power on, set_par+enable, init TE/monitor | observed, high |
| `0x8022e15c` | `jzfb_pan_display` | FBIOPAN_DISPLAY; re-queues front (or direct SLCDC kick if no TE) | observed, high |
| `0x8022df58` | `vsync_handler` | GPIO51 TE handler; queue select/start/free old | observed, high |
| `0x8022e0a0` | `jzfb_irq_handler` | LCDC IRQ: EOF frees active buffer; OFU counter/disable | observed, high |
| `0x8022f108` | `vsync_monitor` | 500 ms delayed-work watchdog: printk `reset mcu`, suspend+resume | observed, high |
| `0x8022e058` | `vsync_dumy_timer_func` | fallback 15 ms timer when pdata says no TE IRQ | observed, high |
| `0x8022e1f8` / `0x8022e28c` | `slcd_mcu_command` / `slcd_mcu_data` | wait `SLCDC_STATE.BUSY`; write `SLCDC_DATA` with/without `0x40000000` | observed, high |
| `0x8022e318` | `lcd_display_inited_by_uboot` | returns `(global 0x806b6914 != 0) && (LCDC_CTRL & 8)` | observed, high |
| `0x80019e3c` / `0x80019de8` | `init_vsync` / `uninit_vsync` | request/disable GPIO51 IRQ named `"lcd vsync"`; handler passed as arg | observed, high |
| `0x80019ce8` | `power_io_init` | requests GPIO 88 `"lcd power"`, 16 `"lcd rst"`, 48 `"lcd rd"`; called from probe via pdata+0x40 | observed, high |
| `0x8001a0a0` / `0x80019f3c` | `lcd_power_on` / `lcd_power_off` | pdata+0x68/0x6c; called by resume/suspend; touch/regulator/GPIO sequencing | observed, high (scope limited here) |
| `0x80019ae8` / `0x80019ad0` | `set_window` / `set_dc` | pdata+0x50/0x54 function pointers, no caller found in jzfb | observed, ambiguous |
| `0x806f8ddc` | `jzfb_init` | `platform_driver_register(&0x806b68c0)` | observed, high |
| `0x806b68c0` | platform_driver jz-fb | probe/remove/shutdown `0x8022f1ac/0x8022de08/0x8022d274`; name `"jz-fb"`; no `dev_pm_ops` set | observed, high |
| `0x806b6924` | `fb_ops` | open `0x8022fa94`, release `0x8022c6f0`, check_var `0x8022cae0`, set_par `0x8022e348`, blank `0x8022ca34`, pan `0x8022e15c`, cfb_* `0x8022b6e0/ba00/c250`, ioctl `0x8022fb18`, mmap `0x8022dea8` | observed, high |
| `0x806b6914` | `lcd_inited_flag` (descriptive) | `.data` initial value **1**; only writer found: `jzfb_disable` stores 0 at `0x8022ca18-1c`; read by `lcd_display_inited_by_uboot` | observed, high |
| `0x806b6918` | sysfs attribute group | attributes at `0x806b6984`: `dump_lcd`, `dump_h_color_bar`, `dump_v_color_bar`, `vsync_skip`, `show_fps` | observed, high |
| `0x8069c888` | `jzfb_platform_data` | pdata struct/mode table base; fields §2.2 (a runtime copy is passed from the board device table) | observed, high |
| `0x8069c91c` | `fb_videomode` `"ssd2805"` | 0x38-byte mode; fields §2.2 | observed, high |
| `0x8069c918` | `write_gram_cmd[0]` | dword `0x2c2c2c2c` (four DCS 0x2C bytes); copied to 4 KB DMA cmd buf | observed, high |
| `0x8069c984` | SLCD init table | 73 × 8-byte `{type,value}` entries; type 0=command, 1=data, 2=udelay; full decode in k02-ssd2805 | observed, high |
| `0x8063c550` / `0x8063c65c` / `0x8063c8f4` | strings | `"disable OFU irq\n"`, `"reset mcu\n"`, `"switch buf err\n"` | observed, high |
| `0x80599100` | string `"jzfb"` | fix.id copied at probe `0x8022f73c-0x8022f760` | observed, high |

### 2.2 Platform data `0x8069c888` and mode `0x8069c91c`

All values read directly from the ELF image. Fields whose names come from the
public `mach__jzfb.h`/`jz_fb_v13__jz_fb.h` are marked inferred-name; offsets/values
are observed.

| Offset | Value | Use / evidence | Label, confidence |
|---|---|---|---|
| pdata+0x00 | `1` | `num_modes`; probe `fb_videomode_to_modelist` (`0x8022f3ec-3f8`), ioctl GET_MODENUM | observed, high |
| +0x04 | `0x8069c91c` | modes pointer | observed, high |
| +0x08 | `0` | dsi_pdata (unused) | observed, high |
| +0x0c | `0x8000000d` | lcd_type: SLCD (`LCD_TYPE_SLCD = 0xd \| 1<<31` per public header); compared at `0x8022e460`, `0x8022eb98`, `0x8022ead4` | observed; enum name inferred |
| +0x10 | `0x18` (24) | pdata bpp; `jzfb_get_controller_bpp` returns 32 for 24; var.bits_per_pixel becomes 32 | observed, high |
| +0x14/+0x18 | `0x1f`/`0x1f` (31) | var.width / var.height (mm per public struct comment) copied at probe `0x8022f428-438` | observed; meaning inferred |
| +0x1c | `0` | bitfield: bit0 pinmd → `LCDC_CTRL` bit31; bit1 pixclk_falling_edge → `LCDC_CFG` bit10 (0x400); bit2 data_enable_active_low → bit9 (0x200). None set | observed values; bit names inferred |
| +0x20 | `0` | smart_type (parallel) | observed; name inferred |
| +0x24 | `0x10` | smart bitfield: bit4 `newcfg_fmt_conv` only; drives `SLCDC_CFG_NEW |= 1` and `SLCDC_CTRL |= 1` at `0x8022ee54-ee78` | observed; bit meaning inferred |
| +0x28 | `1` | `length_cmd`; copied into descriptor[2].cmd low bits and cpos | observed, high |
| +0x2c | `0x8069c918` | pointer to write_gram_cmd `{0x2c2c2c2c}` | observed, high |
| +0x30 | `0x10` (16) | smart bus_width; selects SLCDC data width 16 (`SLCDC_CFG_NEW=0x4000`, `SLCDC_CFG` base 0x1400) at `0x8022e46c-504` | observed, high |
| +0x34 | `1` | data_times/newcfg compare value; used only if `bpp/bus_width != 1` at `0x8022ede8`; not taken here (24/16==1) | observed value, name inferred |
| +0x38 | `0x49` (73) | init table count | observed, high |
| +0x3c | `0x8069c984` | init table pointer | observed, high |
| +0x40 | `0x80019ce8` `power_io_init` | called at probe end `0x8022f954-960` | observed, high |
| +0x44 | `0` | callback called in set_par before init table if non-zero | observed, high |
| +0x50/+0x54 | `0x80019ae8`/`0x80019ad0` | `set_window`/`set_dc` pointers; no reference found in jzfb code | observed, ambiguous |
| +0x60 | `0` | callback for ioctl `0x80044650`; absent → `-EFAULT` | observed, high |
| +0x64 | `0` | optional probe post-init callback; 0 means panel init deferred to first open/resume | observed, high |
| +0x68/+0x6c | `0x8001a0a0`/`0x80019f3c` | `lcd_power_on`/`lcd_power_off` callbacks in resume/suspend | observed, high |
| +0x78 | `1` | TE path enable flag: 1 → use `init_vsync`/GPIO51; 0 → 15 ms dummy timer | observed, high |
| +0x7c | `0` | legacy dummy timer flag (unused when +0x78=1) | observed, high |
| +0x80/+0x84 | `0x80019e3c`/`0x80019de8` | `init_vsync`/`uninit_vsync` callbacks | observed, high |
| +0x88 | `0` | optional per-command callback in init-table loop | observed, high |
| +0x8c | `0` | optional post-init callback | observed, high |

Mode at `0x8069c91c` (standard 0x38-byte `fb_videomode`; fields checked against
`jzfb_videomode_to_var` `0x8022c6f8`, `jzfb_get_mode` `0x8022c80c`):

| Offset | Value | Field (name from public header) |
|---|---|---|
| +0x00 | `0x8061514c` | name pointer → ASCII `"ssd2805"` |
| +0x04 | `0` | refresh (overwritten to 243 at set_par runtime) |
| +0x08/+0x0c | `360`/`480` | xres / yres |
| +0x10 | `0x5d01` = 23809 | pixclock (ps), ≈42 MHz |
| +0x14..+0x28 | all 0 | left/right/upper/lower margins, hsync_len, vsync_len |
| +0x2c | `3` | sync (bit0 horizontal high-active, bit1 vertical high-active) |
| +0x30 | `0` | vmode |
| +0x34 | `1` | flag (mode id returned by GET_MODELIST / matched by SET_MODE) |

### 2.3 `fb_info` / private `jzfb` offsets (observed)

`framebuffer_alloc(0x288, dev)` at `0x8022f268`; `fb_info->par` is at `+0x264`
(loaded everywhere as `info+0x264`). `framebuffer_alloc` also zeroes the private
area (inferred from normal kernel API; only explicit writes are listed).

| `fb_info` offset | Meaning / evidence |
|---|---|
| `+0x44` | `var` start (`jzfb_check_var` reads bpp at `+0x5c` = var.bits_per_pixel) |
| `+0x5c` | var.bits_per_pixel (set from pdata bpp 24, then changed to 32 by check_var `0x8022cc08`) |
| `+0xe4` | `fix.id` `"jzfb"` (copied 4 bytes + NUL from `0x80599100` at `0x8022f73c-760`) |
| `+0xf4` | `fix.smem_start` = `jzfb+0x70` (DMA handle of framebuffer; probe `0x8022f7bc-c0`) |
| `+0xf8` | `fix.smem_len` = `jzfb+0x68` = 1,384,448 (probe `0x8022f7c4-c8`) |
| `+0x104` | `fix.visual` = 2 (TRUECOLOR) (probe `0x8022f774`) |
| `+0x10a` | `fix.ypanstep` = 1 (probe `0x8022f76c`) |
| `+0x110` | `fix.line_length` = `((xres+3)&~3)*bpp>>3` = 1440 (probe `0x8022f770-798`) |
| `+0x114/+0x118` | `fix.mmio_start`/`mmio_len` from platform resource (probe `0x8022f79c-7b8`) |
| `+0x234` | `modelist` list_head filled by `fb_videomode_to_modelist` (probe `0x8022f3ec-3f8`) |
| `+0x23c` | selected `struct fb_videomode *mode` (probe/set_par) |
| `+0x240` | `fb_ops` = `0x806b6924` (probe `0x8022f2a4-2b4`) |
| `+0x250` | `screen_base` = `jzfb+0x6c` (CPU virtual coherent fb) (probe `0x8022f7cc-d0`) |
| `+0x258` | `info+0x270` pointer stored in probe delay slot (used by platform_get_irq integration; unresolved exact field name) |
| `+0x264` | `par` = private `jzfb` |

Private `jzfb` offsets (base = `info->par`; global pointer at `0x8077858c`):

| Offset | Meaning / evidence |
|---|---|
| `+0x00` | `enabled` (is_lcd_en): probe 0; enable sets 1; disable/blank-powerdown clear 0 |
| `+0x04` | LCDC IRQ number from `platform_get_irq` (probe `0x8022f7d8-7e0`) |
| `+0x08` | open counter (probe does not explicitly clear it; open increments `0x8022faa8-fabc`) |
| `+0x0c` | OFU error counter used by `jzfb_irq_handler` (`0x8022e100-e13c`) |
| `+0x10` | descriptor count = 4 (`0x8022f2a0/2c0`) |
| `+0x14` | clock name `"lcd"` (`0x80614a0c`) |
| `+0x24` | clock name `"cgu_lcd"` (`0x80614a08`) |
| `+0x44` | IRQ name formatted `"lcdc%d"` (`0x8063c814`) |
| `+0x54` | `fb_info *` |
| `+0x58` | `device *` |
| `+0x5c` | `pdata *` (`0x8069c888`) |
| `+0x60` | ioremap'd LCDC/SLCD register base |
| `+0x64` | `struct resource *` from `__request_region` |
| `+0x68` | framebuffer allocation size = 1,384,448 |
| `+0x6c` | CPU virtual framebuffer base (coherent DMA) |
| `+0x70` | framebuffer DMA/physical handle buffer0 (fix.smem_start; written by ioctl 0x80044651) |
| `+0x78`/`+0x7c` | SLCD write-GRAM command buffer virtual (4 KB) / DMA handle |
| `+0xcc..+0xd8` | `framedesc[0..3]` pointers into coherent 4×0x20 block; [3] is fg1 and not written by set_par |
| `+0xe0` | DMA handle of descriptor block (`framedesc_phys`) |
| `+0x104/+0x108` | sysfs vsync_skip map / ratio |
| `+0x10c` | mutex `"&jzfb->lock"` |
| `+0x144` | mutex `"&jzfb->suspend_lock"` |
| `+0x160` | format order, probe sets **1** (`FORMAT_X8R8G8B8`); 2 selects RGB order 0xd5 |
| `+0x168..+0x17c` | cached display geometry/format: 0, bpp32/16, x/y offsets 0, xres, yres |
| `+0x198` | `clk` (`"lcd"`) |
| `+0x19c` | `pclk` (`"cgu_lcd"`) |
| `+0x1a4` | suspended flag; probe initializes **1**, so first open resumes/sets mode |
| `+0x1a8` | pan_display count printed by fps_store mode 3 |

---

## 3. LCDC / SLCDC register programming

Register offsets and names from `dump_lcd` (`0x8022d420`) and public
`jz_fb_v13__regs.h`; bit names from the public header are used only as
interpretation and marked inferred. `jzfb->base` is the mapped register block.

| Offset | Name | Observed access / write on this board | Label |
|---|---|---|---|
| `0x00` | LCDC_CFG | set_par writes `0x92f0000d` (NEWDES|RECOVER|lcd_type|PSM/CLSM/SPLM/REVM; no HSP/VSP/PCP/DEP here) | observed value; bit names inferred |
| `0x04` | LCDC_VSYNC | 0 for SLCD | observed |
| `0x08` | LCDC_HSYNC | 0 for SLCD | observed |
| `0x0c` | LCDC_VAT | `(xres<<16)|yres = 0x016801e0` | observed |
| `0x10` | LCDC_DAH | xres = 0x168 | observed |
| `0x14` | LCDC_DAV | yres = 0x1e0 | observed |
| `0x18/0x1c/0x20/0x24` | PS/CLS/SPL/REV | read by dump_lcd; `LCDC_CFG` bits 23-20 enable PS/CLS/SPL/REV mode | observed read; bit meaning inferred |
| `0x30` | LCDC_CTRL | set_par ORs `0x40002800` (BST_64|EOFM|OFUM) + PINMD if pdata bit0; enable/disable toggle bit3 `ENA`; `blank` clears DIS bit4 and sets ENA; OFU timeout clears bit11 `OFUM` (`& ~0x800`) | observed; names inferred |
| `0x34` | LCDC_STATE | IRQ handler reads; bit `0x20` = EOF clears active buffer; bit `0x8` = OFU increments counter; enable/blank writes 0 | observed; names inferred |
| `0x38` | LCDC_IID | read-only dump | observed |
| `0x40` | LCDC_DA0 | descriptor address = physical framedesc[2] (`framedesc_dma+0x40`) | observed |
| `0x44/0x48/0x4c` | LCDC_SA0/FID0/CMD0 | dump only; not written by set_par in this build | observed absence |
| `0x50..0x7c` | DA1/SA1/FID1/CMD1/OFFS1/PW1/CNUM1/DESSIZE1 | dump only; fg1 descriptor not configured | observed |
| `0x60..0x6c` | OFF0/PW0/CNUM0/DESSIZE0 | dump only | observed |
| `0x90` | LCDC_RGBC | set_par writes `0x80` (fmt_order 1 = RGBFMT|ODD_RGB|EVEN_RGB); fmt_order 2 would write `0xd5` (BGR) | observed value; bit names inferred |
| `0xa0` | SLCDC_CFG | `0x1400` = pdata smart_type 0 | 0x1400 (DWIDTH 24/16 base) | observed value; bits inferred |
| `0xa4` | SLCDC_CTRL | initially `0x134` (NOT_USE_TE|NEW_MODE|FAST_MODE|DMA_MODE); after init `0x135` (+DMA_EN); `vsync_handler`/pan ORs `0x6` (DMA_MODE|DMA_START); suspend waits until bit1 clears; blank-powerdown clears bit0 | observed values; bit names inferred |
| `0xa8` | SLCDC_STATE | bit0 BUSY polled with 10 µs×10000 timeout in `slcd_mcu_command/data` and set_par; also polled by enable/disable/wait-idle | observed |
| `0xac` | SLCDC_DATA | writes `value|0x40000000` for type0 command (RS_COMMAND), or raw `value` for type1 data; slcd_mcu_command/data same | observed |
| `0xb0/0xb4` | SLCDC_WTIME/TAS | set_par writes 0 | observed |
| `0xb8` | SLCDC_CFG_NEW | `0x4000` (16-bit new data width) then `|=1` (format conversion enable) because pdata+0x24 bit4 is set | observed; bit names inferred |
| `0x2c0` | LCDC_PCFG | set_par writes `0xc7ff2100` (matches public `0xC0000000 | 511<<18 | 400<<9 | 256`) | observed value; formula inferred |

Other registers read by `dump_lcd` are debug-only: CPM/GPIO registers read through
KSEG1 (`0xb0000020`, `0xb00000e4`, `0xb00000b8`, `0xb0000064`, `0xb0010210..240`)
are not written by jzfb.

### 3.1 Descriptor chain and layout (`struct jzfb_framedesc`, 8 words = 0x20 bytes)

Probe allocates 4 descriptors (0x80 bytes coherent) at `jzfb->framedesc[0..3]`
(`jzfb_probe` `0x8022f444-4b4`). `jzfb_set_par` allocates a temporary 0x60-byte buffer for 3 descriptors at `0x8022e744-7a0`, fills it, and
copies it into framedesc[0..2] (`0x8022ea34-eac0`). framedesc[3] (fg1) is not
touched. Observed field layout matches public `struct jzfb_framedesc`:

| Word offset | Field | Descriptor A (`framedesc[0]`) | B (`framedesc[1]`) | C (`framedesc[2]`, start of DMA) |
|---|---|---|---|---|
| `0x00` | next | `framedesc_phys+0x40` (C phys) | `framedesc_phys` (A phys) | `framedesc_phys` (A phys) |
| `0x04` | databuf | `jzfb->vidmem_phys` at set_par; **overwritten every TE frame** by `vsync_handler` with `B[4*idx]` | 0 | `jzfb+0x7c` (4 KB cmd buf DMA) |
| `0x08` | id | `0x00da0da0` (`lui 0xda; addiu 0xda0`) | `0x00da0da1` | `0x00da0da2` |
| `0x0c` | cmd | `0x44000000 | frame_size_words` (EOFINT|FRM_EN|len; frame_size_words=172800=0x2a300 at 32bpp) | `0x24000000` (CMD|FRM_EN|len0) | `0x24000001` (CMD|FRM_EN|len1) |
| `0x10` | offsize | 0 | 0 | 0 |
| `0x14` | page_width | 0 | 0 | 0 |
| `0x18` | cpos | `0x2d000000` (BPP_18_24|PREMULTI|COEF_SLE=1; x/y pos 0; preserves ALPHAMD1 bit31 if old value had it) | 0 | 1 (pdata+0x28; public driver uses 2 for 16-bit bus — HiBy sets 1) |
| `0x1c` | desc_size | `0xff000000 | ((yres-1)<<12) | (xres-1)` = `0xff1df167` | 0 | 0 |

- `LCDC_DA0` (`0x40`) is set to the physical address of descriptor C:
  SLCD branch takes `framedesc[2]` virtual + `0x60000000` (32-bit wrap converts
  KSEG1 `0xa0000000|phys` to phys); non-SLCD branch uses descriptor A's `next`
  field, which is `framedesc_phys+0x40`. Both equal `framedesc_dma+0x40`.
  **observed**, high.
- C's next=A and A's next=C make the hardware traverse C→A→C; C emits the
  one-word command buffer (`0x2c2c2c2c`, four DCS 0x2C bytes), A transfers the
  framebuffer, B is a zero-length command descriptor linking back to A (not
  reached from C). (**observed fields/topology; traversal inferred** from public
  driver and bit names, medium-high.)
- `framedesc[0]+0x04` is the only field mutated at runtime by `vsync_handler`
  (`0x8022e01c-20`), so the active framebuffer address is the queued buffer's B
  address.

### 3.2 Init table execution and U-Boot shortcut

`jzfb_set_par` runs the 73-entry table `0x8069c984` only if:
`lcd_display_inited_by_uboot()` (`0x8022e318`) is false and pdata count/ptr are
non-zero. The helper returns `(*(u32*)0x806b6914 != 0) && (LCDC_CTRL & 8)`.
`0x806b6914` is initialized to 1 in `.data`; the only store found is
`jzfb_disable` (`0x8022ca18-1c`) clearing it to 0. Thus, on first use, if U-Boot
left `LCDC_CTRL.ENA` (bit3) set, the kernel skips re-sending panel init and
skipping its early enable; once `jzfb_disable` runs (e.g. first suspend) the
global becomes 0 and the next set_par runs the full sequence. **observed logic,
high; consequences inferred.**

Init table loop (`0x8022ebf4-0x8022edb0`): for each 8-byte entry
`{type,value}`: type 0 waits `SLCDC_STATE & 1 == 0` (10 µs×10000 timeout, error
`"SLCDC wait busy state wrong"` at `0x8063c584`), writes `SLCDC_DATA =
value | 0x40000000`; type 1 waits then writes raw `value`; type 2 calls
`__udelay(value)`; other types log `"Unknow SLCD data type"` (`0x8063c624`).
Optional per-entry callback pdata+0x88 and post callback pdata+0x8c are zero on
this board. Then if `bpp/bus_width != 1` it updates `SLCDC_CFG_NEW` width/times
(not taken: 24/16==1), and if pdata+0x24 bit4 set it sets `SLCDC_CFG_NEW` bit0
(format conversion) and `SLCDC_CTRL` bit0 (DMA enable), writing `SLCDC_CTRL=0x135`
and `SLCDC_CFG_NEW=0x4001`. (k02-ssd2805 decodes all 73 bytes/commands.)

---

## 4. `fb_check_var` / mode setup

- `jzfb_probe` calls `jzfb_videomode_to_var(&var, first pdata mode, lcd_type)`,
  then `jzfb_check_var`, then sets `jzfb->fmt_order=0x160=1` and copies
  pdata width/height to var (`0x8022f3f8-444`).
- `jzfb_videomode_to_var` (`0x8022c6f8`): copies xres/yres into xres/yres and
  **xres_virtual/yres_virtual equal to xres/yres** (not doubled unlike public
  code), offsets 0, margins/hsync/vsync, sync, vmode; for lcd_type SLCD computes
  `var.pixclock = max(mode->pixclock, 1e9 / (((xres+left+hsync)*60*(yres+upper+lower+vsync))/1000))`
  = 96,450 ps = `0x178c2` for this mode. (**observed**, high; arithmetic inferred.)
- `jzfb_check_var` (`0x8022cae0`): requires `var.bits_per_pixel` either
  `get_controller_bpp()` (32 for pdata bpp 24) or pdata bpp itself (24). It then
  re-populates var from the matched mode and sets XRGB8888 fields:
  for fmt_order 1: red offset16/len8, green offset8/len8, blue offset0/len8,
  transp offset24/len8, bits_per_pixel=32 (`0x8022cbc0-cc0c`). The 16 bpp branch
  (pdata bpp 16) is present but not this board. (**observed**, high.)
- `jzfb_get_mode` (`0x8022c80c`): for non-VGA mode matches xres, yres, vmode,
  right_margin; for SLCD returns without comparing pixclock. Our single mode
  flag=1 (not `0x40000000` VGA bit). (**observed**, high.)
- `jzfb_set_par` pixel clock: `mode->pixclock=23809 ps` →
  `1e9/23809 = 42000` (kHz) ×1000 = **42,000,000 Hz**; writes `mode->refresh =
  42,000,000/480/360 = 243` (`0x8022e56c-5a8`), logs `LCDC: PixClock:%lu` and
  actual `clk_get_rate` to dev_info, then later sets `cgu_lcd` to 42,000,000 Hz.
  Before SLCD init it sets `cgu_lcd` to **1,000,000 Hz** (`0xF4240`,
  `0x8022eb2c-34`). Both observed. (**observed**, high.)
- `fix.line_length` = 1440 for 360 px at 32 bpp; `fix.smem_len` = 1,384,448 =
  `PAGE_ALIGN(((xres+3)&~3) * (yres*2) * (bpp>>3))`, i.e. intentional 2-frame
  reservation even though yres_virtual reports 480. (**observed**, high.)

### 4.1 `jzfb_set_par` sequence (condensed, addresses)

1. `jzfb_get_mode`; error `"Checkout video mode fail"`/`"%s get video mode failed"`
   if none (`0x8022e384`, `0x8022e394`).
2. Compute `ht`, `vt`, `LCDC_CFG` bits, `LCDC_CTRL` add bits, SLCDC config
   (`0x8022e3b8-568`); compute rate/refresh (`0x8022e56c-5f8`).
3. Save old `par->enabled`; call `jzfb_disable(info)` (`0x8022e60c`); lock
   `par+0x10c` (`0x8022e614`).
4. Program registers in order: VAT, DAH, DAV, HSYNC, VSYNC, SLCDC_CFG,
   SLCDC_CTRL, SLCDC_CFG_NEW, SLCDC_WTIME, SLCDC_TAS, LCDC_CFG, CTRL, PCFG
   (`0x8022e620-6b8`).
5. Set `jzfb` cached geometry/bpp (`+0x168..0x17c`), set `LCDC_RGBC`
   (`0x8022e6bc-738`).
6. Allocate temporary `struct jzfb_display_size` (kmem_cache_alloc) and 3
   descriptors (kmalloc), validate fg0 size/position against mode (error
   `"Invalid foreground size or position"` at `0x8063c5d0`), compute sizes,
   build A/B/C, copy to coherent framedesc[0..2], write `LCDC_DA0`
   (`0x8022e740-eb08`), unlock.
7. `cgu_lcd` (par+0x19c): disable if enabled, set rate 1,000,000, enable;
   if not suspended log PixClock values (`0x8022eb10-8c`).
8. If SLCD: maybe `jzfb_enable` if `!lcd_display_inited_by_uboot()`; optional
   pdata+0x44 callback; if not boot-initialized run init table + busy wait +
   optional pdata+0x8c callback + width/times update; maybe disable again if
   originally disabled; if pdata+0x24 bit4 set, set CFG_NEW bit0 and CTRL bit0
   and write CTRL (`0x8022eba0-ee78`).
9. `cgu_lcd`: disable if enabled, set rate 42,000,000, enable; if original
   `par->enabled` was non-zero call `jzfb_enable`; return 0 (`0x8022ee7c-eec4`).

### 4.2 Enable / disable / blank / suspend / resume

| Operation | Address | Observed behavior |
|---|---|---|
| `jzfb_enable` | `0x8022d030` | If already enabled return. Wait `SLCDC_STATE & 1 ==0` (udelay 10). Lock `+0x10c`; if enabled still 0: `LCDC_STATE=0` (`base+0x34`), `LCDC_CTRL |= 0x8` (ENA), `par->enabled=1`; unlock. |
| `jzfb_disable` | `0x8022c9c0` | Lock `+0x10c`; if enabled==0 return; `LCDC_CTRL &= ~0x8`; `par->enabled=0`; `*(0x806b6914)=0`; unlock. |
| `jzfb_blank` | `0x8022ca34` | `blank_mode==0` (UNBLANK): `LCDC_STATE=0`, `LCDC_OSDS=0`, `LCDC_CTRL=(CTRL & ~0x10)|0x8` (clear DIS, set ENA), lock suspend_lock and clear `par+0x1a4` if set, set `par->enabled=1`. Non-zero: `LCDC_CTRL &= ~0x8`, `SLCDC_CTRL &= ~1` (DMA_EN), `par->enabled=0`. Does not touch clocks/power/init table/suspend flag. |
| `jzfb_suspend` | `0x8022d0c8` | Cancel monitor delayed work if armed (`0x807785b8`); if pdata+0x78 call pdata+0x84 (`uninit_vsync`); else legacy timer; wait `SLCDC_CTRL & 2` clear up to 501×1 ms; `jzfb_disable`; clk_disable(`cgu_lcd` then `lcd`); tail-call pdata+0x6c `lcd_power_off`. |
| `jzfb_resume` | `0x8022eef4` | Enable `lcd` then `cgu_lcd` clocks if disabled; if `par->enabled==0` call pdata+0x68 `lcd_power_on`, `jzfb_set_par`, `jzfb_enable`; if pdata+0x78 call pdata+0x80 `init_vsync(0x8022df58)`, else legacy 15 ms timer; arm 500 ms delayed-work monitor (`0x807785bc`) if flag `0x807785b8` not set. |
| `jzfb_suspend_pm` / `resume_pm` | `0x8022d214` / `0x8022f0ac` | Defined but **not referenced** by any instruction/data (no dev_pm_ops pointer in 0x806b68c0 driver); dead helpers in this build. |
| `jzfb_shutdown` | `0x8022d274` | Called by platform driver shutdown; marks `par+0x1a4=1`, if previously not suspended calls `fb_blank(info,4)`. |

**Inferred hazard** (observed code): `jzfb_blank(0)` can clear `par+0x1a4`
without running `jzfb_resume`, setting `enabled=1` while panel power/clocks may
still be off after `SET_SLEEP(1)`. Also `jzfb_blank(non-zero)` sets `enabled=0`
without clearing `0x806b6914`, unlike `jzfb_disable`. Mixing FBIOBLANK with
SET_SLEEP is unsafe.

---

## 5. `jzfb_ioctl` complete dispatch (`0x8022fb18`)

MIPS ioctl encoding is `((dir)<<29)|(type<<8)|nr|(size<<16)` with `_IOC_NONE=1`,
`_IOC_READ=2` (`0x40000000`), `_IOC_WRITE=4` (`0x80000000`). Every handled command
above is shown with its handler address. Any other value returns 0 without error
(**observed**, high). `jzfb_ioctl` arguments: a0=`fb_info*`, a1=`cmd`, a2=`arg`.

| Cmd (hex) | Name / decoding (HiBy/public) | Handler addr | Observed behavior | Label |
|---|---|---|---|---|
| `0x80044620` | `_IOW('F',0x20,4)` SET_SLEEP; same number as FBIO_WAITFORVSYNC on MIPS | `0x8022fde8` | copy u32 from user (returns -EFAULT on bad ptr); if 0: if `par+0x1a4!=0` call `jzfb_resume`, store 0; if non-zero: if `par+0x1a4==0` call `jzfb_suspend`, store 1; under `+0x144` mutex. ARG!=0 SLEEPS LCD. | observed, high |
| `0x80044630` | WAIT_IDLE (`_IOW('F',0x30,4)`); **arg ignored** | `0x8022fe7c` | if `par->enabled==0` return 0; else while `SLCDC_STATE & 1` call `__udelay(1)`; no timeout, no signal/mutex, return 0. Note dispatch gets this constant through branch-delay slot at `0x8022fb70`; `0x80044621` is unhandled. | observed, high |
| `0x80044640` | SWITCH_BUF (`_IOW('F',0x40,4)`) | `0x8022fea4` | copy u32 from user; alignment/copy failure prints `printk("switch buf err\n")` (`0x8063c8f4`) and returns -EFAULT; else stores `(value!=0)` to global `0x807785f4`; no other kernel reference found. | write observed; semantics inferred/unknown |
| `0x80044650` | GET_INFO (`_IOW('F',0x50,4)` constant; 0x24-byte payload) | `0x8022ff00` | zero stack 0x24; if `pdata+0x60==0` return 14 (`-EFAULT`); else call callback `pdata+0x60(buf)` and copy 0x24 to user; on this board pdata+0x60=0 → always 14. | observed, high |
| `0x80044651` | set stored video-memory phys (`_IOW('F',0x51,4)`), public `JZFB_SET_VIDMEM` analogue | `0x8022fcb4` | copy u32 from user into `par+0x70` (`vidmem_phys`); -EFAULT on bad ptr; does not update queue block `0x80778598`, so no effect on the next TE address (vsync overwrites desc databuf from queue). | observed, high |
| `0x80044660` | GET_EMPTY_BUF (`_IOW('F',0x60,4)` encoding; HiBy name from player/log) | `0x8022ff58` | lock `+0x144`; if suspended==0 scan state[0..1] for 0 (lowest free); if none `msleep(2)` and repeat forever; if suspended!=0 pick `last_queued` (B+0x1c) normalized to 0/1; store `last_get=B+0x18`; if idx<2 state[idx]=1; unlock; copy idx to user int* (bad ptr returns -EFAULT after state already marked=1 → leak). | observed, high |
| `0x80044661` | START_DMA (`_IOW('F',0x61,4)`) | `0x80230040` | **arg completely ignored**; load `par+0x1a4`; lock `+0x144`; idx=`last_get` (B+0x18); if idx<2 set state[idx]=2 and `last_queued`(B+0x1c)=idx; if suspended==0 increment global pending count `0x80778594`; unlock; return 0. No user access. | observed, high |
| `0x40044700` | `_IOR('F',0x100,4)` `JZFB_GET_MODENUM` | `0x8022fbf8` | copy 4 bytes from `pdata` (num_modes=1) to user; bad alignment/copy failure returns 0 without error (copy result ignored). | observed, high |
| `0x40044701` | `_IOR('F',0x101,4)` `JZFB_GET_MODELIST` | `0x8022fc2c` | kmalloc(num_modes*4,0x80d0 zeroed); for i=0..n-1 copy `pdata->modes[i].flag` if non-zero; copy n*4 to user (result ignored); kzfree; returns 0. On board returns `[1]`. | observed, high |
| `0x80044703` | `_IOW('F',0x103,4)` `JZFB_SET_MODE` | `0x8022fcec` | copy u32 flag (bad ptr → -EFAULT); scan pdata modes for `flag==value`; on match call `jzfb_videomode_to_var(&info->var, mode, pdata->lcd_type)` then `jzfb_set_par(info)` and return its result; no match logs `"Not find equal video mode at pdata"` (`dev_info`) and returns -EFAULT (delay slot at `0x8022fda0`). | observed, high |
| `0x80044704` | `_IOW('F',0x104,4)` `JZFB_ENABLE` | `0x8022fd74` | copy u32 (bad ptr/failure logs `"copy FB enable value failed\n"` via `_dev_info` and returns -EFAULT); if non-zero `jzfb_enable(info)`, else `jzfb_disable(info)`; return 0. | observed, high |
| `0x80044702` | public `JZFB_SET_VIDMEM` encoding `_IOW('F',0x102,4)` | — | **not handled**: falls to default return 0. (The dead `addiu 0x4702` at `0x8022fb58` is overwritten before compare.) HiBy's functional equivalent is 0x80044651. | observed, high |
| any other | default | `0x8023009c` | return 0 (v0=0), not `-ENOTTY`. | observed, high |

### 5.1 Exact queue pseudocode (from `0x8022ff58-0x80230098`)

```
GET_EMPTY_BUF:
  lock(par->suspend_lock)                         # par+0x144
  if (par->suspended == 0) {                      # par+0x1a4
      while (1) {
          for (idx=0; idx<2; idx++)
              if (B->state[idx] == 0) goto found;
          msleep(2);                              # loop holds mutex, no signal/timeout
      }
  } else {
      idx = B->last_queued;                       # B+0x1c
      if (idx < 0 || idx >= 2) idx = 0;
  }
found:
  if (idx < 2) { B->last_get = idx; B->state[idx] = 1; }
  unlock(par->suspend_lock)
  copy_to_user(arg, &idx, 4)                      # state already changed; failure returns -EFAULT (leaks idx)
  return 0

START_DMA:
  suspended = par->suspended;                     # arg not read at all
  lock(par->suspend_lock)
  idx = B->last_get;
  if (idx < 2) { B->state[idx] = 2; B->last_queued = idx; }
  if (suspended == 0) pending_count++;            # global 0x80778594
  unlock(par->suspend_lock)
  return 0
```

---

## 6. Double-buffer queue, TE start and LCDC EOF completion

Define `B = 0x80778598` (`.bss`, written in probe `0x8022f690-0x8022f738`).
`pending = 0x80778594`; `monitor_flag = 0x80778590`; `par = *(0x8077858c)`;
`monitor_armed = 0x807785b8`.

| B offset | Address | Field | Initial value / writer |
|---|---|---|---|
| `+0x00` | `0x80778598` | `dma[0]` framebuffer buffer0 DMA address | probe `0x8022f6ec` = par->vidmem_phys |
| `+0x04` | `0x8077859c` | `dma[1]` buffer1 DMA address | probe `0x8022f70c-710` = dma[0] + half |
| `+0x08` | `0x807785a0` | `half_size` | probe `0x8022f6b4` = smem_len/2 = 0xA9000 |
| `+0x0c` | `0x807785a4` | `state[0]` | 0; GET sets1, START/pan sets2, vsync sets3, EOF IRQ/new-front clears0 |
| `+0x10` | `0x807785a8` | `state[1]` | same |
| `+0x14` | `0x807785ac` | `front` (active/DMA index) | 0 in probe; vsync handler updates |
| `+0x18` | `0x807785b0` | `last_get` | 0; GET writes |
| `+0x1c` | `0x807785b4` | `last_queued` | 0; START/pan write; GET-suspended reads |

State transitions (all **observed** in code):
1. **GET** `0→1`, sets `last_get=idx`; returns lowest free (0 preferred).
2. **START** sets `state[last_get]=2`, `last_queued=last_get`; if not suspended
   increments `pending` (`0x80778594`). No check that a GET happened; repeated
   START increments pending with state already 2.
3. **TE (`vsync_handler` `0x8022df58`)**:
   - clears `monitor_flag` if set;
   - if `pending==0` return;
   - picks `idx=0` if `state[0]==2`, else `idx=1` if `state[1]==2`, else
     `idx=-1` → clears `pending=0` and returns;
   - `addr = B->dma[idx]`; if zero returns without clearing state;
   - if `idx != front` and `front<2`, sets `state[front]=0` (old front freed);
     sets `front=idx`, `state[idx]=3`, `framedesc[0]->databuf=addr`;
   - if `SLCDC_STATE & 1` (BUSY) return 1 without writing CTRL or decrementing
     `pending`; else `SLCDC_CTRL |= 0x6` (DMA_MODE|DMA_START), `pending--`.
4. **LCDC EOF IRQ (`jzfb_irq_handler` `0x8022e0a0`)**: reads
   `LCDC_STATE`; if bit `0x20` (EOF) and `front<2` sets `state[front]=0`, clears
   EOF by writing `state & ~0x20`; bit `0x8` (OFU) clears OFU, increments
   `par+0xc`; when old count >= 0x65 clears `par+0xc=0`, clears `LCDC_CTRL` bit
   `0x800` (OFUM), logs `"disable OFU irq\n"`.
5. **FBIOPAN_DISPLAY (`jzfb_pan_display`)**: if `par->enabled==0` logs
   `"pan_display: lcd is disable?"` and returns -EINVAL; if pdata+0x78 !=0 (TE):
   gets `front`; if `<2` sets `state[front]=2`, `last_queued=front`; increments
   `pending`; returns 0. If pdata+0x78==0: writes `SLCDC_CTRL |= 6` directly.
   Ignores `var`/yoffset. Does not take `+0x144` mutex (data race with GET/START
   **inferred**).
6. **Watchdog (`vsync_monitor` `0x8022f108`)**: every 500 ms; if `monitor_flag`
   still set (no TE since last pass), prints `"reset mcu\n"` (`0x8063c65c`),
   locks `+0x144`, calls `jzfb_suspend`, sets `par->suspended=1`, calls
   `jzfb_resume`, sets `par->suspended=0`, unlocks; sets `monitor_flag=1` and
   requeues delayed work 500 ms. Armed by `jzfb_resume` if `0x807785b8` clear.
7. **Legacy path**: if pdata+0x78==0 (not this board), resume initializes
   `0x80778570` timer with `vsync_dumy_timer_func` every 15 ms (calls
   `vsync_handler(0,0)`), suspend deletes it.

Hazards (mostly **inferred**, high from code):
- **Leak/hang**: `par+0x1a4`/release do not reset state; process death or close
  between GET and START leaves state=1 forever; two leaks → next GET loops in
  `msleep(2)` with mutex held (task unkillable, likely until reboot). **observed
  mechanism; consequence inferred.**
- **Stale buffer**: after idle/EOF both states 0, GET returns 0 again; buffer1
  can be arbitrarily old. Damage must be tracked per returned index (verify-a).
- **GET suspended**: returns `last_queued` normalized, marks state=1, no blocking
  (observed). **START suspended**: sets state=2 and last_queued but does not
  increment `pending`, so after `SET_SLEEP(0)` a queued state=2 may not be kicked
  until a subsequent GET/START or pan; state update while suspended is
  internally odd. **observed code; runtime effect inferred.**
- **SLCDC busy at TE**: `vsync_handler` sets state=3 and `front=idx` and writes
  descriptor before checking BUSY; if BUSY it returns without kick/decrement.
  Next TE will see no state==2 and clear `pending=0`, leaving state=3/front
  pinned (until EOF/power cycle). **observed path; consequence inferred, needs
  hardware test.**
- **EOF vs new front**: EOF handler frees `state[front]` at IRQ time, so if TE
  advanced `front` first while old transfer was still finishing, the newly
  started state (3) could be cleared (race **inferred**; hardware ordering not
  tested).
- **Pan lock**: pan_display does not lock `+0x144` while GET/START do; concurrent
  pan could race queue state (**inferred**).
- **Blank/SUSPEND desync**: see §4.2.

---

## 7. `jzfb_mmap` (`0x8022dea8`) and framebuffer memory geometry

Observed code (`0x8022dea8-0x8022df54`):
```
start = info->fix.smem_start        # fb_info+0xf4 = par+0x70
len   = info->fix.smem_len          # fb_info+0xf8 = par+0x68 = 1,384,448
off   = vma->vm_pgoff << 12
if (len_page_aligned + off > PAGE_ALIGN((start & 0xfff)+len)) return -EINVAL (-0x16)
vma->vm_flags |= 0x4000              # VM_IO
vma->vm_page_prot = (vma->vm_page_prot & 0xFFFFF1FF) | 0x200
                                     # public: ~_CACHE_MASK, _CACHE_CACHABLE_WA
vma->vm_pgoff = ((start & ~0xfff) + off) >> 12
ret = remap_pfn_range(vma, vma->vm_start, pfn, vm_end-vm_start, vm_page_prot)
return ret ? -EAGAIN (-0xb) : 0
```
- No cache flush is issued; the property is the MIPS write-acceleration cache
  attribute on the user mapping (public driver comment literally
  `/* Write-Acceleration */` in `jz_fb_v13__jz_fb.c:1764`). **observed mask/bit;
  public name inferred; performance unknown.**
- Buffer placement: probe's coherent framebuffer allocation (`dma_alloc_coherent`
  via ops table `0x8069cf10` at `0x8022f5c8-5f8`) stores CPU vaddr at `par+0x6c`
  and DMA phys at `par+0x70`; `B->dma[1] = dma[0] + par->size/2 = dma[0]+0xA9000`.
  The stock player computes the same split independently:
  `smem_len / (line_length*yres) = 1,384,448 / (1440*480) = 2` and uses
  `smem_len/2 = 692,224` (`0x474730-798`). **observed both sides, high.**
- `fb_info` fix: id `"jzfb"`, smem_start=par+0x70, smem_len=par+0x68,
  visual=2, ypanstep=1, line_length=1440, mmio_start/len from resource.
  **observed.**

---

## 8. Userspace contract (stock `hiby_player`, verified)

The player's FB backend (`hgl_fb`) is at `0x4741c0-0x474b1c`; detailed player
RE is in `docs/re/p32-fb-backend.md`. Kernel-relevant confirmations:

| Item | Observed player evidence |
|---|---|
| Init | `0x474680`: open `"/dev/fb0"` (`0x93848c`, O_RDWR), ioctl `0x4602` fixinfo at `0x474708`, ioctl `0x4600` varinfo at `0x474720`, `mmap64(NULL, fix.smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)` at `0x474750`; logs `fb_buffers`/`fb_bpp`; computes 2 buffers and bpp 32. |
| GET/START wrapper | `0x4741e0` with opcode in `a1` (1=GET,2=START): GET ioctl `0x80044660` @`0x474234`, stores returned int at global `0x1192a24`; START ioctl `0x80044661` @`0x47426c` with `a2=NULL`. Call sites `0x458c68/0x458c8c` and `0x8b0b78/0x8b0c1c` follow GET → blit (`0x4742a0`) → START. |
| Sleep/resume | suspend `0x474a60`: sets global flag `0x1192a78=1`, ioctl `0x80044620` @`0x474ab4`; resume `0x474960`: sets flag 0, ioctl `0x80044620` @`0x4749b4`, then ioctl `FBIOPAN_DISPLAY 0x4606` @`0x4749d0` with `&varinfo`; logs failures `0x9385b8`/`0x9385e8`. |
| No other fb ioctls | Whole-player scan found only `0x4600`, `0x4602`, `0x4606`, `0x80044620`, `0x80044660`, `0x80044661` used on fb. No `0x80044630`, `0x80044640`, `0x80044650/51`, `0x800447xx`, `FBIOBLANK`, or `FBIOPUT_VSCREENINFO`. |
| Rotation | setter `0x4748e0` accepts 0 or 180; call sites `0x455434` (0) and `0x455468` (180); blitter reads global `0x1192a28` and swaps coordinates when configured 0 (see p32). |
| First open | probe leaves `par+0x1a4=1`; first `open("/dev/fb0")` enters `jzfb_open` `0x8022fa94`, sees suspended flag, calls `jzfb_resume` → `jzfb_set_par` + `jzfb_enable`; this is when mode setup/panel init (unless U-Boot shortcut) happens. **observed kernel path; player open observed.** |

---

## 9. Confirmations and corrections to earlier reports / likely pitfalls

1. **Confirmed** verify-a / display: `START_DMA` ignores its argument; GET returns
   lowest free index; SET_SLEEP nonzero suspends; PAN ignores yoffset and
   re-queues front; buffer1 is at 692,224; two-buffer tearing semantics; 243
   refresh computed. Evidence: §5, §6, §7.
2. **Clarify** direction/size labels: `0x80044650` has constant encoding
   `_IOW('F',0x50,4)` (MIPS `_IOC_WRITE`), although its handler copies a 0x24-byte
   struct back to user; `0x80044660` encodes `_IOW('F',0x60,4)` under MIPS
   headers; don't infer access direction solely from the name.
3. **Correction/clarification** `docs/design/RE-FINDINGS.md`:
   - `0x80044702` (`JZFB_SET_VIDMEM` encoding) has no handler in this build (returns
     0); the confirmed setter is `0x80044651` writing `par+0x70`.
   - `0x80044650` GET_INFO returns `-EFAULT` (14) on this board because
     `pdata+0x60=0`; it is not a usable info query.
   - `0x80044640` "switch buf" error path actually calls dev_info string
     `"switch buf err\n"` (`0x8063c8f4`) and returns `-EFAULT`, not 0.
   - `vsync_handler` checks `SLCDC_STATE` busy **after** setting state=3/front
     and descriptor databuf; if busy it returns without decrementing pending and
     leaves a state-3 buffer (see §6).
   - Queue state block is at `0x80778598` (`state[0]` at `0x807785a4`,
     `state[1]` at `0x807785a8`); not `0x8077859c` as base.
4. **New/refined**:
   - `GET_EMPTY_BUF` marks `state[idx]=1` before `copy_to_user`; bad user pointer
     returns -EFAULT but leaks the buffer; `GET` while suspended returns
     `last_queued` normalized instead of scanning/blocking.
   - `jzfb_blank` doesn't use `jzfb_disable`/clocks/power and can clear the
     suspended flag without resume; mixing with SET_SLEEP is unsafe.
   - `jzfb_mmap` sets `_CACHE_CACHABLE_WA` (0x200) and `VM_IO`; it uses
     `remap_pfn_range` not ioremap.
   - `jzfb_set_par` sets `cgu_lcd` to 1 MHz around SLCD init then 42 MHz; the
     computed 243 Hz is metadata only (no panel blanking fields in the mode).
   - `var.pixclock` reported to userspace is 96,450 ps, while the hardware clock
     comes from `mode->pixclock=23809 ps`; `jzfb_videomode_to_var` leaves
     `yres_virtual=yres` (not 2*yres) in HiBy's build.
   - Unknown fb ioctl returns 0 rather than -ENOTTY.
   - `jzfb_suspend_pm/resume_pm` are unreferenced dead helpers; no dev_pm_ops.
5. **Cross-refs**: panel/bridge command stream and 73-entry decode are in
   `docs/re/k02-ssd2805.md`; TE/vsync queue timing and GPIO51 detail in
   `docs/re/k03-te-vsync.md`; player blitter/suspend wrapper detail in
   `docs/re/p32-fb-backend.md`. Our report intentionally re-derived the kernel
   controller/ioctl/write values independently and agrees with their core
   findings.

---

## 10. Open questions / not tested

- **Physical LCDC register base and IRQ line** were not extracted from the
  platform-device resource table (probe gets them via `platform_get_resource`
  `0x8022f1f4` and `platform_get_irq` `0x8022f7d8`, stored `par+0x64`/`+0x04`).
  All register offsets and relative behavior are verified; absolute SoC addresses
  (and IRQ number) need the board resource table or a live `/proc/iomem`
  `/proc/interrupts` check (**unknown**, low impact for the driver contract).
- **`0x80044640` switch-buffer flag** (`0x807785f4`): only writes found; no
  reader located in the full kernel disassembly. Its intended consumer/effect is
  unknown (**unknown**).
- **`0x80044650` GET_INFO payload** (0x24 bytes via `pdata+0x60`) has no callback
  on this board; struct layout/meaning unknown (**unknown**).
- **`set_window`/`set_dc` (pdata+0x50/+0x54)**: pointers exist to `0x80019ae8`/
  `0x80019ad0` but no jzfb caller found; whether another driver calls them is
  open (**unknown**).
- **SLCDC busy path at TE / EOF ordering**: static race described in §6; whether
  it can actually occur at panel timing (and whether state=3 pinned hangs
  buffering) needs hardware TE/EOF timing (**inferred, unverified**).
- **Exact `LCDC_STATE` bit semantics and write-1-to-clear behavior**: modeled from
  HiBy code + public names; hardware test needed to confirm OFU/EOF clearing and
  whether clearing `LCDC_CTRL` bit 0x800 at >100 OFU events stops only the IRQ or
  also output (public name OFUM says mask; likely IRQ mask only) (**inferred**).
- **Whether 2 is a hardware limit or driver policy**: 4 coherent descriptors are
  allocated and `desc_num=4`, but queue and ioctls hardcode exactly 2 buffers
  (`idx<2` throughout). A third buffer cannot be used via current ioctls; why
  `desc_num=4` (3 DMA0 descriptors + fg1) is public-driver convention
  (**observed, high for 2-buffer limit**).
- **Actual panel TE/refresh/frame-transfer time and memory bandwidth** remain
  unmeasured; 60 fps claim is not closed by this static report (see
  `docs/research/display.md`, `verify-a.md`).
- **Hardware validation of GET/START sequence, sleep trap, and mmap cache
  behavior** is absent; all executable paths here are static-only, and the
  player's driver wrapper was not run.

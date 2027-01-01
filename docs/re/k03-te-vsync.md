# k03-te-vsync — TE/vsync (GPIO51) + framebuffer double-buffer queue

Date: 2027-01-01. Role: `k03-te-vsync`. Static-only analysis; no device, USB, adb or
firmware execution was used.

## Inputs and method

- Kernel ELF (reconstructed, symbols present):
  `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (`.kernel` VMA `0x80010000`, `.bss` VMA `0x8072c004`; all addresses below are link
  addresses from this ELF).
- Rootfs: `firmware/firmware/v2.2-mirror-extracted/` (`usr/bin/hiby_player` strings and
  call sites only).
- Cross-checks: `docs/research/display.md`, `docs/research/verify-a.md`,
  `docs/research/synth.md`; `third_party/hw/rockbox/boot_log.txt` (Saber 2022 boot log,
  Jan 13 2023 build — corroboration only); public X1000 driver headers/sources in
  `third_party/display/x1000_src/` used only as register-name reference
  (`jz_fb_v13__regs.h`, `jz_fb_v13__jz_fb.h`, `jz_fb_v13__jz_fb.c`).
- Method: linear + targeted disassembly with
  `/opt/homebrew/opt/llvm/bin/llvm-objdump --triple=mipsel`, symbol lookup via
  `llvm-nm`, string/data inspection with `python3 -I`, and a small absolute-address
  reference scanner over the `.kernel` image. No other files were modified.

Notation: **Obs** = observed in the artifact; **Inf** = inferred from the artifact or
hardware behaviour; confidence is High / Medium / Low.

---

## 0. Executive summary

1. The TE/vsync interrupt is **GPIO 51**, requested as input/IRQ named `lcd vsync` and
   registered as Linux IRQ name `slcd_vsync`, rising-edge, handler `vsync_handler`
   (`0x8022df58`). It is set up late (first `fb_open` / resume), not at probe
   (`init_vsync` `0x80019e3c`, `uninit_vsync` `0x80019de8`).
2. `vsync_handler` is a minimal, always-returning hard IRQ handler. It runs on every TE
   edge while enabled, clears a "TE alive" flag, and if a pending frame request exists
   picks the lowest-index **queued** framebuffer, rewrites descriptor 0's `databuf`,
   marks that buffer active, and pulses `SLCDC_CTRL` DMA start/mode bits.
3. Double buffering is a **4-state, 2-buffer** state machine in a small global struct at
   `0x80778598`: states `0=free`, `1=held by GET_EMPTY_BUF`, `2=queued`,
   `3=active/DMA`. `GET_EMPTY_BUF` (`0x80044660`) returns the lowest-index free buffer
   (not alternating) and blocks in a 2 ms `msleep()` loop while holding the
   suspend-lock mutex. `START_DMA` (`0x80044661`) marks the last GET index queued and
   bumps a pending counter (only when not suspended). `pan_display` re-queues the
   currently active buffer (or starts DMA directly if TE mode is disabled).
4. DMA completion is the LCDC **EOF** interrupt (`LCDC_STATE` bit 5 / `0x20`), handled by
   `jzfb_irq_handler` (`0x8022e0a0`); it clears the state of the buffer recorded in the
   active-index field to `0` (free). The same handler counts OFU (output FIFO underrun,
   bit `0x08`) events and disables the OFU interrupt after the counter exceeds 100,
   logging `disable OFU irq`.
5. A 500 ms delayed-work watchdog (`vsync_monitor`, `0x8022f108`) resets the panel
   (`printk("reset mcu")` + `jzfb_suspend`/`jzfb_resume`) if no TE handler call was seen
   in the interval. If the board platform data says TE is not used, a 15 ms dummy timer
   (`vsync_dumy_timer_func`, `0x8022e058`) substitutes for TE.
6. Main hazards (static): a process dying between GET and START leaks a state-1 buffer
   forever (`jzfb_release` is a no-op); two leaks make the next GET sleep forever in an
   uninterruptible loop while holding `par+0x144`; `pan_display` does not take that
   mutex; the SLCDC-busy path in `vsync_handler` can leave a queued buffer in state 3;
   EOF completion frees by the *current* active index at IRQ time.

---

## 1. Key symbols, globals, struct offsets

### 1.1 Symbols (all in `vmlinux.elf`)

| Address | Symbol | Role | Evidence | Label/conf |
|---|---|---|---|---|
| `0x80019de8` | `uninit_vsync` | TE IRQ teardown (`disable_irq`, clear init flag) | disasm `0x80019de8-0x80019e38`; pointer in pdata `0x8069c90c` | Obs High |
| `0x80019e3c` | `init_vsync` | GPIO51 request + `gpio_to_irq` + `request_threaded_irq` | disasm `0x80019e3c-0x80019f38`; pointer in pdata `0x8069c908` | Obs High |
| `0x8022df58` | `vsync_handler` | GPIO51 TE hard-IRQ handler | disasm `0x8022df58-0x8022e054`; passed to `init_vsync` at `0x8022efa4` | Obs High |
| `0x8022e058` | `vsync_dumy_timer_func` | fallback 15 ms software "TE" timer | disasm `0x8022e058-0x8022e098`; timer function pointer set in `jzfb_resume` `0x8022efe0` | Obs High |
| `0x8022e0a0` | `jzfb_irq_handler` | LCDC controller IRQ: EOF frees buffer, OFU counter | disasm `0x8022e0a0-0x8022e158`; `request_threaded_irq` at `0x8022f81c` | Obs High |
| `0x8022e15c` | `jzfb_pan_display` | FBIOPAN path; re-queues active buffer | disasm `0x8022e15c-0x8022e1f8` | Obs High |
| `0x8022e348` | `jzfb_set_par` | mode register setup, sets CTRL EOFM/OFUM, builds descriptor chain | disasm `0x8022e348-0x8022eef0` | Obs High |
| `0x8022f108` | `vsync_monitor` | 500 ms TE watchdog delayed work | disasm `0x8022f108-0x8022f1a8`; function pointer at `0x807785c8` | Obs High |
| `0x8022f1ac` | `jzfb_probe` | initializes state struct, buffer memory, LCDC IRQ; defers power/TE init | disasm `0x8022f1ac-0x8022fa90` | Obs High |
| `0x8022fa94` | `jzfb_open` | increments open count; if suspended flag set, calls `jzfb_resume` | disasm `0x8022fa94-0x8022fb14` | Obs High |
| `0x8022fb18` | `jzfb_ioctl` | private ioctls incl. GET/START/SET_SLEEP/others | disasm `0x8022fb18-0x802300b4` | Obs High |
| `0x8022c6f0` | `jzfb_release` | empty (`return 0`) | disasm `0x8022c6f0` | Obs High |
| `0x8022eef4` | `jzfb_resume` | clocks, panel power, set_par/enable, TE setup, monitor start | disasm `0x8022eef4-0x8022f0a8` | Obs High |
| `0x8022d0c8` | `jzfb_suspend` | cancel monitor, uninit TE, wait SLCDC idle, disable, clocks, power off | disasm `0x8022d0c8-0x8022d210` | Obs High |
| `0x8022d030` | `jzfb_enable` | clears LCDC_STATE, sets `LCDC_CTRL.ENA` (bit 3) | disasm `0x8022d030-0x8022d0c4` | Obs High |
| `0x8022c9c0` | `jzfb_disable` | clears `LCDC_CTRL.ENA` | disasm `0x8022c9c0-0x8022ca30` | Obs High |
| `0x8022dea8` | `jzfb_mmap` | maps buffer memory, sets CCA bits | disasm `0x8022dea8-0x8022df54` | Obs High |

### 1.2 Global state / private driver struct

The private data is `fb_info->par` (loaded from `0x264(fb_info)` everywhere), and a
global pointer to it is stored at **`0x8077858c`** (`jzfb_probe` `0x8022f2bc`).

| Address | Meaning (name used in this report) | Evidence | Label/conf |
|---|---|---|---|
| `0x8077858c` | global `struct jzfb *par` | `sw $4,-0x7a74(0x8078...)` in probe; read by `vsync_handler`, `jzfb_irq_handler` via `param+0x60`, `jzfb_suspend/resume/open` | Obs High |
| `0x80778590` | `M` = TE-alive/missed flag (set by monitor, cleared by `vsync_handler`) | `vsync_handler` `0x8022df5c/df64`; `vsync_monitor` `0x8022f10c/f178` | Obs High |
| `0x80778594` | `T` = pending frame-request counter | `vsync_handler` `0x8022df6c/dfd4/e03c/e048`; `pan_display` `0x8022e1c8/e1d4`; `START_DMA` `0x80230084/3008c` | Obs High |
| `0x80778598` | `S` base of queue state block (see §3.1) | initialized in `jzfb_probe` `0x8022f6a4-0x8022f738`; accessed by GET/START/pan/vsync/irq | Obs High |
| `0x80778598+0x00` | `phys[0]` = buffer 0 DMA/physical address (default `0x02200000` in boot log) | probe `0x8022f6ec`; boot_log `phys0: 02200000` | Obs High (value from boot log build) |
| `0x80778598+0x04` | `phys[1]` = buffer 1 DMA/physical address (`phys[0]+0xa9000`) | probe `0x8022f6b4/f70c/f710`; `vsync_handler` `0x8022dfb8/dfbc/dfc0/e020` | Obs High |
| `0x80778598+0x08` | buffer stride/offset = `smem_len/2` = `0xa9000` = 692,224 bytes | probe `0x8022f6a8-f6b4`; boot log `size 1384448`, `phys0 02200000`, `phys1 022a9000` | Obs High |
| `0x80778598+0x0c` | `state[0]` (0 free, 1 held, 2 queued, 3 active) | see §3 | Obs High |
| `0x80778598+0x10` | `state[1]` | see §3 | Obs High |
| `0x80778598+0x14` | `active` = index last started / currently in DMA | `vsync_handler` `0x8022dfac/e000`; `jzfb_irq_handler` `0x8022e0bc`; `pan_display` `0x8022e19c` | Obs High |
| `0x80778598+0x18` | `last_get` = index returned by last GET_EMPTY_BUF | GET `0x8022ffe4`; START `0x80230054` | Obs High |
| `0x80778598+0x1c` | `last_queued` = index last queued by START or pan | START `0x80230074`; pan `0x8022e1c0`; GET suspended branch `0x8022ff74` | Obs High |
| `0x80778570` | `struct timer_list dummy_vsync_timer` | resume `0x8022efc0-f004`; dummy func `0x8022e07c/e088` | Obs High |
| `0x807785b8` | monitor-scheduled flag (`1` once delayed work armed) | resume `0x8022f00c/f090`; suspend `0x8022d0f4/d10c` | Obs High |
| `0x807785bc` | `struct delayed_work monitor_dwork` (work.func = `vsync_monitor`) | resume `0x8022f018-f088`; monitor `0x8022f184/190` | Obs High |
| `0x807785f0` | `show_fps` mode (sysfs `show_fps`/`fps_store`) | `fps_store` `0x8022dd3c` | Obs High |
| `0x807785f4` | "switch buf" flag written by ioctl `0x80044640`; no reader found | stores at `0x8022fef0/fefc`; absolute-ref scan found no other access; error string `switch buf err\n` at `0x8063c8f4` | Obs write / Inf no reader |
| `0x80752330` | `init_vsync` active/initialized flag | `init_vsync` `0x80019e40/f0c`; `uninit_vsync` `0x80019dec/e20` | Obs High |
| `0x80752334` | stored Linux IRQ number for GPIO51 TE | `init_vsync` `0x80019e6c/e9c/ea0`; `uninit_vsync` `0x80019e08/e14` | Obs High |

Private `jzfb` struct offsets used here (pointer = `par`; size 0x288 from
`framebuffer_alloc(0x288, dev)` at `0x8022f268`):

| Offset | Meaning | Evidence | Label/conf |
|---|---|---|---|
| `+0x00` | `is_lcd_en` (0 disabled, 1 enabled) | `jzfb_enable` sets 1, `jzfb_disable` clears; pan checks it | Obs High |
| `+0x04` | LCDC controller IRQ number | probe `platform_get_irq` `0x8022f7d8/f7e0`; used in `free_irq` error path `0x8022f9c0` | Obs High |
| `+0x08` | open count (incremented in `jzfb_open`) | `0x8022faa8-fabc` | Obs High |
| `+0x0c` | OFU interrupt counter | IRQ handler `0x8022e100-e13c` | Obs High |
| `+0x10` | descriptor count = 4 | probe `0x8022f2c0`; used in desc alloc `0x8022f448`, set_par loops | Obs High |
| `+0x14`, `+0x24` | clock name buffers (`lcdc%d`, second clock) | probe `0x8022f308-f32c`; clk_get `0x8022f338/f34c` | Obs High (names from strings) |
| `+0x44` | LCDC IRQ name buffer, formatted `lcdc%d` | probe `0x8022f7e4-f7f8` | Obs High |
| `+0x54` | `struct fb_info *` | probe `0x8022f2c4`; resume `0x8022ef1c` | Obs High |
| `+0x58` | `struct device *` | probe `0x8022f2c8`; error paths | Obs High |
| `+0x5c` | platform data pointer | probe `0x8022f2cc`; resume `0x8022ef14` | Obs High |
| `+0x60` | ioremap'd LCDC/SLCD registers base | probe `0x8022f3b4-f3c0`; all `regs+0x..` accesses | Obs High |
| `+0x64` | `struct resource *` from request_region | probe `0x8022f2d0`; remove `0x8022de68` | Obs High |
| `+0x68` | framebuffer allocation size `smem_len` = 1,384,448 | probe `0x8022f5c4`; boot log `size: 1384448` | Obs High |
| `+0x6c` | CPU virtual address of coherent framebuffer memory | probe `0x8022f5f4`; stored to fb_info+0x250 `0x8022f7d0` | Obs High |
| `+0x70` | DMA/physical address of framebuffer buffer 0 | probe `dma_alloc_coherent` handle `0x8022f5cc`; stored fb_info fix `0x8022f7c0`; ioctl `0x80044702` writes it | Obs High |
| `+0x7c` | command-buffer physical address used as descriptor 2 databuf | `jzfb_set_par` `0x8022e9fc-ea04`; public analog `desc_cmd_phys` | Obs/Inf Medium-High |
| `+0xcc..0xdb` | `framedesc[0..3]` pointer array (one 0x20-byte coherent descriptor each) | probe `0x8022f484-f4b4`; set_par copy loop `0x8022ea3c-eac0`; vsync uses `[0]` | Obs High |
| `+0xe0` | physical address (DMA handle) of the 0x80-byte coherent descriptor block | probe `0x8022f458` as `dma_alloc_coherent` handle out; set_par `0x8022e8c0/e9c0/e9f0` writes next-pointers | Obs High |
| `+0xcc[0]+0x04` | `framedesc[0].databuf` (source frame physical address) | vsync `0x8022e01c-e020`; public `struct jzfb_framedesc` layout confirms offset +4 = databuf | Obs High |
| `+0x104/+0x108` | `vsync_skip` map/ratio (sysfs) | `vsync_skip_w` `0x8022d39c/d3a0`, `vsync_skip_r` `0x8022ddac/ddc4` | Obs High |
| `+0x10c` | mutex ("lock") used by enable/disable/set_par and vsync sysfs | `jzfb_enable` `0x8022d074`; `jzfb_disable` `0x8022c9d8`; `set_par` `0x8022e614` | Obs High |
| `+0x144` | mutex ("suspend_lock") used by open/resume_pm/suspend_pm/SET_SLEEP/GET/START/watchdog | probe mutex_init `0x8022f300`; `jzfb_open` `0x8022fad4`; GET `0x8022ff60`; START `0x8022fbdc` | Obs High |
| `+0x1a4` | suspended flag (1 = suspended/blanked, 0 = active) | `jzfb_enable`/quiet; `jzfb_open` `0x8022fadc-faf4`; SET_SLEEP `0x8022fe2c-fe68`; probe init 1 at `0x8022f2d8` | Obs High |

Platform data (`pdata`) base is **`0x8069c888`** (pointer word at `0x8071efbc`), with
the fields used by TE setup:

| pdata offset | Value | Meaning | Evidence | Label/conf |
|---|---|---|---|---|
| `+0x00` | 1 | number of video modes | probe `0x8022f3ec`; dword at `0x8069c888` | Obs High |
| `+0x04` | `0x8069c91c` | `fb_videomode` array/pointer (360x480, pixclock 23809 ps) | probe `0x8022f3f0/f3f4`; data at `0x8069c91c` | Obs High |
| `+0x0c` | `0x8000000d` | `lcd_type` magic (`LCD_TYPE_SLCD`-like) checked in set_par | `jzfb_set_par` `0x8022eac8-ead4`; data `0x8069c894` | Obs High |
| `+0x40` | `0x80019ce8` | `power_io_init` callback; called in probe | probe `0x8022f950-f960`; pdata word `0x8069c8c8` | Obs High |
| `+0x60` | 0 | optional 0x24-byte get-info callback used by ioctl 0x80044650 (absent here) | ioctl `0x8022ff10-ff20`; pdata `0x8069c8e8`=0 | Obs High |
| `+0x64` | 0 | optional callback after probe power_io_init; 0 => probe returns early, deferring panel init to first `fb_open` | probe `0x8022f968-f96c`; pdata `0x8069c8ec`=0; boot log `lcd vsync` at 6.708s vs probe at 0.697s | Obs High |
| `+0x68` | `0x8001a0a0` | `lcd_power_on` callback used by `jzfb_resume` | resume `0x8022ef64-ef70`; pdata `0x8069c8f0` | Obs High |
| `+0x6c` | `0x80019f3c` | `lcd_power_off` callback tail-called by `jzfb_suspend` | suspend `0x8022d1c0/d1f4`; pdata `0x8069c8f4` | Obs High |
| `+0x78` | 1 | TE mode selector: nonzero = use GPIO51 hardware TE | resume `0x8022ef88-ef94`; pan `0x8022e188-1d8`; pdata `0x8069c900` | Obs High |
| `+0x7c` | 0 | dummy-timer selector (only used when `+0x78==0`): 1 = 15 ms timer | resume `0x8022ef90-efbc`; pdata `0x8069c904` | Obs High |
| `+0x80` | `0x80019e3c` | `init_vsync` function pointer | resume `0x8022ef94-efa4`; pdata `0x8069c908` | Obs High |
| `+0x84` | `0x80019de8` | `uninit_vsync` function pointer | suspend `0x8022d11c-d130`; pdata `0x8069c90c` | Obs High |

Register names/offsets used below (base = `par+0x60`; names from public
`third_party/display/x1000_src/jz_fb_v13__regs.h` and checked against values written
by firmware):

| Offset | Name | Bits used | Evidence | Label/conf |
|---|---|---|---|---|
| `+0x00` | `LCDC_CFG` | set in `jzfb_set_par` | set_par `0x8022e694` | Obs/Inf High |
| `+0x30` | `LCDC_CTRL` | `ENA` bit3 (`0x8`); `OFUM` bit11 (`0x800`); `EOFM` bit13 (`0x2000`); `BST/PINMD` top bits | enable `0x8022d098/a4`; disable `0x8022ca00/a08`; set_par `0x8022e6a0/e6a8`; IRQ handler `0x8022e124-e130` | Obs High (bits match public names) |
| `+0x34` | `LCDC_STATE` | `EOF` bit5 (`0x20`); `OFU` bit3 (`0x08`) | IRQ handler `0x8022e0a4-e0e4`; public `regs.h` | Obs High |
| `+0x40` | `LCDC_DA0` | descriptor 0 physical address (set to `framedesc[2] - 0xa0000000`) | set_par `0x8022eac4-eaf4` | Obs High |
| `+0xa4` | `SLCDC_CTRL` | bits 1|2 (`0x6`) = DMA_START \| DMA_MODE; base value `0x134`/`0x135` | vsync `0x8022e038-e044`; pan `0x8022e1d8-e1e0`; set_par `0x8022e670/e674` | Obs High (public names) |
| `+0xa8` | `SLCDC_STATE` | bit0 (`0x1`) = BUSY | vsync `0x8022e024-e030`; wait-idle ioctl `0x8022fe88-fe94`; suspend `0x8022d15c-d170`; set_par waits | Obs High |
| `+0xb0/+0xb4` | `SLCDC_WTIME/TAS` | zeroed by set_par | set_par `0x8022e684/e68c` | Obs/Inf High |
| `+0xb8` | `SLCDC_CFG_NEW` | mode flags | set_par `0x8022e67c` etc. | Obs/Inf High |
| `+0x2c0` | `LCDC_PCFG` | set to `0xc7ff2100` | set_par `0x8022e6b8` | Obs High |

---

## 2. TE/vsync interrupt on GPIO51

### 2.1 Enable path and registration (Observed, High)

| Claim | Evidence (address, symbol, file) | Label/conf |
|---|---|---|
| GPIO51 (`0x33`) is requested with name `"lcd vsync"`, converted to IRQ with `gpio_to_irq`, and registered via `request_threaded_irq`. | `init_vsync` `0x80019e78-0x80019ed4`: `gpio_request(0x33, 0x806150a0)`; `__gpio_to_irq(0x33)`; `request_threaded_irq(irq, $a1, NULL, 1, "slcd_vsync" @0x8061510c, NULL)`; string dump at `0x806150a0`, `0x8061510c` | Obs High |
| Handler registered is `vsync_handler` (`0x8022df58`). | `jzfb_resume` `0x8022efa0-0x8022efa8`: `lui $4,0x8023; jalr $2; addiu $4,$4,-0x20a8` = `0x8022df58`, where `$2 = pdata+0x80` (`init_vsync`) | Obs High |
| IRQ flags value `1` = rising-edge trigger (Linux 3.10 `IRQF_TRIGGER_RISING`), primary hard-IRQ handler with NULL thread function and NULL dev_id. | `init_vsync` `0x80019ecc`: `$6=0` (thread_fn), `0x80019ed4`: `$7=1`; `0x80019ec0/f?`: stack `dev_id=0`, `name=0x8061510c`; standard Linux 3.10 flag value (no header in tree) | Obs flags / Inf naming High |
| `init_vsync` is idempotent: stores global init flag `0x80752330` and IRQ number `0x80752334`; on re-entry after `uninit_vsync`, it calls `enable_irq(stored_irq)` instead of requesting again. | `init_vsync` `0x80019e40-e60` (flag check), `0x80019e6c-e74` (stored irq nonzero -> `enable_irq` at `0x80019f00-f0c`) | Obs High |
| `uninit_vsync` only calls `disable_irq(stored_irq)` and clears the init flag; it never calls `free_irq` or `gpio_free(51)`. | `uninit_vsync` `0x80019de8-0x80019e38`: `disable_irq` at `0x80019e14`, `sw zero,0x80752330` at `0x80019e20` | Obs High |
| `init_vsync` failure paths: if `gpio_to_irq` returns negative it prints `Unable to get vsync_irq number...`; if `request_threaded_irq` fails it prints `%s: request_irq failed with %d`, calls `gpio_free(51)` and returns `-1`. | `init_vsync` `0x80019ea4-0x80019f20`; strings `0x806150d4`, `0x80615118` | Obs High |
| No `gpio_direction_input(51)` is called in `init_vsync`; no pinctrl/mux setup is present in this function. | complete disasm `0x80019e3c-0x80019f38` only calls `gpio_request`, `__gpio_to_irq`, `request_threaded_irq`, `enable_irq`, `disable_irq`, `gpio_free` | Obs High; whether direction is already input is Inf/unverified |
| `init_vsync` is not called at `jzfb_probe`; it is called from `jzfb_resume` only when `pdata+0x78 != 0` and `pdata+0x80 != 0`. | `jzfb_resume` `0x8022ef84-0x8022efac`; probe does not reference `init_vsync` (absolute-ref scan: only pdata table `0x8069c908` and `jzfb_resume` indirect call) | Obs High |
| For this kernel's pdata, `+0x78=1`, `+0x7c=0`, `+0x80=init_vsync`, `+0x84=uninit_vsync`, so hardware TE path is selected and dummy timer path disabled. | data words `0x8069c900..0x8069c90c`; `jzfb_resume` branch at `0x8022ef88`; `jzfb_suspend` branch at `0x8022d11c` | Obs High |
| First TE setup actually happens at first framebuffer open, not boot: probe sets `par+0x1a4=1` and returns early because `pdata+0x64==0`; `jzfb_open` sees `par+0x1a4!=0`, calls `jzfb_resume`, then clears the flag. Boot log corroborates GPIO51 request at 6.708 s vs probe print at ~0.697 s. | probe `0x8022f2d8` (`par+0x1a4=1`), `0x8022f968-f96c` (check `pdata+0x64`); open `0x8022fad8-faf4`; `third_party/hw/rockbox/boot_log.txt` lines 502-505 | Obs High (boot log is different build, Jan 2023) |

### 2.2 `vsync_handler` algorithm (`0x8022df58-0x8022e054`) — Observed, High

Exact decoded order:

1. `if (M != 0) M = 0;` (`0x8022df5c-df64`). `M` is at `0x80778590`.
2. `if (T == 0) return IRQ_HANDLED;` (`0x8022df6c-df70`). `T` is at `0x80778594`.
3. Choose `idx`:
   - if `state[0] == 2` → `idx = 0`;
   - else if `state[1] == 2` → `idx = 1`;
   - else `idx = -1`.
   Evidence `0x8022df7c-dfa4`; state array at `S+0x0c`/`S+0x10`.
4. If `idx == -1`: `T = 0; return IRQ_HANDLED;` (`0x8022dfd0-dfd4`).
5. Load `phys = S.phys[idx]` (`0x8022dfb4-dfc0`). If `phys == 0`, return IRQ_HANDLED (`0x8022dfc0-dfcc`; `S.phys` at `S+0x00/+0x04`).
6. Let `old = S.active` (`S+0x14`, `0x8022dfac`). If `idx != old && old < 2`, set `state[old] = 0` (`0x8022dfd8-dff4`).
7. Set `S.active = idx` (`0x8022dff8-8022dffc/sw 0x14`).
8. Set `state[idx] = 3` (`0x8022e000-e010`).
9. Write `phys` to `*(par->framedesc[0] + 4)` = `framedesc[0].databuf` (`0x8022e014-e020`; `par+0xcc` pointer array, `par=*(0x8077858c)`).
10. If `*(regs+0xa8) & 1` (SLCDC busy): return IRQ_HANDLED without decrementing `T` (`0x8022e024-e034`, `beqzl/bnezl` to `0x8022e050` with `$2=1`).
11. Else: `*(regs+0xa4) |= 0x6` (`SLCDC_CTRL.DMA_MODE|DMA_START`), `T--`, store `T`, return `IRQ_HANDLED` (`0x8022e038-e050`).

Notes/inferences:

- The handler always returns `IRQ_HANDLED` (`1`) and never disables its own IRQ. Because `init_vsync` leaves IRQ enabled until `uninit_vsync`, the handler wakes on every TE edge even when idle (Observed code; consequence Inf High).
- `T` is a pending-request counter, not a simple flag: START/pan increment, successful start decrements; if `T!=0` but no buffer is in state 2, the handler resets `T=0` (`0x8022dfd0-dfd4`).
- Selection is fixed priority buffer 0 before buffer 1, not alternating (Observed).
- `S+0x08` buffer offset is not used in this handler; only `S+0x00/+0x04` and `S+0x0c/+0x10/+0x14`.
- If the SLCDC busy check succeeds, the handler has already updated `active`, `state[idx]=3`, and `framedesc[0].databuf`, but did not pulse start and did not decrement `T` (Observed). The next TE may then see no state-2 buffer and clear `T`; whether a later EOF IRQ frees state 3 is timing-dependent (Inf; see open questions).

### 2.3 Suspend/resume TE lifecycle (Observed, High)

- `jzfb_suspend` (`0x8022d0c8`):
  1. If monitor flag `0x807785b8 != 0`: `cancel_delayed_work(&0x807785bc)` and clear flag (`0x8022d0f4-d10c`).
  2. If `pdata+0x78 != 0` and `pdata+0x84` (`uninit_vsync`) non-null, call it with argument `vsync_handler` (`0x8022d110-d134`; `lui $4,0x8023; addiu $4,$4,-0x20a8` = `0x8022df58`; `uninit_vsync` ignores the argument).
  3. Else if `pdata+0x7c == 1`, `del_timer(&0x80778570)` (`0x8022d13c-d154`).
  4. Wait up to 501 × 1 ms (`$18=0x1f5`) while `SLCDC_STATE & 1` (`0x8022d15c-d180`); no error message if still busy.
  5. `jzfb_disable(fb_info)` (`0x8022d184`), disable both clocks, then tail-call `pdata+0x6c` (`lcd_power_off`) if non-null (`0x8022d18c-d1f4`).
- `jzfb_resume` (`0x8022eef4`):
  1. Enables both clocks if disabled (`0x8022ef18-ef50`).
  2. If `par->is_lcd_en == 0`: calls optional `pdata+0x68` (`lcd_power_on`), then `jzfb_set_par(fb_info)`, then `jzfb_enable(fb_info)` (`0x8022ef58-ef84`).
  3. TE setup: if `pdata+0x78 != 0`: if `pdata+0x80` (`init_vsync`) non-null, call `init_vsync(vsync_handler)` (`0x8022ef88-efac`). Otherwise if `pdata+0x7c == 1`: init timer at `0x80778570` with function `vsync_dumy_timer_func` (`0x8022e058`) and arm with `msecs_to_jiffies(15)` (`0x8022efb4-f008`).
  4. If monitor flag `0x807785b8 == 0`: initialize delayed work at `0x807785bc` with work func `vsync_monitor` (`0x8022f108`), timer function `0x800503f0` (delayed_work_timer_fn), and queue it for `msecs_to_jiffies(500)`; set flag `0x807785b8=1` (`0x8022f018-f090`).
- `jzfb_suspend_pm` / `jzfb_resume_pm` (PM callbacks) use the same `par+0x1a4` flag and call suspend/resume under `par+0x144` mutex (`0x8022d214-270`, `0x8022f0ac-104`).
- `jzfb_release` is literally `return 0` (`0x8022c6f0`); it does not decrement open count or clear queue state (Observed).

### 2.4 Software fallback TE timer (Observed code; disabled on this board)

| Claim | Evidence | Label/conf |
|---|---|---|
| If `pdata+0x78==0 && pdata+0x7c==1`, `jzfb_resume` arms timer at `0x80778570` with function `vsync_dumy_timer_func`, first expiry 15 ms. | `jzfb_resume` `0x8022efb4-f004`; `init_timer_key` at `0x8022efd0`, `sw 0x8022e058,0x10(timer)` at `0x8022efe4`, `mod_timer` at `0x8022f000` | Obs High |
| `vsync_dumy_timer_func` calls `vsync_handler(0,0)` directly, then re-arms itself for `jiffies + msecs_to_jiffies(15)`. | `0x8022e058-e09c`: `jal 0x8022df58` at `0x8022e068`; `lw jiffies` (`0x8069e240`), `msecs_to_jiffies(15)`, `mod_timer(0x80778570,...)` at `0x8022e07c-e088` | Obs High |
| On this board pdata `+0x78=1`, so this timer path is not used; hardware GPIO51 TE is used instead. | data `0x8069c900=1`; resume branch `0x8022ef88` | Obs High |
| In fallback mode the dummy timer still calls `vsync_handler`, which clears `M`, so `vsync_monitor` cannot distinguish a dead hardware TE from this timer; watchdog reset would be suppressed. | handler path `0x8022df5c-df64`; timer `0x8022e068`; monitor checks `M` `0x8022f10c-f120` | Inf High |

### 2.5 TE watchdog `vsync_monitor` (`0x8022f108-0x8022f1a8`) — Observed, High

- Runs as delayed work from `0x807785bc` every 500 ms (`msecs_to_jiffies(0x1f4)` at
  `0x8022f170-f190`), rescheduling itself unconditionally at the end
  (`queue_delayed_work_on(1, *(0x80692780=system_wq-like ptr), 0x807785bc, delay)`;
  `0x8022f17c-f194`).
- On entry reads `M` (`0x80778590`, `0x8022f10c`).
  - If `M != 0`: `printk("reset mcu\n")` (`string 0x8063c65c`, `0x8022f128-f134`);
    `mutex_lock(par+0x144)`; `jzfb_suspend()`; `par+0x1a4=1`;
    `jzfb_resume()`; `par+0x1a4=0`; `mutex_unlock` (`0x8022f138-f168`). The
    `par+0x1a4=1` write is in the delay slot of the `jzfb_resume` call
    (`0x8022f154-f158`), then cleared after (`0x8022f15c-f160`).
  - Regardless of whether reset happened, sets `M = 1` (`0x8022f16c-f178`) before
    re-arming the work.
- Because `vsync_handler` clears `M` on every TE edge (`0x8022df5c-df64`), `M` is 0 at
  the next monitor run iff at least one TE edge/`vsync_handler` call occurred in the
  preceding interval. If no call occurred, `M` is still 1 and the monitor logs
  `reset mcu` and power-cycles the panel; if TE remains dead it repeats about every
  500 ms (Inf High from observed logic).
- Effects/consequences of watchdog reset (Inf Medium):
  - `jzfb_suspend` calls `uninit_vsync` (disables GPIO51 IRQ) and cancels the monitor
    delayed work/clears `0x807785b8`; `jzfb_resume` re-initializes the monitor work and
    re-enables TE via `init_vsync` (`enable_irq` path).
  - Queue state (`S` states and `T`) is **not cleared** by either suspend or resume
    (`jzfb_suspend`/`jzfb_resume` do not write `S`), so pending state survives a
    watchdog reset; any state-1 leak also survives.
  - `vsync_monitor` then queues the same delayed work again after reset
    (`0x8022f16c-f194`), after `jzfb_resume` already initialized and queued it during
    the reset; net effect is a re-arm of the same work object (no separate work
    allocated), but the sequence is unusual and worth testing on hardware (Inf).

---

## 3. LCDC controller IRQ and DMA completion

### 3.1 Probe registration (Observed, High)

- `jzfb_probe` gets IRQ via `platform_get_irq(pdev, 0)` (`0x8022f7d8`), stores it in
  `par+0x04` (`0x8022f7e0`), formats IRQ name at `par+0x44` with `"lcdc%d"` string
  `0x8063c814` (`0x8022f7ec-f7f8`), and calls
  `request_threaded_irq(irq, 0x8022e0a0, NULL, 0, par+0x44, par)` at
  `0x8022f800-f820` (handler `$5=0x8022e0a0`, thread_fn `$6=0`, flags `$7=0`,
  stack name `par+0x44`, dev_id `par`).
- If registration fails, probe logs `"request irq failed"` (`0x8063c81c`) and unwinds
  (`0x8022f8a4-f8b4`).
- The handler is a hard IRQ (`thread_fn == NULL`); it does not take any mutex/spinlock
  in the function (Observed disasm; no locking calls).

### 3.2 `jzfb_irq_handler` (`0x8022e0a0-0x8022e158`) — Observed, High

Decoded order:

1. `state = *(regs+0x34)` (`LCDC_STATE`), where `regs = *(par+0x60)` and `par` is `dev_id` passed as `$5` (`0x8022e0a0-e0a8`).
2. **EOF** (`state & 0x20`):
   - `idx = S+0x14` (`S.active`, `0x8022e0bc`).
   - If `idx < 2`: set `state[idx] = 0` (free) — `0x8022e0c0-e0dc` (writes `0` at `S+0x0c+4*idx`).
   - Clear EOF by writing `*(regs+0x34) = state & ~0x20` (`0x8022e0c8-e0e4`; mask loaded as `0xffffffdf` at `0x8022e0c8/e0e0`).
3. **OFU** (`state & 0x08`):
   - Clear OFU by writing `*(regs+0x34) = state & ~0x08` (`0x8022e0e8-e0fc`; uses the original `state` value; mask `~8` loaded at `0x8022e0f0`).
   - Increment `par+0x0c` (`0x8022e100-e10c`); if new/old comparison `old < 101` returns handled; equivalently when old counter is `>=101` (on the 102nd OFU after reset from 0) (`slti $2,$2,0x65` at `0x8022e108`):
     - reset `par+0x0c = 0` (`0x8022e120`);
     - clear `LCDC_CTRL` bit `0x800` (`OFUM`) (`0x8022e124-e130`);
     - `dev_err(par->dev, "disable OFU irq\n")` (`0x8022e134-e140`, string `0x8063c550`);
     - return `IRQ_HANDLED` (`1`) (`0x8022e148-e150`).
4. Returns `1` (`0x8022e154-e158`).

Register/bit meaning cross-check: public `jz_fb_v13__regs.h` defines
`LCDC_STATE_EOF = 1<<5` (0x20), `LCDC_STATE_OFU = 1<<3` (0x08),
`LCDC_CTRL_EOFM = 1<<13` (0x2000), `LCDC_CTRL_OFUM = 1<<11` (0x800),
`SLCDC_STATE_BUSY = 1` (0xa8 bit0), `SLCDC_CTRL_DMA_START = 1<<1`,
`SLCDC_CTRL_DMA_MODE = 1<<2`. The firmware's strings and masks match these names
(`"disable OFU irq\n"`, `0x800` clear, `0x20`/`0x08` status bits), so the naming is
High confidence, though the actual silicon equality is inferred from the public X1000
driver.

### 3.3 Interrupt enable masks in `jzfb_set_par` (Observed, High)

- `jzfb_set_par` calls `jzfb_disable(fb_info)` (`0x8022e60c`), then writes LCDC
  registers. It sets `LCDC_CTRL` bits by OR-ing `local_3c` into existing `CTRL`:
  - `local_3c = 0x40002800` or `0xc0002800` (`0x8022e448-e45c`), where `0x2800` =
    `LCDC_CTRL_EOFM (0x2000) | LCDC_CTRL_OFUM (0x800)`. `SOFM (0x1000)` is not set.
  - stores to `*(regs+0x30)` at `0x8022e6a0-e6a8`.
- `LCDC_STATE` is cleared in `jzfb_enable` (`sw zero, 0x34(regs)` at `0x8022d090`) before
  setting `CTRL.ENA` bit3 (`ori 8; sw` at `0x8022d094-d0a0`).
- `jzfb_disable` clears only `CTRL.ENA` bit3 (`and ~8` at `0x8022ca00-ca08`); masks stay.

### 3.4 DMA completion notes / races

- The EOF ISR frees the buffer indexed by `S+0x14` read **at interrupt time**
  (`0x8022e0bc`), not a saved transfer index. `vsync_handler` updates `S+0x14` when it
  starts a new frame (`0x8022e000-e010`). In normal timing the LCDC EOF (end of
  transfer) precedes the next TE (start of next frame), so the EOF IRQ sees the correct
  active index; if a delayed EOF from the previous frame were delivered after a TE
  handler switched `S+0x14`, it would free the newly active buffer early (Inf Medium;
  timing unmeasured).
- The EOF clear and OFU clear each write back the original `state` value with one bit
  cleared (`0x8022e0e4`, `0x8022e0fc`). If both EOF and OFU are set in the same read,
  the second write writes `state` with the EOF bit still set. The public X1000 driver
  uses the same two-write pattern, so hardware status-bit semantics are presumably
  compatible, but this is not tested here (Observed code; Inf behavior).
- `jzfb_irq_handler` and `vsync_handler` touch the shared state block without the
  `par+0x144`/`par+0x10c` mutexes; GET/START take `par+0x144`, `pan_display` takes no
  mutex (Observed code; race potential Inf Medium).

---

## 4. Double-buffer queue and state machine

### 4.1 Initialization in `jzfb_probe` (Observed, High)

- `framebuffer_alloc(0x288, dev)` at `0x8022f268` allocates `fb_info` + private 0x288
  bytes; `par = fb_info->par` at `0x264(fb_info)`; stored global `0x8077858c`
  (`0x8022f2bc`).
- `fb_videomode_to_modelist` / `jzfb_videomode_to_var` / `jzfb_check_var` set var
  (`0x8022f3ec-f440`).
- Coherent framebuffer memory:
  - size computed at `0x8022f588-f5c4` from mode:
    `((xres+3)&~3) * (yres*2) * (bpp/8)`, rounded up to 4096;
    with xres 360, yres 480, bpp 32 → `0x152000` = 1,384,448 bytes. Stored
    `par+0x68`; boot log prints `size: 1384448`.
  - `dma_alloc_coherent` returns CPU `par+0x6c` and DMA/physical `par+0x70`
    (`0x8022f5cc-f5f4`, boot log `phys0: 02200000`).
- State block initialization (`0x8022f690-f738`):
  - `S+0x00 = phys0` (`0x8022f6ec`)
  - `S+0x08 = smem_len/2 = 0xa9000 = 692,224` (`0x8022f6b4`)
  - `S+0x04 = phys0 + S+0x08` (`0x8022f70c-f710`; boot log `phys1: 022a9000`,
    delta `0xa9000`)
  - `S+0x0c = 0`, `S+0x10 = 0` (both states free)
  - `S+0x14 = 0`, `S+0x18 = 0`, `S+0x1c = 0` (BSS zero, explicit at `0x8022f730/f738`)
  - printk at `0x8022f6c8-f720` logs `"init buffer:\n"`, `"    size: %d\n"`,
    `"    phys%d: %p\n"` (strings `0x8063c7e4/7f4/804`).
- Descriptor allocation (`0x8022f458-f4b4`): `dma_alloc_coherent(dev, desc_num<<5 = 4*0x20
  = 0x80, handle=par+0xe0)`; stores base virtual at `par+0xcc` and per-index pointers
  at `par+0xcc+4*i` for i=1..3 (base+i*0x20).
- Probe requests the LCDC IRQ (see §3.1), creates sysfs group (`0x8022f8b8-f8cc`,
  group at `0x806b6918`), registers framebuffer (`0x8022f8e8`), then calls
  `pdata+0x40` (`power_io_init`, `0x8022f954-f960`). Because `pdata+0x64 == 0`, it then
  branches to the success epilogue at `0x8022f96c-fa64` (`$17=0`) **without** calling
  `jzfb_resume`, `lcd_power_on`, `pwm_set_brightness`, or clearing `par+0x1a4`
  (Observed; boot log confirms panel GPIOs 88/16/48 requested at 0.710 s from
  `power_io_init`, while GPIO51 TE request appears only at 6.708 s).

### 4.2 State block and state meanings

`S` (`0x80778598`) holds two buffers; each buffer state is one 32-bit word:
`S+0x0c` for index 0, `S+0x10` for index 1.

| Value | Name | Set by | Cleared/overwritten by | Evidence |
|---|---|---|---|---|
| 0 | FREE | probe init; `jzfb_irq_handler` EOF; `vsync_handler` when switching away from old active | — | `0x8022f6f8/708`; `0x8022e0d8`; `0x8022dff4` |
| 1 | HELD (claimed by GET, not queued) | GET_EMPTY_BUF `0x8022fff8` (and suspended branch marks too) | only overwritten by START (→2) or GET? GET only chooses free; not reset by close/release/suspend/resume | `0x8022fff8`; `jzfb_release` empty |
| 2 | QUEUED (waiting for TE) | START_DMA `0x80230070`; pan_display `0x8022e1bc` | `vsync_handler` when it picks (→3); EOF IRQ if active idx points to it (→0) | `0x80230070`; `0x8022e1bc`; `0x8022dfe8/f?` |
| 3 | ACTIVE (DMA started/starting) | `vsync_handler` `0x8022e00c-e010` | EOF IRQ clears `state[active]` to 0 (`0x8022e0d8`); also `vsync_handler` clears previous active if switching | `0x8022e010`; `0x8022e0d8` |

Note the `vsync_handler` switch-away clear: it clears `state[old]` to 0 whenever it
picks a new index `idx != old` and `old < 2` (`0x8022dfd8-dff4`). This is redundant with
the EOF IRQ in the normal case, but is what guarantees old active not stuck if EOF was
missed.

### 4.3 Private ioctl dispatch (`jzfb_ioctl` `0x8022fb18`) — Observed, High

The dispatch tree is ordered compares (verified instruction by instruction with branch
delay-slot effects); all unhandled command numbers return 0:

| Cmd | Behavior | Evidence | Confidence |
|---|---|---|---|
| `0x80044620` | SET_SLEEP/suspend: copies u32 from user; nonzero -> if `par+0x1a4==0`, `jzfb_suspend()`, set `1`; zero -> if `par+0x1a4!=0`, `jzfb_resume()`, set `0`. Holds `par+0x144` mutex. Copy errors return `-EFAULT`. | `0x8022fde8-0x8022fe6c` | Obs High |
| `0x80044630` | Wait SLCDC idle: while `par->is_lcd_en != 0 && (*(regs+0xa8)&1)` `__udelay(1)`; returns 0. | `0x8022fe7c-0x8022fe9c` | Obs High |
| `0x80044640` | Copies u32 from user; 0 -> `*(0x807785f4)=0`, nonzero -> 1. Copy failure prints `switch buf err\n` (`0x8063c8f4`), returns `-EFAULT`. No reader of `0x807785f4` found in kernel. | `0x8022fea4-0x8022fefc` | Obs High |
| `0x80044650` | If `pdata+0x60` callback non-null, calls it with 0x24-byte stack buffer and copies 0x24 bytes to user; if null returns error 0xe. On this pdata `+0x60=0`. | `0x8022ff00-0x8022ff54` | Obs High |
| `0x80044660` | GET_EMPTY_BUF (see §4.4). | `0x8022ff58-0x8023003c` | Obs High |
| `0x80044661` | START_DMA (see §4.5). | `0x8022fbd8-0x8022fbdc`, `0x80230040-0x802300b4` | Obs High |
| `0x40044700` | Copies 4 bytes from `pdata+0x00` (number of modes, value 1) to user; returns 0 (even if access check fails). | `0x8022fbf8-0x8022fc28` | Obs High |
| `0x40044701` | Allocates `num_modes*4` (kmalloc), fills `arr[i] = modedb[i].flag` (offset `+0x34`), copies to user, frees; returns 0. | `0x8022fc2c-0x8022fcb0` | Obs High |
| `0x80044702` | Copies u32 from user into `par+0x70` (framebuffer physical address field); returns 0 or `-EFAULT`. Does not update `S.phys[0]`/`[1]`. | `0x8022fcb4-0x8022fce8` | Obs High |
| `0x80044703` | Copies u32 from user, searches `modedb[i].flag (+0x34)` for match, calls `jzfb_videomode_to_var(fb_info+0x44, mode, pdata+0xc)` and `jzfb_set_par(fb_info)`; logs `Not find equal video mode at pdata` and returns `-EFAULT` if none. | `0x8022fcec-0x8022fd70` | Obs High |
| `0x80044704` | Copies u32 from user; 0 -> `jzfb_disable(fb_info)`; nonzero -> `jzfb_enable(fb_info)`; copy fail logs `copy FB enable value failed`, returns `-EFAULT`. | `0x8022fd74-0x8022fde4` | Obs High |
| `0x80044621`, `0x80044651`, others | No matching case; returns 0. (Earlier notes that listed `0x80044651` as an ioctl are not supported by the dispatch: `0x80044702` is the handled command in that branch.) | branch dispatch `0x8022fb44-0x8022fbf4` | Obs High |

### 4.4 `GET_EMPTY_BUF` (`0x80044660`, handler `0x8022ff58-0x8023003c`) — Observed, High

Pseudo-code from disassembly:

```
mutex_lock(&par->suspend_lock);          // par+0x144, 0x8022ff60
if (par->suspended == 0) {              // 0x8022ff58 loads par+0x1a4, 0x8022ff68 test
    idx = 0;
    for (;;) {
        if (idx > 1) {                  // 0x8022ffbc test idx < 2; else msleep
            msleep(2);                  // 0x8022ffc4
            idx = 0;                    // 0x8022ffd0
        }
        if (state[idx] == 0) break;     // state array at S+0x0c, 0x8022ff90-ffa0
        idx++;                          // 0x8022ffa4 (executed only on busy, branch-likely)
    }
} else {
    idx = S.last_queued;                // 0x8022ff74 (S+0x1c)
    if (idx < 0 || idx >= 2) idx = 0;   // 0x8022ff78-ff8c clamp via movz
}
S.last_get = idx;                       // 0x8022ffe4 (S+0x18)
if (idx < 2) state[idx] = 1;            // 0x8022ffe8-fff8 (HELD)
mutex_unlock(&par->suspend_lock);       // 0x8022fffc/30000
copy_to_user(arg, &idx, 4);             // 0x80230024-3002c
return (copy ok ? 0 : -EFAULT);          // 0x80230030-3003c
```

Consequences (Observed/inferred):

- Returns the **lowest-index free buffer** (0 preferred over 1), not alternating (Obs High).
- Waits in `msleep(2)` (uninterruptible) while holding `par+0x144` and never checks
  signals; a full leak blocks forever at this call (Obs High; impact Inf High;
  corroborates verify-a).
- If suspended (`par+0x1a4 != 0`), it does not wait for a free buffer; it returns
  `S.last_queued` clamped to 0/1 (normally 0 or 1) and marks that buffer state 1 even
  if it was not free (Obs High; hazard Inf Medium).
- `arg` is checked with `(arg+4)|arg & access_mask`; copy error returns `-14`
  (`0x80230020-3003c` encoding; label Obs High).

### 4.5 `START_DMA` (`0x80044661`, handler `0x80230040-0x802300b4`) — Observed, High

```
$16 = par->suspended;                   // loaded in delay slot at 0x8022fbdc before b 30040
mutex_lock(&par->suspend_lock);         // 0x80230040-30048
idx = S.last_get;                       // 0x80230054 (S+0x18)
if (idx < 2) {                          // 0x80230058
    state[idx] = 2;                     // 0x80230060-30070 (QUEUED)
    S.last_queued = idx;                // 0x80230074 (S+0x1c)
}
if (par->suspended == 0) T++;           // 0x80230078-3008c (only if not suspended)
mutex_unlock(&par->suspend_lock);       // 0x80230090-30094
return 0;                               // 0x80230098
```

- The `arg` (`$6`) is never used in this path; START ignores its argument and acts on
  the index last returned by GET (Obs High; agrees with verify-a).
- If suspended, it still marks state 2 and updates `last_queued`, but does **not**
  increment `T`; the frame will not be started by TE until a later non-suspended
  START/pan increments `T` (Obs High; consequence Inf Medium).

### 4.6 `FBIOPAN_DISPLAY` path `jzfb_pan_display` (`0x8022e15c-0x8022e1f8`) — Observed, High

Pseudo-code:

```
if (par->is_lcd_en == 0) {              // 0x8022e160-e188
    printk("pan_display: lcd is disable?\n"); // string 0x8063c564
    return -EINVAL;
}
if (pdata->te_mode == 0) {              // pdata+0x78 == 0, 0x8022e188-e190
    *(regs+0xa4) |= 0x6;                // SLCDC_CTRL DMA_MODE|DMA_START direct start
} else {                                // hardware TE mode (this board)
    idx = S.active;                     // 0x8022e19c (S+0x14)
    if (idx < 2) {                      // 0x8022e1a0
        state[idx] = 2;                 // 0x8022e1b8-e1bc (re-queue current active buffer)
        S.last_queued = idx;            // 0x8022e1c0 (S+0x1c)
    }
    T++;                                // 0x8022e1c8-e1d4 (always increments, even if idx invalid)
}
return 0;
```

- `var` (`$4` in standard `fb_pan_display(var, info)`; here `param_2` in decomp) is never
  read; `yoffset`/`yres_virtual` are ignored (Obs High; agrees with display.md/verify-a).
- It re-queues the **currently active** buffer, not a newly drawn one; `pan` is
  effectively "show active buffer again" in TE mode (Obs High).
- It does not take `par+0x144` mutex and does not call GET (Obs High; race potential Inf).
- In non-TE mode (`pdata+0x78==0`), it does not touch queue states/T and directly sets
  `SLCDC_CTRL` bits 1|2; this could start DMA of whatever `framedesc[0].databuf`
  currently holds (Inf Medium).

### 4.7 Lifecycle transitions that affect queue state

| Event | Queue-state effect | Evidence | Label/conf |
|---|---|---|---|
| Probe | all states 0, `active=0`, `last_get=0`, `last_queued=0`, `T=0`, `M=0` (BSS/expl init) | probe `0x8022f690-f738`; `.bss` zero | Obs High |
| `fb_open` | increments `par+0x08`; if `par+0x1a4!=0`, calls `jzfb_resume` and clears flag; no queue state change | `0x8022fa94-0x8022fb14` | Obs High |
| `fb_release` | no-op; no state/leak cleanup | `0x8022c6f0` | Obs High |
| `SET_SLEEP` nonzero / `suspend_pm` | `jzfb_suspend` (uninit TE, cancel monitor, wait idle, disable LCD, clocks off, power off), flag=1; queue states/T unchanged | `0x8022fde8-fe6c`, `0x8022d0c8-d210`, `0x8022d214-d270` | Obs High |
| `SET_SLEEP` zero / `resume_pm` / first open | `jzfb_resume` (power on, set_par, enable, init/enable TE, start monitor), flag=0; queue states/T unchanged | `0x8022eef4-f0a8`, `0x8022f0ac-104`, `0x8022fa94-fb14` | Obs High |
| Watchdog missed TE | `jzfb_suspend`/`jzfb_resume` under `par+0x144`; queue states/T unchanged; monitor re-armed | `0x8022f108-f1a8` | Obs High (effects Inf) |
| ioctl `0x80044704(0/1)` | calls `jzfb_disable`/`jzfb_enable` only; does not init/uninit TE or clear/queue buffers (if disabled while TE active, `vsync_handler` still runs; pan returns -EINVAL) | `0x8022fd74-fde4`; enable/disable | Obs; side effects Inf Medium |
| ioctl `0x80044702` | writes `par+0x70` only; queue `S.phys[]` unchanged until next `set_par`/probe-like use | `0x8022fcb4-fce8` | Obs High |

### 4.8 Watchdog / dummy timer / TE interaction summary

| Mode | pdata values | TE source | Watchdog behavior | Evidence | Label/conf |
|---|---|---|---|---|---|
| Hardware TE (this board) | `+0x78=1`, `+0x7c=0` | GPIO51 IRQ → `vsync_handler` whenever enabled (init on resume, disabled on suspend) | 500 ms delayed work checks `M`; `M` cleared by every `vsync_handler` call; if still set logs `reset mcu` and calls suspend+resume | resume `0x8022ef88-efac`; monitor `0x8022f108-f1a8`; data `0x8069c900/904` | Obs High |
| Dummy timer | `+0x78=0`, `+0x7c=1` | 15 ms timer → calls `vsync_handler` | Timer clears `M` every 15 ms, so watchdog never sees missed TE unless timer stops | resume `0x8022efb4-f008`; timer `0x8022e058-e09c` | Obs High (path not used here) |
| No TE/no timer | `+0x78=0`, `+0x7c=0` | `vsync_handler` only from pan fallback? `T` never decremented by TE; monitor sees no clears | Monitor will log `reset mcu` and suspend/resume every ~500 ms once started | resume branch `0x8022efb4`; monitor | Inf Medium (not configured here) |

---

## 5. Hazards, invariants and practical consequences

1. **GET/START leak/hang.** GET marks a buffer state 1 forever if the process dies
   before START; `jzfb_release` does nothing and `fb_open` does not reset states
   (`0x8022c6f0`, `0x8022fa94`). Two such leaks leave no state-0 buffer; the next GET
   loops `msleep(2)` holding `par+0x144` with no signal check (`0x8022ff90-ffc8`), and
   other ioctls using that mutex (SET_SLEEP, START) block behind it too. This is
   observed in code; corroborates verify-a's inferred hang. Confidence High (Obs code;
   deadlock consequence Inf High).
2. **Non-alternating buffer reuse / stale buffers.** GET returns lowest free index
   (`0x8022ff90-ffb8`), so after an idle period buffer 1 can stay stale indefinitely;
   per-index damage tracking is required (agrees with verify-a). Obs High.
3. **`vsync_handler` busy-path state.** If `SLCDC_STATE.BUSY` bit 0 is set when TE
   fires, the code has already switched `S.active` and set the queued buffer state to 3
   and rewritten `framedesc[0].databuf`, but returns without pulsing DMA start and
   without decrementing `T` (`0x8022e01c-e034`). The next TE may find no state-2 buffer
   and clear `T` (`0x8022dfd0-dfd4`), leaving that buffer at state 3 until an EOF IRQ
   clears `state[S.active]` (or forever if no EOF arrives). Whether this happens on
   hardware depends on SLCDC busy timing; unmeasured. Observed code; impact Inf Medium.
4. **EOF/TE ordering race.** EOF IRQ frees `state[S.active]` using the live active
   index (`0x8022e0bc-e0dc`). `vsync_handler` changes active index at each new frame
   (`0x8022e000`). Normal ordering (EOF before next TE) is required; a late EOF from
   the old frame would free the new active buffer early. Inf Medium; timing unmeasured.
5. **Status-register writeback with both EOF and OFU set.** The ISR writes
   `state & ~0x20` then `state & ~0x08` using the original `state`; if both bits were
   set, the second write re-writes the EOF bit as 1. Same pattern as public X1000
   driver, but hardware write semantics not tested. Obs code; Inf open.
6. **No locking in IRQ handlers; pan_display unlocked.** GET/START/pan vsync state
   updates use no atomics/locks in `vsync_handler`, `jzfb_irq_handler`, or
   `pan_display`; GET/START use `par+0x144` but ISR does not. Observed; races Inf
   Medium.
7. **Suspended GET/START quirks.** GET while suspended returns `last_queued` clamped
   and marks state 1 without finding a free buffer; START while suspended marks state
   2 but does not increment `T`. Observed code; consequences Inf Medium.
8. **Suspend/resume does not reset queue objects.** Watchdog reset cycles TE/panel
   under mutex; pending state 2/3 and leaks persist across resets; a queued frame can be
   shown right after resume if `T` remains nonzero. Observed code; consequence Inf.
9. **TE IRQ stays enabled while awake.** `init_vsync` requests once, `uninit_vsync`
   only `disable_irq`; handler is invoked at full TE rate even when idle and returns
   `IRQ_HANDLED` unconditionally. Observed; CPU cost low (short handler) but real.
10. **No `gpio_direction_input(51)`.** `init_vsync` relies on the GPIO already being
    input/pinctrl configured; not set by this function. Observed absence; whether
    bootloader/other init sets it is open.

---

## 6. Corroboration from rootfs / boot log / existing docs

| Evidence | What it confirms | Label |
|---|---|---|
| `str` in `usr/bin/hiby_player`: `(hgl_fb: W) failed to access ioctl GET_EMPTY_BUF`, `failed to access ioctl START_DMA`, `/dev/fb0`, `fb_buffers %d`, `hgl_hw_fb_resume/suspend` | Userspace uses the same `/dev/fb0` and private GET/START ioctls; matches display.md call sites | Obs High |
| `third_party/hw/rockbox/boot_log.txt` lines ~195-203: `gpio_request GPIO 88 lcd power`, `GPIO 16 lcd rst`, `GPIO 48 lcd rd`, and lines ~497-505: `init buffer:`, `size: 1384448`, `phys0: 02200000`, `phys1: 022a9000`, then `[6.708014] gpio_request GPIO 51 , name lcd vsync`, `(hgl_fb: I) fb_buffers 2`, `fb_bpp=32` | Probe runs at ~0.7 s (power_io_init GPIOs), buffers/phys addresses match `S` layout, TE GPIO51 is requested only later when player opens fb (deferred resume); `fb_buffers 2` corroborates two-buffer driver | Obs in different build (Jan 2023) High for layout, caution build differs from fw 2.2 Feb 2023 (noted verify-a) |
| `docs/research/display.md` §3 & verification corrections | GET/START/SET_SLEEP/wait-idle numbers, two-buffer stride `0xa9000`, per-buffer damage, EOF freeing, watchdog description | Confirms/cross-checks our RE; use our addresses/state details for HZ/locking-specific behavior |
| Public `third_party/display/x1000_src/jz_fb_v13__regs.h`, `jz_fb_v13__jz_fb.c` | Register names (`LCDC_CTRL`, `LCDC_STATE`, `SLCDC_CTRL`, `SLCDC_STATE`), descriptor struct layout, same `disable OFU irq` pattern, same `framedesc[2]-0xa0000000` DA0 setup | Observed reference for register semantics; firmware code independently re-disassembled |

---

## 7. Open questions / not verified

1. **Actual Linux IRQ numbers** for LCDC (`platform_get_irq(pdev,0)`) and GPIO51
   (`__gpio_to_irq(51)`) were not resolved from the resource table; only the symbolic
   names in `/proc/interrupts` (`lcdc0` for LCDC, `slcd_vsync` for TE) can be stated.
2. **GPIO51 direction/pinctrl**: `init_vsync` never calls `gpio_direction_input(51)`.
   Which code/boot stage configures PB19 as input/IRQ source (bootloader, pinctrl
   default, or GPIO request side effect) is not established statically.
3. **Real TE rate, SLCDC busy timing, DMA transfer duration, EOF-vs-TE ordering** are
   unmeasured; all state-machine race notes (busy path, late EOF, status writeback) need
   on-hardware timing/observation (static only here).
4. **Exact hardware semantics of `LCDC_STATE` writes** when EOF and OFU are both set
   (whether the public/firmware two-write pattern can re-raise EOF or is harmless)
   unverified.
5. **Purpose/reader of `0x807785f4` ("switch buf")**: only two writes in `jzfb_ioctl`
   (cmd `0x80044640`, error string `switch buf err`) were found by absolute-reference
   scan; whether another driver reads it indirectly, or it is a dead/legacy hook, is
   unresolved.
6. **`0x80044702` writing `par+0x70`** changes the fb physical address field but not
   `S.phys[0/1]`; whether any userspace caller uses this ioctl and what it expects is
   unknown.
7. **Exact DMA completion ownership**: whether `LCDC_STATE_EOF` is always generated for
   the smart-LCD descriptor chain and whether `SLCDC_STATE.BUSY` can be set exactly at
   a TE edge in real operation is unmeasured.
8. **Behavior of `jzfb_pan_display` in non-TE mode** (`pdata+0x78==0`) and of the 15 ms
   dummy timer is code-only; this board's pdata selects hardware TE, so that mode is
   not exercised here.
9. **Watchdog reset interaction with `delayed_work` re-initialization/re-queueing**
   inside `vsync_monitor` (suspend cancels/clears flag, resume re-inits/queues, monitor
   queues again after unlock) could produce workqueue warnings or duplicate timing;
   static reasoning only, needs hardware test.
10. **Cross-build differences**: boot log is Jan 13 2023 kernel; analyzed ELF is stock
    fw 2.2 (Feb 7 2023). Addresses/behaviour are from the analyzed ELF; boot log values
    match layout but are corroboration only.

---

## 8. Reproduction / artifacts in scratchpad

Private scratchpad (not repo):
`/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/k03-te-vsync/`

- `probe.asm`, `ioctl.asm`, `set_par.asm`, `vsync_handler_timer.asm`,
  `irq_handler.asm`, `pan_display.asm`, `vsync_monitor.asm`, `resume.asm`,
  `jzfb_enable_suspend.asm`, `jzfb_free_devmem_disable.asm`, `jzfb_release.asm`,
  `open.asm`, `remove_mmap.asm`, `fps_store_skip_r.asm`, `vsync_skip_w.asm`,
  `board_lcd.asm`, `jzfb_init.asm` — LLVM objdump slices.
- `findrefs.py`, `findimm.py`, `findimm2.py`, `data.py` — Python `-I` symbol/string/
  reference scanners used for absolute-address and call-site cross-checks.
- `ghidra_decompile.log` — aborted Ghidra import attempt (not used; timed out before
  decompilation; no conclusions depend on it).
- No firmware binaries were executed; no device/adb/USB access; no git operations.

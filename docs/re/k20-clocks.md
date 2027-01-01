# k20-clocks — CGU/CPM clocks, PLLs, audio clocking, and the CPM_SCRATCH reset handshake

Role: `k20-clocks`. Static RE of stock fw 2.2 (kernel + bootloader + rootfs). No device, adb, USB, emu,
or network was used. Nothing in the repo except this file was written.

Labels: **O** = observed in an artifact (code/data at the address given), **I** = inferred (reasoning
over observed facts, not measured), **D** = documented in a secondary source (Rockbox X1000 headers/code).
Confidence: **high / med / low**.

## 0. Inputs, addresses, and the one secondary reference

- Kernel: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2, 3.10.14,
  `.kernel` VMA 0x80010000, symbols intact). All kernel VAs below are from this ELF.
- U-Boot: `dumps/2027-01-01-stock/mtd0-uboot.bin` (user's unit dump, Dec 12 2020).
  SPL is the SPL image at mtd0 file offsets `0x0000-0x5fff`; U-Boot proper maps `file 0x6000 -> VA
  0x80100000` (checked with the gp-relative thunk: `_gp = 0x80156060` is stored at file 0x6008 and every
  `lui gp; addiu gp; addu gp,t9` recomputes it). U-Boot link addresses are used below; the S22 boot log
  shows U-Boot relocates itself to RAM at 0x83ed4000 at run time.
- Rootfs: `firmware/firmware/v2.2-mirror-extracted/` (init scripts, hiby_player).
- Boot log: `third_party/hw/rockbox/boot_log.txt` — **S22 reference unit**, not this user's unit; used
  only to confirm what the kernel's own printk computes.
- Secondary reference (for register/bit *names* only, cross-checked against the binary):
  `third_party/recovery/rockbox/firmware/target/mips/ingenic_x1000/`
  (`x1000/cpm.h`, `x1000/aic.h`, `x1000/pcm.h`, `x1000/tcu.h`, `x1000/wdt.h`, `x1000/ost.h`,
  `x1000/rtc.h`, `clk-x1000.c`, `aic-x1000.c`, `boot-x1000.h`, `spl-x1000.c`). These are Rockbox's X1000
  register headers, not HiBy source. Where kernel and Rockbox agree I note both; where they differ I say so.

CPM addressing quirk (O, high): physical CPM base is `0x10000000` (uncached `0xb0000000`). The kernel
stores `0xa0000000` in `__cpm_base` at `0x8055cd70` (`plat_mem_setup` 0x806ea8ac) and every CPM access
does `base + 0x10000000 + offset`. All offsets below are offsets from `0xb0000000` unless noted.

---

## 1. Bottom line

1. **The stock SPL programs the PLLs and the main clock tree; the kernel and U-Boot only read them.**
   In the user's mtd0 SPL: APLL is written `0xa9000120` = 1008 MHz, MPLL `0x98000080` = 600 MHz, and the
   final `CPM_CCR` is `0x9a052210` = CCLK 1008, L2CLK 504, H0CLK 200, H2CLK 200, PCLK 100 MHz. This
   matches the S22 boot log line `CCLK:1008MHz L2CLK:504Mhz H0CLK:200MHz H2CLK:200Mhz PCLK:100Mhz`
   exactly. Kernel has no PLL or CPU/bus divider writer and no cpufreq driver. (O for code/values; I that
   the same SPL runs on this unit — the dump is from this unit.)
2. **The kernel has a private "Ingenic custom clock" framework, not the common clk framework**: 69 clocks
   in a table at `0x80698c40`, a custom `clk_get/clk_enable/clk_set_rate` API, and a debugfs-like
   `/proc/jz/clock` interface. It builds the tree at boot from the hardware registers (`init_all_clk`
   0x806eab50), caches rates in the clock structs, and gates device clocks through CPM_CLKGR bits.
3. **Audio clocks are two-layer**: the HBC3000 FPGA is the real I2S master (from `audio.md`); the kernel
   *also* programs the SoC-side `CPM_I2SCDR`/`CPM_I2SCDR1` and `AIC_I2SDIV` (or `CPM_PCMCDR`/`PCMCDR1`
   and `PCM_DIV` for the PCM/DSD path) from three static rate tables. I2S mode selects MPLL (600 MHz),
   SPDIF mode selects SCLKA (1008 MHz). Rates are selected per sample rate, and the table produces a
   64·fs bit clock (e.g. 44100 → `M=75,N=1993,AIC_I2SDIV=7`, MCLK ≈ 22.5792 MHz).
4. **CPM_SCRATCH (`0xb0000034`) and CPM_SCRATCH_PROT (`0xb0000038`) are the U-Boot↔kernel boot-status
   registers.** Protected write sequence: write `0x5a5a` to PROT, value to SCRATCH, then `0xa5a5` to PROT.
   Only the low 16 bits are used as boot marks: `0x1a1a` = recovery, `0xa1a1` = "kernel watchdog
   signature" armed before normal boot, `0x3535` = kernel "wdt" reset marker; `0` = clean. U-Boot arms
   `0xa1a1` on normal boot, only `/etc/init.d/S99__99__end` (`echo clear > /proc/jz/reset/reset`) clears
   it; if it is still `0xa1a1` (kernel died before S99) the next U-Boot enters Recovery boot mode (mtd3).
   Volume-Up/ADC ch7 (`raw < 101`) also forces Recovery boot mode.

---

## 2. CPM register map (observed offsets; names from Rockbox `x1000/cpm.h`, O/D)

| Off | Rockbox name | Seller/kernel evidence | Confidence |
|---|---|---|---|
| 0x00 | `CPM_CCR` (kernel calls it CPCCR) | `cpm_reset`, `init_cpccr_clk` 0x806eb218, `cpccr_get_rate` 0x800172c0, `cgu_ddr` etc. | high |
| 0x04 | `CPM_LCR` | `cpu_idle_write` 0x800199f0 prints it as `lcr`; also written by SPL/U-Boot. | high |
| 0x08 | `CPM_RSR` | not touched in CGU code found | med |
| 0x10 | `CPM_APCR` (APLL) | `pll_get_rate` 0x80017490, `init_ext_pll` 0x806eb3bc; SPL writes it. | high |
| 0x14 | `CPM_MPCR` (MPLL) | same | high |
| 0x20 | `CPM_CLKGR` | `clocks_show` 0x800157b0 prints `CLKGR`; `cpm_gate_enable` 0x800173d0; `cpm_reset` 0x806ea7e4; `init_gate_clk` 0x806eb2d4 | high |
| 0x24 | `CPM_OPCR` | kernel labels it `LCR1` in `clocks_show` (`0x80614610`) and `opcr` in `cpu_idle_write` (`0x80614fb4`); `opcr_get_rate` 0x80017590; SPL sets bits 1,5 (`0x22`) early. Rockbox: OPCR, bit2 `ERCS`. | high (address), med (name semantics) |
| 0x2c | `CPM_DDRCDR` | `cgu_ddr` desc, `init_cgu_clk` special-case 0x806eb010 | high |
| 0x34 | **`CPM_SCRATCH`** | `jz_wdt_restart` 0x80012a80, `reset_write` 0x80012bf4, U-Boot 0x80101de4/0x80101cbc | high |
| 0x38 | **`CPM_SCRATCH_PROT`** | same code; key values 0x5a5a/0xa5a5 | high |
| 0x3c-0x48 | `CPM_USBPCR/RDT/VBFIL/PCR1` | not used by CGU; Rockbox names D | med |
| 0x50 | `CPM_USBCDR` | `cgu_usb` desc (idx3) | high |
| 0x54 | `CPM_MACCDR` | `cgu_macphy` desc (idx7) | high |
| 0x60 | `CPM_I2SCDR` | `cgu_i2s` audio desc; `jz_i2s_regs_show` prints it `AIC_I2SCDR` (0x804073cc) | high |
| 0x64 | `CPM_LPCDR` | `cgu_lcd` desc (idx6); jzfb `cgu_lcd` | high |
| 0x68 | `CPM_MSC0CDR` | `cgu_msc0` and `cgu_msc_mux` descs (idx5, idx9) | high |
| 0x70 | `CPM_I2SCDR1` | audio companion register written by `cgu_audio_set_rate`; Rockbox aic-x1000.c also reads/writes it | high |
| 0x74 | `CPM_SSICDR` | `cgu_ssi` desc (idx2); SFC parent is `cgu_ssi` | high |
| 0x7c | `CPM_CIMCDR` | `cgu_cim` desc (idx1) | high |
| 0x84 | `CPM_PCMCDR` | `cgu_pcm` audio desc (idx2) | high |
| 0x90-0x9c | `CPM_PSWC0ST..3ST` | `cpm_reset` writes 0,0x10,0x18,8 (same magic as Rockbox `spl_main`) | high |
| 0xa4 | `CPM_MSC1CDR` | `cgu_msc1` desc (idx4) | high |
| 0xb0/0xb4 | `CPM_INTR`, `CPM_INTR_EN` | not used in CGU | med |
| 0xc4 | `CPM_SRBC` | not used in CGU | med |
| 0xd0 | `CPM_DRCG` | `cgu_reset`? not in CGU paths inspected | med |
| 0xd4 | `CPM_CSR` | SPL waits on mux/busy bits after CCR writes; Rockbox clk-x1000.c defines SRC/CPU/AHB0/AHB2 mux bits 31..28 and busy bits 2..0 | high |
| 0xe0 | `CPM_PCMCDR1` | audio PCM companion register | high |

Other physical blocks referenced by the clock code (not part of CPM):

| Physical | Kernel uncached | Contents (O) |
|---|---|---|
| 0x10002000 | 0xb0002000 | TCU + WDT share this block: WDT registers at +0x00..0x0c (Rockbox `wdt.h`), TCU_STOP at +0x1c/+0x2c/+0x3c |
| 0x10003000 | 0xb0003000 | RTC (`x1000/rtc.h`): CR +0x00, registers to +0x48; write key `0xa55a` to +0x3c in kernel |
| 0x10020000 | 0xb0020000 | AIC: `AIC_I2SDIV` = +0x30, `AIC_DR` = +0x34, AIC+0x04 etc. (`jz_i2s_regs_show` 0x80407290) |
| 0x10070000 | 0xb0071000 | PCM controller: `PCM_DIV` at +0x14 (`0xb0071014`), written by the PCM audio-clock path |
| 0x12000000 | 0xb2000000 | OST: CTRL +0x0, CLEAR +0x8, 1FLG +0xc, 1MSK +0x10, ENABLE_SET +0x34, ENABLE_CLR +0x38 (`ost.h`) |
| 0x13000000 | 0xb3010000 | DDR controller/PHY (`0xb3011004`, `0xb3012068`, `0xb3012088` in `init_cgu_clk` cgu_ddr special case) |

Kernel `cpm_reset` (0x806ea7e4, called from `setup_init` 0x806ea85c) does: `CPM_CLKGR =
(CPM_CLKGR & 0xffcbffff) | 0x07cafffe` and writes the four PSWC magic values. Decoding the CLKGR write
with the gate-bit map below: it forces **gated** (bit=1) efuse, sfc, otg1, msc0, msc1, scc, i2c0-3, aic,
vpu, sadc, uart0, uart1, dmic, ssi0, cim, lcd, aes, mac, pcm; forces **enabled** (bit=0) nemc, uart2,
rtc, apb0, ahb0, cpu, ddr; leaves tcu, sys_ost, pdma bits unchanged. (O, high — immediate arithmetic.)

---

## 3. PLLs (APLL/MPLL) and boot clock initialization

### 3.1 SPL writes the PLLs and CCR (O, high)

User's mtd0 SPL, linear code at file offsets 0xbb4-0xc18 (decoded with rizin, raw MIPS LE):

```
0x0bc4  sw 0x55700000 -> 0xb0000000   ; CPM_CCR: SEL_SRC=EXCLK, all bus mux=SCLK_A, CE bits=1
0x0bd4  poll CPM_CSR (0xd4) & 0xf0000007 == 0xf0000000
0x0be4  clear APCR.ENABLE (bit 8), 0x0bf4 clear MPCR.ENABLE (bit 7)
0x0c0c  write CPM_APCR (0x10) = 0xa9000120
0x0c18  write CPM_MPCR (0x14) = 0x98000080
0x0c24  poll APCR bit 10 (ON) set
0x0c44  poll MPCR bit 0  (ON) set
0x0c68  write CPM_CCR = 0x55752210   ; still EXCLK source, dividers set, CE bits still 1
0x0c84  write CPM_CCR = 0x9a052210   ; final: SCLK_A=APLL, CPU=SCLK_A, H0/H2/P=MPLL
0x0c9c  poll (CPM_CSR & 0xf0000000) != 0
```

PLL fields are confirmed by Rockbox `x1000/cpm.h` (`APCR`/`MPCR`: PLLM bits 24..30, PLLN bits 18..22,
PLLOD bits 16..17, BS bit 31, LOCK bit 15/1, ON bit 10/0, BYPASS bit 9/6, ENABLE bit 8/7, PLLST bits
0..7) and by the kernel's own `pll_get_rate` (0x80017490) which computes
`24 MHz * (PLLM+1) / (PLLN+1) / (1<<PLLOD)` (reads ENABLE bits 8 for APLL, 7 for MPLL).

| PLL | register | value written by SPL | M | N | OD | rate | confidence |
|---|---|---|---|---|---|---|---|
| APLL | 0x10 | `0xa9000120` | 41 (=>42) | 0 (=>1) | 0 | **1008 MHz** | high (O + D) |
| MPLL | 0x14 | `0x98000080` | 24 (=>25) | 0 (=>1) | 0 | **600 MHz** | high (O + D) |

The Rockbox X1000 port independently uses the same two values (`clk_init_early` comment "24 MHz * 25
= 600 MHz" and `clk_init` "24 MHz * 42 = 1008 MHz", `clk-x1000.c` lines 231-266), and the kernel's audio
clock tables use 600,000,000 and 1,008,000,000 as the only two parent rates, so 24 MHz × (M+1) / (N+1)
is confirmed three ways (O/D, high).

### 3.2 Final CPM_CCR = `0x9a052210` (O, high)

Bit fields from Rockbox `CPM_CCR` plus kernel tables at `0x8055cae0` and `0x8055cb04`:

| field | bits | value in 0x9a052210 | meaning |
|---|---|---|---|
| CDIV | 3:0 | 0 | CPU divider = field+1 = /1 |
| L2DIV | 7:4 | 1 | L2 /2 |
| H0DIV | 11:8 | 2 | H0 /3 |
| H2DIV | 15:12 | 2 | H2 /3 |
| PDIV | 19:16 | 5 | PCLK /6 |
| CE_CPU/AHB0/AHB2 | 22:20 | 0 | change strobes idle (Rockbox sets them during an update then clears) |
| GATE_SCLKA | 23 | 0 | SCLKA not gated |
| SEL_H2PLL | 25:24 | 2 | H2/PCLK mux = MPLL |
| SEL_H0PLL | 27:26 | 2 | H0 mux = MPLL |
| SEL_CPLL | 29:28 | 1 | CPU/L2 mux = SCLK_A |
| SEL_SRC | 31:30 | 2 | SCLKA mux = APLL |

Result: SCLKA = APLL = 1008 MHz; CCLK = 1008/1 = **1008 MHz**; L2 = 1008/2 = **504 MHz**; H0 = 600/3 =
**200 MHz**; H2 = 600/3 = **200 MHz**; PCLK = 600/6 = **100 MHz**. The intermediate values match Rockbox
`clk_set_ccr_mux/div` sequence semantics (0x55700000 sets muxes to EXCLK/SCLK_A with CE=1; 0x55752210
sets dividers with CE still 1; 0x9a052210 selects the PLLs and clears CE). Kernel `cpccr_get_rate`
(0x800172c0) implements exactly these field shifts:
- cclk: div shift 0, parent shift 28; l2clk: 4, 28; h0clk: 8, 26; h2clk: 12, 24; pclk: 16, 24 (table
  `0x8055cae0`, 6-byte entries); 2-bit parent mux maps via `0x8055cb04` = {STOP, sclka, mpll, STOP}.
- sclka (special, flags high byte 5): no divider; 2-bit parent at bits 31:30 maps via `0x8055cad0` =
  {STOP, ext1, apll, STOP} (cpccr_get_rate copies 0x10 bytes of this table to stack).

### 3.3 Kernel/U-Boot only read PLLs

- Kernel: `init_ext_pll` (0x806eb3bc) assigns fixed rates to ext0/id1=32768, ext1/id2=24,000,000,
  otg_phy/id3=48,000,000; for apll (id5) and mpll (id6) it sets parent = ext1 and ops = `pll_get_rate`
  (0x80017490), which **only reads** APCR/MPCR. No code writes 0x10/0x14 in the kernel (search for the
  two addresses and for clk_set_rate on apll/mpll found none).
- U-Boot proper: only function 0x80100668 reads 0x10/0x14 to compute APLL/MPLL rate (same M/N/OD
  formula, used for UART/clock rate); no writes. Only the SPL writes PLL/CCR.
- CPM_CCR writes: only SPL (file 0xbc4/0xc68/0xc84). U-Boot proper has none.

**Confidence: high.** Open question: exact run-time PLL lock timing and whether the BootROM/S22's
Sep-2022 U-Boot/SPL uses the same constants (only the user's Dec-2020 mtd0 was disassembled; the S22
boot log MHz match is consistent).

---

## 4. CPU frequency, bus clocks, idle

### 4.1 CPU/bus rates

- `init_all_clk` (0x806eab50) prints the five rates at 0x806ead28-0x806ead94:
  `CCLK:%luMHz L2CLK:%luMhz H0CLK:%luMHz H2CLK:%luMhz PCLK:%luMhz` (fmt `0x806146e4`). It loads the cached
  rates from clock entries 9..13 (`base+0x16c`, `+0x194`, `+0x1bc`, `+0x1e4`, `+0x20c`) and divides by
  1,000,000. S22 boot log line 77: `CCLK:1008MHz L2CLK:504Mhz H0CLK:200MHz H2CLK:200Mhz PCLK:100Mhz`
  — exactly the decode of CCR=0x9a052210 above (O for code, O for S22 log; user's unit not measured).
- **No cpufreq / CPU scaling exists** in the stock kernel: symbol grep for `cpufreq`, `cpu_freq`,
  `clk_set_rate_cpu` has 0 hits, and the cpccr clock ops table (`0x80698b60`) has only a `get_rate`
  pointer (0x800172c0) — `set_rate` is NULL. `clk_set_rate()` (0x80015ec4) returns `-0x16` (EINVAL)
  when `ops->set_rate == 0`, so writing `/proc/jz/clock/cclk/rate` cannot change CPU frequency.
  CPU runs fixed at 1008 MHz from reset until power-off. (O, high)
- `create_cpu_core` (0x806ebb90) creates `/proc/jz/cpu/`; its `idle` file (name string `0x8063df94`,
  dir string `0x80613730`) uses `cpu_idle_write` 0x800198f0 / `cpu_idle_show` 0x800198d0.
  Writing `idle`:
  1. prints `opcr = %x`, `lcr = %x`, `clkgr = %x` from CPM+0x24, +0x04, +0x20;
  2. prints `entry idle\n`, reads CPM+0x1004 (prints as `imr0_val = %x`) and CPM+0x1024;
  3. writes `CPM+0x1004 = 0xfffc0fff`, `CPM+0x1024 = 0xffffffff`, `OST+0x38 = 1` (ENABLE_CLR),
     executes the MIPS `wait` instruction, then `OST+0x34 = 1` (ENABLE_SET);
  4. restores CPM+0x1004/0x1024 from saved values, prints `exit idle\n`, iounmaps CPM.
  (O, high for the sequence; semantics of CPM+0x1004/+0x1024 are not named in Rockbox's cpm.h: **open**.)
- Timer/clocksource clocks: `jz_clocksource_init` (0x80713364) gets clock **"ext1"** (24 MHz) and
  registers it as clocksource; it also gets gate clock **"sys_ost"** and enables it (`clk_get` 0x800159d0,
  strings at 0x80614418/0x80614420). It writes OST registers (0xb2000000 |= 8; 0xb2000034 = 2).
  `jzcpu_timer_setup` (0x807134a8) also gets "ext1" and "sys_ost" (enables the gate), writes OST
  CTRL/CLEAR/1MSK/1FLG/1DFR (`0xb2000008`, +0x10, +0x38, +0x0c, +0x14) and uses the 24 MHz rate/16.
  `jz_rtc_probe`/rtc_init uses clock **"rtc"** (gate id 34). (O, high)

---

## 5. Kernel clock framework, table, and device clock tree

### 5.1 API and data structures

- API functions (all in `.kernel`, O): `clk_get` 0x800159d0, `clk_enable` 0x80015af4, `clk_is_enabled`
  0x80015be4, `clk_disable` 0x80015bf4, `clk_get_rate` 0x80015cfc, `clk_put` 0x80015d6c,
  `clk_set_rate` 0x80015ec4, `clk_set_parent` 0x80015f84, `clk_get_parent` 0x80015ffc.
  `clk_get(dev, name)` linearly scans the table (`get_clk_sources_size` returns **0x45 = 69**,
  `get_clk_from_id` = `0x80698c40 + id*0x28`, `get_clk_id` 0x80017a30).
- Clock struct (0x28 bytes, at `0x80698c40`): `+0x00 name ptr`, `+0x04 cached rate`, `+0x08 parent ptr`,
  `+0x0c flags`, `+0x10 ops ptr`, `+0x14 enable refcount` (LL/SC), `+0x18 pending-enable flag`,
  `+0x1c is_dynamic/allocated?`, `+0x20 parent refcount?`, `+0x24 id` (used by pll_get_rate/cpccr).
  At boot `flag bit0x100` is checked by clk_get (0x80015a88): looks up `flags>>16 & 0xff` and clears
  `+0x20` of that parent. (O; field roles high, minor fields inferred)
- Flags encoding (O, high): `0x001` fixed external rate; `0x004` gate; `0x008` CCR clock;
  `0x010` CGU clock; `0x020` PLL; `0x040` CGU audio; `0x080` fixed-parent byte in bits 16..23;
  `0x200` WDT; `0x400` softclk; bits 24..31 hold a type-specific index (gate bit for gates, descriptor
  index for CGU/audio, CPCCR field index for CCR, register offset for PLLs, bit index for softclk).
  `clk_get` has a branch for flag bit 0x100 (parent lookup `flags>>16 & 0xff`, then clears parent's
  `+0x20`), but no stock table entry has 0x100 set in the image. No entry has flag bit 0x002 set.

### 5.2 Clock table (all 69 ids; O)

| id | name | type | parent / source | detail |
|---|---|---|---|---|
| 0 | (empty) | - | - | placeholder for "STOP" in mux tables |
| 1 | ext0 | EXT | 32768 Hz fixed | `init_ext_pll` id==1 => 0x8000 (32.768 kHz crystal) |
| 2 | ext1 | EXT | 24,000,000 Hz fixed | `init_ext_pll` id==2 => 0x16e3600 (24 MHz EXCLK) |
| 3 | otg_phy | EXT | 48,000,000 Hz fixed | `init_ext_pll` id==3 => 0x2dc6c00 |
| 4-5-... | (empty) | - | - | holes |
| 5 | apll | PLL | parent ext1 | reg CPM+0x10; `pll_get_rate` formula, 1008 MHz |
| 6 | mpll | PLL | parent ext1 | reg CPM+0x14; `pll_get_rate` formula, 600 MHz |
| 7 | sclka | CCR | {STOP,ext1,apll,STOP} bits31:30 | no divider; 1008 MHz final |
| 9 | cclk | CCR | {STOP,sclka,mpll,STOP} bits29:28 | div bits3:0; 1008 MHz |
| 10 | l2clk | CCR | same mux bits29:28 | div bits7:4; 504 MHz |
| 11 | h0clk | CCR | bits27:26 | div bits11:8; 200 MHz |
| 12 | h2clk | CCR | bits25:24 | div bits15:12; 200 MHz |
| 13 | pclk | CCR | bits25:24 | div bits19:16; 100 MHz |
| 17 | cgu_pcm | AUDIO | CPM_PCMCDR 0x84; desc idx2 | fields DIV_M/DIV_N, CE bit29; parent table row1 |
| 18 | cgu_cim | CGU | CPM_CIMCDR 0x7c; desc idx1 | parent {sclka,sclka,mpll,mpll}; div low 8 bits; STOP bit27 (CE29/BUSY28) |
| 19 | cgu_ssi | CGU | CPM_SSICDR 0x74; desc idx2 | parent {sclka,ext1,mpll,invalid}; div low8; STOP bit27 |
| 20 | cgu_msc_mux | CGU | CPM_MSC0CDR 0x68; desc idx9 | no divider (width 0), mux only; ops NULL |
| 21 | cgu_usb | CGU | CPM_USBCDR 0x50; desc idx3 | parent {ext1,ext1,sclka,mpll}; STOP bit27; also toggles PHY_GATE bit26 |
| 22 | cgu_msc1 | CGU | CPM_MSC1CDR 0xa4; desc idx4 | fixed parent id20 (0x14) cgu_msc_mux; (field+1)*2 |
| 23 | cgu_msc0 | CGU | CPM_MSC0CDR 0x68; desc idx5 | fixed parent id20; (field+1)*2 |
| 24 | cgu_lcd | CGU | CPM_LPCDR 0x64; desc idx6 | parent sclka/mpll; STOP bit26 (CE28/BUSY27); div low8 |
| 26 | cgu_i2s | AUDIO | CPM_I2SCDR 0x60; desc idx0 | DIV_M bits21:13, DIV_N bits12:0, CE bit29, CS/PCS bits31:30 |
| 27 | cgu_macphy | CGU | CPM_MACCDR 0x54; desc idx7 | parent sclka/mpll; div low8; STOP bit27 (CE29/BUSY28) |
| 28 | cgu_ddr | CGU | CPM_DDRCDR 0x2c; desc idx8 | init_cgu_clk special case (DDRC 0xb3011004 bit17); ops NULL |
| 30 | ddr | GATE | CLKGR bit31 | parent ext1 (flags lack 0x80); gate |
| 31 | cpu | GATE | bit30 | parent ext1; gate |
| 32 | ahb0 | GATE | bit29 | parent ext1 |
| 33 | apb0 | GATE | bit28 | parent ext1 |
| 34 | rtc | GATE | bit27 | parent ext1; rtc driver uses clk_get("rtc") |
| 35 | pcm | GATE | bit26 | parent ext1; jz-asoc-pcm uses clk_get("pcm") |
| 36 | mac | GATE | bit25 | parent ext1 |
| 37 | aes | GATE | bit24 | parent ext1 |
| 38 | lcd | GATE | bit23 | parent ext1; jzfb uses clk_get("lcd") |
| 39 | cim | GATE | bit22 | parent id 0x26 (lcd) |
| 40 | pdma | GATE | bit21 | parent ext1 |
| 41 | sys_ost | GATE | bit20 | parent ext1; clocksource/timer enable this |
| 42 | ssi0 | GATE | bit19 | parent ext1 |
| 43 | tcu | GATE | bit18 | parent ext1 |
| 44 | dmic | GATE | bit17 | parent ext1 |
| 45 | uart2 | GATE | bit16 | parent id2 (ext1) — console UART clock 24MHz |
| 46 | uart1 | GATE | bit15 | parent ext1 |
| 47 | uart0 | GATE | bit14 | parent ext1 |
| 48 | sadc | GATE | bit13 | parent ext1 |
| 49 | vpu | GATE | bit12 (Rockbox names bit12 JPEG) | parent id 0x26 (lcd) |
| 50 | aic | GATE | bit11 | parent ext1; AIC driver devm_clk_get("aic") |
| 51-54 | i2c3..i2c0 | GATE | bits10..7 | parent id 0x0d (pclk); driver builds "i2c%u" |
| 55 | scc | GATE | bit6 | parent pclk |
| 56-57 | msc1,msc0 | GATE | bits5,4 | parent pclk; jzmmc_clk_ctrl toggles two clocks from driver data |
| 58 | otg1 | GATE | bit3 | parent ext1; dwc2 probe gets "otg1" |
| 59 | sfc | GATE | bit2 | parent id 0x13 (cgu_ssi); SFC driver gets "sfc" + "cgu_ssi" |
| 60 | efuse | GATE | bit1 | parent id 0x0c (h2clk); jz_efuse_probe gets "h2clk" |
| 61 | nemc | GATE | bit0 | parent id 0x0c (h2clk) |
| 62 | wdt | WDT | flags 0x200; ops `0x80698be0` | enable=`cpm_wdt_enable` 0x80017654 (TCU stop clr/set bit16); get_rate=`opcr_get_rate` 0x80017590 |
| 66 | dmic_enable | SOFT | bit index 2 | toggles DMIC AIC registers via `dmic_start/stop` |
| 67 | i2s_enable | SOFT | bit index 1 | toggles AIC I2S start/stop (AIC+0x04 bit15/bit0) |
| 68 | aec_enable | SOFT | bit index 0 | soft mic-enable bit |

Empty slots: 4, 8, 14, 15, 16, 25, 29, 63, 64, 65. Names/strings are in the table at 0x80698c40;
the majority of name strings are in the 0x80614970-0x80614ab0 cluster.

### 5.3 CGU descriptor table (0x80698990) and audio descriptor table (0x80698ab0)

CGU descriptors (0x18 bytes each, indexed by clock flags high byte): `+0 reg offset`, `+4 STOP bit
position` (1 = clock stopped; from Rockbox CDR fields: CE = STOP+2, BUSY = STOP+1; STOP is 27 for
cgu_cim/ssi/usb/msc1/msc0/macphy/ddr, 26 for cgu_lcd because LPCDR's STOP/CE/BUSY are 26/28/27),
`+8 fixed divider` (parent / this; 1 or 2 for msc), `+0xc divider width` (number of low bits-1 mask;
8 for most, 4 for ddr, 0 for msc_mux), `+0x10 parent-table group` (table index *4 at 0x8055c530),
`+0x14 cached pending register value`. Entries 1..9: cgu_cim reg 0x7c, cgu_ssi 0x74, cgu_usb 0x50,
cgu_msc1 0xa4, cgu_msc0 0x68, cgu_lcd 0x64, cgu_macphy 0x54, cgu_ddr 0x2c, cgu_msc_mux 0x68.

Audio descriptors (0x20 bytes each, indexed by flags high byte; only idx0 cgu_i2s and idx2 cgu_pcm are
used): `+0 reg offset` (0x60 / 0x84), `+4 enable mask` (0x20000000 = CE bit29), `+8 DIV_M mask`
(0x003fe000), `+0xc DIV_M shift` (13), `+0x10 DIV_N mask` (0x001fff), `+0x14 0`, `+0x18 parent table
row` (0 for I2S, 1 for PCM), `+0x1c cached last register value`; word at `+0x20` of an audio desc is
used as the companion register offset (I2S idx0 +0x20 -> 0x70 = CPM_I2SCDR1; PCM idx2 +0x20 ->
0xe0 = CPM_PCMCDR1).

Parent-id tables:
- `0x8055c530` (CGU parent rows, 4 ids each): desc1 cgu_cim {sclka,sclka,mpll,mpll}; desc2 cgu_ssi
  {sclka,ext1,mpll,invalid}; desc3 cgu_usb {ext1,ext1,sclka,mpll}; desc4/5 msc1/msc0
  {sclka,sclka,mpll,mpll}; desc6 lcd, desc7 macphy, desc9 msc_mux {sclka,sclka,mpll,mpll}; desc8 ddr
  {invalid,sclka,mpll,invalid}.
- `0x8055c5a0` (audio parent rows): row0 I2S {ext1,sclka,ext1,mpll}; row1 PCM {sclka,ext1,mpll,invalid}.
  The bit layout matches Rockbox `CPM_I2SCDR`/`CPM_PCMCDR`: bits31:30 = (PCS<<1)|CS where CS=0 means
  external clock (24 MHz ext1) and CS=1/PCS=0 SCLKA, CS=1/PCS=1 MPLL (O/D high).
- `0x8055cae0` = CPCCR field descriptors (6 bytes each: div shift u16, parent shift u16, aux u16),
  `0x8055cb04` = CPCCR parent ids {STOP,sclka,mpll,STOP}, `0x8055cad0` = sclka parent ids
  {STOP,ext1,apll,STOP}.

Ops tables (all in `.kernel`): `0x80698a80` cgu_ops {enable,get_parent,set_parent,get_rate,set_rate}
= {0x800162bc,0x80016020,0x8001650c,0x800167c0,0x800160b0}; `0x80698b40` audio ops
{0x80016aec,0x800168b0,0x80016c14,0x80016978,0x80016d74}; `0x80698b60` cpccr ops
{enable=0,get_parent=0,set_parent=0,get_rate=0x800172c0,set_rate=0}; `0x80698b80` gate ops
{enable=0x800173d0, rest 0}; `0x80698bb0` pll ops {get_rate=0x80017490}; `0x80698be0` wdt ops
{enable=0x80017654,get_rate=0x80017590}; `0x80698c10` softclk ops {enable=0x80017864}.

### 5.4 Gate control, CGU enable quirks, and device consumers (O, high)

- `cpm_gate_enable` (0x800173d0): gate index = flags>>24; bit = 1<<index; accesses CPM+0x20 (CLKGR0).
  enable (arg!=0) clears the bit; disable sets it. An index/32 lookup array has a second slot 0, but
  every gate index is 0..31 so only CLKGR0 is ever used (dead/buggy second slot, harmless).
- `init_gate_clk` (0x806eb2d4): parent is `flags>>16 & 0xff` when (flags & 0x80), otherwise clock id 2
  (ext1 24 MHz); reads CLKGR0 snapshot cached at 0x807522d4 and sets flags bit1 "enabled" when the gate
  bit is 0.
- `cgu_enable` (0x800162bc): bit `1<<desc[4]` in the CGU register is the **STOP** bit (1 = stopped,
  0 = running; Rockbox CDR fields CE=STOP+2, BUSY=STOP+1). The op starts (clears STOP) or stops (sets
  STOP and asserts CE) the clock; the divider-update strobe is CE with a BUSY poll. `init_cgu_clk`
  sets flags bit1 "enabled" when the STOP bit is 0. For cgu_usb (desc idx3) the op also sets/clears
  **PHY_GATE bit 26** (0x04000000; Rockbox `CPM_USBCDR_PHY_GATE`). When a divider must change while a
  CGU clock cannot take it immediately, `cgu_set_rate` stores a pending register value in desc+0x14 and
  later consumes it through the same STOP/CE/BUSY sequence, clearing desc+0x14. The divider search in
  cgu_set_rate masks only the low `desc[0xc]` bits; details are kernel-internal.
- `init_cgu_clk` special cases: idx8 (cgu_ddr) reads `0xb3011004 & 0x20000`; if set it ORs 0x04000000
  into CPM_DDRCDR (0x2c, **GATE_EN bit 26** per Rockbox `CPM_DDRCDR_GATE_EN`), ORs 0x90000000 into DDRC
  reg 0xb3012068 and ORs 4 into 0xb3012088; otherwise it only ORs 4 into 0xb3012088. cgu_ddr and
  cgu_msc_mux end up with ops=NULL (their rates are cached at init; set_rate/enable unsupported).
- Device consumers found by name/xref scan (O): `jzfb_probe` 0x8022f30c/0x8022f320 (clk_get "lcd",
  "cgu_lcd"); `jz_efuse_probe` 0x80278640 ("h2clk"); `sfc_nand_plat_resource_init` 0x802a562c/0x802a565c
  ("cgu_ssi", "sfc"); `jz_spi_probe`/`jz_spi_setupxfer` ("cgu_ssi"); `dwc2_jz_probe`
  0x8035a23c/0x8035a270 ("otg1","cgu_usb"); `jz_aic_probe` 0x80406ba8 ("aic", fallback "cgu_i2s"
  0x80406d7c); `jz_i2s_platform_probe` 0x80408cf4 ("i2s_enable"); `jz_pcm_platform_probe` 0x804099ec
  ("pcm", stored +0x14) and 0x80409ad4 ("cgu_pcm", string 0x806149c4, stored +0x10; both disabled on
  remove 0x80408ff8/0x80409000, but no clk_set_rate on cgu_pcm exists — see §6/§9);
  `init_ddr_proc` 0x806ea98c ("ddr"); `init_clk_proc` 0x806eadfc ("cclk"); `rtc_init` 0x806feacc
  ("rtc"); `jz_clocksource_init`/`jzcpu_timer_setup` ("ext1","sys_ost"); `i2c_jz_probe` builds `i2c%u`
  (fmt 0x8066d4f8) and clk_get; `jzmmc_clk_ctrl` (0x803b85f8) toggles two clocks stored in its device
  struct; `dapm_clock_event` 0x803fc0c0 uses clk_enable/disable for DAPM widgets.
- `/proc/jz/clock` (O, high): `init_clk_proc` 0x806eadc4 creates directory `clock` (string 0x8065869c)
  with files `clocks` (0x80614798) and `misc` (0x806147a0), both using `clocks_open` 0x80015994 /
  `clocks_show` 0x800157b0 (data 0 = full list, data 1 = header CLKGR/OPCR); for every non-empty clock
  it creates `/proc/jz/clock/<name>/` with `enable` (0x80614ae0; handlers `enable_show` 0x80015950 /
  `enable_write` 0x80015e18) and `rate` (0x80658684; handlers `rate_show` 0x80015d30 / `rate_write`
  0x80015efc). `enable_write` accepts '1' (clk_enable) and '0' (clk_enable then clk_disable); `rate_write`
  parses a decimal with kstrtol_from_user and calls clk_set_rate; read display is
  `%2d %-10s %4d.%02dMHz %3sable   %d %s\n` (0x80614694; enable state from flags bit1, parent name or
  "root"). Reading `clocks` also prints CLKGR (0x20) and LCR1/OPCR (0x24) header.
- No `/sys` clock framework, no debugfs clk, no cpufreq. Stock init scripts and hiby_player do **not**
  reference `/proc/jz/clock` (rootfs grep; player has no such string).

---

## 6. Audio clock selection (SoC CGU + AIC + FPGA)

### 6.1 Who selects what

- HBC3000 FPGA is the actual I2S clock master (SoC is slave; `audio.md` §4, `r3pro_hw_params` passes fmt
  0x1001). It has its own 22.5792/24.576 MHz crystals and its own clock-word table at 0x805b86b4
  (`hbc2500_set_samplerate` 0x8040c448; clock word `reg<<10 | xtal<<9 | mode<<7 | div<<3 | imode`,
  see `audio.md`). That path is unchanged from the audio report.
- In parallel the kernel sets the **SoC-side** audio clocks. `r3pro_hw_params` (0x8040e5b0) calls
  `hbc2500_set_spdif_mode(0)`, `hbc2500_set_samplerate(rate)`, `snd_soc_dai_set_fmt(cpu_dai, 0x1001)`,
  then `snd_soc_dai_set_sysclk(cpu_dai, 1, rate, 0)`. For device 0 (jz-asoc-aic-i2s) that reaches
  `jz_set_sysclk` 0x80408ac0 → `aic_set_rate` 0x804071f4:
  1. `aic_work_mode_str(chip->work_mode)` (0x8040711c): 1→"i2s mode" (0x80614850), 2→"spdif mode"
     (0x8061480c), 3→"ac97 mode" (0x806148b0), else "no mode" (0x806148bc);
  2. `cgu_audio_set_aic_mode(str)` (0x800171c8) stores the string in global `0x807522c0` (only accepts
     those exact strings, else prints "sorry don't support this mode %s");
  3. `clk_set_rate(aic->clk, rate)` where `aic->clk` at +0x10 is **"cgu_i2s"** (AIC probe sets
     `cgu_i2s` to 24 MHz and enables both "aic" and "cgu_i2s", 0x80406dac-0x80406dcc). For device 1
     (`jz_pcm_set_sysclk` 0x80408e00) the set_sysclk op is a stub (`return 0`).
- Note: the "rate" passed to `clk_set_rate(cgu_i2s, ...)` is the **sample rate** (e.g. 44100), not MCLK;
  `cgu_audio_set_rate` 0x80016d74 treats it as a table key (`entry.sample_rate == rate`).

### 6.2 Rate tables (all at 0x8055c5c0 / 0x8055c728 / 0x8055c998, 0x18 bytes per entry; O high)

Each entry = `{u32 parent_rate, u32 sample_rate, u32 DIV_M, u32 DIV_N, u32 AIC_I2SDIV_or_aux, u32 aux2}`.
Only two parent rates exist: 600,000,000 (MPLL) and 1,008,000,000 (SCLKA/APLL). Example entries:

| mode / table | rate | parent | DIV_M | DIV_N | aux (written AIC_I2SDIV or PCM_DIV) | aux2 |
|---|---|---|---|---|---|---|
| I2S `0x8055c5c0` [13 entries] | 8000 / 44100 / 48000 / 96000 / 192000 / 352800 / ... | 600 MHz | 32 / **75** / **192** / 128 / 384 / 335 / ... | 3125 / **1993** / **3125** / 3125 / 3125 / 4451 / ... | 11 / **7** / **11** / 3 / 5 / 1 / ... | 11 / 7 / 11 / 3 / 5 / 1 |
| SPDIF `0x8055c728` [25 entries] | 8000..176400 @600 MHz and 8000..192000 @1008 MHz | 600/1008 MHz | e.g. 44100@600: 150 (`0x96`), 44100@1008: 7 | 1993 / 625 | 7 / ... | 7 |
| PCM `0x8055c998` [12 entries] | 8000..176400 | 600 MHz | 75 at 44100 | 1993 at 44100 | 15 (`0xf`) at 44100 | 7 |

I2S mode chooses parent clock id 6 = **mpll** (600 MHz) and table `0x8055c5c0`; SPDIF mode chooses id 7 =
**sclka** (1008 MHz) and table `0x8055c728`; if mode is neither, it prints "sorry not support %s" and
defaults to I2S. `cgu_pcm` (flags high byte 2) takes a separate branch using table `0x8055c998` and the
same chosen parent clock id (MPLL/SCLKA), matched by `entry.parent_rate == clk_get_rate(parent)` and
`entry.sample_rate == requested`. If no entry matches, it prints `cgu aduio set rate err parent rate:%lu,
sample_rate:%lu!` (0x80614874) and does not program a new divider.

### 6.3 Register programming (O high for I2S; examples arithmetic verified)

For the I2S path (`cgu_audio_set_rate`, `cgu_i2s` desc idx0):
- `CPM_I2SCDR (0x60) = (parent_mux << 30) | 0x20000000(CE) | (DIV_M << 13) | DIV_N`, preserving upper
  bits and with parent bits set by `cgu_audio_set_parent` (row0 table: index 3 = MPLL for I2S mode).
- `CPM_I2SCDR1 (0x70) = 0x40000000 (D_EN) | (DIV_N >> 1)`.
- `AIC_I2SDIV (0xb0020030) = entry.aux` (Rockbox: `bclk = mclk / (AIC_I2SDIV+1)`).
Worked examples (parent MPLL 600 MHz):
  - 44100: DIV_M=75, DIV_N=1993, aux=7 → `CPM_I2SCDR = 0xE00967C9`, `CPM_I2SCDR1 = 0x400003E4`,
    `AIC_I2SDIV = 7`. MCLK = 600e6*75/1993 ≈ 22,579,027 Hz (512·fs); BCLK = MCLK/8 ≈ 2,822,378 Hz
    (64·fs); the FPGA/table selects the same 64fs bit clock.
  - 48000: DIV_M=192, DIV_N=3125, aux=11 → `CPM_I2SCDR = 0xE0180C35`, `CPM_I2SCDR1 = 0x4000061A`,
    `AIC_I2SDIV = 11`; MCLK=36.864 MHz (768·fs), BCLK=3.072 MHz (64·fs).
- PCM path (`cgu_pcm` desc idx2): `CPM_PCMCDR (0x84) = (parent_mux << 30) | 0x20000000 | (DIV_M<<13) |
  DIV_N`, `CPM_PCMCDR1 (0xe0) = 0x40000000 | (DIV_N >> 1)`, and `PCM_DIV (0xb0071014) = entry.aux |
  0x3840`. Its parent table row1 has MPLL at index 2 (so parent bits become 0x80000000) — i.e. the PCM
  path programs different bits31:30 than I2S for the same MPLL source (observed table/code; **open**
  whether hardware PCMCDR bit semantics differ from I2SCDR, or a vendor quirk).
  Example PCM 44100: `CPM_PCMCDR = 0xA00967C9`, `CPM_PCMCDR1 = 0x400003E4`, `PCM_DIV = 0x384F`.

`cgu_audio_get_rate` (0x80016978) has an arithmetic quirk: it masks `DIV_M` **without shifting it back**
(`reg & 0x3fe000` = DIV_M<<13) and divides by `(((AIC_I2SDIV & 0x3f)+1)<<6) * DIV_N`, i.e. it returns
`128 × BCLK` (8192 × fs for 64fs) instead of BCLK. For the 44100 example it returns 361,264,425 Hz, not
44100. In SPDIF mode it right-shifts the result by 1 (so 64×BCLK). Its PCM branch reads `PCM_DIV`
(0xb0071014) and uses `((reg & 0x7c0)>>3)+8` as the divider, similarly returning a multiple, not fs.
Because `aic_set_rate` stores this cache in `chip->rate` (not used for audio rate decisions) this is
probably a dormant bug, but it is what /proc/jz/clock/cgu_i2s/rate reports (**O**, high; **open** why).

Rotating mode bit: default `init_cgu_audio_clk` sets `0x807522c0 = 0x80614850` ("i2s mode"). AIC
`aic_set_work_mode` (0x80407164) only stores chip->work_mode; `jz_set_dai_fmt` for i2s calls nothing
clockwise; mode is changed when `aic_set_rate` is called (via DAI set_sysclk) and by `jz_pcm_set_dai_fmt`
for PCM only modifies AIC registers. `cgu_pcm`/`CPM_PCMCDR` has **no `clk_get("cgu_pcm")` consumer**
found anywhere in the kernel: the PCM DAI set_sysclk is a stub, so device 1 (DSD/PCM) likely relies on
the FPGA master clock and AIC PCM port settings; the PCM clock branch in `cgu_audio_set_rate` appears
unreachable from stock DAI ops (O; **open** whether something calls clk_set_rate("cgu_pcm") by id).

Audio-related register reads for diagnostics: `jz_i2s_regs_show` 0x80407290 reads AIC_FR (0x0),
AIC_CR (0x4), AIC_I2SCR (0x10), AIC_SR (0x14), AIC_I2SSR (0x1c), AIC_I2SDIV (0x30), AIC_DR (0x34),
CPM_I2SCDR (0xb0000060, printed as `AIC_I2SCDR`) and AIC+0x14 (printed as `AICSR`); this is the source
of the "CPM+0x60" name. `cgu_audio_enable`/`disable` only toggles the CE bit in the audio CGU registers and
`AIC_I2SCR.STPBK` etc is handled in jz_i2s_hw_params/startup (see `aic_full` disassembly).

---

## 7. CPM_SCRATCH and the U-Boot reset handshake (`0xb0000034`/`0xb0000038`)

### 7.1 Registers and protocol

- `CPM_SCRATCH` = physical `0x10000034` / kernel VA `0xb0000034`; `CPM_SCRATCH_PROT` = `0xb0000038`
  (Rockbox `x1000/cpm.h` lines 677-687; both are 32-bit read/write). Only the low 16 bits are used as
  boot marks by stock code; high 16 bits are preserved on all writes except the kernel `wdt` path which
  writes 0x3535 as a full word.
- Correct protected write (Rockbox `boot-x1000.h` `cpm_scratch_set`; matches U-Boot disassembly):
  `SCRATCH_PROT = 0x5a5a; SCRATCH = value; SCRATCH_PROT = 0xa5a5;` (kernel uses `0` instead of
  0xa5a5 after the write — see §7.4 and open questions).
- Kernel reads/compares only `SCRATCH & 0xffff` in `jz_wdt_restart` and `reset_write`; no other kernel
  code references 0x34/0x38 (scanned all instructions with immediate 0xa1a1/0x1a1a/0x3535/0x5a5a and
  the cpm-base+0x34/0x38 addresses; only `jz_wdt_restart` 0x80012a80 and `reset_write` 0x80012bf4).
- Stock SPL (mtd0 file offsets 0-0x5fff) does **not** initialize SCRATCH (unlike Rockbox's SPL which
  writes 0 and saves/restores it): a search of the SPL for `lui 0xb000` + offsets 0x34/0x38 found no
  access (the 0x34/0x38 writes at SPL 0x1458/0x1464 are DDR PHY init with a different base).

### 7.2 U-Boot side (mtd0; O high)

Link VAs given; file offset = VA - 0x80100000 + 0x6000. Global string base `0x80140000` = `gp-0x7fd0`
(`gp = 0x80156060`).

- **`boot_mode` 0x80101de4** (called from `choose_boot` 0x80101eb8 at 0x80101ed8):
  ```
  v1 = *(u32*)0xb0000034 & 0xffff
  if v1 == 0x1a1a: clear_sig(0x1a1a); print "uboot:set recovery signature\n" (0x80141530); return 2
  if v1 == 0xa1a1: clear_sig(0xa1a1); print "uboot:set kernel watchdog signature\n" (0x80141550); return 2
  if adc_key() (ADC ch7 raw 0..100): print "uboot:recovery key(adc) press\n" (0x80141578); return 2
  return 1
  ```
  `adc_key` 0x80101b88 reads ADC channel 7 through a function pointer at `gp-0x7efc` with a0=7 and
  returns `(0 <= value < 0x65=101)`. (O high; matches ADC key table in hw.md)
- **`clear_sig` 0x80101bdc(arg)**: if arg is 0x1a1a/0xa1a1, stores arg into global `0x8014be20`
  (`*(gp-0x7fa4)-0x41e0`); regardless, clears low 16 bits of SCRATCH (preserving high 16) by writing
  `PROT=0x5a5a`, delay loop 0x3fff, `SCRATCH=(old&0xffff0000)`, `PROT=0xa5a5`, then loops until
  `(SCRATCH&0xffff)==0`; prints "clear SIGNATURE\n" (0x801414fc). Returns 1. (O high)
- **`choose_boot` 0x80101eb8** (called from U-Boot init function at 0x8013e9d0):
  ```
  rc = boot_mode()
  if rc == 2:
      env set bootargs = "console=ttyS2,115200n8 mem=32M@0x0 ip=off" (0x80141598, via 0x801415c4)
      print "Mod:   Recovery boot mode.\n" (0x801415c4)
      env set bootcmd = "sfcnand read 0x900000 0x500000 0x80600000 ;bootm 0x80600000" (0x801415e8)
  else:
      print "Mod:   Normal boot mode.\n" (0x80141624)
      env set bootcmd = "sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000" (0x80141640)
  ```
  Recovery reads 5 MiB at 0x900000 (mtd3), normal reads 4 MiB at 0x300000 (mtd2) into 0x80600000.
- **`arm_sig` 0x80101cbc** (called from autoboot path at 0x80111f78, just before running bootcmd;
  strings "bootdelay"/"Hit any key to stop autoboot" at 0x80145aec/0x80145af8 confirm context):
  ```
  a0 = global 0x8014be20; if a0 == -1: a0 = *(0xb0000034)&0xffff; global = a0
  if a0 == 0x1a1a or a0 == 0xa1a1: s1 = 0
  else:
      v = adc_key()
      s1 = (v == 0) ? 0xa1a1 : 0        ; key NOT pressed => arm 0xa1a1; key pressed => 0
  loop until *(0xb0000034)&0xffff == s1:
      if mismatch: print s1? "set KERNEL WATCHDOG SIGNATURE\n" (0x80141510) or
                   "clear SIGNATURE\n" (0x801414fc); PROT=0x5a5a; delay 0x3fff;
                   SCRATCH=(old&0xffff0000)|s1; PROT=0xa5a5; re-read
  ```
  So every normal boot with no recovery key and no pending mark arms **0xa1a1**; a recovery-key press
  or a previous mark leaves it 0. (O high)
- The only other CPM register reads in U-Boot proper: 0xb0000010/0x14 in 0x80100668 (PLL rate calc),
  none written. No U-Boot code writes 0xb0000000/0x2c etc. (O high)

### 7.3 Behaviour table (O for all code paths, I for cause/effect on next reset)

| Situation on next reset | SCRATCH low16 after reset | U-Boot `boot_mode` | Boot target |
|---|---|---|---|
| clean power-on / normal boot (no key) | armed to `0xa1a1` by `arm_sig` during boot | normal path returns 1; after arm later `arm_sig` sets 0xa1a1 | Normal (mtd2) |
| kernel reaches S99: `echo clear > /proc/jz/reset/reset` | `0` | normal | Normal |
| kernel dies/resets before S99 (or `/proc/jz/reset/reset` write `wdt` while armed) | stays `0xa1a1` | returns 2 ("set kernel watchdog signature"), clear_sig clears it | **Recovery (mtd3)** |
| `echo recovery > /proc/jz/reset/reset` (also hiby_player string) | kernel sets `0x1a1a` then WDT | returns 2 ("set recovery signature"), clears | **Recovery (mtd3)** |
| Volume-Up/ADC ch7 held at boot (raw ≤100) | 0 (arm_sig sees key, s1=0) | returns 2 ("recovery key(adc) press") | **Recovery (mtd3)** |
| `echo wdt > /proc/jz/reset/reset` after clear | kernel sets `0x3535` (full word) | returns 1 (unknown mark) | Normal (mtd2) |
| `echo clear > /proc/jz/reset/reset` (S99 / S39_recovery) | `0` | returns 1 | Normal |

### 7.4 Kernel side implementation (O high)

- The proc directory is created in `wdt_probe` 0x800132ec via `jz_proc_mkdir("reset")` (dir string
  0x8066bed8), with files:
  - `reset` (ops 0x80698840: read `reset_show` 0x80012838, write `reset_write` 0x80012bf4) —
    `/proc/jz/reset/reset`, **not** a separate name; `reset_show` prints the 4 strings at 0x8055c1b0
    ("wdt", "hibernate", "recovery", "clear") + "\n".
  - `wdt_control` 0x80613924 (show 0x800127fc prints `>off<on`/`off>on<`; write 0x800128c0 starts/stops
    a kernel thread `reset_task` 0x800129f0 which calls `wdt_start_count(time+1000ms)` then kicks WDT
    (`*(u32*)0xb0002008=0`) every `time` ms and sleeps).
  - `wdt_time` 0x80613930 (show 0x800127d4 prints `%d msecs\n`; write 0x80012740 parses decimal and
    clamps to 1000..30000 ms; default from probe = 3000 ms at +4 of wdt_control struct).
- `reset_write` (0x80012bf4) matches the input exactly against the 4 strings, disables IRQs
  (`arch_local_irq_disable` 0x8001328c), then dispatches:
  - **"clear"** → loop: `s = *(0xb0000034); if (s&0xffff)==0 done; else PROT=0x5a5a; SCRATCH=s&0xffff0000;
    udelay(100); PROT=0` until low16 == 0. (Clears the mark; preserves high16.)
  - **"recovery"** → `jz_wdt_restart("recovery")`: if `(SCRATCH&0xffff) != 0x1a1a`, print
    "set RECOVERY_SIGNATURE\n" (0x80613880), `PROT=0x5a5a`, `SCRATCH=(old&0xffff0000)|0x1a1a`,
    `udelay(100)`, `PROT=0`, repeat until low16==0x1a1a; then `wdt_start_count(4)` (≈4 ms), then a
    201 ms delay loop and `printk("check wdt.\n")` forever (0x80613898).
  - **"wdt"** → `jz_wdt_restart(NULL)`: if `(SCRATCH&0xffff) == 0xa1a1` → `wdt_start_count(4)` directly
    (leaves 0xa1a1 → next U-Boot sees recovery); otherwise print, `PROT=0x5a5a`, `SCRATCH=0x3535`
    (writes full word, clobbering high16), `PROT=0`, loop until low16==0x3535, then `wdt_start_count(4)`
    and the same wait/`check wdt.` loop. (Source rather than reset; relies on WDT to restart.)
  - **"hibernate"** → jumps to 0x80012c98 with s0=RTC base 0xb0003000, s1=cpm_base; polls RTC_CR
    (0xb0003000) bit7 (WRDY) before each write and writes the RTC block with write key `0xa55a` to
    RTC+0x303c. Observed sequence: saves RTC_CR, computes `old RTC+0x3004 + 5` into RTC+0x3008, then
    writes RTC+0x3024 = 0x7fe0, +0x3028 = 0x800, +0x3030 = 0, +0x302c = 9, +0x3020 = 1, clears
    RTC+0x3008 at the end, and sets RTC_CR bit0; after ~201 ms if execution continues it loops printing
    `"hibernate_restart:We should NOT come here.%08x\n"` (fmt 0x806138bc, name 0x8055c1c0, value
    RTC+0x3020). Does not touch SCRATCH. The same RTC write sequence is in `jz_hibernate` 0x800134b4;
    `reset_keep_power` 0x800138f8 clears RTC+0x3048 bit0 via key 0xa55a at early init
    (`setup_init` 0x806ea85c stores its return at 0x80752180). RTC bit meanings are not decoded here
    (outside clocks; see open questions).
- WDT hardware programming in `wdt_start_count` 0x80012670: writes `0xb000203c = 0x10000`
  (TCU_STOP_CLR, Rockbox tcu.h; bit16 meaning unverified), `0xb0002008 = 0` (WDT_COUNT), computes
  clamp((ms*512)/1000, ≤0xffff) and writes `0xb0002000 = count` (WDT_DATA), `0xb000200c = 0x1a`
  (WDT_CTRL: source=RTC(2), prescale=BY_64(3) => 32768/64 = 512 Hz), `0xb0002004 = 0` then `1`
  (WDT_ENABLE). `wdt_stop_count` 0x800126ec reverses: `0xb000203c=0x10000`, `0xb0002008=0`,
  `0xb0002000=0xffff`, `0xb000202c=0x10000` (TCU_STOP_SET). `cpm_wdt_enable` 0x80017654 (WDT clock
  `wdt` ops enable) only writes `0xb000203c=0x10000` (enable) or `0xb000202c=0x10000` (disable).
  Note `0x1a = 0b11010`: WDT_CTRL source field bits 0-2 = 2 (RTC) and prescale bits 3-5 = 3 (BY_64),
  giving 512 ticks/s, consistent with `ms*512/1000` (O/D high).
- Rootfs callers (O): `firmware/firmware/v2.2-mirror-extracted/etc/init.d/S99__99__end` line 12
  `echo clear > /proc/jz/reset/reset`; `S39_recovery` line 22 same before `reboot`; `usr/bin/hiby_player`
  contains the literal string `echo recovery > /proc/jz/reset/reset` (offset 5465508) and
  `echo recovery_all > /data/recovery_all` / `echo recovery_data > /data/recovery_all`. No stock init
  script or player string references `/proc/jz/clock`.
- `jz_wdt_restart("recovery")` leaves SCRATCH low16 = 0x1a1a (or 0x3535/0xa1a1) until the WDT fires;
  U-Boot only consumes/clears it on the next boot.

---

## 8. Confidence summary / observed-vs-inferred

| Claim | Evidence | Confidence | Type |
|---|---|---|---|
| CPM base 0x10000000, kernel VA 0xb0000000, stored 0xa0000000+0x10000000 | 0x8055cd70, plat_mem_setup, all CGU code | high | O |
| SPL sets APLL=1008 MHz, MPLL=600 MHz, final CCR=0x9a052210 | mtd0 SPL 0xbc4-0xc18; Rockbox cpm.h/clk-x1000.c cross-check | high | O (SPL) / I (effect on device) |
| Boot log 1008/504/200/200/100 = decode of CCR | kernel printk 0x806eab50; S22 boot_log line 77 | high | O code + O log |
| No cpufreq / CPU frequency fixed | no cpufreq symbols; cpccr ops set_rate NULL; 0x80015ec4 error path | high | O |
| 69 clock table at 0x80698c40 with names/flags | symbols + table dump + functions | high | O |
| Gate bits CLKGR0 0..31 mapping and cpm_reset gate pattern | 0x806eb2d4, 0x800173d0, 0x806ea7e4; Rockbox CLKGR enum matches | high | O/D |
| Audio tables 0x8055c5c0/0x8055c728/0x8055c998, MPLL/SCLKA parent, register values | cgu_audio_set_rate 0x80016d74, tables, AIC 0x804071f4 | high | O |
| Audio get_rate returns 128×BCLK (8192×fs) | 0x80016978 disasm arithmetic | high | O (quirk; intent unknown) |
| CPM_SCRATCH 0xb0000034 / PROT 0xb0000038, markers 0x1a1a/0xa1a1/0x3535, key 0x5a5a/0xa5a5 | U-Boot 0x80101bdc/0x80101cbc/0x80101de4; kernel 0x80012a80/0x80012bf4; Rockbox boot-x1000.h | high | O/D |
| U-Boot normal boot arms 0xa1a1, S99 clears 0, uncleared → recovery boot | U-Boot arm_sig/boot_mode/choose_boot; S99; verify-b cross-ref | high | O (code) / I (causal updater loop) |
| ADC ch7 <101 = recovery key | U-Boot 0x80101b88; hw.md; ADC key table | high | O/D |
| Hibernate RTC sequence | reset_write 0x80012c98; jz_hibernate 0x800134b4 | med | O code, bits not decoded |
| cgu_msc_mux uses CPM_MSC0CDR and ops NULL | desc idx9 + init_cgu_clk | high | O |
| cgu_ddr GATE_EN/DDRC special | init_cgu_clk 0x806eb010-0x806eb070 | med | O (DDRC semantics unknown) |

---

## 9. Open questions / caveats

1. **CPM_SCRATCH retention over resets** — U-Boot's whole recovery/watchdog handshake assumes
   `CPM_SCRATCH` survives a WDT/software reset and is not cleared by the BootROM or stock SPL. Stock SPL
   (the user's mtd0) does not touch it; Rockbox's header marks this "TODO: see if this holds its state
   over a WDT reset" (`boot-x1000.h`). Power-cycle behaviour (does it survive power loss?) is also
   unproven from static RE.
2. **PROT unlock value difference**: U-Boot and Rockbox complete the sequence with `0xa5a5`; the kernel's
   `jz_wdt_restart` and `reset_write("clear")` write `0` to CPM_SCRATCH_PROT after the scratch write
   (0x80012b04, 0x80012b20, 0x80013250). Whether hardware treats 0 as "relock" or leaves a write window
   open is unknown; static code alone cannot tell.
3. **Meaning of the kernel `wdt` marker 0x3535**: it overwrites the full 32-bit SCRATCH (not preserving
   high16) and U-Boot `boot_mode` does not recognize 0x3535, so it yields a normal boot; whether
   U-Boot/boot ROM uses 0x3535 elsewhere (high16 flags?) was not found.
4. **Kernel writes CPM+0x1004/0x1024** in `/proc/jz/cpu/idle` (and reads them as `imr0_val`);
   these registers are not in Rockbox's cpm.h (which ends at 0xd4). Their names/bitfields are unknown.
   Similarly `CPM_OPCR.ERCS` read in `opcr_get_rate` returns RTC clock or ext1>>9 (46,875 Hz) — why
   >>9 is unexplained; no caller besides the WDT clock get_rate may exist.
5. **PCM audio path**: `jz_pcm_platform_probe` does fetch `clk_get("cgu_pcm")` (0x80409ad4, string
   `0x806149c4`) and `clk_get("pcm")` (0x804099ec), and `cgu_audio_set_rate` has full PCMCDR/PCMCDR1/
   PCM_DIV programming plus a 12-entry rate table. But `jz_pcm_set_sysclk` (0x80408e00) is `return 0`
   and no `clk_set_rate(cgu_pcm)` call was found anywhere in the kernel; so device 1 (PCM/DSD) likely
   never programs `CPM_PCMCDR` from sample rate in stock use (unless userspace writes
   `/proc/jz/clock/cgu_pcm/rate`). Confirm on a running unit; also the PCM parent table row
   {sclka,ext1,mpll,invalid} maps MPLL to parent bits 2 rather than I2S's 3 — likely vendor table quirk,
   needs hardware/datasheet confirmation.
6. **cgu_audio_get_rate arithmetic** returns 128×BCLK (8192×fs) because it multiplies by the unshifted
   DIV_M mask (0x3fe000) and divides by ((AIC_I2SDIV&0x3f)+1)<<6. Whether this is a real kernel bug or
   intended "clock oversampling" unit is unknown; it only affects reported rates/caches, not CPM writes.
7. **cgu_ddr init** checks DDRC 0xb3011004 bit17 and sets CPM_DDRCDR GATE_EN bit26 and
   DDRC 0xb3012068/0xb3012088 bits; exact DDR PHY/controller semantics and effect on DDR frequency are
   not decoded here (separate area).
8. **CPM_PSWC0ST..3ST magic** (0,0x10,0x18,8) is identically written by stock cpm_reset and Rockbox
   SPL; its hardware role (pins/swizzle/clock?) is not documented in the local headers.
9. **S22 vs this unit**: PLL/CCR values are from the user's Dec-2020 mtd0 SPL; the Sep-2022 S22
   U-Boot/SPL was not disassembled here; the boot-log MHz line only confirms the S22 kernel's output.
10. **Hibernate/RTC bits**: reset_write("hibernate") and jz_hibernate write RTC registers 0x3004/08/
    3020/24/28/2c/30 + key 0x303c; exact alarm/wake/power-off meaning and whether hibernate touches
    clocks beyond RTC was not traced here (WDT/TCU area overlaps k22-reset).
11. **MSC mux oddity**: cgu_msc_mux (id20) and cgu_msc0 (id23) both point at CPM_MSC0CDR 0x68;
    cgu_msc1 (id22) points at CPM_MSC1CDR 0xa4 but its parent is forced to id20 cgu_msc_mux. The
    software clock tree may not model the real hardware mux for msc1; only static code observed.
12. **U-Boot boot_mode caller context**: `choose_boot` is invoked at 0x8013e9d0 inside a larger
    U-Boot init function (that function also sets env vars/bt_mac nearby); exact function name/symbol
    is unavailable (U-Boot is stripped). `arm_sig` caller 0x80111f78 is in the autoboot countdown
    routine. Addresses in this report are link-time; the S22 log shows U-Boot relocates to 0x83ed4000.

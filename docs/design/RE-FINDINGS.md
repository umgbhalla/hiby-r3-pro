# RE findings — the three subsystems our player must drive directly

Source: Ghidra decompilation of the reconstructed stock 2.2 kernel (`vmlinux.elf`, not stripped). Raw decompiled C for every function cited here is in `re/decomp/*.c`. All addresses are kernel virtual (0x8xxxxxxx). Cross-checked against `docs/research/verify-a.md` / `verify-b.md`; where this file and a research report disagree, this file wins (it is read from the binary).

## 1. Display — `jzfb_ioctl` @ 0x8022fb18

The private framebuffer ioctls, decoded from the switch. `fb` mem is two 360x480 XRGB8888 buffers; a 2-entry buffer-state array lives at `DAT_8077859c[idx+2]` with states **0=free, 1=got, 2=queued-for-DMA**.

| ioctl | dir/size | meaning |
|---|---|---|
| `0x80044660` | _IOR 4 | **GET_EMPTY_BUF** — lock; scan idx 0..1 for state==0; if none, `msleep(2)` and rescan (spins forever if both leaked); mark chosen state=1; return idx. |
| `0x80044661` | _IOW 4 | **START_DMA** — lock; mark last-got idx state=2; if not suspended, `DAT_80778594`(pending)++. **Ignores its argument.** |
| `0x80044620` | _IOW 4 | **SET_SLEEP (TRAP)** — arg!=0 → `jzfb_suspend()`; arg==0 → `jzfb_resume()`. This is the number generic headers call FBIO_WAITFORVSYNC. **Never call it to wait for vsync; it sleeps the panel.** |
| `0x80044630` | _IOW | WAIT_IDLE — busy-wait `while (lcdc[0xa8] & 1) udelay(1)`. |
| `0x80044640` | _IOW 4 | SWITCH_BUF on/off flag (`DAT_807785f4`). |
| `0x80044650` | _IOR 0x24 | GET_INFO — 36-byte struct via callback `ops[0x18]`. |
| `0x80044702/3/4` | _IOW 4 | set stored value / set-videomode-by-id (→ `jzfb_set_par`) / enable(1)|disable(0). |
| `0x40044700/1` | _IOR | num video modes / mode-id list. |

**Completion / TE:** `jzfb_irq_handler` @ 0x8022e0a0. On status bit `0x20` (frame shown) it sets the displayed buffer's state back to **0 (free)** — that is what unblocks a waiting GET_EMPTY_BUF. Status bit `0x8` is output-FIFO-underflow; after 100 it disables that IRQ ("disable OFU irq"). TE itself is a rising-edge GPIO IRQ on **GPIO51** ("slcd_vsync", from `init_vsync` @0x80019e3c).

**Player rule:** one GET_EMPTY_BUF → render into `fb + idx*stride` → one START_DMA, with signals blocked between GET and START (a death there leaks the index; two leaks hang the next GET permanently). Panel command/data go via `slcd_mcu_command`/`slcd_mcu_data` (@0x8022e1f8 / 0x8022e28c). 60fps remains UNMEASURED — must time GPIO51 TE interval on the device.

## 2. Audio / DAC — `es9218_core_set_power_state` @ 0x80405084

Power-up path (`param_2==1`): enable 4 regulators, toggle reset GPIOs, `udelay`, then:

- **Runtime DAC detect:** `regmap_read(reg 0x40)`; `(val & 0x8c)==0x8c` → **es9219** (prints "DAC is es9219", sets +0x74=1), else **es9218** (+0x74=0). This is the only reliable revision probe; our unit strap (GPIO19=0) only says "ES-series".
- **Init table reload (the hazard):** loads a register patch via `es9218_regmap_register_patch` — **es9219 → 40 regs @`DAT_806d050c`, es9218 → 13 regs @`DAT_806d064c`**. The patch is written over i2c to one channel, and to the second channel too when +0x58==1 (balanced/dual). **Every power-state 0→1 reloads this whole table**, which is why an output-port switch (it cycles power) resets the DAC, including volume.

Controls (all via `es9218_snd_soc_*`):
- **Volume:** `es9218_vola_put`/`volb_put` → register **0x0F** (0..255, 0=loudest). Deferred if drvdata+0x70 (mute flag) set; the init-table reload does NOT restore 0x0F → after any port switch the app must re-write both volumes.
- **Filter:** `es9218_filter_put` → reg **0x07**, bits `0xE0` (value<<5), range **0..7**.
- **DoP/mute/balance:** `es9218_dop_enable_put`, `es9218_mute_put`, `es9218_set_hp_bal_mode`.
- Current output port: `es9218_get_current_out_flag` reads drvdata+0x58.

**Player rule:** stop stream → switch port → re-apply filter + both volumes; never switch during playback. Confirmed against verify-a.

## 3. FPGA (HBC3000 / Gowin GW1N-1) — two layers

**Chip layer `hbc3000_*`:**
- `hbc3000_program_ram` @0x8040bc20 — the bitstream loader. IRQ-off, `jtag_reset`, read idcode (`jtag_read_code 0x11`) == **0x0900281B** (GW1N-1) else abort. If usercode (0x13) already `0xF3/0x87`, skip. Else JTAG instr sequence, then bit-bang **172 × 256 = 44032 bytes** from embedded `&DAT_806d1000` (kernel 0x806d1000), MSB-first over TDI/TCK GPIOs; finalize; verify usercode `0xF3/0x87`.
- `hbc3000_probe` @0x8040bf14 — claims JTAG GPIOs (TDI/TDO/TMS/TCK) + control GPIOs (RESET/SDO/CLK/CS).
- `hbc3000_spi_write` @0x8040c17c — 12-bit bit-banged word to FPGA over CLK/SDO/CS, `udelay(1000)`/bit (slow control path).
- `hbc3000_set_codec_type` — selects codec type 0..6 (`DAT_806dbc58`), which chooses the sample-rate table.

**Control layer `hbc2500_*`:**
- `hbc2500_enable` @0x8040c6ac — `jz_gpio_set_func(0x24,6)` (JTAG mux), power FPGA, **program_ram with up to 3 retries** (power-cycle between tries), `jz_gpio_set_func(0x24,1)` back, then spi_write config + `hbc2500_set_samplerate`.
- `hbc2500_set_samplerate` @0x8040c448 — per-codec-type rate table lookup → 16-bit config word → `hbc2500_stop(); hbc3000_spi_write(cfg); hbc2500_start()`. **Rates < 32000 fall through to the last table entry** (the clock table floor) → resample below 32k in software, as verify-a says. DSD path gated by `DAT_807812e5`.
- `hbc2500_set_input_select` / `set_spdif_mode` — input routing, also via spi_write.

**Player rule — why we keep the stock kernel:** the 44032-byte FPGA bitstream is embedded at kernel 0x806d1000 and the only loader is in-kernel (`hbc2500_enable`→`hbc3000_program_ram`). The FPGA is the I2S clock master; without it there is no audio clock. A from-scratch kernel would have to carry both the blob and this JTAG bit-bang loader. Our player drives audio through ALSA, which sits on top of this — we do not touch JTAG.

---
_Generated from `re/decomp/` (Ghidra 12.2). UNMEASURED items needing the device: TE/frame rate (GPIO51), real copy throughput, whether the es9218 init table writes 0x0F=0._

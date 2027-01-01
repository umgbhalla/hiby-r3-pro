# k26-proc-jz: `/proc/jz` and `/sys/devices/platform` misc interfaces

Role: `k26-proc-jz` (static RE swarm). Date: 2027-01-01.
Inputs (read-only): kernel ELF `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
(HiBy R3 Pro stock 2.2, Linux 3.10.14, symbols intact, base `0x80010000`), extracted rootfs
`firmware/firmware/v2.2-mirror-extracted/`, `docs/research/*.md` (fw/audio/hw/verify-b).
No device, adb, USB or network used; nothing executed from firmware.

Labels: **observed** = decoded from ELF/rootfs bytes; **inferred** = reasoning from observation;
**unknown** = not established. All addresses are ELF virtual addresses.

## 1. Bottom line

- `/proc/jz` is a vendor debug/control tree created by `jz_proc_*` on top of procfs. Directories are
  mode **0555** (`proc_mkdir` default `0x16d = 0555`), so any user can list them; files are mostly
  **0444** or **0600** and several **0444** files still have `write` callbacks intended for root
  (`CAP_DAC_OVERRIDE`), exactly how S99 writes `clear` to `/proc/jz/reset/reset`.
- Eight top-level directories exist: `reset`, `efuse`, `gpio`, `ddr`, `clock`, `cpu`, `pmon`, `exec`.
  There is **no** `/proc/jz/irq`, `/proc/jz/tcu`, `/proc/jz/gpio/...` entry beyond the ones below,
  and no other `/proc/jz` creator besides the eight initcall/probe sites listed in §2.
- Highest-risk root-writable interfaces (all static, not exercised on hardware):
  - `/proc/jz/exec/proc-exec` (0600): writes run `call_usermodehelper()` with a `:`-split argv
    and fixed environment. A kernel-side root command runner left in the image.
  - `/proc/jz/reset/reset` and `wdt_control` (0444, root-writable): `recovery`/`wdt` trigger
    watchdog reset after writing CPM scratch state; `clear` zeros the low 16 bits of CPM
    scratch `0xb0000034`; `hibernate` runs the low-level hibernate/poweroff path.
  - `/proc/jz/clock/<name>/{enable,rate}` (0600): can enable/disable and re-rate any of 58 SoC
    clocks (CPU, DDR, NAND, LCD, I2C, TCU, WDT, ...), including critical ones.
  - `/proc/jz/ddr/ddr_monitor1..3` (0444 root-writable): write to DDR controller / clock
    registers (`0xb34f0000` region, `0xb00000d0`) and start periodic timers; mon2/mon3
    touch `0xb00000d0` before validating the command.
- `/sys/devices/platform` has 37 board/sound platform devices but only a handful of custom
  attributes. Notable: `dac_choice` (0644 show-only), `earpods_adc_sw` (0644),
  `sa_information/sa_verification` (**0666**, world-writable), `jz-dwc2` `id`/`vbus`/
  `otg_id_pull` and `jz-dwc2/dwc2/otg_id`, plus standard gpiolib/pwm/framebuffer sysfs.
- Reset/efuse/GPIO/IRQ/DDR/TCU have **no dedicated sysfs attributes** under their platform
  devices except `jz-pwm` exposing standard PWM class nodes and `gpio-keys`/`earpods_adc` keys.
  The Ingenic controls are in `/proc/jz/*`, `/dev/jz-efuse-v13`, and `/sys/class/*`.

## 2. The jz proc framework

| Item | Addr | Evidence / behavior | Confidence |
|---|---|---|---|
| root mkdir | `0x80011ac0` `jz_proc_mkdir` | calls `proc_mkdir(name, parent)`; first call creates `/proc/jz` under procfs root (`0x80613210` = `"jz"`). `proc_mkdir` → `proc_mkdir_data(mode=0)`; default `0x16d` = 0555 (observed at `0x8011aee8`/`0x8011aef8`, `0x8011af70`). | observed |
| create wrapper | `0x80011aa0` `jz_proc_create`; `0x80011b2c` `get_jz_proc_root` | `jz_proc_create(name, mode, parent, ops, data=0)` → `jz_proc_create_data`; `get_jz_proc_root` helper unused by other drivers. | observed |
| create_data | `0x800119e4` `jz_proc_create_data` | allocates `0xd0` bytes file_operations; sets `read=seq_read` (`0x800eb9f4`), `write=jz_proc_write` (`0x80011964`), `open=jz_proc_open` (`0x800119ac`), `release=single_release` (`0x800ec77c`); stores `data` at `ops+8`, passes `ops` as PDE data to `proc_create_data(name, mode, parent, fops, data=ops)`. | observed |
| show/write | `0x80011910` `jz_proc_show`, `0x800119ac` `jz_proc_open`, `0x80011964` `jz_proc_write` | `jz_proc_open` does `single_open(file, jz_proc_show, PDE_DATA(inode))`. On show/write, swaps `seq->private`/file private with `ops+8` (driver data) around calling `ops->show` or `ops->write`. Ops layout: `{show, write, data}` 12 bytes. | observed |
| modes | — | mode arg is passed verbatim to `proc_create_data`. `0x124`=0444, `0x180`=0600, `0x1a4`=0644. | observed |

No other `jz_proc_mkdir`/`proc_mkdir` call under `/proc/jz` was found: callers are `wdt_probe`
(`reset`), `jz_efuse_probe` (`efuse`), `init_proc_pmon` (`pmon`), `init_proc_exec` (`exec`),
`init_ddr_proc` (`ddr`), `init_clk_proc` (`clock`), `init_gpio_proc` (`gpio`), `create_cpu_core`
(`cpu`). All files/dirs below are observed in those init/probe functions.

Summary of every `/proc/jz` file:

| Path | Mode | Created at | Show / read callback | Write callback | Who uses / risk |
|---|---|---|---|---|---|
| `/proc/jz/reset/reset` | 0444 | `wdt_probe` `0x80013340-0x80013374` | `reset_show` `0x80012838` | `reset_write` `0x80012bf4` | S99/S39 write `clear`; hiby_player writes `recovery`. Very high risk for other strings. |
| `/proc/jz/reset/wdt_control` | 0444 | `wdt_probe` `0x80013378-0x80013394` | `wdt_control_show` `0x800127fc` | `wdt_control_write` `0x800128c0` | Unused in rootfs. Starts/stops watchdog thread. |
| `/proc/jz/reset/wdt_time` | 0444 | `wdt_probe` `0x80013398-0x800133b4` | `wdt_time_show` `0x800127d4` | `wdt_time_write` `0x80012740` | Unused. Sets 1000..30000 ms timeout; default 3000. |
| `/proc/jz/efuse/efuse_serial_nb` | 0444 | `jz_efuse_probe` `0x8027885c-0x80278878` | `efuse_read_serial_nb_proc` `0x80278df0` | none | hiby_player reads (`/proc/jz/efuse/efuse_serial_nb` string). |
| `/proc/jz/efuse/efuse_chip_id` | 0444 | `jz_efuse_probe` `0x80278894-0x802788ac` | `efuse_read_chip_id_proc` `0x80278d2c` | none | Read-only eFuse dump. |
| `/proc/jz/efuse/efuse_user_id` | 0444 | `jz_efuse_probe` `0x802788c8-0x802788e0` | `efuse_read_user_id_proc` `0x80278c68` | none | Read-only eFuse dump. |
| `/proc/jz/gpio/gpios` | 0600 | `init_gpio_proc` `0x806eb4c0` | `gpio_proc_show` `0x80017df0` | none | Root-only read of GPIO INT/MASK/PAT registers. |
| `/proc/jz/ddr/ddr_Register` | 0444 | `init_ddr_proc` `0x806ea9c0` | `dump_out_ddr` `0x80013f00` (single_open) | none (no write fop) | Read-only DDRC/DDRP register dump. |
| `/proc/jz/ddr/ddr_monitor1` | 0444 | `init_ddr_proc` `0x806ea9e0` | `ddr_mon1_proc_read` `0x80013aa8` | `ddr_mon1_proc_write` `0x80013e24` | Writes DDR monitor reg, timer. |
| `/proc/jz/ddr/ddr_monitor2` | 0444 | `init_ddr_proc` `0x806eaa00` | `ddr_mon2_proc_read` `0x80013a44` | `ddr_mon2_proc_write` `0x80013cc4` | Writes `0xb00000d0` before parse; timer. |
| `/proc/jz/ddr/ddr_monitor3` | 0444 | `init_ddr_proc` `0x806eaa20` | `ddr_mon3_proc_read` `0x800139e0` | `ddr_mon3_proc_write` `0x80013bec` | Same, performance counters. |
| `/proc/jz/clock/clocks` | 0600 | `init_clk_proc` `0x806eae58-0x806eae74` | `clocks_show` `0x800157b0` | none | Root-only clock table. |
| `/proc/jz/clock/misc` | 0600 | `init_clk_proc` `0x806eae78-0x806eae9c` (data=1) | `clocks_show` | none | Root-only CPM misc/register/frequency summary. |
| `/proc/jz/clock/<name>/enable` | 0600 | `init_clk_proc` loop `0x806eaeb4-0x806eaedc` | `enable_show` `0x80015950` | `enable_write` `0x80015e18` | 58 clocks; root can disable critical clocks. |
| `/proc/jz/clock/<name>/rate` | 0600 | same loop `0x806eaee0-0x806eaef8` | `rate_show` `0x80015d30` | `rate_write` `0x80015efc` | Root can `clk_set_rate` arbitrary. |
| `/proc/jz/cpu/idle` | 0600 | `create_cpu_core` `0x806ebb90` | `cpu_idle_show` `0x800198d0` | `cpu_idle_write` `0x800198f0` | Writes CPM regs and executes `wait`; unused. |
| `/proc/jz/pmon/proc-pmon` | 0644 | `init_proc_pmon` `0x806ea534-0x806ea5d0` | `pmon_read_proc` `0x80010e50` | `pmon_write_proc` `0x80010b7c` | CPU performance counter start/select; world-readable, root-writable. |
| `/proc/jz/exec/proc-exec` | 0600 | `init_proc_exec` `0x806ea5ac-0x806ea5d8` | none (`show=0`) | `exec_write_proc` `0x80011540` | Kernel command runner, root-only write; unused by stock rootfs. |

## 3. `/proc/jz/reset` — reset, watchdog, hibernate

Created by `wdt_probe` (`0x800132ec`), platform device/driver **`wdt_reset`** id 0
(`/sys/devices/platform/wdt_reset.0`, driver at `0x80698640`, device at `0x80698698`; string
`0x80613968`). `init_reset` (`0x806ea938`) registers both. `reset_init` (`0x806ea910`) sets
`pm_power_off = jz_hibernate` (`0x800134b4`) and `pm_restart = jz_wdt_restart` (`0x80012a80`)
at `0x807523a0/0x807523a8`.

### 3.1 Files and modes

`wdt_probe` calls `jz_proc_mkdir("reset")` (`"reset"` is reused from the tail of the string
`"gslx680 reset"` at `0x8066bed8`) then `jz_proc_create_data` three times with mode `0x124`
(0444): `reset` (`0x8066bed8`), `wdt_control` (`0x80613924`), `wdt_time` (`0x80613930`).
The jz_proc_ops tables are at `0x80698840` (`reset_show/write`), `0x8069884c`
(`wdt_control_show/write`), `0x80698858` (`wdt_time_show/write`). `wdt_probe` allocates a
private struct (`0x80013314`) with fields: `+0` control/state flag initialized 1, `+4` timeout ms
initialized `0xbb8`=3000, `+8` thread pointer, `+0xc` thread sequence. It `dev_set_drvdata`s it.

Because mode is 0444, non-root cannot open for write, but root can (CAP_DAC_OVERRIDE); S99
relies on that. Reading is world-readable.

### 3.2 `reset` read/write

- `reset_show` (`0x80012838`) prints the four accepted command names from the array at
  `0x8055c1b0`: `wdt` (`0x80613974`), `hibernate` (`0x80613978`), `recovery` (`0x80642014`),
  `clear` (`0x8066c770`), each with format `%s\t` (`0x80613854`) and trailing `\n`.
- `reset_write` (`0x80012bf4`) takes the user string, matches it against those four names
  (loop uses `strlen` of each target; stock writes via shell `echo` work, so trailing newline is
  tolerated by the comparison), disables interrupts (`arch_local_irq_disable`), then dispatches:
  - `clear` (index 3) → `0x8001325c`: computes CPM scratch reg `cpm_base + 0x10000034` =
    **`0xb0000034`** (`cpm_base` global `0x8055cd70` is set to `0xa0000000` in `plat_mem_setup`
    `0x806ea8a4-0x806ea8ac`), reads it, writes `0x5a5a` to `cpm_base+0x10000038` =
    **`0xb0000038`**, writes `old & 0xffff0000` (clears low 16 bits) to `0xb0000034`, writes 0
    to `0xb0000038`, delays 100 us, and loops until the low 16 bits read back 0. It does **not**
    reset the board; it returns normally. This matches verify-b's updater-loop finding: U-Boot
    arms `0xa1a1` in `0xb0000034`; S99 (`/etc/init.d/S99__99__end:12`) and S39
    (`/etc/init.d/S39_recovery:22`) write `clear` to disarm it.
  - `recovery` (index 2) → calls `jz_wdt_restart("recovery")` (`0x80012a80`). In the
    `"recovery"` branch (`0x80012b2c`): it writes `(old & 0xffff0000) | 0x1a1a` to **`0xb0000034`**
    using the same `0x5a5a`->`0xb0000038` sequence, loops until low16 reads `0x1a1a`, calls
    `wdt_start_count(4)` (4 ms watchdog), waits 200 × 1000 us, then loops forever printing
    `"check wdt."` (`0x80613898`) while waiting for the watchdog reset. `hiby_player` has the
    string `echo recovery > /proc/jz/reset/reset` (used before the SD `.upt` update/reboot path).
    **Open question:** verify-b found U-Boot arms/checks `0xa1a1`, while this path writes
    `0x1a1a`; whether U-Boot treats any nonzero/low16 mismatch as recovery or whether another
    bootloader value is involved was not resolved here.
  - `wdt` (index 0) → calls `jz_wdt_restart(NULL)`. Default branch (`0x80012b68`): reads low16 of
    `0xb0000034`; if it already reads `0xa1a1`, it skips straight to the watchdog; otherwise it
    writes `0x3535` (same lock sequence) and loops until readback `0x3535`, then
    `wdt_start_count(4)` and the same `"check wdt."` loop. (Observed values `0xa1a1` and `0x3535`.)
  - `hibernate` (index 1) → jumps into the inlined low-level hibernate sequence at `0x80012c98`
    (IRQs already disabled): polls bit `0x80` at `cpm_base+0x10003000` (`0xb0003000`), writes
    `0xa55a` to `0xb000303c` and timing values to `0xb0003008/0x3024/0x3028/0x3030/0x302c/0x3020`
    (offsets observed), calls `jz_notifier_call(2,5,NULL)`, and if it ever returns, loops
    printing `"%s:We should NOT come here.%08x"` (`0x806138bc`, string `0x806138a0`/`jz_hibernate`
    at `0x8055c1a0`) with `0xb0003020` state. The separate exported `jz_hibernate` (`0x800134b4`,
    `pm_power_off`) is a near-duplicate sequence. **Inferred:** this is the SoC's hibernate/self-
    refresh/power-off path; writing it can drop power/hang the unit without a clean shutdown.
- `wdt_control_show` (`0x800127fc`) prints `0x8061383c` (`">off<on\n"`) when state !=0 or
  `0x80613848` (`"off>on<\n"`) when state ==0. State 1 (initial) = watchdog thread stopped;
  state 0 = thread running.
- `wdt_control_write` (`0x800128c0`) accepts `"on"` (`0x80684a84`) and `"off"` (`0x8063fd2c`).
  `"on"` (state==1) creates a kthread `reset_task` (`0x800129f0`) via
  `kthread_create_on_node(..., "reset_task%d")`, wakes it, stores pid, sets state=0.
  `"off"` (state==0) calls `kthread_stop(thread)` and sets state=1.
- `wdt_time_write` (`0x80012740`) only works while state !=0 (thread stopped, otherwise -EBUSY);
  parses an int with `sscanf(..., "%d\n", ...)` (format at `0x8064b03c`), clamps to 1000..30000 ms
  (`0x3e8..0x7530`), stores at +4.
  `wdt_time_show` (`0x800127d4`) prints `"%d msecs\n"` (`0x80613830`).
- `reset_task` (`0x800129f0`): sets SCHED_FIFO priority 99, calls
  `wdt_start_count(timeout + 1000)` once, then loops: `kthread_should_stop`; write **0** to
  `cpm_base+0x10002008` (`0xb0002008`); `msleep(timeout)`; on stop calls `wdt_stop_count`.
  `wdt_start_count` (`0x80012670`) computes `count = ms*512/1000` (min `0xffff` if smaller?) and
  writes `0xb000203c=1`, `0xb0002008=0`, `0xb0002000=count`, `0xb000200c=0x1a`,
  `0xb0002004=0` then `1`. `wdt_stop_count` (`0x800126ec`) writes `0xb000203c=1`,
  `0xb0002008=0`, `0xb0002000=0xffff`, `0xb000202c=1`. `wdt_shutdown` = `wdt_stop_count`.
  **Inferred:** this is the SoC watchdog using the shared timer register block at `0xb0002000`
  (same block as `tcu_init` base); default is off (state 1) so stock boot is unaffected.
- Risk: `reset`/`wdt_control`/`wdt_time` are root-only in practice (0444 + write callbacks) and
  intentionally cause resets/hibernate; any root process (including a broken replacement
  player) can trigger them. `wdt_control` “on” with a stalled thread or large timeout can reset
  the unit. Never expose these to untrusted code.

## 4. `/proc/jz/efuse` and `/dev/jz-efuse-v13`

- Platform device `jz-efuse-v13` id 0 (`0x80699d78`, board list entry 18) with 4-byte platform
  data at `0x8069654c` = `0x12`; platform driver at `0x806bb704` (`jz_efuse_init` `0x806fb9cc`,
  driver name `"jz-efuse-v13"` at `0x80614e08`), probe `jz_efuse_probe` `0x8027863c`, remove
  `0x80278520`.
- Probe gets clocks `h2clk` (`0x806149b4`) and `efuse` (`0x80614ab4`), enables `efuse` clock,
  computes `0x3b9aca00 / rate` and sets/validates efuse timing; allocates state, sets register
  base **`0xb3540000`** (`lui v0,0xb354` at `0x8027876c`, stored at state+0x44), writes a
  computed timing word to `0xb3540004` (`0x802789b4-0x802789bc`). Segment base table at
  `0x806bb6e0`: `id0=0x200`, `id1=0x210`, `id2=0x220`, `id3=0x23e` (state+0x2c points there).
- **Proc files** under `/proc/jz/efuse` (dir 0555 created by `jz_proc_mkdir` at `0x802789c8`,
  name `"efuse"` at `0x80614ab4`; files created directly by `proc_create_data` with mode `0x124`
  = 0444):
  - `efuse_serial_nb` at `0x80640858`, fops `0x8059b630` (open `0x80278604`, write none),
    show `efuse_read_serial_nb_proc` `0x80278df0`: reads 16 bytes from segment id 0 via
    `jz_efuse_read(0,16,buf)`, prints `%08X` of **`buf[0] ^ 0x48694279`** (`0x80640ad8`), then
    newline. The first `seq_printf` at `0x80278e24-0x80278e30` passes address `0x8061f5d4` which
    is an empty string (no header). hiby_player reads `/proc/jz/efuse/efuse_serial_nb`.
  - `efuse_chip_id` at `0x80640894`, fops `0x8059b69c` (open `0x802785cc`), show
    `efuse_read_chip_id_proc` `0x80278d2c`: `jz_efuse_read(0,16,buf)`, prints header
    `"--------> chip id: "` (`0x80640ac4`) then four `%08x` (`0x80638ce4`) words and newline.
  - `efuse_user_id` at `0x806408d0`, fops `0x8059b708` (open `0x80278594`), show
    `efuse_read_user_id_proc` `0x80278c68`: `jz_efuse_read(2,32,buf)`, prints header
    `"--------> user id: "` (`0x80640ab0`) then eight `%08x` words and newline.
- `jz_efuse_read` (`0x80278a08`): ID selects segment; length checks observed: id0/1 require
  `len*8 == 0x80` (16 bytes), id2 requires `len*8 == 0x100` (32 bytes), id3 requires len<=4;
  computes a controller command, writes `0xb3540000` regs through state+0x44, polls bit 1 at
  state base+8, reads words from `state+0xc`? (controller data register), and copies 4-byte
  words into caller buffer; protected by spinlock at state+0x34. **Read-only path: no efuse
  write/program code exists in this driver** (the string `"Write user id failed"` at `0x80640ae0`
  is only in error/switch text; no call in the disassembled paths).
- **Misc char device:** `misc_register` at `0x802787b0` on a `miscdevice` at state+8 with
  `minor=0xff` (MISC_DYNAMIC_MINOR), `name="jz-efuse-v13"` (`0x80614e08`), fops `0x806bb758`
  (open `0x80278510`, release `0x80278518`, unlocked_ioctl `0x80278e84`; no read/write fops).
  `efuse_ioctl` (`0x80278e84`) copies a 0x28-byte struct from user, accepts commands in the
  `0x40044502..0x40044505` family and `0x80044500/1` aliases (observed constants at
  `0x80278ed4-0x80278f14`), calls `jz_efuse_read`, copies result back; command `0x40044504` has an
  extra argument check (arg0 must be 2, arg1 checked against 0x11). It never writes eFuse.
  Node ownership/mode depends on mdev/device-node policy, not established statically.
- Risk: reading eFuse exposes chip ID / user ID / serial (the serial is XOR-obfuscated with
  `0x48694279`); read-only, no persistent eFuse write path found. Do not call the controller
  write paths; low risk from normal reads.

## 5. `/proc/jz/gpio/gpios`

- `init_gpio_proc` (`0x806eb4c0`): `jz_proc_mkdir("gpio")` (`0x80614bd0`) then
  `proc_create_data("gpios" at 0x80614c08, mode 0x180=0600, parent=/proc/jz/gpio,
  fops 0x8055cb54)`. Path is **`/proc/jz/gpio/gpios`** (observed; note plural file under
  singular `gpio` dir).
- fops at `0x8055cb54` has only `open`/`read=seq_read`/`release` (no write); open/show →
  `gpio_proc_show` (`0x80017df0`). It prints header `"INT\t\tMASK\t\tPAT1\t\tPAT0\n"`
  (`0x80614ae8`) then loops over 4 GPIO port entries (`0x80699724`, stride `0x110`), printing
  four 32-bit values per port with `"0x%08x\t0x%08x\t0x%08x\t0x%08x\n"` (`0x80614b00`) from
  fields at +0x10/+0x20/+0x30/+0x40 of each port struct. These are the GPIO interrupt
  status/mask/pattern registers (names from the header). Root-only read (0600); no write.
- Standard gpiolib sysfs code is built in (symbols `gpiod_export`, `gpio_value_show/store`,
  `gpio_direction_show/store`, `gpio_edge_show/store`; DEVICE_ATTR table at `0x80598014` etc:
  `value`, `active_low` 0644; `direction`, `edge` 0644). Whether `/sys/class/gpio` is active
  depends on CONFIG_GPIO_SYSFS (no embedded .config; **inferred** enabled since the code and
  initcall are in the image). If present, root can export any unclaimed GPIO and drive it;
  many board pins are already requested (LCD reset/power, DAC resets, FPGA pins, backlight,
  USB/WiFi/BT), so export fails for those, but an incorrect GPIO can still disturb hardware.

## 6. `/proc/jz/ddr`

- `init_ddr_proc` (`0x806ea968`) creates dir `/proc/jz/ddr` (`"ddr"` right after `"cgu_"` in
  string table, `0x80614a28`) and four files via `proc_create_data` with mode **0x124=0444**:
  - `ddr_Register` (`0x80613ba8`), fops `0x8055c1f0`: open `ddr_register_proc_open` `0x80013bb4`
    → `single_open(show=dump_out_ddr 0x80013f00)`; read-only dump of DDRC/DDRP registers.
  - `ddr_monitor1` (`0x80613bb8`), fops `0x8055c25c`: open `ddr_mon1_proc_open` `0x80013b7c`
    (`single_open(show=ddr_mon1_proc_read 0x80013aa8)`), write `ddr_mon1_proc_write`
    `0x80013e24`.
  - `ddr_monitor2` (`0x80613bc8`), fops `0x8055c2c8`: open `ddr_mon2_proc_open` `0x80013b44`,
    show `ddr_mon2_proc_read` `0x80013a44`, write `ddr_mon2_proc_write` `0x80013cc4`.
  - `ddr_monitor3` (`0x80613bd8`), fops `0x8055c334`: open `ddr_mon3_proc_open` `0x80013b0c`,
    show `ddr_mon3_proc_read` `0x800139e0`, write `ddr_mon3_proc_write` `0x80013bec`.
- `dump_out_ddr` (`0x80013f00`) is a large `seq_printf` dump of DDRC1 registers at base
  **`0xb34f0000`** (offsets `0x0,0x4,0x8,0xc,0x60,0x64,0x68,0x6c,0x70,0x74,0x18,0x24,0x28,
  0x9c,0xa0,...`, plus further offsets for DDRP; names from strings `0x80613d54`/`0x8061406c`
  etc), no writes. Note `0xb34f0000` is the KSEG1 alias of physical `0x134f0000`; the block is
  the DDR controller (DDRC/DDRP) by its register names.
- Monitor writes:
  - `mon1` (`0x80013e24`): parses an unsigned with `simple_strtoul`; `0` → prints
    Monitor1 CLOSED (`0x80613cf4`), `del_timer(0x80752190)`, writes **0** to
    `0xb34f030c`, `msleep(1000)`. `1` → prints Monitor1 START (`0x80613d24`), writes
    **0x100003ff** to `0xb34f030c`, `msleep(1000)`, initializes timer at `0x80752190` with
    callback `timercount1` (`0x80013da4`) and `mod_timer(expires=HZ-ish global+10)`
    (`0x80013ed4-0x80013ee4`). Other values ignored (returns count).
  - `mon2` (`0x80013cc4`) and `mon3` (`0x80013bec`): **before parsing input**, each does:
    read `0xb00000d0`, OR with `0x40`, write back; then write `0x7d` (`mon2`) or leave? (mon3:
    only OR 0x40; mon2 also writes 0x7d), read and `printk("ddr_drcg = 0x%x\n" 0x80613be8)`
    (`mon2` observed writes 0x7d; `mon3` at 0x80013c00-0x80013c10 ORs 0x40 then reads; verify
    exact: mon2 has `addiu v0,zero,0x7d; sw v0,0xd0(v1)` at `0x80013ce8`; mon3 lacks that
    store). Then parse: 0 → print CLOSED (mon3 `0x80613bfc`, mon2 `0x80613c5c`),
    `del_timer`, return; 1 → print START (`0x80613c2c` / `0x80613c8c`), init timer with
    callback `timercount3` `0x800143b8` / `timercount2` `0x800144ec`, `mod_timer(+10)`.
    All writes are root-only in practice (0444), but the pre-parse side effect means even
    writing `0`/invalid data changes `0xb00000d0` on mon2/mon3.
- Timer callbacks read/write DDRC performance registers at `0xb34f00d4..0xe4` (setup/clear
  counters, status) and `printk` rate statistics (`0x80614330` etc) to dmesg every 1 ms/100 ms/1000 ms
  depending on mode. `ddr_mon*_proc_read` (`0x800139e0`/`0x80013a44`/`0x80013aa8`) **calls
  `printk`, not `seq_printf`** — the proc file output itself is empty; the usage text
  ("Usage: For Example", "Start: echo 1 > /proc/jz/ddr/ddr_monitor1", etc at `0x806139d0`
  /`0x80613a14`) goes to the kernel log when the file is opened/read.
- Risk: root-only writes directly modify DDR controller performance/monitor registers
  (`0xb34f030c`) and CPM/DDR-related `0xb00000d0`; malformed or unexpected state could affect
  memory timing or hang; monitors spawn periodic printk/timer load. No stock script/player
  string references these files.

## 7. `/proc/jz/clock`

- `init_clk_proc` (`0x806eadc4`) checks `clk_get(NULL,"cclk")`, creates dir
  `/proc/jz/clock` (`"clock"` at `0x8065869c`), then:
  - `/proc/jz/clock/clocks` (name `0x80614798`, mode **0x180=0600**, fops `0x8055c3e0`,
    data=0, open `clocks_open` `0x80015994`, show `clocks_show` `0x800157b0`, buffer 0x2000).
  - `/proc/jz/clock/misc` (name `0x806147a0`, 0600, same fops, data=1). `clocks_show` if
    private != 0 prints CPM register/summary lines (`"CLKGR: %08x"` `0x80614606`, `"LCR1: %08x"`,
    `"CLKGR"`/`"OPCR"` etc, format at `0x80614600`/`0x806146e4`); if 0 prints header
    `"ID NAME       FRE        stat       count     parent"` (`0x80614620`) and a row per clock
    using format `0x80614694`.
  - For each non-empty of 69 clock-table entries (base `0x80698c40`, stride `0x28`), calls
    `proc_mkdir(name, /proc/jz/clock)` (0555 subdir) then creates `enable` (name `0x80614ae0`,
    mode **0x180=0600**, fops `0x8055c44c`, open `enable_open`/show `enable_show`/write
    `enable_write`, data=clock struct) and `rate` (name `0x80658684`, 0600, fops `0x8055c4b8`,
    show `rate_show`, write `rate_write`). 58 non-empty names observed:
    `ext0, ext1, otg_phy, apll, mpll, sclka, cclk, l2clk, h0clk, h2clk, pclk, cgu_pcm, cgu_cim,
    cgu_ssi, cgu_msc_mux, cgu_usb, cgu_msc1, cgu_msc0, cgu_lcd, cgu_i2s, cgu_macphy, cgu_ddr,
    ddr, cpu, ahb0, apb0, rtc, pcm, mac, aes, lcd, cim, pdma, sys_ost, ssi0, tcu, dmic, uart2,
    uart1, uart0, sadc, vpu, aic, i2c3, i2c2, i2c1, i2c0, scc, msc1, msc0, otg1, sfc, efuse,
    nemc, wdt, dmic_enable, i2s_enable, aec_enable`.
  - `enable_write` (`0x80015e18`): reads first byte; `'1'` → `clk_enable(clk)`; `'0'` →
    `clk_enable(clk)` then `clk_disable(clk)` (observed odd sequence), then `clk_put`.
    `enable_show` reports `clk_is_enabled` as `"enabled"`/`"disabled"` (strings at
    `0x806145f4` etc). `rate_write` parses a long with `kstrtol_from_user`, `clk_get`, then
    `clk_set_rate(clk, rate)`, `clk_put`; `rate_show` calls `clk_get_rate` and prints
    `"rate: %ld"` (`0x80614738`).
- Risk: root-only (0600) but extremely powerful; writing `0`/bad rate to `cpu`, `ddr`,
  `ahb0`, `apb0`, `sfc`/`nemc`/`lcd`/`tcu` etc. can hang/corrupt immediately. `tcu` and `wdt`
  are also listed as gate clocks (`/proc/jz/clock/tcu`, `/proc/jz/clock/wdt`), although stock
  code should only touch them via TCU/WDT drivers. No stock rootfs user found.

## 8. `/proc/jz/cpu/idle`

- `create_cpu_core` (`0x806ebb90`) calls `jz_proc_mkdir("cpu" at 0x80613730)` then
  `jz_proc_create("idle" at 0x8063df94, mode **0x180=0600**, ops `0x8069c6d0` {show
  `cpu_idle_show` `0x800198d0`, write `cpu_idle_write` `0x800198f0`}). Path `/proc/jz/cpu/idle`.
- `cpu_idle_show` prints `"idle\n"` (`0x80614fac`).
- `cpu_idle_write` (`0x800198f0`): copies input (max 9 bytes) and only acts if the string is
  `"enable"` (compare at `0x800199a0-0x800199d4` against 5-byte string; no effect for other
  input, returns count). It prints `opcr = %x`, `lcr = %x`, `clkgr = %x` from CPM/base regs
  (`0xb0000024`? Actually `s0=cpm_base`; reads `0xb0000024`, `0xb0000004`, `0xb0000020`),
  prints `"entry idle"`, reads `0xb0001004` and `0xb0001024`, writes `0xfffc0fff` to
  `0xb0001004` and `0xffffffff` to `0xb0001024`, writes 1 to `0xb2000038`, executes MIPS
  `wait` (`0x80019a80`), writes 1 to `0xb2000034`, restores the saved regs, prints
  `"exit idle"`, and calls `__iounmap(0xb0001000)` (observed). This is a CPU low-power/idle
  test path; root-only and stale/odd (iounmap of static KSEG address), unused in rootfs.
  Risk: `wait` may stall if no wake interrupt; register writes could disturb system clocks.

## 9. `/proc/jz/pmon/proc-pmon`

- `init_proc_pmon` (`0x806ea528`) creates dir `pmon` (`0x80612d9c`) and file `proc-pmon`
  (`0x80612da4`) with mode **0x1a4=0644**, ops `0x806960c0` {show `0x80010e50`
  `pmon_read_proc`, write `0x80010b7c` `pmon_write_proc`}. Path
  **`/proc/jz/pmon/proc-pmon`**. World-readable, root-writable.
- `pmon_read_proc` (`0x80010e50`) disables IRQs, calls `on_each_cpu_pmon_read(0)`, restores
  IRQs, loads four counters from `0x806960b0..0x806960bc` and prints format `0x80612dc0`
  `"CPU%d:\n%x %x %x %x\n"` with CPU id 0. (Observed.)
- `pmon_write_proc` (`0x80010b7c`) copies up to 0x40 bytes and recognizes:
  - `"cycle"` (`0x80612db0`) → `on_each_cpu_pmon_prepare(0)` (`0x80010c0c-0x80010cb8`)
  - `"cache"` (`0x8067cb80`; reused cache-name string) → `on_each_cpu_pmon_prepare(1)`
  - `"tlb"` (`0x80612e90`) → `on_each_cpu_pmon_prepare(2)`
  - `"start"` (`0x80643b1c`) → `on_each_cpu_pmon_start(0)`
  with IRQs disabled around PMON register programming. Unknown strings return count without
  action. Risk: root-only write selects/arms CPU performance monitor counters; read leaks
  timing/perf counters and is world-readable; low stability risk but a debug backdoor.

## 10. `/proc/jz/exec/proc-exec` — kernel command runner

- `init_proc_exec` (`0x806ea5a0`) creates dir `exec` (`0x80622f7c`) and file `proc-exec`
  (`0x806131e8`) with mode **0x180=0600**, ops `0x806960d0` {show=0, write=`0x80011540`
  `exec_write_proc`}. Path **`/proc/jz/exec/proc-exec`**. Root-only write; no read output.
- `exec_write_proc` (`0x80011540`):
  - zeroes a 0x80-byte stack buffer at `sp+0xd0` and a 0xc0-byte argv area at `sp+0x10`
    (`memset` at `0x80011580`/`0x80011590`), then calls `__copy_user(sp+0xd0, userbuf,
    count)` with the unfiltered write count (`0x800115b4-0x800115c0`). No explicit clamp of
    `count` to 0x80/0xb0 was found in the disassembly; a large write can overwrite the stack
    (observed code; crashability **inferred**, root-only input).
  - builds fixed environment array at `sp+0x160`: `"HOME=/"` (`0x806129a4`),
    `"PATH=/sbin:/bin:/system/bin"` (`0x806131f4`), NULL (`sp+0x168`). `TERM=linux` exists
    nearby at `0x806129ac` but is not stored into this envp array (no xref in this function).
  - splits input into up to 3 strings separated by `':'` (separator literal at `0x8065a900`,
    compared in loop `0x800115f8-0x80011768`), placing argv[0] at `sp+0x10`, argv[1] at
    `sp+0x50`, argv[2] at `sp+0x90` depending on count; argv pointer array at `sp+0x150`;
  - calls `call_usermodehelper(path=sp+0x10, argv=sp+0x150, envp=sp+0x160,
    wait=2 /*UMH_WAIT_EXEC*/)` at `0x800117cc`.
- Risk: **high** (root-only, but arbitrary usermode execution as root from the kernel, with
  no stock caller in rootfs/scripts). Any root compromise/script mistake that can write to this
  file becomes command execution; if file permissions were ever widened, local privilege
  escalation. `show=NULL` means reads do nothing useful.

## 11. `/sys/devices/platform` — platform devices and misc sysfs

### 11.1 Registered platform devices

`board_base_init` (`0x806ea5e0`) calls `sound_info_register` (`0x8001219c`,
`platform_add_devices` of 6 at `0x8071f054`) then registers 27 devices listed at `0x8071ef10`
(name pointer, platform_data, size). Then `init_reset` registers `wdt_reset` id0 (`0x80698698`),
`wlan_device_init` (`0x806ea7c4`) registers `bcmdhd_wlan` id1 (`0x80698290`),
`sa_information_init` (`0x806ffc2c`) registers `sa_information`
(`0x806cb5d0`) plus its driver, and `sa_spdif_device_init` (`0x8070bd14`) registers
`sa_spdif` id0 (`0x806e01b0`). Platform-device directory names use `<name>` for id `-1`
(`0xffffffff`) and `<name>.<id>` otherwise, so e.g. `jz-i2c.1`, `wdt_reset.0`,
`jz-efuse-v13.0`, `pwm-backlight.0`, `earpods_adc.0`, while `jz-pwm`, `jz-dwc2`,
`ingenic-r3pro-es9218`, `sa_information` have no suffix (naming convention confirmed by
hiby_player's `/sys/devices/platform/jz-i2c.1/...` string).

Device list (observed from data tables):

| Name | id | Source | Custom sysfs noted |
|---|---:|---|---|
| gpio-keys | -1 | board | `keys`/`switches` 0444, `disabled_keys`/`disabled_switches` 0644, `charge_enable` 0444 (table `0x806c80b8..`) |
| jz-uart | 0, 2 | board | console/tty standard only |
| jzmmc_v1.2 | 0, 1 | board | `partitions` 0444, `present` 0600 (`0x806ca3e0/0x806ca400`) |
| bt_power | -1 | board | power GPIO driver, no custom attrs found |
| jz-asoc-aic, jz-asoc-aic-dma | -1 | board | ASoC platform devices |
| jz-asoc-pcm, jz-asoc-pcm-dma | -1 | board | ASoC PCM |
| `pcm dump`, `spdif dump` | -1 | board | debug dump devices |
| jz-dwc2 | -1 | board | see §11.2 `vbus`/`id`/`otg_id_pull` (group `0x805a52e0`) |
| jz-pwm | -1 | board | PWM class (`pwmchip`), see §11.3 |
| jz-fb | -1 | board | framebuffer/lcd platform data (k01/k02) |
| pwm-backlight | 0 | board | `/sys/class/backlight/pwm-backlight.0/*` (standard) |
| jz-dma | -1 | board | DMA driver; `irq_desc` string used in probe |
| jz-rtc | 0 | board | RTC class |
| jz-efuse-v13 | 0 | board | no custom platform attr; `/proc/jz/efuse` + `/dev/jz-efuse-v13` |
| jz-sfc | 0 | board | `sfc_write_protect` 0644 (`0x806c00a4`) |
| jz-i2c | 0, 1, 2 | board | i2c adapters; codec attrs under i2c clients |
| gpio-sw-regulators | -1 | board | regulator framework |
| sa-config | -1 | board | misc device `sa-config` (rootfs? no user found) |
| adc_key | 0 | board | input device, ADC keys |
| earpods_adc | 0 | board | sysfs group `earpods_adc`; attr `earpods_adc_sw` 0644 |
| sa_sound_switch | 0 | sound | `enable` 0644 (`0x806e0428`) |
| ingenic-r3pro-cs43131 | -1 | sound | `dac_choice` 0644 (when strap GPIO19=1) |
| cs43131-codec | -1 | sound | codec device |
| ingenic-r3pro-es9218 | -1 | sound | `dac_choice` 0644 (when strap GPIO19=0) |
| es9218-codec | -1 | sound | codec device |
| hbc2500 | -1 | sound | FPGA driver; no custom sysfs |
| bcmdhd_wlan | 1 | wlan init | WiFi power/OOB; no custom platform attrs found |
| wdt_reset | 0 | reset init | no custom platform attrs; `/proc/jz/reset` |
| sa_information | -1 | sa info init | `sa_verification` **0666** |
| sa_spdif | 0 | spdif init | ASoC dummy SPDIF |

Generic platform-core sysfs exists for all: device directories/`uevent`/`modalias`/`driver`
symlinks (root-owned), `/sys/bus/platform/drivers/<driver>/{bind,unbind}` writable by root
(standard 0200); a root process can unbind/rebind devices (some drivers have no remove and
would leave state), so treat as root-only maintenance interface.

### 11.2 Custom platform attributes (scan of `device_attribute` tables)

A full scan of `[stringptr, mode, show, store]` tables found 618 attributes in the kernel;
relevant custom (non-class/framework) ones:

| Path | Mode | show/store | Addr (table / attr) | Notes |
|---|---:|---|---|---|
| `/sys/devices/platform/ingenic-r3pro-es9218/dac_choice` or `/sys/devices/platform/ingenic-r3pro-cs43131/dac_choice` | 0644 | `r3pro_dac_get` `0x8040dffc` / `0x8040e9d0`, store NULL | groups `0x805b8be0`/`0x805b8ab0`; attrs `0x806dff6c`/`0x806dfbe8` | Show-only; prints `"0"` or `"1"` (GPIO19 strap; `1`=CS43131). Only the matching driver's probe completes (`chip_probe` `0x8040dcf8` for CS43131, `r3pro_platform_probe` `0x8040e69c` for ES9218 reject the other strap). hiby_player does `find /sys/devices/platform -name dac_choice`. |
| `/sys/devices/platform/sa_information/sa_verification` | **0666** | `get_sa_verification` `0x803c8040` / `set_sa_verification` `0x803c7e44` | group `0x805b4c40`; attrs `0x806cb7cc`; attr `0x806cb7d4` | Created by `sa_information_probe` `0x803c7e18` via `sysfs_create_group`; default buffer initialized to `"smartaction"` (`0x80673f60`) in `sa_information_init` `0x806ffc60`. Setter only accepts exact-ish tokens `bt`/`wifi`/`smartaction`/`sau` (`0x80673f54/58/60/6c`) and stores into `0x807899a4`. bluetoothd has the path string. World-writable! |
| `/sys/devices/platform/earpods_adc.0/earpods_adc/earpods_adc_sw` | 0644 | `get_earpods_adc_sw` `0x80382f78` / `set_earpods_adc_sw` `0x80383304` | group `0x805a6730` (group name `"earpods_adc"` at `0x80613390`); attrs `0x806c8164`; attr `0x806c816c` | Created by `earpods_adc_probe` `0x80382fa4` (`sysfs_create_group` at `0x803831dc`). Set `"on"` (`0x80684a84`) sets global `0x8077...` flag, clears per-key states, queues delayed work (500 ms) to rescan ADC/earpods; any other string cancels work, clears flag, calls callbacks. hiby_player does `find ... -name earpods_adc_sw`. |
| `/sys/devices/platform/jz-dwc2/{vbus,id,otg_id_pull}` | vbus 0600; id 0444; otg_id_pull 0600 | vbus `jz_vbus_show/set` `0x803598e8`/`0x80359f80`; id `jz_id_show` `0x80359894`; otg_id_pull `jz_otg_id_pull_get/set` `0x80359820`/`0x80359610` | group `0x805a52e0`; attrs array `0x806c33a8`; attrs `0x806c33b8`, `0x806c33c8`, `0x806c33d8` | Created by `dwc2_jz_probe` `0x8035a10c` via `sysfs_create_group` (`0x8035a654`, a1=`0x805a52e0`). `otg_id_pull_set` drives GPIO(s) with `gpio_direction_output`, including hardcoded **GPIO 37 (`0x25`)** in one branch; on R3 Pro GPIO37 is the ES9218 reset per audio.md, so writing it is risky/stale (inferred). |
| `/sys/devices/platform/jz-dwc2/dwc2/otg_id` | 0400 | `get_otg_id` `0x8034d100`, store NULL | `0x806c3314`; registered by `dwc2_probe` `0x8034db2c` via `sysfs_create_file` at `0x8034df44` | Path from hiby_player string `/sys/devices/platform/jz-dwc2/dwc2/otg_id`; mode 0400 = root-read only (hiby_player/early_mount run as root). |
| `/sys/devices/platform/gpio-keys/{keys,switches,disabled_keys,disabled_switches,charge_enable}` | keys/switches 0444; disabled_* 0644; charge_enable 0444 | `gpio_keys_show_*`/`store_*` `0x803824c8...` | attrs `0x806c80b8..0x806c80f8` | Driver uses these to list/ignore keys/switches; `disabled_keys`/`disabled_switches` root-writable (can disable Power/Previous etc. until re-enabled or reboot/inferred). Rootfs has no user. |
| `/sys/devices/platform/jz-sfc.0/sfc_write_protect` (path inferred: device `jz-sfc.0`) | 0644 | `sfc_write_protect_show/store` `0x802a3790/0x802a3758` | attr `0x806c00a4` | SPI NAND write-protect control; root-only write; not traced further (k19). |
| `/sys/devices/platform/jzmmc_v1.2.{0,1}/{partitions,present}` | partitions 0444, present 0600 | `jzmmc_partitions_show`, `jzmmc_present_show/store` | attrs `0x806ca3e0/0x806ca400` | SD/eMMC card detect/present override (root-only write). |
| `/sys/devices/platform/sa_sound_switch/enable` | 0644 | `switch_get_enable`/`switch_set_enable` `0x8040f36c/0x8040ef10` | attr `0x806e0428` | Vendor sound switch sysfs; root-only write. |
| `/sys/devices/platform/jz-pwm` (PWM class `/sys/class/pwm/pwmchipN`) | standard | PWM core | `pwmchip_add` in `jz_pwm_probe` `0x802252b8` | See §11.3. |

Other non-platform-*path* custom attrs observed in the scan that the player/other agents may
care about:
- `/sys/devices/platform/jz-i2c.1/i2c-1/1-0048/reg_w` (0644, write-only store `reg_w_store`
  `0x80404d78`, attr `0x806d06c0`) and `reg_r` (0644, `reg_r_get` `0x8040452c`, `reg_r_store`
  `0x804044a4`, attr `0x806d06d0`) — es9218 I2C register read/write debug. hiby_player uses
  `echo` to these paths. Also es9218 core `debug` 0644 (`0x806d0908`). **Writable debug
  registers are root-writable and can alter codec state**; rootfs has no stock script using
  them, only hiby_player strings (shared across models).
- `jz-i2s`/`jz-pcm`/`jz-spdif` `i2s_regs`/`pcm_regs`/`spdif_regs` 0444 (`0x806d0ab4..`).
- `dsd_native_enable` and `string_assoc` **0666** (`0x806c7d64/0x806c7d74`) in `u_sa`
  USB-audio gadget (not under platform tree; likely under `/sys/class/android_usb` or gadget
  configfs); world-writable, cross-check k18-uac. `functions`/`idVendor` etc 0644.
- `dsd_native_enable` and `string_assoc` and `sa_verification` are the only 0666 custom
  attributes found besides standard char-device/console attrs; worth flagging.
- Strings `set_spdif_input`, `osr_bypass`, `filter_path`, `hm100/...` exist in hiby_player
  but **not** in this kernel's string table (searched); those paths are from other HiBy models
  and should be treated as nonexistent on R3 Pro.

### 11.3 TCU / jz-pwm

- `tcu_init` (`0x806eaa48`) allocates `jz_tcu` state at `0x807522b0` and stores base
  `0xb0002000`; sets up 8? IRQ handlers for IRQ numbers `0xed..0x103` (loop `s0=0xed` to `0x104`)
  via `irq_set_chip_data`/`irq_set_chip_and_handler_name(..., "jz-tcu" 0x80614578)` and
  `__irq_set_handler`. There is **no `/proc/jz/tcu` or custom `/sys/devices/platform/jz-tcu`**;
  `"jz-tcu"` is an irq_chip name (pointer at `0x80698914`). TCU control is internal/exported
  via `tcu_request` (`0x80015300`), `tcu_as_timer_config` etc; `tcu_request` rejects channel 5
  (and invalid >=8) specifically, leaving channels 0-7 except 5 available to PWM.
- `jz-pwm` platform device (`0x80699bd0`, id `-1`, `/sys/devices/platform/jz-pwm`) bound to
  platform driver `jz-pwm` (`0x806b6660`), probe `jz_pwm_probe` `0x802252b8`:
  - `pwmchip_add` at `0x80225324`; `npwm=8` fields (`0x34`=8, `0x30`=-1). `jz_pwm_request`
    `0x80225218` rejects channel 5 (`addiu v0,zero,5; bne a2,v0`) and calls `tcu_request`
    for others; `jz_pwm_config` `0x80225054` computes TCU timer values and calls
    `tcu_as_timer_config`; `jz_pwm_enable`/`disable` call `tcu_enable`/`tcu_disable`.
  - Standard PWM class attributes (Linux 3.10): `/sys/class/pwm/pwmchipN/{npwm (0444),
    export,unexport (0200 root)}, pwmN/{period,duty_cycle,enable,polarity? (0644)}`; the
    `pwmchip` device is under the platform device/class (exact device path depends on
    `pwmchip_add` naming; `/sys/class/pwm/pwmchip0` is the stable interface). Root can export
    channels 0-4,6,7 and drive TCU outputs; channel 5 is reserved (likely pwm-backlight,
    inferred). Writes alter TCU registers at base `0xb0002000` and can change PWM/backlight
    or pin mux; root-only in practice.
- `/proc/jz/clock/tcu` and `/proc/jz/clock/wdt` also expose gate enable/rate for those blocks
  (root-only 0600) as listed in §7.

### 11.4 IRQ interfaces

- No vendor `/proc/jz/irq`/sysfs IRQ files exist. `jz-intc` (`0x80614db4`, irq_chip struct
  at `0x80699b70`, mask/unmask `intc_irq_mask` `0x80018e4c`/`intc_irq_unmask` `0x80018e88`)
  and `jz-tcu` (`0x80614578`) are internal IRQ-chip names, not user paths.
- Standard `/proc/interrupts` and `/proc/irq` exist (kernel generic; not vendor-added). The
  only vendor GPIO IRQ register visibility is `/proc/jz/gpio/gpios` (INT/MASK/PAT1/PAT0,
  root-only read, §5). `"irq_desc"` string (`0x80614efc`) is used by `jzdma_probe` only (as a
  name/debug field), not a procfs path.
- Risk: no user-writable IRQ routing/affinity vendor interface found; GPIO interrupt config is
  changed via GPIO driver only (kernel internal; sysfs `edge` attr on exported gpio if enabled).

## 12. Who uses these (rootfs evidence)

- `/etc/init.d/S99__99__end:12`: `echo clear > /proc/jz/reset/reset` on every normal boot;
  this disarms the U-Boot warm-reset updater mark, so S99 must remain executable and must
  return success (rcS early-exit mechanism per verify-b).
- `/etc/init.d/S39_recovery:22`: `echo clear > /proc/jz/reset/reset` before `reboot` in the
  factory-recovery `/data/recovery_all` path.
- `usr/bin/hiby_player` strings: `echo recovery > /proc/jz/reset/reset` (reboot-to-recovery
  update path), reads `/proc/jz/efuse/efuse_serial_nb` (device serial), reads
  `/sys/devices/platform/jz-dwc2/dwc2/otg_id` (via string), `find /sys/devices/platform -name
  dac_choice` (DAC variant selection), `find ... -name earpods_adc_sw`, and i2c reg_r/reg_w
  debug paths; also `/sys/devices/platform/sa_information/sa_verification` is in
  `usr/sbin/bluetoothd`.
- `usr/bin/early_mount` strings: `/sys/devices/platform/jz-dwc2/dwc2/otg_id` and jz_mac
  operstate (not `/proc/jz`).
- No stock rootfs script/binary was found using `/proc/jz/{ddr,clock,cpu,pmon,exec,efuse/*id}`
  or the GPIO sysfs path (searched all files under `firmware/firmware/v2.2-mirror-extracted`).

## 13. Risk summary / recommendations

| Interface | Permission | Risk if misused (root) | Stock usage |
|---|---|---|---|
| `/proc/jz/exec/proc-exec` | 0600 | **High**: run arbitrary `call_usermodehelper` command as root; large writes can overflow stack (inferred) | none |
| `/proc/jz/reset/reset` | 0444 (w root) | **High**: `recovery`/`wdt` watchdog reset, `hibernate` powerdown/hang; `clear` modifies CPM scratch | S99/S39 `clear`; player `recovery` |
| `/proc/jz/reset/wdt_control`, `wdt_time` | 0444 (w root) | **High**: starts kernel watchdog thread with up to 30 s reset; configure only while off | none |
| `/proc/jz/clock/*` (`enable`,`rate`, `clocks`,`misc`) | 0600 | **High**: disable/re-rate CPU/DDR/NAND/LCD/TCU/WDT clocks | none |
| `/proc/jz/ddr/ddr_monitor1..3` | 0444 (w root) | **High/medium**: DDRC register writes + timers; mon2/3 side effects on 0xb00000d0 | none |
| `/proc/jz/cpu/idle` | 0600 | **Medium**: CPM writes + `wait`; possible hang | none |
| `/proc/jz/pmon/proc-pmon` | 0644 (w root) | Low/medium: PMON registers start/select; timing inference | none |
| `/proc/jz/efuse/efuse_*` | 0444 (read) | Low: leaks chip/user/serial IDs; no write path | player reads serial |
| `/proc/jz/gpio/gpios` | 0600 (read) | Low: leak GPIO IRQ regs | none |
| `/dev/jz-efuse-v13` | node policy unknown | Low: read-only ioctl, info leak | none |
| `/sys/.../sa_information/sa_verification` | **0666** | Low/medium: any user can change vendor SA token (state used by bluetoothd) | bluetoothd |
| `/sys/.../earpods_adc.0/earpods_adc/earpods_adc_sw` | 0644 | Low/medium: root can toggle earphone ADC detection/rescan | player |
| `/sys/.../jz-dwc2/{vbus,id,otg_id_pull}`, `.../dwc2/otg_id` | 0600/0444/0400 | Medium: USB ID/VBUS pin control (otg_id_pull touches GPIO 37 path) | player reads otg_id |
| `/sys/.../gpio-keys/{disabled_*} ` | 0644 | Low: root can disable keys | none |
| `/sys/.../jz-i2c.1/i2c-1/1-0048/{reg_r,reg_w,debug}` | 0644 | Medium: writes codec I2C registers directly | player strings only |
| `/sys/.../ingenic-r3pro-*/dac_choice` | 0644 read-only | Low: DAC strap visibility | player |
| standard GPIO/PWM class, platform driver bind/unbind | root-only by default | Medium/High: can disturb board pins/PWM/timekeeping/clocks | none |

For a custom firmware: keep `/proc/jz/reset/reset` `clear` at boot and keep the S99 path;
never expose any `/proc/jz` control file to non-root; do not write `exec`, `ddr_monitor*`,
`clock/*/enable|rate`, `hibernate`, `wdt_control`, or `otg_id_pull`; consider unmounting/
neutralizing `proc` access or restricting via mount namespace/init script (permissions are
0722/0444 in some cases and root-capable writers can override). For audit, the `exec` proc
entry and root-only `recovery` path are the notable backdoor-like features in stock 2.2.

## 14. Open questions

- U-Boot scratch protocol: our `reset_write` writes `0x1a1a` for `recovery` and `0x3535`/keeps
  `0xa1a1` for `wdt`; verify-b found U-Boot arms `0xa1a1` in `0xb0000034`. Whether the
  bootloader accepts `0x1a1a` as "recovery" or whether both values map to warm-reset/updater
  needs cross-check against mtd0 U-Boot disassembly (boot role).
- Exact names of the register blocks at `0xb00000d0`, `0xb0002000..0x203c`, `0xb34f0000` from
  the X1000 datasheet were not opened here; identified functionally from driver code/strings.
- `CONFIG_GPIO_SYSFS` and devtmpfs/mdev policy on the stock image determine whether
  `/sys/class/gpio/*` and `/dev/jz-efuse-v13` nodes exist and their modes; no .config in kernel.
- Cleanup of `wdt_probe`/`reset_task`: driver has no remove function? `wdt_reset` platform
  driver table at `0x80698640` has probe, shutdown, suspend, resume, remove NULL; unbinding could
  leave proc entries. Not exercised.
- `sa_verification` getter/setter semantics and `sa_information` consumers; only
  bluetoothd path string observed. `earpods_adc_sw` delayed work behavior was only summarized
  from `set_earpods_adc_sw`; exact ADC/earpods behavior belongs k14-input.
- Whether `/proc/jz` set differs in older firmware (we inspected only 2.2 kernel; 1.1/1.2/1.7/2.0
  not inspected for these interfaces).

## 15. Method / artifacts

- Disassembled vmlinux.elf with rizin (MIPS32, no execution); decoded strings/data with
  `python3 -I`; resolved cross references with a Python LUI/ADDIU reference scanner in
  scratchpad `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/k26-proc-jz/`.
- Cross-checked rootfs binaries/scripts only as data (`strings`, `grep`), no firmware executed;
  no device/adb/USB/hardware/network access; no edits outside `docs/re/k26-proc-jz.md`.
- Key addresses: jz proc framework `0x80011910-0x80011b80`; reset `0x80012670-0x800139e0`;
  ddr `0x800139e0-0x80014620`; clock `0x800156b0-0x80017a50`; gpio `0x80017bd4-0x80018df0`;
  efuse `0x80278510-0x80279000`; jz_pwm/tcu `0x80014bf0-0x80015600`, `0x80224fb0-0x80225370`;
  init/probe sites `0x806ea520-0x806ea6a0`, `0x806ea8f0-0x806eaf40`, `0x806eb4c0-0x806ebe00`,
  `0x806fb9cc`, `0x8070bcb4-0x8070bd5c`.

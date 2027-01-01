# k22 — watchdog / reset / hibernate / suspend and `/proc/jz/reset`

Role: `k22-watchdog-reset`. Static analysis only; no device, adb, USB, hardware, network, or firmware execution.
Inputs: kernel ELF `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2), `dumps/2027-01-01-stock/mtd0-uboot.bin`, `mtd3-recovery.bin`, `firmware/firmware/v2.2-mirror-extracted/` (rootfs 2.2), `third_party/hw/rockbox/boot_log.txt` (Saber 2022 UART log), and as corroborating non-binary source `third_party/audio/kernel-hx/arch/mips/xburst/soc-x1000/common/reset.c` and headers.

Labels: **observed** = read in the cited binary/script; **source-analog** = matches the generic Ingenic source tree, used only to name registers/fields after the binary check; **inferred** = reasoning not directly executed. All addresses are virtual addresses in the image named in the heading.

> Tool note: `kernel-hx` is *close but not identical* to HiBy's 2.2 kernel. Where they differ, the binary is authoritative; discrepancies are listed at the end.

---

## 1. Bottom line (the things that matter)

1. **The reset/WDT driver is HiBy-modified Ingenic `reset.c`**, built in at `0x80012660..0x800139e0`, symbol names in ELF. It provides `/proc/jz/reset/{reset,wdt_control,wdt_time}` and installs `pm_power_off=jz_hibernate` and `_machine_restart=jz_wdt_restart` via `reset_init` at `0x806ea910` (observed).
2. **CPM scratch handshake is in `CPM_CPPSR`/`CPM_CPSPPR`** at physical `0x10000034`/`0x10000038` (`0xb0000034`/`0xb0000038` via the kernel’s `cpm_base + 0x10000000` scheme; `cpm_base` is literally `0xa0000000`, stored at `0x8055cd70` by `plat_mem_setup`). Values used: low16 `0xa1a1` = "kernel watchdog signature", `0x1a1a` = "recovery", `0x3535` = kernel reboot signature. `0xa1a1`/`0x1a1a` drive U-Boot boot-mode selection; `0x3535` is not tested by U-Boot (observed).
3. **U-Boot normal boot**: after autoboot countdown, U-Boot writes `CPM_CPPSR[15:0]=0xa1a1` and prints `set KERNEL WATCHDOG SIGNATURE`; the kernel’s last init script S99 writes `clear` to `/proc/jz/reset/reset`, which clears `CPM_CPPSR[15:0]` and prints `clear SIGNATURE`. S39 does the same before its factory-reset reboot. The Saber boot log shows both lines (observed).
4. **U-Boot recovery selection** (function `0x80101de4`): if `CPM_CPPSR[15:0]` is `0x1a1a` **or still `0xa1a1`**, or if ADC channel 7 reads ≤100 (Volume+ held), U-Boot chooses recovery mode (`bootcmd` reads mtd3 at `0x900000`, size `0x500000`) and sets `bootargs="console=ttyS2,115200n8 mem=32M@0x0 ip=off"`; otherwise normal (`bootcmd` reads mtd2 at `0x300000`, size `0x400000`). This confirms the "Updater loop" mechanism: any reset before S99 clears the mark leaves `0xa1a1` and the next boot enters recovery/updater (observed code; consequences **inferred**/boot-log-corroborated for normal boot).
5. **Kernel reboot** (`jz_wdt_restart` at `0x80012a80`) is HiBy-modified relative to `kernel-hx`: in the non-`"recovery"` path it **preserves an already-present `0xa1a1`** and only writes `0x3535` if `CPM_CPPSR[15:0] != 0xa1a1 && != 0x3535`; it then starts the WDT for 4 ms and spins in `printk("check wdt.\n")`. `echo recovery` instead loops until `CPM_CPPSR[15:0]==0x1a1a` (preserving upper 16 bits) then the same WDT reset.
6. **Poweroff** = `jz_hibernate` (`0x800134b4`) via `pm_power_off`: RTC hibernate sequence + `jz_notifier_call(NOTEFY_PROI_HIGH=2, JZ_POST_HIBERNATION=5, NULL)` + `RTCCR|=1` + ~200 ms delay + infinite `printk("jz_hibernate:We should NOT come here.%08x\n")`. The `reset` proc command `hibernate` runs a separate inlined `hibernate_restart` (RTC alarm `RTCSAR=RTCSR+5`, `HWCR=0x9`, no notifier) and also never returns.
7. **Suspend** (`echo mem > /sys/power/state` from `hiby_player` at file offset `0x536294`/vaddr `0x936294`) uses `platform_suspend_ops` at `0x8069c6a0` (`.valid=suspend_valid_only_mem`, `.enter=x1000_pm_enter`). `x1000_pm_enter` (`0x80019770`) calls a TCSM sleep library via the pointer at `0xb3422004`; the 8 KiB blob at `mtd0` offset `0x4000..0x5fff` is linked at `0xb3422000` (header `{1, 0xb3422f28}` at `0xb3422000/4`). SPL code at mtd0 offset `0x24e8` zeroes `0xb3422000`+`0x2000` and then calls a loader with args (`0x4000`, `0x2000`, `0xb3422000`) — strongly indicating it copies that blob there at boot (**inferred** copy semantics).
8. **No `/dev/watchdog` interface is registered** by this driver; control is only `/proc/jz/reset/*`. Default state is watchdog **off** (`stop=1`): `CONFIG_SUSPEND_WDT` is not compiled in; `wdt_start_count` is only called by `reset_task` (when started via `wdt_control`) and by `jz_wdt_restart` (`4` ms).

---

## 2. Kernel symbols and addresses (vmlinux.elf, 2.2)

All ranges include ELF symbols (non-stripped) and raw disassembly.

| Symbol | Address | Role |
|---|---|---|
| `rtc_is_enabled` | `0x80012660` | returns `(g_is_use_rtc < 1)`; reads `0x80752180` |
| `wdt_start_count` | `0x80012670` | program WDT count `(msecs<<9)/1000`, clamp 65535, enable |
| `wdt_stop_count` | `0x800126ec` | stop WDT clock (TSSR bit16), TDR=65535 |
| `wdt_shutdown` | `0x80012738` | tail jump `wdt_stop_count` |
| `wdt_time_write` | `0x80012740` | `/proc/jz/reset/wdt_time` write |
| `wdt_time_show` | `0x800127d4` | `"%d msecs\n"` |
| `wdt_control_show` | `0x800127fc` | `">off<on\n"` if `stop` else `"off>on<\n"` |
| `reset_show` | `0x80012838` | prints command list `wdt\thibernate\trecovery\tclear\t\n` |
| `wdt_control_write` | `0x800128c0` | `on`/`off` starts/stops `reset_task` |
| `reset_task` | `0x800129f0` | kthread; `wdt_start_count(msecs+1000)` then feed loop |
| `jz_wdt_restart` | `0x80012a80` | `_machine_restart`; prints "Restarting after 4 ms\n"; signature logic; WDT reset; infinite printk loop |
| `reset_write` | `0x80012bf4` | `/proc/jz/reset/reset` write; commands `wdt`/`hibernate`/`recovery`/`clear` |
| `wdt_probe` | `0x800132ec` | allocates WDT state, creates `/proc/jz/reset/*` |
| `wdt_resume` | `0x800133f8` | restart kthread if `stop==0` |
| `wdt_suspend` | `0x80013480` | stop kthread if `stop==0` |
| `jz_hibernate` | `0x800134b4` | `pm_power_off` |
| `reset_keep_power` | `0x800138f8` | clears one bit of `RTC_PWRONCR`; returns 0/-1 |
| `setup_init` | `0x806ea85c` | calls `cpm_reset`, `reset_keep_power`; stores to `0x80752180` |
| `reset_init` | `0x806ea910` | installs `pm_power_off` and `_machine_restart` |
| `init_reset` | `0x806ea938` | registers `wdt_reset` platform driver/device |
| `machine_restart` | `0x8001dec0` | jumps through `*(0x807523a8)` with arg untouched |
| `machine_halt` | `0x8001dee0` | jumps through `*(0x807523a4)`; never written (no-op) |
| `machine_power_off` | `0x8001df00` | jumps through `*(0x807523a0)` (`pm_power_off`) |
| `x1000_pm_enter` | `0x80019770` | suspend `.enter`; calls `*(0xb3422004)` |
| `x1000_pm_init` | `0x806ebb6c` | `suspend_set_ops(0x8069c6a0)` |
| `kernel_restart` | `0x8004b694` | calls `kernel_restart_prepare`, `syscore_shutdown`, `machine_restart(cmd)` |
| `kernel_halt` | `0x8004b708` | ... `machine_halt()` |
| `kernel_power_off` | `0x8004b778` | notifier, device shutdown, optional `*(0x80764e60)`, `machine_power_off()` |
| `sys_reboot` | `0x8004b8cc` | magic/command validation and dispatch |
| `poweroff_work_func` / `orderly_poweroff` | `0x8004b800` / `0x8004e12c` | usermodehelper `poweroff_cmd` path |

**Data tables (observed):**
- `0x807523a0` = `pm_power_off` (machine_power_off calls it); `0x807523a4` = `_machine_halt`; `0x807523a8` = `_machine_restart`.
- `reset_init` (`0x806ea910`): stores `0x800134b4` (`jz_hibernate`) to `0x807523a0` (`0x806ea91c`), and `0x80012a80` (`jz_wdt_restart`) to `0x807523a8` (`0x806ea92c`). No store to `0x807523a4` found anywhere in `.kernel`.
- `reset_init` pointer also appears in the initcall table at `0x805d5000`; `init_reset` at `0x805d5004`; `x1000_pm_init` at `0x805d5044` (observed literal pointers).
- `0x8069c6a0` suspend ops: `+0x00 = 0x8006a7b0` (`suspend_valid_only_mem`), `+0x10 = 0x80019770` (`x1000_pm_enter`), other fields zero.
- `0x80698640` `wdt_pdrv` (platform_driver): `probe=0x800132ec`, `remove=0`, `shutdown=0x80012738`, `suspend=0x80013480`, `resume=0x800133f8`, driver name string `0x80613968 = "wdt_reset"`. `init_reset` registers driver `0x80698640` and device `0x80698698`.
- `0x80698840` reset ops `{show=0x80012838, write=0x80012bf4, data slot}`; `0x8069884c` wdt_control ops `{0x800127fc, 0x800128c0}`; `0x80698858` wdt_time ops `{0x800127d4, 0x80012740}`. `jz_proc_create_data` (`0x800119e4`) populates the data slot (+8) with the `wdt` state pointer.

---

## 3. Register map / effective addresses

`plat_mem_setup` (`0x806ea88c`) executes at `0x806ea8a4`:
`lui $3,0xa000; sw $3, 0x8055cd70` → global `0x8055cd70 = 0xa0000000` (**observed**). Driver code loads this pointer (`lw $r,-0x3290(lui 0x8056)` = `0x8055cd70`) and adds `0x10000000 + offset`, so effective KSEG1 addresses are `0xb0000000 + offset` (physical `0x10000000 + offset`).

| Device / reg | Offset (physical) | Effective address | Evidence |
|---|---|---|---|
| `CPM_CPSPPR` | `0x38` (phys `0x10000038`) | `0xb0000038` | U-Boot unlock/lock writes: `0x5a5a` then `0xa5a5`; kernel writes `0x5a5a` then `0x00` |
| `CPM_CPPSR` | `0x34` (phys `0x10000034`) | `0xb0000034` | signature scratch register, low16 tested everywhere |
| `CPM_RSR` | `0x08` (phys `0x10000008`) | `0xb0000008` | cleared to 0 in `hibernate_restart` (`reset_write` inline at `0x80012dfc..0x80012e04`) |
| `TCU_TSCR` | `0x3c` (phys `0x1000203c`) | `0xb000203c` | `wdt_start_count`: writes `1<<16` (clear WDT clock stop) |
| `TCU_TSSR` | `0x2c` (phys `0x1000202c`) | `0xb000202c` | `wdt_stop_count`: writes `1<<16` (stop WDT clock) |
| `WDT_TDR` | `0x00` (phys `0x10002000`) | `0xb0002000` | timeout value |
| `WDT_TCER` | `0x04` (phys `0x10002004`) | `0xb0002004` | enable/disable (`0` then `1` in `wdt_start_count`) |
| `WDT_TCNT` | `0x08` (phys `0x10002008`) | `0xb0002008` | cleared in start/feed/stop |
| `WDT_TCSR` | `0x0c` (phys `0x1000200c`) | `0xb000200c` | `wdt_start_count` writes `0x1a` = DIV64 + RTC clock (bits 3:5=3, bit1=1) |
| `RTC_IOBASE` | `0x10003000` | `0xb0003000` | RTCCR/0, RTCSR/4, RTCSAR/8, HCR/0x20, HWFCR/0x24, HRCR/0x28, HWCR/0x2c, HWRSR/0x30, HSPR/0x34, WENR/0x3c, PWRONCR/0x48 |

`wdt_start_count` (`0x80012670`) observed sequence:
1. `time = (msecs << 9) / 1000`, clamped to `0xffff` (i.e. `msecs*512/1000`; matches 32768 Hz RTC /64 = 512 Hz selected by `TCSR=0x1a`).
2. `TCU_TSCR = 1<<16`; `WDT_TCNT = 0`; `WDT_TDR = time`; `WDT_TCSR = 0x1a`; `WDT_TCER = 0`; `WDT_TCER = 1`.

`wdt_stop_count` (`0x800126ec`): `TCU_TSCR=1<<16`; `WDT_TCNT=0`; `WDT_TDR=0xffff`; `TCU_TSSR=1<<16`.

**WDT semantics:** `jz_wdt_restart` says "Restarting after 4 ms"; `wdt_start_count(4)` computes 2 ticks at 512 Hz, and the code then forever prints `check wdt.\n` while waiting for hardware reset (observed). The WDT reset is therefore a real SoC reset; `CPM_CPPSR` is used to communicate the reason across it (inferred from register persistence + U-Boot checking it).

---

## 4. `/proc/jz/reset` interface (kernel)

Created by `wdt_probe` (`0x800132ec`), after `jz_proc_mkdir("reset")` under root `jz` (`0x80613210 = "jz"`):
- `/proc/jz/reset/reset` — mode `0x124` (0444 octal), ops `0x80698840`, show `0x80012838`, write `0x80012bf4`.
- `/proc/jz/reset/wdt_control` — mode 0444, show `0x800127fc`, write `0x800128c0`.
- `/proc/jz/reset/wdt_time` — mode 0444, show `0x800127d4`, write `0x80012740`.

State allocated in `wdt_probe`: `wdt->count=0`; `wdt->msecs=3000 (0xbb8)`; `wdt->stop=1` (**`CONFIG_SUSPEND_WDT` is off** — probe sets stop=1 directly; observed). `dev_set_drvdata`.

### 4.1 `/proc/jz/reset/reset`
`reset_show` (`0x80012838`) prints the four command strings from table `0x8055c1b0`: `wdt`, `hibernate`, `recovery`, `clear`, separated by tabs (strings at `0x80613974`, `0x80613978`, `0x80642014`, `0x8066c770`).

`reset_write` (`0x80012bf4`): `usize==0` → `-EINVAL`; prefix-compares against the table (`strncmp` for each command length; newline allowed). On match, disables IRQs (`arch_local_irq_disable` at `0x8001328c`) and dispatches on index (`$16`):

| index/command | Address | Action |
|---|---|---|
| 0 `wdt` | `0x800132ac` → `0x8001321c` with `a0=0` | `jz_wdt_restart(NULL)` |
| 1 `hibernate` | `0x800132b4` → `0x80012c98..0x8001320c` | inlined `hibernate_restart()` (see §6.2) |
| 2 `recovery` | `0x80013214` | `a0=0x80642014 ("recovery")`; `jz_wdt_restart("recovery")` at `0x8001321c` |
| 3 `clear` | `0x8001325c` (HiBy custom) | clears `CPM_CPPSR[15:0]` preserving `[31:16]`, prints `clear SIGNATURE\n` when nonzero, loops until readback low16==0, returns `usize` |

`clear` branch detail (`0x8001325c..0x80013288` and `0x80013224..0x80013254`): reads `CPM_CPPSR`; if `(val & 0xffff)==0`, returns count immediately; otherwise `printk("clear SIGNATURE\n")` using string `0x806138e0`, writes `0x5a5a` to `CPM_CPSPPR`, writes `(val & 0xffff0000)` to `CPM_CPPSR`, `udelay(100)`, writes `0` to `CPM_CPSPPR`, re-reads until low16 is 0. This is HiBy’s replacement for `jz_burner_boot` in the generic source (no `CPM_SLPC`/`burn` path found in binary). Boot log line 495 `[ 6.261851] clear SIGNATURE` is this `printk` from S99 (observed).

### 4.2 `/proc/jz/reset/wdt_control`
`wdt_control_show`: `wdt->stop ? ">off<on\n" : "off>on<\n"` (strings `0x8061383c` and `0x80613848` — note reversed-looking text is in the stock binary; source identical).
`wdt_control_write` (`0x800128c0`):
- If input starts with `"on"` (2 bytes; `strncmp`-like, string at `0x80684a84`) and `stop==1`: increments `count`, creates kthread `"reset_task%d"` via `kthread_create_on_node(reset_task, wdt, -1, ...)`, wakes it, stores task at `wdt+8`, sets `stop=0`.
- Else if input starts with `"off"` (3 bytes; `0x8063fd2c`) and `stop==0`: `kthread_stop(wdt->task)`, sets `stop=1`.
- Returns `usize`.

`reset_task` (`0x800129f0`): `sched_setscheduler(current, SCHED_RR(2), priority=99)`; calls `wdt_start_count(wdt->msecs + 1000)` (binary adds 1000 ms to timeout; observed `addiu $4,$4,0x3e8` at `0x80012a28`); then while `!kthread_should_stop()`, writes `0` to `WDT_TCNT` (`0xb0002008`) and `msleep(wdt->msecs / 3)`; on stop calls `wdt_stop_count`. So with defaults: timeout 4000 ms, feed every 1000 ms. Any stall >4 s causes a real WDT reset.

### 4.3 `/proc/jz/reset/wdt_time`
`wdt_time_show`: `"%d msecs\n"` (`0x80613830`).
`wdt_time_write` (`0x80012740`): if `stop==0` (watchdog running) returns `-EBUSY` (`-0x10` at `0x800127bc`); else `sscanf(buffer,"%d\n",&msecs)` (format `0x8065b03c`), clamps to `[1000, 30000]`, stores to `wdt+4`, returns `usize`.

### 4.4 Suspend/resume/shutdown hooks
`wdt_suspend` (`0x80013480`): if `stop==0` calls `kthread_stop(wdt->task)`; `reset_task` then stops the WDT. `wdt_resume` (`0x800133f8`): if `stop==0` creates and wakes a new `reset_task`. `wdt_shutdown` (`0x80012738`) unconditionally runs `wdt_stop_count`. If watchdog left off (default), suspend/resume are no-ops.

---

## 5. Reset / warm reset paths

### 5.1 sys_reboot dispatch
`sys_reboot` (`0x8004b8cc`) checks magic1 `0xfee1dead` (`0x8004b914..0x8004b91c`) and one of the four magic2 values (`0x16041998`, `0x05121996`, `0x20112000`, `0x28121969`; observed comparisons at `0x8004b920..0x8004b958`). If `cmd==0x4321fedc` (POWER_OFF) and `pm_power_off` at `0x807523a0` is NULL, it rewrites cmd to `0xcdef0123` (HALT) (`0x8004b960..0x8004b988`). Under `mutex_lock`:
- `0x01234567` (RESTART) → `kernel_restart(NULL)` (`0x8004b9c4`→`0x8004ba58`)
- `0xa1b2c3d4` (RESTART2) → copies user arg string (<=0xff bytes) to stack and calls `kernel_restart(buf)` (`0x8004ba2c..0x8004ba58`)
- `0xcdef0123` (HALT) → `kernel_halt` (`0x8004ba0c`)
- `0x4321fedc` (POWER_OFF) → `kernel_power_off` (`0x8004ba1c`)
- `0x89abcdef` (CAD_ON) / `0` (CAD_OFF) → writes 1/0 to `0x8069e4bc` (`0x8004b9f8..0x8004ba08`). `ctrl_alt_del` (`0x8004baa4`) then either queues work (`0x8069e4ec`, `poweroff_work_func`) or signals `cad_pid` (`0x80764e64`) depending on that flag; inittab maps ctrl-alt-del to `/sbin/reboot`.
- Other commands, including `0xd000fce2` (SW_SUSPEND), return `-EINVAL` (no hibernation/SW_SUSPEND case in this kernel). Suspend is via `/sys/power/state` only.

`kernel_restart` (`0x8004b694`): `kernel_restart_prepare` (reboot notifier + device_shutdown; this calls `wdt_shutdown`), `migrate_to_reboot_cpu`, `syscore_shutdown`, prints restart message, `kmsg_dump(4)`, then `machine_restart(cmd)` (`0x8004b6e8`). `machine_restart` (`0x8001dec0`) jumps to `_machine_restart` (`*(0x807523a8)` = `jz_wdt_restart`) with `a0` unchanged, so the RESTART2/`reboot recovery` string reaches `jz_wdt_restart` (inferred that `reboot recovery` works via reboot2 string; static code path is clear).

### 5.2 `jz_wdt_restart` (`0x80012a80`)
- Entry: `printk("Restarting after 4 ms\n")` (string `0x80613868`).
- If `command != NULL` and `strcmp(command,"recovery")==0` → `0x80012b2c` (recovery path).
  - Repeatedly read `CPM_CPPSR`; if `(val & 0xffff) != 0x1a1a`: `printk("set RECOVERY_SIGNATURE\n")` (`0x80613880`), write `0x5a5a` to `CPM_CPSPPR`, write `(val & 0xffff0000) | 0x1a1a` to `CPM_CPPSR`, `udelay(100)`, write `0` to `CPM_CPSPPR`, re-read until low16 == `0x1a1a`.
  - Then `wdt_start_count(4)` (`0x80012b58`), delay loop 201×1000 µs (`0x80012bc8..0x80012bd4`), then forever `printk("check wdt.\n")` (`0x80613898`, loop `0x80012be4..0x80012bec`).
- Else (`command == NULL` or any other string) → `0x80012b68`/`0x80012b6c`:
  - Read `CPM_CPPSR`; if `(val & 0xffff) == 0xa1a1` → skip all writes and go straight to `wdt_start_count(4)` (**observed HiBy modification: preserves the U-Boot watchdog signature across a reboot before S99**).
  - Else if low16 != `0x3535`: loop writing `0x5a5a` to `CPM_CPSPPR`, `0x3535` to `CPM_CPPSR`, `0` to `CPM_CPSPPR` until readback low16 == `0x3535` (observed loop `0x80012b94..0x80012bb8`; `0x3535` literal built at `0x80012ba4`).
  - Then same `wdt_start_count(4)` and infinite `"check wdt.\n"` loop.

`jz_wdt_restart` is called from `reset_write` (`0x8001321c`) only; it is installed as `_machine_restart` by `reset_init` (`0x806ea92c`) and invoked by `machine_restart` from `kernel_restart`/`emergency_restart` (`0x8004b5f4`, `0x8004b6e8`).

**Summary of CPM scratch values / meanings (observed):**

| Value / field | Writer | U-Boot reader behavior |
|---|---|---|
| `CPM_CPPSR[15:0] = 0xa1a1` | U-Boot `0x80101cbc` before normal kernel boot (`set KERNEL WATCHDOG SIGNATURE`); preserved by kernel `jz_wdt_restart(NULL)` if still present; cleared by kernel `reset` `clear` (S99/S39) | U-Boot `0x80101de4`: if low16 `0xa1a1` → **recovery mode** (stale watchdog mark = failed normal boot) |
| `CPM_CPPSR[15:0] = 0x1a1a` | kernel `jz_wdt_restart("recovery")` (or `echo recovery > /proc/jz/reset/reset`; also `reboot recovery` via RESTART2 string in principle) | U-Boot `0x80101de4`: low16 `0x1a1a` → **recovery mode** |
| `CPM_CPPSR[15:0] = 0x3535` | kernel `jz_wdt_restart(NULL)` only when current low16 is neither `0xa1a1` nor `0x3535` | U-Boot does not test `0x3535` (no `0x3535` immediate in mtd0); falls through to ADC-key check → normal boot, then U-Boot overwrites low16 with `0xa1a1` |
| `CPM_CPPSR[15:0] = 0` | kernel `reset` `clear` (S99/S39); U-Boot `0x80101bdc` clearing | normal boot path unless ADC key held |

Note the upper 16 bits of `CPM_CPPSR` are preserved by kernel `recovery`/`clear` and U-Boot clear/set; kernel non-recovery path writes full `0x00003535` (upper bits lost) when it does write. Only low16 is ever compared (observed `andi ...,0xffff` in every reader).

---

## 6. Poweroff and hibernate

### 6.1 `pm_power_off = jz_hibernate` (`0x800134b4`)
`reset_init` sets `pm_power_off = 0x800134b4` (`0x806ea91c`). `kernel_power_off` (`0x8004b778`) runs notifier (SYS_POWER_OFF=3), `__usermodehelper_disable`, `device_shutdown`, then optionally calls function pointer at `0x80764e60` (read at `0x8004b7b0`; no writer found in `.kernel`, standard 3.10 `pm_power_off_prepare` — **inferred**), then `migrate_to_reboot_cpu`, `syscore_shutdown`, `kmsg_dump(6)`, then `machine_power_off()` (`0x8004b7ec`) → `pm_power_off` → `jz_hibernate`.

`jz_hibernate` observed sequence (`0x800134b4..0x800138f4`):
1. `arch_local_irq_disable` (`0x802118e0`).
2. RTC writes via inlined `rtc_write_reg` (waits `RTCCR.WRDY` bit7, writes `WENR(0x3c)=0xa55a`, waits `RTCCR.WRDY` and `WENR.WEN` bit31, writes register, waits `WRDY`; timeout prints `WARN:NO USE RTC!!!!!` at `0x806138a4` and returns -1):
   - `HWFCR (0x24) = 0x7fe0` (`HWFCR_WAIT_TIME(1000)` from source formula)
   - `HRCR (0x28) = 0x800` (`HRCR_WAIT_TIME(125)`)
   - `HWRSR (0x30) = 0`
   - `HWCR (0x2c) = 0x8`
   - `HCR (0x20) = 0x1` (enter hibernate)
3. `jz_notifier_call(NOTEFY_PROI_HIGH=2, JZ_POST_HIBERNATION=5, NULL)` at `0x80013804` (`jal 0x80011c90`). Source comment: "poweroff the pmu"; the callback registration is outside `reset.c` (likely AXP202/PMIC driver or board code; not resolved here). Event/priority constants from `jz_notifier.h` (source-analog).
4. `RTCCR |= 1` via RTC write (`0x80013814..0x8001389c`).
5. Delay ~201 ms (`201×udelay(1000)` at `0x800138b4..0x800138c0`).
6. Infinite loop `printk("%s:We should NOT come here.%08x\n", "jz_hibernate", *(RTC_HCR))` (`0x800138e0..0x800138f0`, format `0x806138bc`, name `0x8055c1a0`). Intended to never return; if it does, the PMU is expected to be off/reset (inferred).

No `RTCSAR` (wake alarm) write in `jz_hibernate`, so poweroff relies on the PMU notifier/wake sources rather than a timer alarm.

### 6.2 `reset` command `hibernate` — inlined `hibernate_restart` (`0x80012c98..0x8001320c`)
HiBy’s `reset_write` `hibernate` branch is a full inlined copy of the static `hibernate_restart()` (string name `0x8055c1c0 = "hibernate_restart"` used in the final printk at `0x800131f8`). Observed behavior:
1. Wait `RTCCR.WRDY` bit7.
2. Read `RTC_RTCSR (0x04)`, `RTC_RTCCR (0x00)`; write `RTCSAR (0x08) = RTCSR + 5` (5-second alarm) via RTC write sequence.
3. Modify `RTCCR`: clear bits 4 and 1 (`and` with `~0x12` at `0x80012d5c..0x80012d60`), set bits 2:3 = `0x3 << 2` (`ori 0xc`), write `RTCCR`.
4. `cpm_outl(0, CPM_RSR)` (`0xb0000008`) (`0x80012dfc..0x80012e04`).
5. `HWFCR=0x7fe0`, `HRCR=0x800`, `HWRSR=0`, `HWCR=0x9`, `HCR=0x1`, `RTCCR |= 1` (same RTC write helper).
6. ~201 ms delay; infinite `printk("%s:We should NOT come here.%08x\n", "hibernate_restart", *(RTC_HCR))` (`0x800131fc..0x8001320c`).

Difference vs `jz_hibernate`: it sets a 5-second RTC alarm (`RTCSAR`), uses `HWCR=0x9` instead of `0x8`, clears `CPM_RSR`, and does **not** call `jz_notifier_call`. For `jz_hibernate` the wake source is not an alarm; for `hibernate` the RTC alarm + hibernate reset/wakeup path is intended (inferred from register names and source-analog).

### 6.3 `reset_keep_power` at boot (`0x800138f8`)
`setup_init` (`0x806ea85c`) calls `cpm_reset` then `reset_keep_power` and stores its return in `g_is_use_rtc` (`0x80752180`).
Observed binary: reads `RTC_PWRONCR (0x48)`, masks with `0xfffffffe` (clears **bit 0**, `addiu $3,0,-2`/`and` at `0x80013910..0x80013918`; kernel-hx source says `~(1<<2)` bit 2 — binary differs), writes it back through the RTC unlock/ready sequence (`WENR=0xa55a`); returns 0 on success, -1 on timeout. `rtc_is_enabled()` (`0x80012660`) returns 1 iff `g_is_use_rtc==0`. The source comment says this keeps CPU core power across reset so EPC/TCSM survive a reset-key press (source-analog; actual retained state not verified).

`reset_write` hibernate path does not call `reset_keep_power`; it is only at boot.

### 6.4 `pm_power_off` and halt
- `machine_power_off` (`0x8001df00`) loads `0x807523a0` and jumps; set to `jz_hibernate` by `reset_init`.
- `machine_halt` (`0x8001dee0`) loads `0x807523a4`; no writer found → NULL/no-op; `kernel_halt` then returns; `sys_reboot` would `do_exit(0)` (observed code, runtime effect inferred).
- `orderly_poweroff`/`poweroff_work_func` (`0x8004e12c`/`0x8004b800`) run `poweroff_cmd` via `call_usermodehelper`, then `kernel_power_off` if requested; global `poweroff_cmd` string at `0x8069e3a0` area; standard reboot.c path.

---

## 7. Suspend (`/sys/power/state`)

- `hiby_player` contains the command string `"echo mem > /sys/power/state"` at file offset `0x536294`, vaddr `0x936294` (section `.rodata` vaddr `0x92a400`/off `0x52a400`). The function at `0x46bec0..0x46bf18` invokes it via helper at `0xa6fb90` (`0x46bee8` `lui $4,0x93; addiu $4,0x6294`), between `/usr/bin/bt_suspend` and `/usr/bin/bt_resume` calls (`0x936284`, `0x9362b0`/`0x9362bc` strings). So the stock player triggers `mem` suspend through sysfs (observed strings/call site; runtime behavior inferred).
- Kernel `x1000_pm_init` (`0x806ebb6c`) calls `suspend_set_ops(0x8069c6a0)`. Ops: `.valid = suspend_valid_only_mem` (`0x8006a7b0`), `.enter = x1000_pm_enter` (`0x80019770`). Standard `pm_suspend(PM_SUSPEND_MEM)` → `suspend_devices_and_enter` (`0x8006a7fc`) → platform `.enter`.
- `x1000_pm_enter` (`0x80019770`): `printk("enter sleep lib\n")` (`0x80614f08`), load function pointer from `0xb3422004` (`lui $2,0xb342; lw $2,0x2004($2); jalr $2` with `a0=state`), then `printk("quit sleep lib\n")` (`0x80614f1c`), return 0.
- **TCSM sleep library**: `0xb3422000` is `SLEEP_TCSM_SPACE` (kernel-hx `tcsm_layout.h`). The 8 KiB blob at `mtd0` file offset `0x4000..0x5fff` (word0=`0x00000001`, word1=`0xb3422f28`) disassembles coherently when mapped at `0xb3422000`:
  - `0xb3422f28` (file off `0x4f28`): entry, `jal 0xb3422ae8`, then `a0=0xb3422d04`, `jal 0xb3422008`, return 0.
  - Other functions in the blob manipulate CPM/DDR/TCSM registers and save/restore state; header word1 is exactly the pointer `x1000_pm_enter` calls.
  - SPL code at `mtd0` offset `0x24e8..0x2508`: `lui s0,0xb342; a0=s0+0x2000=0xb3422000; a1=0; a2=0x2000; jal ...` (memset-like), then `a2=0xb3422000; a0=0x4000; a1=0x2000; jal ...` — i.e. clears and loads the 8 KiB TCSM region from `0x4000` before U-Boot proper at `0x6000`. (Loading/copy interpretation **inferred** from arguments and blob layout; blob↔address mapping observed by disassembly.)
- During suspend, platform device suspend calls `wdt_suspend` (`0x80013480`) if the watchdog was enabled (`stop==0`); it stops the kthread, which calls `wdt_stop_count`; `wdt_resume` restarts it. With default `stop=1`, no action.
- Note `pm_suspend`/`suspend_devices_and_enter` also run device callbacks; the display/LCD power behavior is covered elsewhere (`k01-lcdc`/`k03`), not repeated here.

---

## 8. U-Boot boot-mode / `0xa1a1` handshake (mtd0-uboot.bin)

**Address mapping (observed):** U-Boot proper starts at `mtd0` file offset `0x6000` and is linked at `0x80100000`, so `vaddr = file_offset + 0x800fa000` (`C = 0x800fa000`). Confirmed by GOT pointer values (e.g. `0x80140000` at file `0x54090`; string refs like `0x801414fc = "clear SIGNATURE"` match file `0x474fc`) and by `verify-b`’s addresses matching this base. U-Boot proper’s strings/rodata use a GP-relative base `0x80140000`; `gp = 0x80156060` for these functions.

| U-Boot function | Address | Evidence / behavior |
|---|---|---|
| ADC recovery-key check | `0x80101b88` | calls function ptr at `gp-0x7efc` with `a0=7`, `a1=&val`; returns 1 iff call succeeds and `0 <= val < 0x65` (≤100), else 0. Strings `"uboot:recovery key(adc) press\n"` (`0x80141578`) emitted by caller. |
| `clear_and_record_signature(sig)` | `0x80101bdc` | if `sig==0x1a1a || sig==0xa1a1` stores `sig` to global `0x8014be20` (initial `0xffffffff` at file `0x51e20`); then reads `CPM_CPPSR` (`0xb0000034`); while `(val&0xffff)!=0`: prints `"clear SIGNATURE\n"` (`0x801414fc`), `CPSPPR=0x5a5a`, delay loop (`0x3fff` iterations), `CPPSR=(val&0xffff0000)`, `CPSPPR=0xa5a5`, re-read; returns 1. (Disassembly `0x80101bdc..0x80101cb8`) |
| boot-mode selection | `0x80101de4` | reads `CPM_CPPSR[15:0]`. If `0x1a1a`: calls `0x80101bdc(0x1a1a)`; if nonzero prints `"uboot:set recovery signature\n"` (`0x80141530`) and returns 2. Else if `0xa1a1`: calls `0x80101bdc(0xa1a1)`; if nonzero prints `"uboot:set kernel watchdog signature\n"` (`0x80141550`) and returns 2. Else calls ADC check; if key pressed prints `"uboot:recovery key(adc) press\n"` and returns 2; else returns 1. |
| set bootcmd/bootargs | `0x80101eb8` | calls `0x80101de4`; if return==2 prints `"Mod:   Recovery boot mode.\n"` (`0x801415c4`), sets `bootargs` (`0x80141410 = "bootargs"`) to `0x80141598 = "console=ttyS2,115200n8 mem=32M@0x0 ip=off"`, then sets `bootcmd` (`0x801415e0`) to `0x801415e8 = "sfcnand read 0x900000 0x500000 0x80600000 ;bootm 0x80600000"`; else prints `"Mod:   Normal boot mode.\n"` (`0x80141624`) and sets `bootcmd` to `0x80141640 = "sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000"`. Uses helper `0x8010a240` (likely `setenv`) for `bootargs`/`bootcmd`; tail calls at `0x80101f00/0x80101f50`/`0x80101f5c`. |
| arm watchdog signature | `0x80101cbc` | called from autoboot code at `0x80111f78` (after countdown). Reads global `0x8014be20`; if `0xffffffff` stores `CPM_CPPSR[15:0]` there. If stored value is `0x1a1a` or `0xa1a1` → sets `s1=0` (does not re-arm; goes to clear-if-needed loop). Else calls ADC key check: if key pressed → `s1=0`; else `s1=0xa1a1`. Loop reads `CPM_CPPSR`; while low16 != `s1`: prints `"set KERNEL WATCHDOG SIGNATURE\n"` (`0x80141510`), `CPSPPR=0x5a5a`, delay, `CPPSR=(old&0xffff0000)|s1`, `CPSPPR=0xa5a5`, re-read until matched; returns 1. |
| autoboot caller | `0x80111f78` (within function `~0x80111e..`) | prints countdown (`0x8010d118` printf, format at `0x8010abf8` etc), calls `0x80101cbc` when autoboot not interrupted, then runs `bootcmd`/loop. Boot log places `set KERNEL WATCHDOG SIGNATURE` immediately after `Hit any key to stop autoboot: 0` and before the normal NAND read. |

Other U-Boot data:
- `0x80101cbc` pointer literal at mtd0 file `0x54480`; `0x80101de4` at `0x54168`; `0x80101eb8` at `0x54894` — function-pointer/initcall tables in U-Boot data (observed literals). `0x80101de4` is called by `0x80101eb8`; `0x80101b88`/`0x80101bdc` called from those.
- U-Boot writes `0x5a5a` then `0xa5a5` around `CPM_CPPSR` updates (unlock/lock style); kernel writes `0x5a5a` then `0x00` (observed difference).
- No `0x3535` literal anywhere in `mtd0` (imm scan across all file words); U-Boot only checks `0x1a1a`/`0xa1a1`.

**Boot log corroboration** (`third_party/hw/rockbox/boot_log.txt`, Saber 2022 build; mechanism same):
- line 51 `Mod:   Normal boot mode.`
- line 54 `set KERNEL WATCHDOG SIGNATURE`
- lines 56-57 `NAND read: device 0 offset 0x300000, size 0x400000`
- line 495 `[    6.261851] clear SIGNATURE` (from S99).
This matches normal path: `0x80101de4` returns 1 (CPPSR low16 not `1a1a`/`a1a1`, no ADC key) → normal bootcmd → `0x80101cbc` writes `0xa1a1`/prints → kernel boots → S99 `clear` prints and clears.

**Reset-cause / boot-mode consequences (observed code, behavior inferred):**
- `echo recovery > /proc/jz/reset/reset` (or kernel RESTART2 with string `recovery`) → low16 `0x1a1a` → WDT reset → U-Boot recovery bootcmd (reads mtd3 at `0x900000`, 5 MiB).
- Any warm reset (software reboot before S99, WDT timeout, reset key, panic restart) while `0xa1a1` remains → U-Boot treats as failed normal boot → recovery/updater bootcmd. If an `r3pro.upt` is on the SD card, recoveryd updates kernel/rootfs again (this is the issue-7 "Updater V1.1" loop mechanism from verify-b; updater details are in `b47-recoveryd.md`).
- Normal reboot after S99 clear: kernel sees low16 `0` (not `0xa1a1`) → writes `0x3535` → U-Boot ignores `0x3535` → normal bootcmd → U-Boot re-arms `0xa1a1`.
- Hardware WDT timeout from `reset_task` when enabled: does **not** change `CPM_CPPSR`; if S99 already ran (normal running system) low16=0 → normal boot after WDT reset; if watchdog stalls before S99, low16=`0xa1a1` → recovery (inferred).
- Recovery key via ADC channel 7 ≤100 bypasses signature and enters recovery with `bootargs` override; U-Boot itself also clears the recorded signature in `0x80101bdc` when any signature was present.

---

## 9. Rootfs usage and reboot wrappers

| File | Evidence | Meaning |
|---|---|---|
| `firmware/firmware/v2.2-mirror-extracted/etc/init.d/S99__99__end` | `echo clear > /proc/jz/reset/reset` line 11 | last init script clears U-Boot kernel-watchdog mark after successful boot; also writes `/tmp/start.ok`. Boot log line 495 confirms `clear SIGNATURE` printk. |
| `etc/init.d/S39_recovery` | contains `echo clear > /proc/jz/reset/reset; reboot; exit 1` after `/usr/bin/recovery_all.sh` when `/data/recovery_all` exists | factory-reset path clears signature and calls busybox `reboot` |
| `etc/init.d/rcS` | runs `S??*`; for non-`.sh` scripts `if [ "$?" != "0" ]; then exit 1; fi`; S92 starts the selected player in background via `($PL01 &)`; `S99` is last | if any earlier S script fails, S99 is skipped → `0xa1a1` stays armed → next reset enters recovery (observed rcS text + U-Boot code; inferred consequence) |
| `usr/bin/hiby_player.sh` | runs `/usr/bin/hiby_player`, `sleep 1`, `reboot` | exits trigger busybox reboot → `sys_reboot` → `jz_wdt_restart(NULL)` |
| `usr/bin/hiby_player` | string `"echo recovery > /proc/jz/reset/reset"` at file off `0x536594` (vaddr `0x936594`); xref `lui $4,0x93; addiu $4,$4,0x6594` at `0x46c5c8`, helper `0xa6fb90` after `sleep 1000` call at `0x46c5b8` (function starts `0x46c580`) | stock UI has a recovery-reboot action (likely system()/popen helper; runtime path not exercised) |
| same | string `"echo mem > /sys/power/state"` at file off `0x536294` (vaddr `0x936294`); xref at `0x46bee8` (`lui $4,0x93; addiu $4,$4,0x6294`) between `/usr/bin/bt_suspend` and `/usr/bin/bt_resume` helper calls in function containing `0x46bec0..0x46bf18` | suspend trigger (sleep) path |
| `/sbin/reboot`, `/sbin/poweroff`, `/sbin/halt` | symlinks to `../bin/busybox` | standard BusyBox applets calling reboot(2)/sys_reboot; `poweroff` reaches `kernel_power_off` → `jz_hibernate`; `reboot` reaches `jz_wdt_restart` |
| `etc/inittab` | `::ctrlaltdel:/sbin/reboot` | CAD userspace action |
| `mtd3-recovery.bin` | raw string scan for `/proc/jz/reset`, `/sys/power/state`, `recovery` found none in raw image (rootfs likely compressed/not searched) | recoveryd does not expose these strings in the raw uImage; no evidence it writes the scratch register directly |

No other rootfs file contained `/proc/jz/reset` or `/sys/power/state` in the extracted 2.2 tree (scan of all files).

---

## 10. Confidence / observed vs inferred

**High confidence, observed in binary/rootfs/boot log:**
- All kernel addresses, call targets, register offsets, scratch values, command dispatch, proc file creation and show/write logic in §§2–6.
- U-Boot base mapping and functions `0x80101b88/0x80101bdc/0x80101cbc/0x80101de4/0x80101eb8`, strings, bootcmd/bootargs values, and `0xa1a1`/`0x1a1a` checks.
- Rootfs scripts and `hiby_player` command strings/xrefs.
- Boot log lines `Mod: Normal boot mode.`, `set KERNEL WATCHDOG SIGNATURE`, normal NAND 0x300000 read, `clear SIGNATURE` at 6.26 s.

**Medium confidence / inferred:**
- That the SPL call with `(0x4000,0x2000,0xb3422000)` copies the 8 KiB blob at mtd0 offset 0x4000 into TCSM; the blob/address/entry match is observed, the call is not symbol-resolved.
- Runtime consequences of `jz_hibernate` notifier (`JZ_POST_HIBERNATION`) — likely PMIC/AXP202 power-off handler; not resolved here.
- Exact hardware reset cause preservation of `CPM_CPPSR` across 10-second Power hold/PMIC reset; scratch values across WDT reset are assumed retained (supported by the handshake design and boot log).
- `reboot recovery` via RESTART2 string reaches `jz_wdt_restart("recovery")`; code path observed, not runtime-tested.

**Open questions:**
1. Which driver registers a `jz_notifier` for `JZ_POST_HIBERNATION` and what does it write to PMIC (AXP202)? Not found in `reset.c`; cross-ref `docs/re/k11-axp202.md` reports AXP202 poweroff register `0x32` bit7 via the `jz_hibernate` notifier (not re-verified here).
2. Does the recovery kernel (mtd3, ramdisk) clear `CPM_CPPSR` or run S99? Raw mtd3 strings do not show `/proc/jz/reset`; recovery rootfs is not unpacked here. If not cleared, behavior after a recovery-kernel reset depends on U-Boot’s `global=0x1a1a/a1a1` suppression and `CPM_CPPSR` state (U-Boot clears scratch when signature detected).
3. Why binary `reset_keep_power` clears `RTC_PWRONCR` bit 0 while kernel-hx source clears bit 2? Which bit actually controls core-power retention on X1000? (Binary authoritative for write; hardware effect not verified.)
4. Actual WDT clock source frequency and whether `wdt_start_count(4)` produces exactly ~4 ms (formula/TCSR imply 512 Hz RTC-derived clock, 2 ticks; datasheet not checked here).
5. Are `/proc/jz/reset/*` writes by unprivileged users possible given mode 0444? Stock S99/S39 root writes succeed (boot log), but root override semantics / procfs permission check not tested; VFS CAP_DAC_OVERRIDE likely allows root (inferred).
6. What function is U-Boot `0x8010a240` (assumed `setenv`) and what are the exact call sites of the literal pointers at `0x80101de4`/`0x80101eb8` in U-Boot’s initcall/board tables? (Literals detected; exact table names not resolved.)
7. Does U-Boot’s normal-boot path ever see `0x3535` differently (it has no `0x3535` test; it simply overwrites with `0xa1a1`)? Confirmed absence of immediate, behavior inferred from flow.
8. Is `jz_hibernate` reachable via BusyBox `poweroff`/`halt` commands and does `hwclock`/RTC wake actually restore? Static only; not tested.
9. TCSM sleep library inner implementation (CPM/DDR save/restore, `0xb3422008`, `0xb3422ae8`) was not fully decompiled; only entry path verified.
10. `mtd0` SPL link base / exact load address was not resolved (code at offsets `0x24e8` calls targets in `0x8400xxxx`; the SPL is a separate stage and not needed for the kernel/U-Boot handshake).

---

## 11. Discrepancies between stock binary and `kernel-hx` source (useful for future patching)

| Topic | `kernel-hx` source (`arch/mips/xburst/soc-x1000/common/reset.c`) | Stock 2.2 binary (`vmlinux.elf`) |
|---|---|---|
| `reset_write` command 3 | `"burnerboot"` → `jz_burner_boot()` writes `CPM_SLPC='burn'`, `wdt_start_count(2)` | `"clear"` → clears `CPM_CPPSR[15:0]` via unlock/lock, prints `clear SIGNATURE`, loops until 0. No `burn`/`CPM_SLPC` code in vmlinux |
| `jz_wdt_restart` non-recovery | writes `0x3535` once; no `0xa1a1` check | if `CPM_CPPSR[15:0]==0xa1a1` skips writing `0x3535`; otherwise loops until readback `0x3535` |
| `jz_wdt_restart` recovery | loops writing full `RECOVERY_SIGNATURE` (`0x1a1a`) | masks/ORs low16 preserving upper 16 bits; loops until readback low16 `0x1a1a` |
| `wdt_start_count` formula | branches on `OPCR_ERCS`; uses `EXTAL/512/64` formula | `(msecs<<9)/1000` clamp 65535; TCSR=0x1a (DIV64+RTC clk) |
| `reset_task` timeout | `wdt_start_count(wdt->msecs)` | `wdt_start_count(wdt->msecs + 1000)` |
| RTC timeout message | `"RTC : %s timeout!\n"` | `"WARN:NO USE RTC!!!!!\n"` (`0x806138a4`) |
| `reset_keep_power` mask | `& ~(1 << 2)` | `& 0xfffffffe` (clears bit 0) |
| suspend `.enter` | `soc_pm_enter` (kernel-hx `pm_p0.c` with `save_goto` etc.) | `x1000_pm_enter` calling TCSM pointer `0xb3422004`; `pm_p0.c` symbols not matching stock |
| `wdt` proc files | `proc_create_data("wdt_control"/"wdt_time", 0444, ...)` (no `reset` file) | `jz_proc_create_data` creates `reset`, `wdt_control`, `wdt_time` all mode 0444 under `/proc/jz/reset` |

---

## 12. Quick reference: files/offsets

- Kernel ELF: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`, `.kernel` load `0x80010000` (section off `0x124`), text/data symbols as listed in §2.
- U-Boot: `dumps/2027-01-01-stock/mtd0-uboot.bin`, U-Boot proper at file offset `0x6000` (link `0x80100000`; `vaddr = file_off + 0x800fa000`); sleep blob at file offset `0x4000..0x5fff` (link `0xb3422000`); SPL TCSM setup at file offset `0x24e8..0x2508`.
- Boot log: `third_party/hw/rockbox/boot_log.txt` lines 51/54/56-57/495.
- Rootfs scripts: `firmware/firmware/v2.2-mirror-extracted/etc/init.d/S99__99__end`, `S39_recovery`, `rcS`, `usr/bin/hiby_player.sh`.
- `hiby_player` strings/xrefs: file offsets `0x536594`/`0x536294`, vaddrs `0x936594`/`0x936294`; xref instructions at `0x46c5c8` and `0x46bee8`.
- Registers: `CPM_CPPSR`=`0xb0000034`, `CPM_CPSPPR`=`0xb0000038`, `CPM_RSR`=`0xb0000008`, WDT/TCD `0xb0002000..203c`, RTC `0xb0003000..3048`, TCSM sleep entry pointer at `0xb3422004` (blob base `0xb3422000`).
- U-Boot scratch/state global `0x8014be20` initial `0xffffffff` (file off `0x51e20`).

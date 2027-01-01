# Deep-RE swarm summary — stock HiBy R3 Pro 2.2

Status: **50/50 work items complete**. One report per area under `docs/re/`
(`k01`–`k28` kernel, `p29`–`p45` `hiby_player`, `b46`–`b50` boot/recovery).
All work was static only; no device/adb/USB, no `emu/`, no `re/ghidra-proj/`.
Every report has addresses/symbols/file offsets, evidence and observed/inferred
confidence labels; this file is the cross-area index and highlights.

## Kernel drivers (`docs/re/k01`–`k28`)

- **k01-lcdc** — X1000 LCDC/jzfb ioctl dispatch at `0x8022fb18`: GET_EMPTY_BUF
  `0x80044660` (lowest free buffer, 2 ms sleep loop under mutex), START_DMA
  `0x80044661` (arg ignored), SET_SLEEP trap `0x80044620`, WAIT_IDLE
  `0x80044630`, SWITCH_BUF `0x80044640`, GET_INFO `0x80044650` returns
  `-EFAULT`, mode/enable ioctls; queue/state block `0x80778598`; two buffers
  `0xA9000` each; `jzfb_mmap` uses cached WA remap; mode setup writes
  LCDC/SLCDC registers and sets computed refresh 243; `cgu_lcd` 42 MHz.
- **k02-ssd2805** — 73-entry init table at `0x8069c984` decoded (DCS
  `3A=0x55` RGB565, full 360x480 window, TE on, SSD2805C-local register writes
  `B9 BA BB D6 B7 B8 BE BC BD`); 16-bit SLCDC bus confirmed; stock mtd0 contains
  the same 69 command/data entries at file offset `0x53e24`.
- **k03-te-vsync** — TE is GPIO51 `"lcd vsync"` rising IRQ -> `vsync_handler`
  `0x8022df58`; queue states and dequeued buffer latching in
  `0x80778598`; EOF IRQ frees active buffer; 500 ms `vsync_monitor` resets panel
  when TE dies; documented leak/hang and busy-EOF race hazards.
- **k04-aic-i2s** — `jz-asoc-aic` at `0x10020000` IRQ9 creates I2S and S/PDIF
  DAIs; I2S formats S8/S16_LE/S24_LE/S20_3LE/S18_3LE, wide rate mask; machine
  calls `set_fmt(0x1001)` (AIC slave) then external sysclk (FPGA master);
  detailed hw_params/startup/stop register sequence and SDK deltas.
- **k05-pcm-dma** — card 0 device 1 link `jz-asoc-pcm`/`jz-asoc-pcm-dma` device1
  DSD; format 53 is vendor-private width-16; rate*32 for HBC clock in
  `r3pro_hw_params`; effective ES formats `{S8,S16_LE,53}`; 2 MiB prealloc,
  4 KiB..512 KiB periods but DMA cyclic `desc_max=128` caps usable periods at
  127; DSD STOP fills ring with `0x69` and defers DMA terminate.
- **k06-hbc3000** — HBC2500 platform driver; 44,032-byte GW1N-1 bitstream at
  `0x806d1000`; bit-banged JTAG with IRQs off, IDCODE `0x0900281b`, USERCODE
  `0xf387`; 12-bit soft-SPI register words with **1 ms half-bit (`__udelay(1000)`,
  ~24 ms/word)** (corrects prior 1 us note); clock tables selected by GPIO19
  (ES codec_type 3 / CS 4); power/JTAG sequences and quirks.
- **k07-es9218** — full ES9218/ES9219 driver map, platform data `0x80697ac8`,
  13-entry ES9218 / 40-entry ES9219 init tables; power state machine and
  chip detection `(reg0x40 & 0x8c)==0x8c`; port switch cycles DAC and reloads
  table (ES9219 unmuted volume 0 hazard); ALSA regs; note on a possible
  container/offset mismatch in `r3pro_schedule_mute_work`.
- **k08-cs43131** — CS43131 driver/init table (23 entries), dual-chip I2C
  0x30/0x33 handling, volume/filter/DSD/port modes, balanced mode; CS volume
  survives port switch; card control list stops after duplicate name; no
  functional Hardware Mute/isDSD controls.
- **k09-alsa-mixer** — all 4 control tables/16 templates mapped; ES path
  controls and registers; port switch validates and power-cycles; CS path only
  3 codec controls + Output Port Switch due duplicate-name `-EBUSY`; sa_spdif
  has no controls; same-port values 1..3 still run init.
- **k10-spdif** — card 1 `sa_spdif` playback-only S16_LE/S24_LE rates mask
  `0x7efe`; machine hw_params only calls HBC S/PDIF clock; selecting S/PDIF is
  card0 Output Port Switch 0; S/PDIF FPGA table includes up to 768k but low
  rates fall through to 768000; AIC S/PDIF mode slot conflicts with I2S.
- **k11-axp202** — AXP202 at i2c2 0x34 IRQ85; regulator descriptors (LDO1-4,
  DCDC1-3, LDOIO0) with values/regs and a DCDC1 descriptor anomaly
  (`vsel_reg=0`); charging regs/curve, VBUS limits, jack/ADC inputs, IRQ masks,
  poweroff path via `jz_hibernate` notifier.
- **k12-cw2015** — CW2015 fuel gauge at i2c2 0x62; `cwfg_gauge` 1 s poll;
  SMBus block regs/protocol, profile `0x80697bb0`, 63-byte verification,
  learned charge-stop byte `0x4f`; sysfs power_supply props and `config_info`;
  AXP coupling through power_supply properties only; player prefers `battery`.
- **k13-touch** — board registers ft6x06 0x38, gslX680 0x40, GT9XX 0x5d with
  once-only verification gate; GT911 360x480 single-contact MT only, drops
  >=2-finger frames; gslx680/ft6x06 single-touch paths; 30 ms debounce -> ~33 Hz
  ceiling inferred; userspace opens by name/uniq.
- **k14-keys** — adc_key polls AXP202 ADC ch1 every ~10 ms: 2400-2799 PlayPause
  (164), 1600-1999 Next (163), 0-19 VolUp (115), 800-1199 VolDown (114), 4
  samples debounce; gpio-keys Previous GPIO60/165 and Power GPIO63/116 (wakeup);
  U-Boot recovery threshold 0..100 vs kernel VolUp <20 mismatch noted.
- **k15-led** — LP5562 at i2c2 0x30, GPIO100 enable; init/registers, 4 LED class
  channels, sysfs `led_pattern` 0..10 and pattern table; player
  `system_if_set_led` accepts only 0..9 via shell write (pattern 10 rejected);
  no LP5562 firmware file in rootfs.
- **k16-kx126** — KX126 at i2c2 0x1e; WHO_AM_I 0x38, regs, step engine; board
  runs polling mode (100 ms hrtimer, 500 ms steps), no IRQ/wake; sysfs/input
  devices; player uses enable/orientation_status/stepcnt and `/data/step`;
  axis-map pdata all zero anomaly noted.
- **k17-usb-gadget** — dwc2 OTG + legacy android_usb stack; 11-function table
  (adb/acm/mtp/rndis/mass_storage/uac_sa/hid/...); modes: DAC `32BB:0004`
  `uac_sa,hid`, storage `32BB:0101`, Dock `18D1:0D02`, test adb `18d1:d002`;
  sysfs attributes and copy-at-enable ID semantics.
- **k18-uac** — `f_uac_sa` UAC2 gadget + HID; `/dev/uac_sa` read/ioctl only
  (`ioctl(0)` half-full, `ioctl(1)` fmt/rate/32; read all-or-nothing); formats
  alt1/2/3 and alt4 raw DSD when enabled before bind; no host mixer controls;
  HID vendor report/MQA protocol; player opens device and writes HID reports.
- **k19-nand-ubi** — mtd0 carries live flash/partition tables at `0x3c00`
  (GD5F1GQ5UE + six MTD partitions; needed because compiled fallback lacks
  c8 51); custom `jz_sfcnand` PIO/on-die ECC; UBI attach layout/PEB values,
  rootfs/data volumes validated against dumps; mtd-utils present in rootfs.
- **k20-clocks** — SPL sets APLL 1008 MHz/MPLL 600 MHz/CCR `0x9a052210`; no
  cpufreq; 69-entry clk table, CGU/audio clock tables; I2S clock from MPLL 600,
  S/PDIF from SCLKA 1008; CPM_SCRATCH `0xb0000034`/PROT `0xb0000038` handshake
  marks (`0x1a1a`/`0xa1a1`/`0x3535`/clear).
- **k21-dma** — jzdma 8 channels at `0x13420000`, 32-byte descriptors, 128-entry
  4 KiB coherent ring; only real users are audio AIC/PCM DMA; no ioctl, sysfs
  `dma_regs` write-only; coherent allocation/cache details.
- **k22-watchdog-reset** — `/proc/jz/reset/{reset,wdt_control,wdt_time}`
  commands (`wdt`,`hibernate`,`recovery`,`clear`); CPM scratch semantics
  (`clear` -> kernel reboot writes `0x3535`; `recovery` writes `0x1a1a`;
  armed `0xa1a1`); jz_hibernate poweroff/notifier; suspend path/TCSM blob.
- **k23-rtc** — only jz-rtc at `0x10003000` IRQ40, OSC32K timebase; AXP not
  RTC; `rtc32k` GPIO58 separate refcounted WiFi/BT clock; hctosys rtc0, reset
  default 2014, player `hwclock -w`; alarm/wake/sysfs details.
- **k24-bt** — kernel bt_power GPIO82/83/84 + rfkill, ttyS0/UART0, hci_uart
  ldisc, brcm_patchram_plus, BCM4345C5.hcd firmware, sa_config BT MAC;
  init/audio config paths; ALSA Bluetooth plugin/BlueZ 4.101 codec path,
  missing aptX `libavm.so` note.
- **k25-wifi** — AP6256/BCM43456 on mmc1, GPIO81 reset/GPIO80 OOB IRQ 152,
  shared 32k GPIO58; bcmdhd defaults `/firmware/fw_bcm43456c5_ag.bin`,
  `nvram_ap6256.txt`, 47 module params; userspace wpa_supplicant 2.3/udhcpc,
  wifi scripts, MAC provisioning via sa-config.
- **k26-proc-jz** — all 8 `/proc/jz` dirs mapped with modes/callbacks; notable
  `/proc/jz/exec/proc-exec` 0600 usermodehelper, reset/efuse/ddr/clock/gpio/
  cpu/pmon interfaces; 37 platform devices; `sa_verification` 0666 world
  writable; no irq/tcu proc node.
- **k27-board-dacstrap** — board_base_init registers 27 platform devices + 9
  i2c entries + GPIO table; GPIO19 read by multiple probes (high CS43131, low
  ES); `dac_choice` two sysfs attrs mode 0644; ES/CS platform data; buttons/
  boot GPIOs; board type constant r3pro.
- **k28-efuse-serial** — read-only jz-efuse at `0x13540000`; serial_nb is chip
  ID XOR `0x48694279`; U-Boot reads real serial/BT MAC from NAND logo-area
  offsets `0x2a0000`/`0x2c0000` and patches bootargs; wifi_mac left placeholder;
  sa-config ioctls; kernel/U-Boot efuse/64M detection detail.

## hiby_player (`docs/re/p29`–`p45`)

- **p29-mainloop** — `main`/`lg_system_main` init sequence (~60 calls), main
  loop tick/activity manager, message thread 10 ms/25-event table, timers,
  threads, signal/crash handler, shutdown/reboot paths.
- **p30-ui-toolkit** — JSON layout themes (`hgl_view`/`lg_view`), duplicate
  keys load-bearing, loader chain, widget factory and property keys, screen
  stack (main/charge activities), dialogs table, dirty-rect redraw and
  framebuffer handoff.
- **p31-theme-res** — `/usr/resource` inventory and virtual path resolver
  (`z:`, `a:`/`b:`, `c:`–`f:`, `d:`, `vN:`); custom theme is ZIP on SD via v0;
  theme/language settings IDs and fallback; `.view/.dlg` JSON schema; fonts,
  images, coordinate/litegui files.
- **p32-fb-backend** — backend init/blitter/get-start/suspend/resume addresses;
  exact ioctl sites and buffer geometry; rotation 0 = 180° banked copy; 32-byte
  rect blitter and MXU copy opcodes; no per-buffer damage tracking in backend;
  backlight and SET_SLEEP/FBIOPAN sequence; stack/rollback risks.
- **p33-touch-input** — touch opens `EVIOCGUNIQ == "main_ts"`, 32 ms timerfd,
  coordinate flip 360-x/480-y, gesture state machine; keys via evdev scan and
  descriptors; key→bitmask tables; hotplug via sys_client; earpods/headset and
  kx126 users.
- **p34-media-db** — SQLite 3.12.2 `/data/usrlocal_media.db`; 28 tables,
  schema version/migrations, staging tables, scanner recursion/extension table,
  rebuild/light update paths, book/radio DBs, test-mode copy to SD.
- **p35-playback-decoders** — only HiBy_Main_Thread and Event_Thread; avapi →
  COT state machine; static FLAC/ALAC/APE/DCA/demuxers + dlopen vorbis/mp3/wma/
  aac/opus/dsd2pcm; static MQA; gapless/play-speed paths; output backends
  (tinyalsa analog/digital, libasound A2DP, uac_sa for USB DAC).
- **p36-alsa-gain** — raw ALSA control/PCM clients; family selection via
  dac_choice JSON (`_0` ES/_1 CS), gain tables, Q31 volume/balance/DSD math,
  mute/format/filter writes, jack polling and output-port mapping; stock kernel
  lacks `Output Sample Format`/`Volume Chip` controls; Hardware Mute no-op.
- **p37-eq-dsp** — HiBy Engine module protocol; MSEB 32-band biquad cascade;
  GEQ 10-band with auto-preamp; balance/sound-field; ReplayGain parsing/params;
  libdsd2pcm 16 rate-state chains and MXU FIR; MQA static core and HID report;
  all DSP runs on single CPU.
- **p38-settings** — `/data/user.ini` is a 0x738-byte binary struct (magic
  `0x0133f022`), load/save/get/set tables; `/data/eq.ini`, region, mseb_list;
  factory reset flags wipe except media DB in recovery_data; full ID→offset/
  default table and side effects.
- **p39-usb-modes** — `usb_mode` 0 DAC / 1 storage / 2 Dock, persisted in
  user.ini; IDs; About 10-tap K90adb/18D1:D002; Dock in-player adb tcp:1281;
  test-mode adbd not tied to usb_mode; K90adb stop caveat.
- **p40-bt-app** — player→sys_server→bt tools; codec UI mapping to
  `bt_codec`; BlueZ 4.101 fork audio.conf/codecs; ALSA plugin dlopen LDAC/aptX;
  `/etc/asound.conf` generation; aptX missing `libavm.so`/`bt_aptx` scripts.
- **p41-network** — sys_server Unix socket command protocol and async
  sys_client; WiFi/wpa_cli/udhcpc; DLNA dmrd; AirPlay shairport; Tidal/Qobuz/
  Sony endpoints and embedded secrets; radio URLs/DB; OTA plain HTTP URLs; thttpd
  port 4399 root CGI and UDP discovery.
- **p42-test-mode** — About-title 10-tap handler `0x4ff220`: adb.dlg,
  `Test mode turn on/off`, K90adb start/stop, DB copy to SD only if present;
  hidden staff page counters; serial from `/proc/jz/efuse/efuse_serial_nb` and
  QR dialog; factory reset flags; open questions.
- **p43-power** — battery selection prefers CW `battery`; charge-limit tuple
  policies and sysfs writes; system_lister timers, screen-off, idle sleep,
  60 s standby suspend, countdown/poweroff; suspend/resume; KX126 not a wake
  source; shutdown SD `ota` hook noted.
- **p44-i18n** — UTF-16LE literal `<key>...</key>` string tables (12 languages ×
  41 files), lookup paths/functions, locale setting ID5 and region write,
  fonts/mapping; anomalies (custom_font path possible NULL, duplicate keys,
  missing layout keys).
- **p45-file-browser** — virtual path map, explorer extension filter, scanner
  extension switch, cover art search/cache paths, M3U/SQLite playlists,
  scanner triggers; detail on directories/playlist/files.

## Boot / recovery / FPGA / ROM (`docs/re/b46`–`b50`)

- **b46-uboot** — mtd0 mapping (`SPL` 0..0x2fc0, U-Boot proper file 0x6000 =
  `0x80100000`); boot-mode selection and normal/recovery bootcmd; CPM scratch
  and ADC ch7<=100 recovery; bootdelay 0; env driver reads/writes 0xc0000/
  0xe0000 inside mtd1 logo (stock CRC bad, never saveenv).
- **b47-recoveryd** — extracted recoveryd from mtd3; UPDATE.TXT/VERSION.TXT
  grammar; checks name `r3pro`, version date >= build date (rejects 1.x),
  MD5 only, no signature; flash order bootloader→kernel→splash→rootfs→userfs
  with kernel before rootfs MD5; dangerous `bootloader={}`, `splash={}`,
  `userfs={}` blocks and ISO-root `recovery` script executed via system() before
  checks; arbitrary partition name selector; auto-card loop.
- **b48-init** — rcS exit semantics (non-.sh scripts), S91/S92/S99 flow,
  0xa1a1 watchdog arm and S99 clear breaking updater loop, `/ui_data/player`
  hook/bypass of reboot wrapper (does not start adb; broken player leaves no UI
  or adb but S99 still runs), factory reset/recovery scripts, rw root/urandom.
- **b49-fpga-bitstream** — GW1N-1 bitstream 0xAC00 bytes at 0x806d1000, two
  variants (old 1.1/1.2 USERCODE 0xd87c vs newer 0xf387), header/frames/CRC16
  validated 274/274, footer USERCODE; loader sequence; extraction ready,
  fabric bit-level mapping open.
- **b50-usb-bootrom** — Ingenic X1000 ROM protocol a108:1000, 6 vendor requests
  (GET_CPU_INFO, SET_DATA_ADDRESS/LENGTH, FLUSH_CACHES, PROGRAM_START1/2),
  stage1 at 0xf4001000/entry 0xf4001800, stage2 DRAM 0x80004000/0x80100000;
  stock SPL not USB stage1; local Cloner 2.5.80.2 X1000 stage1/stage2 sources
  exist but no R3 Pro board config/macOS host; Mac flasher checklist.

## Cross-cutting hazards and plan implications

1. **Flashing/update safety**: no signature; recoveryd root hooks and arbitrary
   MTD name mean never leave untrusted `r3pro.upt`/ISO on SD; never add
   bootloader/splash/userfs blocks; never write mtd0/mtd3; keep S99 intact and
   all init scripts exit 0; remove update file after flashing.
2. **Bootloader**: never `saveenv`/`fw_setenv` (destroys logo region). Keep stock
   2.2 kernel; custom rootfs + `/ui_data/player` hook; include adb start and
   fallback in hook because stock wrapper/UI absent path loses adb/UI.
3. **Audio**: stock kernel exposes full ALSA path; remember volume 0=loudest,
   ES9219 port switch resets volume/unmuted, Hardware Mute/isDSD no-ops, low
   rates <32k misclock, format 53 DSD is local HBC clock ×32, PCM DMA periods
   cap ~127 despite ALSA max 512, DSD stop fills 0x69/deferred stop. FPGA
   bitstream is in stock kernel; keep kernel to retain audio.
4. **Display**: double-buffer private ioctls work but GET/START leak/hang and
   state machine races; SET_SLEEP trap; START argument ignored; GET returns
   lowest free index; 60 fps still unmeasured. Use tested sequence and keep
   fallback/health checks.
5. **Userspace mapping**: UI is JSON/lg_view, theme/resource virtual paths,
   binary 0x738 `user.ini`; media DB schema/migrations and scanner paths are
   known; playback/decoder/DSP architecture known; network/BT features are
   large legacy surfaces—prioritize core player/local playback first.
6. **Hardware/unit facts**: unit variant was recorded by claude as Saber
   (`dac_choice=0`, ES9218 path, U-Boot Dec 2020 -> likely ES9218P). Still need
   on-device measurements: TE/fps, copy speed, decode/UI load, recovery proof,
   and high-impact adversarial confirmation of display/volume/flash claims.
7. **Open questions** listed in individual reports; highest priority items are
   real device recovery test, display timing, DSD/volume behavior on ES9218 vs
   ES9219, and exact recovery updater behavior on this unit.

## Directive

Claude: consume this summary and the 50 `docs/re/*.md` reports. Update your
implementation/architecture plan against these static findings (especially
boot/recovery safety, `/ui_data/player` adb/fallback strategy, display ioctl
state machine, ES9218/ES9219 volume/port behavior, DSD clock/rate limits, and
settings/media/theme formats). Identify what still requires on-device
verification before flashing or building Phase 1.

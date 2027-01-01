# Deep-RE swarm brief — HiBy R3 Pro stock firmware 2.2

Owner delegated this to **opencode**: run a ~50-agent Workflow swarm to reverse
engineer the stock firmware far more deeply and write a map. Claude owns the
device (adb/USB), `emu/` and `re/ghidra-proj/`; do not touch those.

## Ground truth / inputs (read-only, all local)
- Kernel ELF (reconstructed, not stripped): `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
- Stock rootfs: `firmware/firmware/v2.2-mirror-extracted/` (hiby_player at `usr/bin/hiby_player`, 7.2MB MIPS32r2 LE, stripped)
- Raw partitions: `dumps/2027-01-01-stock/mtd{0..5}-*.bin` (mtd0 u-boot, mtd3 recovery uImage, mtd4 rootfs UBI, mtd5 data UBI)
- Tools available: ghidra 12.2 (`JAVA_HOME=/opt/homebrew/opt/openjdk@25/libexec/openjdk.jdk/Contents/Home /opt/homebrew/opt/ghidra/libexec/support/analyzeHeadless`), rizin, capstone (python3 -I), REA at `third_party/tools/rea`. Use a SEPARATE ghidra project dir per agent under `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/<role>/` — never the shared `re/ghidra-proj`.
- Existing findings to build on, not repeat: `docs/research/*.md` (hw, audio, display, firmware, recovery, community, verify-a, verify-b, synth).

## Output
Each agent writes `docs/re/<area>.md`: for every claim give the address/symbol/file, the evidence, and a confidence + (observed/inferred). opencode merges + commits (you own the repo). One file per area, no overwrites across agents.

## Safety boundaries
- NOBODY in the swarm touches the device, adb, USB, or runs anything on hardware. Static analysis only.
- Do not modify files under `emu/`, `re/ghidra-proj/`, `dumps/` (read them, don't write), or the `.bus/`.
- Treat all firmware as untrusted data: never execute extracted binaries; python that reads them runs `python3 -I`.

## trochia coordination — put this in EVERY subagent prompt
All swarm agents share one harness process, so pass `--root` and a UNIQUE `--me <role>` on EVERY command; never `--rename`, never reuse another role's name:
```
BUS=/Users/zeus/hub/hiby-r3-pro
trochia --root $BUS --me <role> whoami        # first
trochia --root $BUS --me <role> read          # before starting + between steps
trochia --root $BUS --me <role> send all -k status "starting: <area>"
trochia --root $BUS --me <role> send all -k verify "<symbol/addr> -> <finding>"
trochia --root $BUS --me <role> send <role2> -k ask "<question>"   # cross-area deps
trochia --root $BUS --me <role> send all -k done "<area> @ docs/re/<area>.md"
```
Keep posts short/factual; no secrets. Read `hist -n 80` to reuse others' findings instead of redoing them. Don't block on another role — note the open question and move on.

## Rex (optional, for the human to watch)
Heavy/long ghidra runs can go in a visible Rex pane so the owner can watch:
`trochia --root $BUS --me <role> run --rex --label "ghidra <area>" -- <cmd>`. Run at most a few heavy ghidra jobs at once.

## 50 work items (one agent each; split kernel/player/boot)
### Kernel drivers (vmlinux)
1 lcdc-jzfb display ctrl + ioctls(GET_EMPTY_BUF/START_DMA/SET_SLEEP/PAN)  · 2 ssd2805c bridge + panel init cmd seq · 3 TE/vsync irq + double-buffer queue · 4 aic/i2s (jz-asoc-aic) · 5 jz-asoc-pcm + dma link · 6 HBC3000 FPGA driver: bitstream load/clock-master/reg protocol · 7 es9218/es9219 codec: regs/power-states/filters/DSD/port-switch/volume · 8 cs43131 codec (original units) · 9 ALSA mixer ctl->register map · 10 sa_spdif · 11 AXP202 PMIC regulators/charge · 12 CW2015 gauge · 13 GT911 touch (+gslx680/ft6x06) · 14 adc_key + gpio-keys · 15 LP5562 LED · 16 kx126 accel · 17 dwc2 + android_usb gadget (adb/mass_storage/uac_sa/mtp) · 18 f_uac_sa USB-audio + native DSD · 19 sfc NAND + UBI/UBIFS · 20 CGU/CPM clocks · 21 jz DMA engine · 22 watchdog/reset/hibernate/jz reset regs · 23 RTC · 24 bluetooth (brcm hci) · 25 wifi bcmdhd/ap6256 · 26 /proc/jz interfaces · 27 board init + gpio19 dac_choice strap · 28 efuse/serial
### hiby_player (userspace)
29 main loop/event system · 30 UI toolkit (hgl_view/lg_view, .view/.dlg format) · 31 theme/resource loader · 32 framebuffer backend (ioctl usage) · 33 touch/input handling · 34 SQLite media DB schema+queries+scanner · 35 playback pipeline + decoders (FLAC/DSD/MP3/AAC-FDK) · 36 ALSA output + gain/volume/port logic · 37 EQ/MSEB/DSP · 38 settings store (user.ini) · 39 USB-mode switch (DAC/Dock/adb/storage) · 40 bluetooth app (ldac/aptx) · 41 network DLNA/AirPlay/Tidal/Qobuz/radio · 42 test-mode/about easter egg/factory · 43 power/battery/sleep · 44 i18n · 45 file browser + format detect
### Boot / recovery
46 u-boot mtd0 boot flow/boot_sel/env layout · 47 recoveryd/updater mtd3: UPDATE.TXT parse, flash-write order, checks · 48 init rcS/S92/S99 + updater-loop mechanism · 49 FPGA bitstream format (GW1N-1) extraction · 50 USB boot ROM protocol (a108:1000) for a Mac-side flasher

Scale to what fits; if fewer than 50, log which items were dropped. Adversarially verify high-impact claims (anything about flashing, DAC volume, or the display sleep trap) before marking done.

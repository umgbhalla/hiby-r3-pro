# AGENTS.md

Custom music player for the HiBy R3 Pro. We replace the userspace app and keep
the stock Linux 3.10.14 kernel and its drivers. The UI uses Halo, not LVGL.

This repo is **public**. Anything committed here is published.

## Start here

| Need | Read |
|---|---|
| Overall design | `docs/design/ARCHITECTURE.md` (its LVGL parts are superseded by Halo) |
| Halo port contract | `docs/halo-port/PORT-SPEC.md` |
| Display rules and real numbers | `docs/design/MEASURED-DISPLAY.md` |
| Running code on the device | `docs/design/DEBUG-FIRMWARE.md` |
| Boot, flash layout, hook | `docs/research/firmware.md`, `docs/re/b48-init.md` |
| One driver or stock feature | `docs/re/k*.md` (kernel), `docs/re/p*.md` (stock player) |

When documents disagree about the display, `MEASURED-DISPLAY.md` wins. The
"40 fps" and "11 fps" figures elsewhere are old and wrong.

## Layout

```text
app/halo/port/      Halo port: display, input, system, assets, UI
app/halo/vendor/    vendored Halo, git-ignored; never edit, add a patch instead
app/core/           player engine
app/test/           on-device test programs and the dev boot wrapper
app/player/         old LVGL player, kept for reference
emu/                SDL model of the front panel
docs/               research, reverse engineering, design
dumps/              stock flash backup; never modify
firmware/           vendor images, git-ignored
third_party/        downloads and adb, git-ignored
```

## Build

```sh
app/halo/port/build.sh host     # native build with an in-memory display
app/halo/port/build.sh mips     # device binary: app/halo/build/mips/hibyui
app/halo/port/build.sh smoke    # quick host run plus a static MIPS link
```

- Add `--compile-only` to skip linking. Set `HIBY_BUILD_DIR` to build elsewhere.
- Needs `zig` and a local copy of `app/halo/vendor/`.
- Device target: `-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`.
  Keep `+nomadd4`; this CPU's fused multiply-add is unsafe for compiled code.
- Link statically. The device has glibc 2.16 and no libstdc++.
- Budget for one core at about 1 GHz and 57 MB of RAM.

## Device safety

Breaking one of these can brick the player or hurt someone's ears.

- Never write mtd0 (bootloader), mtd3 (recovery), the U-Boot environment, PMIC
  registers or eFuse.
- Never flash firmware older than 2.2, or a package for an X1600 model (R3 II,
  R3 Pro II, R1).
- Volume **0 is the loudest**. Changing the output port can reset volume to
  loudest: stop the stream, switch, set volume, then play.
- Ask the owner before the first sound from new audio code. Headphones out.
- Never call ioctl `0x80044620`. Linux headers call it `FBIO_WAITFORVSYNC`; here
  it puts the LCD to sleep.
- Killing `hiby_player` alone reboots the unit. Stop `hiby_player.sh` first.

## Running on the device

No flashing is needed. At boot, `S92_03_start_music_player` runs
`/ui_data/player` if it exists, otherwise the stock player.

- adb: `third_party/platform-tools-dl/platform-tools/adb`
- Only one agent uses adb at a time. Check the bus first.
- The installed `/ui_data/player` is `app/test/ui_data_player.sh`. It starts adb
  before our binary, so a crash never costs us the shell. Keep it that way.
- Strip binaries before pushing. Push to a temporary name, compare md5, then
  `mv` into place. Use timeouts, because adb pushes can hang.
- Back to stock: `adb shell 'rm -rf /ui_data; sync; reboot'`

## Display code

- Draw only through `app/halo/port/hiby_display.c`.
- One program owns the screen. After `SIGCONT`, redraw everything.
- Never exit between `GET_EMPTY_BUF` and `START_DMA`; that loses a buffer.
- No on-screen test controls. Tests must run without anyone tapping.

## Working with other agents

Several agents share this checkout through `trochia`.

- Run `trochia who` and `trochia read` before starting and before finishing.
- Post your start, blockers, checks and handoff with `trochia send all -k KIND`.
- Subagents pass `--root` and their own `--me ROLE` on every command.
- Stay inside your assigned paths. Stage files by name, never `git add -A`.
- The Halo source repo (PopkaStudio) is read-only from here.

## Before you commit

- Never add vendor firmware, new device dumps, serials, MAC addresses or Wi-Fi
  credentials. The tracked stock dump is a deliberate exception by the owner.
- Label claims as measured, observed in source, or inferred.
- Say what you ran and what you did not. Compiling is not the same as working on
  the device.

## Explaining things

- Use plain language and keep it short. Assume no kernel or embedded background.
- Show structure, flow and timing as an aligned ASCII drawing in a `text` fence:
  no boxes, at most 80 columns, one main point, real names and numbers.
- Mark anything not read or measured as `(proposed)` or `(illustrative)`.

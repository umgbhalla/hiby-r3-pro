# Proposal (unbuilt) — HiBy build pipeline files

Static-analysis deliverables for item 9; see `docs/halo-port/build-pipeline.md`.
Everything here is a **proposal, unbuilt**, and nothing in `~/hub/PopkaStudio` was modified.

Files:

- `boards/hiby/board.json` — proposed PopkaStudio board passport for a 360×480 rectangular, compact, LE-565 board named `hiby`. Intended path if/vendor-integrated: `PopkaStudio/boards/hiby/board.json` (needs owner acceptance; PopkaStudio is read-only to us). `"load": false` keeps the ESP32 GUI flasher away from this non-ESP32 board.
- `ports/hiby_r3pro/board.h` — proposed `lib/Halo/src/ports/hiby_r3pro/board.h`: `HALO_W 360`, `HALO_H 480`, `HALO_PX` identity (port converts 565→XRGB8888), `HALO_COMPACT 1`, `HALO_CPU_MHZ 1000`, no `HALO_ROUND`/`HALO_SQUARE`. Final numbers belong to PORT-SPEC (item 11).
- `patches.md` — the small PopkaStudio-side routing edits the passport/board.h assume (`halo_board.h` branch, `hello.h` `POPKA_BOARD` fallback), plus a note on vendoring instead.
- `build_sketch.py` — **unbuilt** headless driver sketch: imports PopkaStudio's `studio.py` read-only, injects the `hiby` passport in memory, redirects `studio.ROOT` to a private copy of `tools/halo_assets.py` + `tools/fonts` (so `halo_assets.py` previews/downloads never write into PopkaStudio), disables Wi-Fi secrets and network weather, optionally uses a custom base sketch (`--base-sketch`), then calls `studio.write_sketch(project, outdir, meta)`. Syntax-checked only; never executed.
- `project-min.json` — minimal `popkastudio/2` project for `board: "hiby"` (one empty screen) to smoke-test the generator.

Read `docs/halo-port/build-pipeline.md` §5–§7 before using any of this: reusing PopkaWatch's base sketch for the HiBy music player is **not** recommended without item 8's minimal subset; `halo_assets.py` + a HiBy `halo.conf` is the reusable half.

#!/usr/bin/env python3
"""Proposal (unbuilt) — headless sketch generator driver for the HiBy R3 Pro Halo port.

Read-only-safe wrapper around PopkaStudio's studio.write_sketch() for headless use (no GUI, no HTTP server):
  * imports ~/hub/PopkaStudio/studio/studio.py as a module (inert: no threads started at import);
  * injects the proposed "hiby" board passport (boards/hiby/board.json) into studio.BOARDS in memory, so
    PopkaStudio/boards/ stays untouched (and avoids the silent BOARDS[0]=amoled175 fallback);
  * copies PopkaStudio's tools/halo_assets.py (+ scene_pack.py, tools/fonts, tools/scenes) into a private
    tool root and points studio.ROOT at it, so halo_assets.py previews/downloads never write into PopkaStudio;
  * disables Wi-Fi secrets (studio.wifi_pick / wifi_read) and network weather (studio.weather_for stub);
  * defaults meta=None (no POPKA_LOADED timestamp) for deterministic output;
  * calls studio.write_sketch(project, outdir, meta) and prints its report.

NEVER executed/tested by the analysis swarm; syntax-checked only. Run it from this repo with a Python that has
numpy + Pillow (PopkaStudio/.venv/bin/python or system python3).

Example:
  python3 app/halo/proposal/halo-build-pipeline/build_sketch.py \
      --project app/halo/proposal/halo-build-pipeline/project-min.json \
      --out /tmp/hiby-sketch --popka ~/hub/PopkaStudio

Note: write_sketch copies the base sketch (default PopkaStudio/firmware/PopkaWatch) and generates PopkaWatch-shaped
layers.h/config.h/fonts. For the HiBy music player, pass --base-sketch <our HiBy sketch dir> or call
tools/halo_assets.py directly on a hand-written HiBy assets/halo.conf (see docs/halo-port/build-pipeline.md §7/§9).
"""
import argparse
import importlib.util
import json
import os
import shutil
import sys
import tempfile


def load_studio(popka):
    studio_dir = os.path.join(popka, "studio")
    sys.dont_write_bytecode = True
    for p in (studio_dir, os.path.join(popka, "tools")):
        if p not in sys.path:
            sys.path.insert(0, p)
    spec = importlib.util.spec_from_file_location("popka_studio", os.path.join(studio_dir, "studio.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def prepare_private_root(popka, cache):
    """Copy the tools halo_assets.py needs into cache/ so ROOT/build and ROOT/tools/fonts are ours, not PopkaStudio's."""
    tools_src = os.path.join(popka, "tools")
    tools_dst = os.path.join(cache, "tools")
    os.makedirs(tools_dst, exist_ok=True)
    for name in ("halo_assets.py", "scene_pack.py"):
        src = os.path.join(tools_src, name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(tools_dst, name))
    for sub in ("fonts", "scenes"):
        src = os.path.join(tools_src, sub)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(tools_dst, sub), dirs_exist_ok=True)
    return cache


def inject_passport(studio, passport_path):
    with open(passport_path, encoding="utf-8") as f:
        passport = json.load(f)
    studio.BOARDS = [b for b in studio.BOARDS if b.get("id") != passport["id"]] + [passport]
    studio.BOARDS.sort(key=lambda b: b["order"])
    if not studio.known_board(passport["id"]):
        raise RuntimeError("failed to register passport " + passport["id"])
    return passport


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description="Headless write_sketch driver for board hiby (proposal, unbuilt)")
    ap.add_argument("--popka", default=os.path.expanduser("~/hub/PopkaStudio"), help="PopkaStudio checkout (read-only)")
    ap.add_argument("--project", default=os.path.join(here, "project-min.json"))
    ap.add_argument("--out", required=True, help="output sketch directory (must not be inside --popka)")
    ap.add_argument("--passport", default=os.path.join(here, "boards/hiby/board.json"))
    ap.add_argument("--base-sketch", default=None,
                    help="sketch directory whose *.h/*.ino are copied (default: PopkaStudio/firmware/PopkaWatch)")
    ap.add_argument("--cache", default=os.path.join(tempfile.gettempdir(), "hiby-halo-tools"),
                    help="private tool root (tools/halo_assets.py, tools/fonts, build/halo_assets previews)")
    ap.add_argument("--meta-pid", default="")
    ap.add_argument("--meta-rev", type=int, default=None, help="if set, pass meta to write_sketch (adds POPKA_* block)")
    a = ap.parse_args()

    popka = os.path.realpath(os.path.expanduser(a.popka))
    out = os.path.realpath(os.path.abspath(a.out))
    if out == popka or out.startswith(popka + os.sep):
        raise SystemExit("refusing to write inside PopkaStudio (read-only): " + out)

    studio = load_studio(popka)
    inject_passport(studio, a.passport)

    cache = prepare_private_root(popka, os.path.abspath(a.cache))
    studio.ROOT = cache                              # write_sketch -> cache/tools/{halo_assets,scene_pack}.py
    studio.FIRMWARE = os.path.abspath(a.base_sketch) if a.base_sketch else os.path.join(popka, "firmware/PopkaWatch")

    # Never embed PopkaStudio/secrets/wifi.json into the sketch, and never hit the network for weather.
    studio.wifi_read = lambda: {"current": "", "nets": {}}
    studio.wifi_pick = lambda: None
    studio.weather_for = lambda cities, units: [{} for _ in cities]

    with open(a.project, encoding="utf-8") as f:
        project = json.load(f)
    if project.get("board") != "hiby":
        raise SystemExit("project board must be 'hiby', got %r" % (project.get("board"),))
    if not studio.known_board(project["board"]):
        raise SystemExit("passport not registered")

    meta = None if a.meta_rev is None else {"pid": a.meta_pid, "rev": a.meta_rev}
    os.makedirs(out, exist_ok=True)
    report = studio.write_sketch(project, out, meta)
    print(report, end="")
    print("sketch written to", out)


if __name__ == "__main__":
    main()

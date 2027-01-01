#!/bin/sh
# PROPOSAL, UNBUILT — copy the Halo asset compiler into our repo (PopkaStudio read-only)
# and generate HiBy sketch fonts. NOT EXECUTED by the analysis swarm.
set -eu
ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
POPKA="${POPKA:-$HOME/hub/PopkaStudio}"

mkdir -p "$ROOT/app/halo/tools/fonts" "$ROOT/app/halo/sketch/assets" "$ROOT/app/halo/sketch/src"
cp "$POPKA/tools/halo_assets.py" "$ROOT/app/halo/tools/halo_assets.py"
# only if weather/live-card images are ever used:
cp "$POPKA/tools/gen_icons.py" "$ROOT/app/halo/tools/gen_icons.py"
cp "$POPKA"/tools/fonts/*.ttf "$POPKA"/tools/fonts/*-OFL.txt "$ROOT/app/halo/tools/fonts/"
cp "$ROOT/app/halo/proposal/halo-fonts-assets/halo.conf" "$ROOT/app/halo/sketch/assets/halo.conf"

# HALO_PX_LE=1 matches board.h HALO_PX identity: images stored native LE RGB565 (no bswap).
# ROOT inside halo_assets.py resolves to app/halo (previews -> app/halo/build/halo_assets/<sketch>).
HALO_PX_LE=1 python3 -I "$ROOT/app/halo/tools/halo_assets.py" "$ROOT/app/halo/sketch"
echo "generated: $ROOT/app/halo/sketch/src/halo_assets.{h,cpp}"

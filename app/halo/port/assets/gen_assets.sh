#!/bin/sh
# Regenerate halo_assets.{h,cpp} from halo.conf using OFL fonts in ./fonts.
# Hermetic: only reads ./fonts and writes ./halo_assets.* and previews under /private/tmp.
# Needs Pillow, numpy and freetype-py (without it text is softer): HALO_PYTHON, or uv fetches them.
set -eu
cd "$(dirname "$0")"
export HALO_PX_LE=1   # board.h HALO_PX(c) is identity (little-endian RGB565)

if [ -n "${HALO_PYTHON:-}" ]; then
  PY="$HALO_PYTHON"
else
  PY=""
  for c in python3 /opt/homebrew/bin/python3 "$HOME/hub/PopkaStudio/.venv/bin/python3"; do
    if command -v "$c" >/dev/null 2>&1 && "$c" -B -c 'import PIL, numpy' >/dev/null 2>&1; then
      PY="$c"; break
    fi
  done
fi
if [ -z "$PY" ]; then
  echo "gen_assets.sh: need Python 3 with Pillow and numpy (set HALO_PYTHON)" >&2
  exit 1
fi

PREVIEWS="${HALO_PREVIEWS:-/private/tmp/halo-assets-previews}"
exec "$PY" -B tools/halo_assets.py --conf halo.conf --out . --fonts fonts --previews "$PREVIEWS"

#!/bin/sh
# Round 6 mutation check: rebuild hosttest on a private copy of app/halo with the old
# swap-in-place home_layout expression (never edits repo UI files) and require the
# motion tests to fail.
#
#   HIBY_HOSTTEST_WORK=<dir> sh app/halo/port/hosttest/mutation_check.sh [mut-dir]
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
MUT="${1:-${TMPDIR:-/tmp}/halo-motion-mutation}"
WORK="${HIBY_HOSTTEST_WORK:-$MUT/work}"
export HIBY_HOSTTEST_WORK="$WORK"
rm -rf "$MUT/repo" "$WORK"
mkdir -p "$MUT/repo/app"
cp -R "$ROOT/app/halo" "$MUT/repo/app/halo"
UI="$MUT/repo/app/halo/port/ui/halo_music_ui.cpp"
python3 - "$UI" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = "const float dx = floorf(halo_pager_x(s.pager, p) + 0.5f);  // whole pixels: text stays sharp while it slides"
new = "const float dx = floorf((float)p - s.pager.off.x) * (float)HALO_W;  // MUTATION: old swap-in-place"
assert old in s, "mutation target line not found"
s = s.replace(old, new, 1)
open(p, "w").write(s)
PY
sh "$MUT/repo/app/halo/port/hosttest/build.sh"
set +e
"$WORK/halo-hosttest" "$WORK/out" > "$WORK/run.log" 2>&1
rc=$?
set -e
echo "mutation_rc=$rc"
grep -E "^FAIL: motion|^frames=|^failures:" "$WORK/run.log" | head -120
if [ "$rc" = 0 ]; then
  echo "MUTATION NOT CAUGHT" >&2
  exit 1
fi

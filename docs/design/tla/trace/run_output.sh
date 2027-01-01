#!/usr/bin/env bash
# Runs the real app/core/output on its mock kernel and lets TLC check each recorded run against
# Output.tla. Touches no device.
#   run_output.sh [SEEDS] [SCENARIO...]     default: seeds 1 to 3, all scenarios
# Env: WORK (default a new directory in $TMPDIR), SRC (another copy of app/core/output, to try mistakes),
#      JAVA. TLC needs one worker here, so TLA_JAR must be the real tla2tools.jar, not a wrapper.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
SRC=${SRC:-$ROOT/app/core/output}
WORK=${WORK:-$(mktemp -d "${TMPDIR:-/tmp}/output-trace.XXXXXX")}
JAVA=${JAVA:-java}
TLA_JAR=${TLA_JAR:-$ROOT/third_party/tla/tla2tools-real.jar}
SEEDS=${1:-3}; [ $# -gt 0 ] && shift
[ $# -gt 0 ] || set -- plain route fail deadctl late dry two
mkdir -p "$WORK"; cd "$WORK"
clang -Wall -Wextra -std=c11 -g -O1 -I"$ROOT/app/core/include" -I"$SRC/test" -I"$SRC" \
    "$SRC"/*.c "$HERE/output_trace.c" -o output_trace -lpthread
bad=0
for sc in "$@"; do
    fail=FALSE; job=4; loud="NoLoud "
    case $sc in fail|deadctl) fail=TRUE ;; late) job=6; loud="" ;; esac   # late: the kernel's job comes after the wait
    for seed in $(seq 1 "$SEEDS"); do
        d=$sc$seed; mkdir -p "$d"
        ./output_trace "$sc" "$seed" > "$d/OutputTraceData.tla"
        cp "$HERE/../Output.tla" "$HERE/OutputTrace.tla" "$d/"
        sed -e "s/Fail = FALSE/Fail = $fail/" -e "s/JobMax = 4/JobMax = $job/" -e "s/TypeOK /TypeOK $loud/" \
            "$HERE/OutputTrace.cfg" > "$d/t.cfg"
        if (cd "$d" && "$JAVA" -Xmx2g -XX:+UseParallelGC -cp "$TLA_JAR" tlc2.TLC -workers 1 -metadir st \
                -config t.cfg OutputTrace.tla > out.txt 2>&1); then r=ok; else r=NOT; bad=$((bad + 1)); fi
        rm -rf "$d/st"
        echo "$d $r $(grep -o '"explained".*' "$d/out.txt" | tr -d '>",') $(grep -o '[0-9]* distinct states found' "$d/out.txt" | tail -1)"
    done
done
echo "not explained: $bad   (logs in $WORK)"
[ "$bad" = 0 ]

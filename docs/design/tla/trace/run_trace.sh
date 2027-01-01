#!/bin/bash
# run_trace.sh services|display [FIRST_SEED [RUNS [STEPS]]]
# Builds the real C code on a fake system, records random runs, lets TLC explain them with the model.
# No device needed. Ends with 0 when every run was explained.
set -eu
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../../.." && pwd)
work=${WORK:-$(mktemp -d)}; seed=${2:-1}; runs=${3:-20}; steps=${4:-}
jar=${TLC_JAR:-$root/third_party/tla/tla2tools.jar}
cc="${CC:-cc} -std=gnu11 -g -O2 -fsanitize=address,undefined"
mkdir -p "$work"
case ${1:-} in
services)
  s=$root/app/core/services; src=
  for f in "$s"/*.c; do case ${f##*/} in svc_card.c|svc_usb.c|svc_power.c) ;; *) src="$src $f" ;; esac; done
  $cc -I"$root/app/core/include" -I"$s" -I"$s/test" "$here/services_trace.c" "$s/test/fake.c" $src -lpthread -o "$work/prog"
  model=Lifecycle; logs=Logs; steps=${steps:-300} ;;
display)
  $cc -I"$here/fake" -I"$root/app/halo/port" "$here/display_trace.c" -o "$work/prog"
  model=Display; logs=DisplayLogs; steps=${steps:-40} ;;
*) sed -n 2,4p "$0"; exit 2 ;;
esac
cp "$here/../$model.tla" "$here/${model}Trace.tla" "$here/${model}Trace.cfg" "$work"
cd "$work"
./prog "$seed" "$runs" "$steps" > $logs.tla
java -Xmx2g -XX:+UseParallelGC -cp "$jar" tlc2.TLC -workers 1 -metadir "$work/states" ${model}Trace.tla

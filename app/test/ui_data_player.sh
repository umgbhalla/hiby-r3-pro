#!/bin/sh
# /ui_data/player — DEV wrapper. Priority: never lose adb. Never hand USB to stock.
D=${D:-/ui_data}
UI=$D/hibyui
DBG=$D/rdbg
LOG=${LOG:-/tmp/player.log}
STATE=${STATE:-/data/rdbg}
mkdir -p "$STATE" 2>/dev/null

# 1) adb up FIRST, always (our control channel). Re-assert the adb gadget.
start_adb() {
  pidof adbd >/dev/null 2>&1 && return
  cd /sys/class/android_usb/android0 2>/dev/null && {
    echo 0 > enable; echo 18d1 > idVendor; echo d002 > idProduct; echo adb > functions; echo 1 > enable
  }
  /sbin/adbserver.sh >/dev/null 2>&1 &
}
start_adb

# 2) explicit escapes (need a working adb-less path): SD flag or held key -> hand to stock on purpose
[ -f /mnt/sd_0/hiby_stock ] && exec /usr/bin/hiby_player.sh
[ -x /ui_data/keyheld ] && /ui_data/keyheld /dev/input/event5 165 500 && exec /usr/bin/hiby_player.sh

# RAM-only kernel tweak: drop the touch driver's 30 ms wait. It checks the kernel first; failing is harmless.
[ -x "$D/touchfast" ] && "$D/touchfast" 0 >> "$LOG" 2>&1

# 3) supervise. The music UI runs first; the debug UI takes over when the UI is missing, exits cleanly,
#    crashes 3 times within 60 s of starting, or when $STATE/debug exists.
#    On any crash, re-assert adb. NEVER fall to stock automatically, because stock reclaims the USB
#    gadget and we lose the shell.
up() { cut -d. -f1 /proc/uptime 2>/dev/null || date +%s; }
i=0; bad=0
while :; do
  BIN=$DBG
  [ -x "$UI" ] && [ "$bad" -lt 3 ] && [ ! -f "$STATE/debug" ] && BIN=$UI
  [ -x "$BIN" ] || break
  t0=$(up); echo "$t0 launch #$i $BIN" >> "$LOG"
  "$BIN" >> "$LOG" 2>&1
  rc=$?
  t1=$(up); echo "$t1 exit rc=$rc $BIN" >> "$LOG"
  if [ "$BIN" = "$UI" ]; then
    if [ "$rc" -eq 0 ]; then bad=3; elif [ $((t1-t0)) -lt 60 ]; then bad=$((bad+1)); else bad=0; fi
  else
    [ "$rc" -eq 0 ] && break           # debug UI, clean exit = intentional
  fi
  start_adb                            # make sure adb survived
  i=$((i+1)); sleep ${BACKOFF:-2}
done
# nothing left to run: hold adb open rather than handing USB to stock
start_adb; while true; do sleep 3600; done

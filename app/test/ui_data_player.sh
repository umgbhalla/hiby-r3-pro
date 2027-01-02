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
  G=/sys/class/android_usb/android0
  # adbd can be alive with its USB function switched off, when our app died while changing USB modes
  pidof adbd >/dev/null 2>&1 && [ "$(cat $G/enable 2>/dev/null)" = 1 ] && grep -q adb $G/functions 2>/dev/null && return
  cd /sys/class/android_usb/android0 2>/dev/null && {
    echo 0 > enable; echo 18d1 > idVendor; echo d002 > idProduct; echo adb > functions; echo 1 > enable
  }
  # adbserver.sh restarts adbd for ever: a second one must not start while adbd is between two lives
  ps | grep -q '[a]dbserver.sh' || /sbin/adbserver.sh >/dev/null 2>&1 &
}
start_adb

# 2) explicit escapes (need a working adb-less path): SD flag or held key -> hand to stock on purpose
[ -f /mnt/sd_0/hiby_stock ] && exec /usr/bin/hiby_player.sh
[ -x /ui_data/keyheld ] && /ui_data/keyheld /dev/input/event5 165 500 && exec /usr/bin/hiby_player.sh

# RAM-only kernel tweak: drop the touch driver's 30 ms wait. It checks the kernel first; failing is harmless.
[ -x "$D/touchfast" ] && "$D/touchfast" 0 >> "$LOG" 2>&1

# The link can die with the cable still in: a hub drops out and comes back, and the computer does not see us until
# somebody replugs. Cable power there but no computer talking for 30 s: take our USB side off the bus and put it back,
# as a replug does. Then after 1, 2, 4, 5, 5 ... minutes, because a wall charger or a sleeping Mac looks the same.
# It also keeps adb at 12 Mbit/s: at 480 long copies froze behind two hubs. Every event goes to usb.log on flash.
# Only in plain adb mode: storage and DAC belong to the app.
usb_note() {
  f=$STATE/usb.log
  [ "$(wc -c < $f 2>/dev/null || echo 0)" -gt 20000 ] && mv $f $f.old
  echo "$(date '+%F %T') up $(up): $*" >> $f
}
usb_guard() {
  g=${GADGET:-/sys/class/android_usb/android0}; on=${USB_ONLINE:-/sys/class/power_supply/usb/online}
  n=0; lim=3; was=
  while sleep "${GUARD_TICK:-10}"; do
    if [ "$(cat $on 2>/dev/null)" != 1 ]; then n=0; lim=3; was=; continue; fi
    if [ "$(cat $g/functions 2>/dev/null)" != adb ] || [ "$(cat $g/enable 2>/dev/null)" != 1 ]; then n=0; continue; fi
    s=$(cat $g/state 2>/dev/null); l=
    [ -x "$D/usblink" ] && l=$("$D/usblink" 2>/dev/null)
    case "$s $l" in
      "CONFIGURED high alive") usb_note "linked at 480, going to 12 Mbit/s"; "$D/usblink" full; n=0; was=ok; continue ;;
      "CONFIGURED full alive"|"CONFIGURED ") [ "$was" = ok ] || usb_note "linked ($l)"; was=ok; n=0; lim=3; continue ;;
    esac
    [ "$was" = dead ] || usb_note "no computer, cable in ($s, $l)"
    was=dead
    n=$((n+1)); [ $n -lt $lim ] && continue
    usb_note "replugging in software ($s, $l)"
    echo 0 > $g/enable; sleep "${GUARD_OFF:-1}"
    [ "$(cat $g/functions 2>/dev/null)" = adb ] && echo 1 > $g/enable
    n=0; lim=$((lim*2)); [ $lim -gt 30 ] && lim=30
  done
}

# 3) supervise. The music UI runs first; the debug UI takes over when the UI is missing, exits cleanly,
#    crashes 3 times within 60 s of starting, or when $STATE/debug exists.
#    On any crash, re-assert adb. NEVER fall to stock automatically, because stock reclaims the USB
#    gadget and we lose the shell.
up() { cut -d. -f1 /proc/uptime 2>/dev/null || date +%s; }
usb_guard &
i=0; bad=0
while :; do
  BIN=$DBG
  [ -x "$UI" ] && [ "$bad" -lt 3 ] && [ ! -f "$STATE/debug" ] && BIN=$UI
  [ -x "$BIN" ] || break
  t0=$(up); echo "$t0 launch #$i $BIN" >> "$LOG"
  "$BIN" >> "$LOG" 2>&1
  rc=$?
  t1=$(up); echo "$t1 exit rc=$rc $BIN" >> "$LOG"
  [ -e /tmp/poweroff ] && while :; do sleep 60; done   # the UI is switching the player off: start nothing
  if [ "$BIN" = "$UI" ]; then
    if [ "$rc" -eq 0 ]; then bad=3; elif [ $((t1-t0)) -lt 60 ]; then bad=$((bad+1)); else bad=0; fi
  else
    [ "$rc" -eq 0 ] && break           # debug UI, clean exit = intentional
    bad=0                              # killed: try the music UI again
  fi
  start_adb                            # make sure adb survived
  i=$((i+1)); sleep ${BACKOFF:-2}
done
# nothing left to run: hold adb open rather than handing USB to stock
start_adb; while true; do sleep 3600; done

#!/bin/sh
# /ui_data/player — DEV wrapper. Priority: never lose adb. Never hand USB to stock.
BIN=/ui_data/rdbg
LOG=/tmp/player.log
STATE=/data/rdbg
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

# 3) supervise our binary. On crash, re-assert adb and relaunch. NEVER fall to stock automatically,
#    because stock reclaims the USB gadget and we lose the shell.
i=0
while [ -x "$BIN" ]; do
  echo "$(cut -d. -f1 /proc/uptime) launch #$i" >> "$LOG"
  "$BIN" >> "$LOG" 2>&1
  rc=$?
  echo "$(cut -d. -f1 /proc/uptime) exit rc=$rc" >> "$LOG"
  [ "$rc" -eq 0 ] && break            # clean exit = intentional (power off handled elsewhere)
  start_adb                            # make sure adb survived the crash
  i=$((i+1)); sleep 2                  # brief backoff; keep adb, keep trying
done
# if binary missing/removed, hold adb open rather than handing USB to stock
start_adb; while true; do sleep 3600; done

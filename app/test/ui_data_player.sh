#!/bin/sh
# /ui_data/player — dev wrapper for our ground-up player. Guarantees adb + stock fallback.
STOCK=/usr/bin/hiby_player.sh
BIN=/ui_data/rdbg
STATE=/data/rdbg
mkdir -p "$STATE" 2>/dev/null

# 1) adb up no matter what (only if not already running)
pidof adbd >/dev/null 2>&1 || /etc/init.d/K90adb start >/dev/null 2>&1 &

# 2) fallbacks to stock
boot_to_stock() { exec "$STOCK"; }
[ -f /mnt/sd_0/hiby_stock ] && boot_to_stock
if [ -f "$STATE/force_stock" ]; then rm -f "$STATE/force_stock"; boot_to_stock; fi
# held-key escape (Prev = gpio-keys) via the keyheld helper if present
[ -x /ui_data/keyheld ] && /ui_data/keyheld /dev/input/event5 165 400 && boot_to_stock
# crash-loop guard
N=$(cat "$STATE/crashes" 2>/dev/null || echo 0)
T=$(cat "$STATE/crash_t0" 2>/dev/null || echo 0)
NOW=$(cut -d. -f1 /proc/uptime)
[ $((NOW - T)) -gt 120 ] && { N=0; echo "$NOW" > "$STATE/crash_t0"; }
[ "$N" -ge 3 ] && { echo 0 > "$STATE/crashes"; touch "$STATE/force_stock"; sync; reboot; }

[ -x "$BIN" ] || boot_to_stock

# 3) run our binary; count abnormal exits
echo $((N+1)) > "$STATE/crashes"
"$BIN"
RC=$?
[ "$RC" -eq 0 ] && echo 0 > "$STATE/crashes"   # clean exit = intentional
# if it returns at all in boot context, fall back so the screen isn't dead
boot_to_stock

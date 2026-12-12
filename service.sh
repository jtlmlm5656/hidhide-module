#!/system/bin/sh
# HIDHide boot service:
#   1. retry the LKM load if the loader was not ready at post-fs-data
#   2. recover "plugged at boot" devices: USB enumeration happens before
#      the hook is installed, so a keyboard/mouse left plugged across a
#      reboot stays external. Detect such stale USB keyboard/mouse devices
#      and re-enumerate them (authorized 0/1) so the hook patches them.
#      Any number of devices on the same hub are handled in one pass, so a
#      keyboard + mouse on one dock are both recovered.
#   3. write an automatic diagnostic report (see collect.sh).
MODDIR=${0%/*}

# engine ordering safety net: if the boot-time (post-fs-data) load ran too
# early, retry once here. load.sh exits immediately if already loaded.
sh "$MODDIR/load.sh" >> "$MODDIR/logs/boot.log" 2>&1

until [ "$(getprop sys.boot_completed)" = "1" ]; do sleep 5; done
sleep 20

# ---- stale USB keyboard/mouse recovery ----
# /proc/bus/input/devices prints bitmaps as space-separated 64-bit words,
# HIGH word first, e.g. "400 0 0 0 0 10000 0 0 0 0 0 0".
# We query capability bits by index:
#   keyboard: EV_KEY(bit0 of EV=1) + KEY_A(30) + KEY_Z(44)
#   mouse:    EV_REL(bit2 of EV=2) + REL_X(0) + REL_Y(1) + BTN_LEFT(0x110=272)
fix_stale_usb_hid() {
    cat /proc/bus/input/devices 2>/dev/null | awk '
        function hexval(c,   v) {
            v = index("0123456789abcdef", c)
            if (v == 0) v = index("0123456789ABCDEF", c)
            return v - 1
        }
        # bitmap: space-separated 64-bit words, HIGH word first.
        # Query one bit by absolute index (0-based from bit 0).
        function getbit(bmp, bitidx,   nw, words, wi, hexstr, di, ch, v) {
            nw = split(bmp, words, " ")
            wi = int(bitidx / 64)
            if (wi >= nw) return 0
            hexstr = words[nw - wi]              # words are HIGH first
            di = int((bitidx % 64) / 4)          # hex digit index, from right
            if (di >= length(hexstr)) return 0
            ch = substr(hexstr, length(hexstr) - di, 1)
            v = hexval(ch)
            if (v < 0) return 0
            return int(v / (2 ^ (bitidx % 4))) % 2
        }
        function is_kbd(key,   a, z) {
            a = getbit(key, 30)                  # KEY_A
            z = getbit(key, 44)                  # KEY_Z
            return (a && z)
        }
        function is_mse(key, rel,   x, y, b) {
            x = getbit(rel, 0)                   # REL_X
            y = getbit(rel, 1)                   # REL_Y
            b = getbit(key, 272)                 # BTN_LEFT (0x110)
            return (x && y && b)
        }
        BEGIN { RS="" }
        /Bus=0003/ {
            key=""; rel=""; sys=""
            n=split($0, L, "\n")
            for (i=1; i<=n; i++) {
                if (L[i] ~ /^B: KEY=/)  key=substr(L[i], 8)
                if (L[i] ~ /^B: REL=/)  rel=substr(L[i], 8)
                if (L[i] ~ /^S: Sysfs=/) sys=substr(L[i], 10)
            }
            if (sys == "") next
            if (is_kbd(key) || is_mse(key, rel)) print sys
        }' | while read -r sp; do
            dev=$(echo "$sp" | grep -oE 'usb[0-9]+/[0-9]+-[0-9.]+/' | head -1 | cut -d/ -f2)
            [ -n "$dev" ] && [ -w "/sys/bus/usb/devices/$dev/authorized" ] || continue
            echo 0 > "/sys/bus/usb/devices/$dev/authorized" 2>/dev/null
            sleep 1
            echo 1 > "/sys/bus/usb/devices/$dev/authorized" 2>/dev/null
            echo "re-enumerated stale usb keyboard/mouse: $dev" >> "$MODDIR/logs/boot.log"
        done
}

fix_stale_usb_hid
sleep 25

sh "$MODDIR/collect.sh" >/dev/null 2>&1

# keep only the newest 5 reports in module storage
ls -t "$MODDIR"/logs/device-diag-*.txt 2>/dev/null | tail -n +6 | while read f; do rm -f "$f"; done

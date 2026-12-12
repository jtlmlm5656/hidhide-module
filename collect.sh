#!/system/bin/sh
# HIDHide diagnostic collector.
# Collects everything needed to verify the disguise, writes a timestamped
# report with an innocuous filename (no "hid" in the path: a scanner
# sweeping shared storage must not find self-evidence).
# Primary copy lives in the module log dir; a public copy goes to the
# Download folder via the first reachable path of the fallback chain
# (/storage/emulated/0/Download -> /sdcard/Download -> module logs only).
MODDIR=${0%/*}
[ -d "$MODDIR" ] || MODDIR=/data/adb/modules/hidhide
CONF=$MODDIR/hidhide.conf
LOGDIR=$MODDIR/logs
mkdir -p "$LOGDIR" 2>/dev/null

# shared-storage target with fallback chain: the su/service mount
# namespace may lack the /sdcard bind, and with the screen locked (FBE
# direct-boot) emulated storage is entirely unavailable -> in that case
# the report lives in the module log dir only.
OUTDIR=""
for d in /storage/emulated/0/Download /sdcard/Download; do
    if [ -d "$d" ] && touch "$d/.wtest" 2>/dev/null; then
        rm -f "$d/.wtest"; OUTDIR="$d"; break
    fi
done

TS=$(date +%Y%m%d-%H%M%S)
OUT=$LOGDIR/device-diag-$TS.txt

get_conf() { grep -E "^$1=" "$CONF" 2>/dev/null | head -1 | cut -d= -f2- | tr -d '"'; }
VID=$(get_conf TARGET_VID);  PID=$(get_conf TARGET_PID)
FAKE=$(get_conf FAKE_NAME)

# effective per-type identities (module defaults unless manually overridden)
KBD_NAME=$(get_conf KBD_NAME); [ -n "$KBD_NAME" ] || KBD_NAME=atkbd
MSE_NAME=$(get_conf MSE_NAME); [ -n "$MSE_NAME" ] || MSE_NAME=mouse
if [ -n "$FAKE" ]; then KBD_NAME="$FAKE"; MSE_NAME="$FAKE"; fi

# auto mode: vid missing / 0 / 0x0 / ...
AUTO=1
case "$VID" in
    ""|0|0x0|0x00|0x000|0x0000) AUTO=1 ;;
    *) AUTO=0 ;;
esac

# Reports may be shared for support. Remove input-device unique identifiers by
# default; model/kernel information can still identify a device, so the report
# carries an explicit review warning below.
DEVS=$(cat /proc/bus/input/devices 2>/dev/null | sed 's/^U: Uniq=.*/U: Uniq=<redacted>/')

# does any input device with the given effective name show Bus=0018 (I2C)?
name_is_i2c() {
    echo "$DEVS" | awk -v n="Name=\"$1\"" '
        BEGIN { RS="" }
        index($0, n) { if ($0 ~ /Bus=0018/) found=1 }
        END { exit !found }'
}

# does any device still present as external USB with keyboard/mouse capability?
usb_hid_left() {
    echo "$DEVS" | awk '
        function hexval(c,   v) {
            v = index("0123456789abcdef", c)
            if (v == 0) v = index("0123456789ABCDEF", c)
            return v - 1
        }
        function getbit(bmp, bitidx,   nw, words, wi, hexstr, di, ch, v) {
            nw = split(bmp, words, " ")
            wi = int(bitidx / 64)
            if (wi >= nw) return 0
            hexstr = words[nw - wi]
            di = int((bitidx % 64) / 4)
            if (di >= length(hexstr)) return 0
            ch = substr(hexstr, length(hexstr) - di, 1)
            v = hexval(ch); if (v < 0) return 0
            return int(v / (2 ^ (bitidx % 4))) % 2
        }
        BEGIN { RS="" }
        /Bus=0003/ {
            key=""; rel=""
            n=split($0, L, "\n")
            for (i=1; i<=n; i++) {
                if (L[i] ~ /^B: KEY=/) key=substr(L[i], 8)
                if (L[i] ~ /^B: REL=/) rel=substr(L[i], 8)
            }
            kbd = getbit(key,30) && getbit(key,44)
            mse = getbit(rel,0) && getbit(rel,1) && getbit(key,272)
            if (kbd || mse) cnt++
        }
        END { print cnt+0 }'
}

KBD_OK=0; MSE_OK=0
name_is_i2c "$KBD_NAME" && KBD_OK=1
name_is_i2c "$MSE_NAME" && MSE_OK=1
USB_LEFT=$(usb_hid_left)

if [ "$KBD_OK" = "1" ] && [ "$MSE_OK" = "1" ]; then
    VERDICT="PASS  - keyboard (\"$KBD_NAME\") and mouse (\"$MSE_NAME\") both present as builtin I2C"
elif [ "$USB_LEFT" -gt 0 ]; then
    VERDICT="REVIEW - $USB_LEFT external USB keyboard/mouse device(s) still visible; re-plug the dock/peripherals and regenerate"
elif [ "$KBD_OK" = "1" ] || [ "$MSE_OK" = "1" ]; then
    VERDICT="PARTIAL - only one of keyboard/mouse was rewritten; check that both are plugged in and re-plug the dock"
else
    VERDICT="NOT_FOUND - no rewritten keyboard/mouse seen (unplugged, or hook not active?)"
fi

{
echo "===== input diagnostic report ====="
echo "privacy: review model, kernel and device details before sharing"
echo "date:    $(date)"
echo "device:  $(getprop ro.product.model)"
echo "android: $(getprop ro.build.version.release) (sdk $(getprop ro.build.version.sdk))"
echo "kernel:  $(uname -r)"
echo
echo "--- module status ---"
[ -f "$MODDIR/hidhide.kpm" ] && echo "module file: hidhide.kpm (KPM)"
[ -f "$MODDIR/hidhide.ko" ]  && echo "module file: hidhide.ko (LKM)"
echo "target kernel: $(uname -r)"
echo "boot load result: $(cat "$MODDIR/logs/boot.log" 2>/dev/null || echo unknown)"
KPMLOADED=0
ksud kpm list 2>/dev/null | grep -qi hidhide && KPMLOADED=1
for p in /data/adb/modules/*/bin/kpatch /data/adb/ap/bin/kpatch; do
    [ -x "$p" ] && "$p" kpm list 2>/dev/null | grep -qi hidhide && KPMLOADED=1
done
[ "$KPMLOADED" = "1" ] && echo "kpm: LOADED" || echo "kpm: not loaded"
lsmod 2>/dev/null | grep -q '^hidhide' && echo "lkm: LOADED" || echo "lkm: not loaded"
echo
echo "--- effective config ---"
if [ "$AUTO" = "1" ]; then
    echo "mode: AUTO (USB keyboard+mouse capability matcher)"
else
    echo "mode: explicit $VID:$PID"
fi
echo "keyboard identity: $KBD_NAME"
echo "mouse identity:    $MSE_NAME"
echo
echo "--- kernel log (relevant lines) ---"
dmesg 2>/dev/null | grep -iE "hidhide|\[hh\]" | tail -20
echo
echo "--- input devices (/proc/bus/input/devices) ---"
echo "$DEVS"
echo
echo "--- verdict ---"
echo "$VERDICT"
} > "$OUT" 2>&1

chmod 644 "$OUT" 2>/dev/null
if [ -n "$OUTDIR" ]; then
    cp "$OUT" "$OUTDIR/" 2>/dev/null
    chmod 644 "$OUTDIR/device-diag-$TS.txt" 2>/dev/null
    # make it visible to MTP / file managers
    am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE \
       -d "file://$OUTDIR/device-diag-$TS.txt" >/dev/null 2>&1
    PUBLIC_PATH=$OUTDIR/device-diag-$TS.txt
else
    echo "(shared storage unavailable - screen locked? report kept in module logs)" >> "$OUT"
    PUBLIC_PATH=$OUT
fi

# keep only the newest 5 reports in each location
[ -n "$OUTDIR" ] && ls -t "$OUTDIR"/device-diag-*.txt 2>/dev/null | tail -n +6 | while read f; do rm -f "$f"; done
ls -t "$LOGDIR"/device-diag-*.txt 2>/dev/null | tail -n +6 | while read f; do rm -f "$f"; done

echo "REPORT_PATH=$PUBLIC_PATH"
echo "VERDICT=$VERDICT"

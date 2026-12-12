#!/system/bin/sh
# HIDHide loader (dual engine): KPM preferred, LKM fallback.
#
# Engine choice, in order:
#   1. hidhide.kpm present + usable KernelPatch engine (ksud kpm / kpatch)
#      -> load the KPM: no vermagic, no symbol CRC binding.
#   2. Otherwise insmod hidhide.ko: must match the device kernel generation
#      (GKI KMI CRCs; see .github/workflows/build-lkm.yml).
#
# Usage:
#   load.sh                          # read config from hidhide.conf
#   load.sh "vid=0x.. pid=0x.."      # explicit args (WebUI)
#
# Both engines match USB keyboards and mice by capability bits; each
# input_dev is judged independently, so a dock with one keyboard and one
# mouse is hidden in the same pass. name=/phys= are optional manual
# identity overrides; when omitted each kind gets its own builtin identity.
MODDIR=${0%/*}
CONF=$MODDIR/hidhide.conf
KPM=$MODDIR/hidhide.kpm
KO=$MODDIR/hidhide.ko

get_conf() { grep -E "^$1=" "$CONF" 2>/dev/null | head -1 | cut -d= -f2- | tr -d '"'; }

VID=$(get_conf TARGET_VID);  PID=$(get_conf TARGET_PID)
NAME=$(get_conf FAKE_NAME);  PHYS=$(get_conf FAKE_PHYS)

# vid=0 / missing = AUTO mode: match any USB keyboard or mouse by capability.
case "$VID"  in 0x[1-9a-fA-F]*) ;; *) VID=0 ;; esac
case "$PID"  in 0x*) ;; *) PID=0 ;; esac
# name/phys empty => per-type automatic identity (recommended)
case "$NAME" in *[!A-Za-z0-9_.-]*) NAME="" ;; esac
case "$PHYS" in *[!A-Za-z0-9_./-]*) PHYS="" ;; esac

kpm_loaded() {
    ksud kpm list 2>/dev/null | grep -qi hidhide && return 0
    for p in /data/adb/modules/*/bin/kpatch /data/adb/ap/bin/kpatch; do
        [ -x "$p" ] && "$p" kpm list 2>/dev/null | grep -qi hidhide && return 0
    done
    return 1
}

kpm_load() {  # $1 = kpatch binary path (or "ksud")
    if [ "$1" = "ksud" ]; then
        ksud kpm load "$KPM" "vid=$VID pid=$PID name=$NAME phys=$PHYS"
    else
        "$1" kpm load "$KPM" "vid=$VID pid=$PID name=$NAME phys=$PHYS"
    fi
}

# ---- engine 1: KPM ----
if [ -f "$KPM" ]; then
    if kpm_loaded; then
        echo "ALREADY engine=kpm"
        exit 0
    fi
    if command -v ksud >/dev/null 2>&1 && ksud kpm list >/dev/null 2>&1; then
        if kpm_load ksud; then echo "OK engine=kpm"; exit 0; fi
    else
        for p in /data/adb/modules/*/bin/kpatch /data/adb/ap/bin/kpatch; do
            if [ -x "$p" ] && kpm_load "$p"; then echo "OK engine=kpm"; exit 0; fi
        done
    fi
    echo "note: hidhide.kpm present but no usable KernelPatch engine; falling back to LKM"
fi

# ---- engine 2: LKM ----
if lsmod 2>/dev/null | grep -q '^hidhide'; then
    echo "ALREADY engine=lkm"
    exit 0
fi

if [ ! -f "$KO" ]; then
    echo "FAIL: no usable engine (need KPatch for .kpm, or hidhide.ko matching kernel $(uname -r))"
    exit 1
fi

rmmod hidhide 2>/dev/null
INSMOD_ARGS="target_vid=$VID target_pid=$PID"
[ -n "$NAME" ] && INSMOD_ARGS="$INSMOD_ARGS fake_name=$NAME"
[ -n "$PHYS" ] && INSMOD_ARGS="$INSMOD_ARGS fake_phys=$PHYS"
if insmod "$KO" $INSMOD_ARGS; then
    echo "OK engine=lkm"
    exit 0
fi

echo "FAIL: insmod failed (kernel generation mismatch? need ko for $(uname -r), or install a KernelPatch engine)"
exit 1

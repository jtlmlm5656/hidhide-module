#!/system/bin/sh
# HIDHide loader (LKM only): insmod the per-kernel compiled module.
# The .ko must be built against the device's exact kernel (see
# .github/workflows/build-lkm.yml which reproduces the device kernel).
# Usage:
#   load.sh                          # read config from hidhide.conf
#   load.sh "vid=0x.. pid=0x.."      # explicit args (WebUI)
#
# v2.1: KPM path removed; matcher is USB keyboard + mouse (capability based).
# name=/phys= are optional manual identity overrides; when omitted the module
# assigns distinct built-in identities to keyboards and mice automatically.
MODDIR=${0%/*}
CONF=$MODDIR/hidhide.conf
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

# already loaded? (avoid duplicates on manual re-run / service.sh retry)
if lsmod 2>/dev/null | grep -q '^hidhide'; then
    echo "ALREADY engine=lkm"
    exit 0
fi

if [ ! -f "$KO" ]; then
    echo "FAIL: hidhide.ko missing (build for kernel $(uname -r) first)"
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

echo "FAIL: insmod failed (kernel version mismatch? need ko built for $(uname -r))"
exit 1

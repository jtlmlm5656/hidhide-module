#!/system/bin/sh
# KernelSU/Magisk/APatch install hook (dual engine).
#
# Engine selection at install time:
#   1. hidhide.kpm present AND a KernelPatch engine is usable
#      (native ksud kpm, or kpatch from KPatch-Next / APatch)
#      -> keep the KPM: no vermagic, works on any kernel the engine supports.
#   2. Otherwise auto-select ko/hidhide-<maj>.ko by `uname -r` major version.
#      GKI devices: symbol CRCs are frozen per KMI generation, and the kernel
#      ignores the vermagic release prefix when MODVERSIONS is on, so one
#      build per GKI generation covers every device on that generation.
#      A CRC mismatch only makes insmod fail cleanly - it is not dangerous.
KVER=$(uname -r)

kpm_engine() {
    if command -v ksud >/dev/null 2>&1 && ksud kpm list >/dev/null 2>&1; then
        return 0
    fi
    for p in /data/adb/modules/*/bin/kpatch /data/adb/ap/bin/kpatch; do
        [ -x "$p" ] && "$p" hello >/dev/null 2>&1 && return 0
    done
    return 1
}

if [ -f "$MODPATH/hidhide.kpm" ] && kpm_engine; then
    ui_print "- KernelPatch engine detected: using KPM (kernel-agnostic)"
    ui_print "  (hidhide.ko kept as fallback; load.sh prefers KPM at boot)"
    exit 0
fi

MAJ=$(printf '%s\n' "$KVER" | sed -n 's/^\([0-9][0-9]*\.[0-9][0-9]*\).*/\1/p')
[ -n "$MAJ" ] || { ui_print "! Cannot parse kernel version: $KVER"; abort "! Manual build required"; }

if [ -d "$MODPATH/ko" ]; then
    if [ -f "$MODPATH/ko/hidhide-$MAJ.ko" ]; then
        ui_print "- Kernel $KVER: using hidhide-$MAJ.ko"
        cp "$MODPATH/ko/hidhide-$MAJ.ko" "$MODPATH/hidhide.ko"
        rm -rf "$MODPATH/ko"
    else
        ui_print "! No prebuilt module for kernel $MAJ (device: $KVER)"
        ui_print "! Available builds:"
        ls "$MODPATH/ko" | while read k; do ui_print "    $k"; done
        ui_print "! If a KernelPatch engine (APatch / KPatch-Next) is present,"
        ui_print "! hidhide.kpm still works - it was kept in the package."
        abort  "! No LKM match for kernel $MAJ"
    fi
elif [ -f "$MODPATH/hidhide.ko" ]; then
    ui_print "- Single LKM build in package (must match kernel $KVER)"
elif [ ! -f "$MODPATH/hidhide.kpm" ]; then
    abort "! Package contains neither hidhide.kpm nor a matching hidhide.ko"
fi

#!/system/bin/sh
# KernelSU/Magisk/APatch module script: load hidhide as early as possible.
# load.sh auto-selects the engine: KPM (if a KernelPatch engine is up) else LKM.
MODDIR=${0%/*}
mkdir -p "$MODDIR/logs"
sh "$MODDIR/load.sh" > "$MODDIR/logs/boot.log" 2>&1

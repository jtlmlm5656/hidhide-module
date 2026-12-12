#!/system/bin/sh
# KernelSU/Magisk/APatch module script: load hidhide as early as possible
# via load.sh (LKM: insmod against the per-kernel compiled module).
MODDIR=${0%/*}
mkdir -p "$MODDIR/logs"
sh "$MODDIR/load.sh" > "$MODDIR/logs/boot.log" 2>&1

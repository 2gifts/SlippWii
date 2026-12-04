#!/bin/sh
# kernel/rtlnet/drv_*.c on their own, on emulated big-endian PowerPC:
# crafted receive transfers, the send headers, the ASIX link at every speed.
# Needs gcc-powerpc-linux-gnu and qemu-user (no root).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
K="${KERNEL:-$HERE/../../../Nintendont/kernel}"
OUT=/tmp/rtlnet_driver_test; rm -rf "$OUT"; mkdir -p "$OUT/src"
cp -r "$K/rtlnet" "$OUT/src/"	# (a tree without the kernel's own headers: shim/ stands in)
powerpc-linux-gnu-gcc -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I "$HERE/shim" -I "$OUT/src" \
	"$HERE/drvtest.c" "$OUT/src/rtlnet/drv_ax88179.c" "$OUT/src/rtlnet/drv_rtl815x.c" -o "$OUT/drvtest"
qemu-ppc -L /usr/powerpc-linux-gnu "$OUT/drvtest"

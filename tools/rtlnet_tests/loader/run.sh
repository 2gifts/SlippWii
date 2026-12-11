#!/bin/sh
# The loader's adapter detection (rtlnet_loader.c) and its drivers
# (rtl815x_core.inc, ax88179.c) on emulated big-endian PowerPC, against
# simulated chips. Needs gcc-powerpc-linux-gnu and qemu-user (no root).
# OLD_REF=<git ref>: also builds the loader as it is at that ref (one with
# loader/source/rtlnet) and checks a Realtek adapter gets exactly the same
# USB requests, in the same order, and the same handoff.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="${REPO:-$HERE/../../..}"
OUT=/tmp/loadertest; rm -rf "$OUT"; mkdir -p "$OUT/old/loader/source/rtlnet" "$OUT/old/common/include"
CC=powerpc-linux-gnu-gcc
FLAGS="-O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -I $HERE/mock"
L="$REPO/Nintendont/loader/source/rtlnet"

# the loader as it is
$CC $FLAGS -I "$REPO/Nintendont/common/include" -iquote "$L" -c "$L/rtlnet_loader.c" -o "$OUT/new_loader.o" 2> "$OUT/new_warn.txt" || { cat "$OUT/new_warn.txt"; exit 1; }
$CC $FLAGS -I "$REPO/Nintendont/common/include" -iquote "$L" -c "$L/ax88179.c" -o "$OUT/new_ax.o" 2>> "$OUT/new_warn.txt" || { cat "$OUT/new_warn.txt"; exit 1; }
$CC $FLAGS -I "$REPO/Nintendont/common/include" -c "$HERE/ldtest.c" -o "$OUT/new_test.o"
$CC -o "$OUT/ldtest_new" "$OUT/new_loader.o" "$OUT/new_ax.o" "$OUT/new_test.o"
echo "--- compiler warnings in the loader's rtlnet code:"; cat "$OUT/new_warn.txt"; echo "---"

Q="qemu-ppc -L /usr/powerpc-linux-gnu"
if [ -z "$OLD_REF" ]; then
	$Q "$OUT/ldtest_new"
	exit $?
fi

# the loader at OLD_REF
for f in rtlnet_loader.c rtlnet_loader.h rtl815x_core.inc rtl815x.h rtl815x_regs.h; do
	git -C "$REPO" show "$OLD_REF:Nintendont/loader/source/rtlnet/$f" > "$OUT/old/loader/source/rtlnet/$f"
done
git -C "$REPO" show "$OLD_REF:Nintendont/common/include/RtlNet.h" > "$OUT/old/common/include/RtlNet.h"
$CC $FLAGS -w -iquote "$OUT/old/loader/source/rtlnet" -c "$OUT/old/loader/source/rtlnet/rtlnet_loader.c" -o "$OUT/old_loader.o"
$CC $FLAGS -DOLD_LOADER -I "$OUT/old/common/include" -c "$HERE/ldtest.c" -o "$OUT/old_test.o"
$CC -o "$OUT/ldtest_old" "$OUT/old_loader.o" "$OUT/old_test.o"

for v in 5c20 4c00 4c10 5c00 5c10 5c30 6000 6010; do
	echo "### Realtek version $v: USB requests and handoff, at $OLD_REF vs now"
	RTL_VER=$v TRACE_OUT="$OUT/trace_old_$v.txt" $Q "$OUT/ldtest_old" > "$OUT/old_$v.log" || { [ "$v" = 5c20 ] && { cat "$OUT/old_$v.log"; exit 1; }; }
	RTL_VER=$v TRACE_OUT="$OUT/trace_new_$v.txt" $Q "$OUT/ldtest_new" > "$OUT/new_$v.log" || { [ "$v" = 5c20 ] && { cat "$OUT/new_$v.log"; exit 1; }; }
	if cmp -s "$OUT/trace_old_$v.txt" "$OUT/trace_new_$v.txt"; then
		echo "identical ($(wc -l < "$OUT/trace_new_$v.txt") lines)"
	else
		diff "$OUT/trace_old_$v.txt" "$OUT/trace_new_$v.txt" | head -20; echo "DIFFERENT"; exit 1
	fi
done
echo "### the full run, as it is"
$Q "$OUT/ldtest_new"

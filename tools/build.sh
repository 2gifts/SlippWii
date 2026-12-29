#!/bin/sh
# Build SlippWii (Slippi Nintendont with Slippi Online) from Git Bash.
# make cannot handle a space in the path ("Melee Decomp"), so such a checkout is
# built through the drive letter W: (subst). Usage: sh tools/build.sh [--sd E: [--forwarder]]
# --sd copies SlippWii to that card; --forwarder copies the SlippWii Forwarder there too.
# SO_SELFTEST=1 sh tools/build.sh: the diagnostic build, with the kernel's hardware self-test
# (selftest=1; docs/TESTING.md). Never a release.
set -e
SD_DRIVE=
FORWARDER=
while [ $# -gt 0 ]; do
	case "$1" in
	--sd) [ -n "$2" ] || { echo "--sd needs a drive, e.g. --sd E:" >&2; exit 1; }; SD_DRIVE="$2"; shift 2 ;;
	--forwarder) FORWARDER=1; shift ;;
	*) echo "unknown argument: $1 (usage: sh tools/build.sh [--sd E: [--forwarder]])" >&2; exit 1 ;;
	esac
done
if [ -n "$FORWARDER" ] && [ -z "$SD_DRIVE" ]; then
	echo "--forwarder copies to the card: give --sd too" >&2
	exit 1
fi
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
case "$ROOT" in
*" "*)
	WIN="$(cygpath -w "$ROOT")"
	# (MSYS's argument conversion off: it mangles the quoted Windows path)
	# (lower case by tr: Git for Windows's grep 3.0 aborts on -iF with a backslash in the pattern)
	WANT="$(printf '%s' "W:\\: => $WIN" | tr 'A-Z' 'a-z')"
	if ! MSYS2_ARG_CONV_EXCL='*' cmd /c subst | tr -d '\r' | tr 'A-Z' 'a-z' | grep -qFx -- "$WANT"; then
		if [ -d /w/Nintendont ]; then
			# never build (and clean) another checkout by mistake
			echo "W: is another checkout: free it with: subst W: /D" >&2
			exit 1
		fi
		MSYS2_ARG_CONV_EXCL='*' cmd /c subst W: "$WIN"
	fi
	ROOT=/w
	;;
esac
cd "$ROOT/Nintendont"
. "$ROOT/tools/env.sh"
rm -f loader/data/zz_pad.bin
make clean >/dev/null 2>&1 || true
# One job: the upstream Makefile can compile MeleeCodes.c while the gecko
# headers it includes are still being generated (a broken build, no error).
make windows=1 -j1 SO_SELFTEST="${SO_SELFTEST:-0}" > "$ROOT/build.log" 2>&1 || { grep -n -i "error" "$ROOT/build.log" | head -20; exit 1; }
# The kernel's memcpy returns the end of the destination, not its start: nothing linked into the
# kernel may use the value (a library that did failed every TLS handshake on a Wii).
python "$ROOT/tools/check_kernel_memcpy.py" "$ROOT/Nintendont/kernel/kernel.elf" || exit 1
# The kernel's offsets into the game's online buffers are Slippi's own (its codes' source says them).
python "$ROOT/tools/check_exi_layout.py" || exit 1
# The loader hangs the Wii at boot, every boot, at some places of its BSS (a black screen, nothing
# logged; cause not found yet). Its layout moves with the kernel's compressed size. Across 5,586
# archived test builds (2026-12-25 forensic audit): 11 of 11 hung whose BSS ENDED at 0xB00 past a
# 4 KB boundary (8021EB00, 80221B00, 80271B00, 80295B00; adjacent 0xAE0/0xB20/0xB80 booted 195/195).
# Preserve the original 0x60 start check too: pad in 32-byte steps until safe.
bss_unsafe() {
	python -c "import struct; d=open('loader/loader.dol','rb').read(256); b,s=struct.unpack_from('>II',d,0xD8); e=b+s; print(1 if ((b&0x3FF)==0x60 or (e&0xFFF)==0xB00) else 0)"
}
rm -f loader/data/zz_pad.bin
pad_n=0
while [ "$(bss_unsafe)" = "1" ] && [ "$pad_n" -lt 4 ]; do
	pad_n=$((pad_n + 1))
	head -c $((pad_n * 32)) /dev/zero > loader/data/zz_pad.bin
	make -C loader windows=1 -j1 >> "$ROOT/build.log" 2>&1 || { rm -f loader/data/zz_pad.bin; grep -n -i "error" "$ROOT/build.log" | tail -20; exit 1; }
	rm -f loader/data/zz_pad.bin
done
if [ "$(bss_unsafe)" = "1" ]; then
	echo "the loader's layout is still one that hangs at boot" >&2
	exit 1
fi
if [ "$pad_n" -gt 0 ]; then
	echo "loader padded ($((pad_n * 32)) B): its BSS was where the boot hangs"
fi
APP="$ROOT/dist/sd/apps/SlippWii"
mkdir -p "$APP"
cp loader/loader.dol "$APP/boot.dol"
cp "$ROOT/release/apps/SlippWii/meta.xml" "$ROOT/release/apps/SlippWii/icon.png" "$APP/"
echo "built: $(sha256sum loader/loader.dol | cut -c1-16)  -> $APP/boot.dol"
# The forwarder: what Priiloader installs in place of SlippWii (forwarder/README.md).
make -C "$ROOT/forwarder" clean >/dev/null
make -C "$ROOT/forwarder" >> "$ROOT/build.log" 2>&1 || { grep -n -i "error" "$ROOT/build.log" | tail -20; exit 1; }
FWD="$ROOT/dist/sd/apps/SlippWii Forwarder"
mkdir -p "$FWD"
cp "$ROOT/forwarder/build/forwarder.dol" "$FWD/boot.dol"
cp "$ROOT/forwarder/meta.xml" "$FWD/"
echo "built: $(sha256sum "$FWD/boot.dol" | cut -c1-16)  -> $FWD/boot.dol"
if [ -n "$SD_DRIVE" ]; then
	SD="/$(echo "$SD_DRIVE" | tr -d ':' | tr 'A-Z' 'a-z')"
	mkdir -p "$SD/apps/SlippWii"
	cp "$APP"/* "$SD/apps/SlippWii/"
	if [ -n "$FORWARDER" ]; then
		mkdir -p "$SD/apps/SlippWii Forwarder"
		cp "$FWD"/* "$SD/apps/SlippWii Forwarder/"
	fi
	powershell -Command "Write-VolumeCache $(echo "$SD_DRIVE" | tr -d ':')"
	echo "copied to $SD_DRIVE${FORWARDER:+ (with the forwarder)}"
fi

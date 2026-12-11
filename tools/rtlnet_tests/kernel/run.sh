#!/bin/sh
# The kernel's USB LAN path on a real network: kernel/rtlnet (every driver),
# lwIP and SlippWii's net.c / so_socket.c / so_tcp.c, built for big-endian
# PowerPC (as the Wii's ARM is big-endian) and run under qemu-ppc, its
# "adapter" a TAP device with dnsmasq (DHCP, DNS) and Linux's stack on the
# other side; once with each driver's framing and link (an RTL8153, an
# AX88179, an AX88772D in native mode, an RTL8156), and once with a handoff
# that names no driver. Needs root, gcc-powerpc-linux-gnu, qemu-user, dnsmasq,
# iproute2. (run_drivers.sh: the drivers alone, no root.)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
K="${KERNEL:-$HERE/../../../Nintendont/kernel}"
OUT=/tmp/rtlnet_kernel_test
mkdir -p "$OUT"

ip link show rtltap0 >/dev/null 2>&1 || ip tuntap add dev rtltap0 mode tap
ip addr flush dev rtltap0
ip addr add 10.77.0.1/24 dev rtltap0
ip link set rtltap0 up
[ -f /tmp/rtl_dnsmasq.pid ] && kill "$(cat /tmp/rtl_dnsmasq.pid)" 2>/dev/null || true
dnsmasq --interface=rtltap0 --bind-interfaces --listen-address=10.77.0.1 --except-interface=lo \
	--dhcp-range=10.77.0.50,10.77.0.99,1h --address=/mm.slippwii.test/10.77.0.1 \
	--no-resolv --no-hosts --pid-file=/tmp/rtl_dnsmasq.pid

# so_net_link alone, out of so_platform.c (the rest of that file is IOS's)
mkdir -p "$OUT"
python3 - "$K/slippi_online/so_platform.c" "$OUT/netlink.c" <<'PY'
import sys
s = open(sys.argv[1]).read()
a = s.index("int so_net_link(u32 *link, u32 *flags, u8 raw[3])")
b = s.index("\n}\n", a) + 3
open(sys.argv[2], "w").write('#include "global.h"\n#include "string.h"\n#include "syscalls.h"\n#include "net.h"\n'
    '#include "slippi_online/so_platform.h"\n#include "slippi_online/so_alloc.h"\n'
    'typedef struct { u32 data; u32 len; } vector;\nstatic u32 so_get_u32(const u8 *p) { return (p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]; }\n' + s[a:b])
PY

RENAME="-Dsocket=k_socket -Dclose=k_close -Dbind=k_bind -Dconnect=k_connect -Dlisten=k_listen -Daccept=k_accept \
	-Dsendto=k_sendto -Drecvfrom=k_recvfrom -Dsetsockopt=k_setsockopt -Dpoll=k_poll"
# copies of the files under test, in a tree with none of the kernel's own
# headers beside them: their quoted includes then find the stand-ins (shim/)
rm -rf "$OUT/src" "$OUT/common" "$OUT"/*.o; mkdir -p "$OUT/src"
cp "$K/net.c" "$K/net.h" "$OUT/src/"
cp -r "$K/rtlnet" "$K/slippi_online" "$OUT/src/"
cp "$HERE/shim/string.h" "$OUT/src/string.h"
cp -r "$K/../common" "$OUT/common"
S="$OUT/src"
CC=powerpc-linux-gnu-gcc
FLAGS="-std=gnu99 -O1 -g -w -DRTLK_LWIP_ASSERTS $EXTRA -I$HERE/shim -I$S -iquote $S/rtlnet -I$S/rtlnet/lwip/include -I$S/slippi_online"
$CC $FLAGS $RENAME -c "$HERE/test_main.c" -o "$OUT/test_main.o"
$CC $FLAGS $RENAME -c "$HERE/mocks.c" -o "$OUT/mocks.o"
$CC $FLAGS $RENAME -c "$HERE/hostplat.c" -o "$OUT/hostplat.o"
$CC $FLAGS $RENAME -c "$OUT/netlink.c" -o "$OUT/netlink.o"
$CC -std=gnu99 -O1 -g -c "$HERE/tapside.c" -o "$OUT/tapside.o"
for f in "$S/net.c" "$S"/rtlnet/*.c "$S"/rtlnet/lwip/core/*.c "$S"/rtlnet/lwip/ipv4/*.c "$S"/rtlnet/lwip/netif/*.c \
	"$S/slippi_online/so_socket.c" "$S/slippi_online/so_tcp.c" "$S/slippi_online/so_alloc.c" "$S/slippi_online/so_util.c"; do
	o="$OUT/$(echo "$f" | md5sum | cut -c1-8)_$(basename "$f" .c).o"
	$CC $FLAGS $RENAME -c "$f" -o "$o"
done
$CC -o "$OUT/kernel_net_test" "$OUT"/*.o -lpthread
for chip in rtl ax ax772d rtl8156 bad; do
	MOCK_CHIP=$chip QUIET=${QUIET:-} timeout 180 qemu-ppc -L /usr/powerpc-linux-gnu "$OUT/kernel_net_test"
done

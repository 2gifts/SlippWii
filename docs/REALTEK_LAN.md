# Realtek USB LAN adapters

IOS's network stack only drives ASIX AX88772 adapters (the Nintendo RVL-015, the Apple A1277 after
its change). This branch also lets SlippWii play online over the common Realtek ones: **RTL8152**,
**RTL8153** and **RTL8153B** (USB IDs in `Nintendont/loader/source/rtlnet/rtl815x_core.inc`,
`rtl_ids[]`). Without such an adapter, nothing changes: the paths below never run.

## How

| Where | What |
|---|---|
| `common/include/RtlNet.h` | The handoff between loader and kernel, and the memory both use |
| `loader/source/rtlnet/` | After the IOS reload, just before the devices close: finds the adapter on `/dev/usb/ven`, programs the chip (the driver is FreeBSD's `if_ure`, ported), copies the kernel's network code to `0x92B70000` and writes the handoff at `0x932C3000` |
| `kernel/rtlnet/` | The adapter's runtime (a bulk-IN receive thread, bulk-OUT sends, the PHY's link state), lwIP 2.2.0 (IPv4, UDP, TCP, DHCP, DNS), and IOS's socket requests answered on them (`rtlk_sock.c`) |
| `kernel/net.c` | `rtlnet_present()` checks the handoff and the copied code; `NCDInit` then leaves IOS's network alone (`top_fd` is `RTLNET_TOP_FD`), and `NetIoctl` / `NetIoctlv` send `top_fd`'s requests to `kernel/rtlnet` |
| `so_socket.c`, `so_tcp.c` | Their IOS calls on `top_fd` go through `NetIoctl` / `NetIoctlv` |
| `so_platform.c` | `so_net_link` says wired while the adapter carries the network |
| `SlippiMemory.c` | The replay ring is 256 KB smaller, only with such an adapter: lwIP's heap (`0x12DC0000`) |
| `usbstorage.c` | The USB drive's hotplug code leaves the adapter alone, as it does the ASIX one |

Memory: the kernel's code region had 2 KB left, so `kernel/rtlnet` is linked into a region of its
own (`kernel.ld`, `.rtlnet`, 64 KB at `0x12B70000`, between the disc cache's top and the Triforce DIMM
region; nothing else uses it), built as Thumb at `-Os` (43 KB), and kept out of `kernel.bin`: the
Makefile writes it to `loader/data/rtlnet_code.bin`, which the loader embeds. The hooks above cost
the code region 552 bytes (`net.o` is built at `-Os` to make that room).

Threads: the receive thread (0x58) hands each frame to lwIP at once; lwIP's timers and the link run on
a thread of their own (0x48). Every lwIP call is made with one lock held; a socket request that waits
(a blocking `recvfrom`, `accept`, a full TCP send window) releases it.

## Tested

- **On a Wii inside SlippWii (2026-12-04)**: a Wii with only the Homebrew Channel, the game on SD,
  an RTL815x adapter in a USB port (100 Mbps full duplex to the router). The adapter's link and
  a DHCP address arrive within 1.5 s of the online client starting; matchmaking (TLS to
  `matchmaking.slippi.gg`) connects in about 25 ms plus the TLS handshake; the connection to the
  opponent is made through the router's NAT (`NAT cone`); several unranked games were played
  against PC players with no disconnects. Not yet measured with `docs/TESTING.md`'s A/B: rollbacks,
  slow frames and the input delay against `main` over the ASIX adapter.
- On a PC, `kernel/rtlnet`, lwIP and SlippWii's own `net.c`, `so_socket.c` and `so_tcp.c`, built for
  big-endian PowerPC and run under qemu-ppc against a simulated adapter on a TAP device, with Linux
  and dnsmasq on the other side: DHCP, DNS, a 70 KB TCP echo (`so_tcp`), 200 datagrams through
  `so_socket` with none lost, a TCP server with `poll` and `accept` (console mirroring's), a LAN
  broadcast, a refused connection, and the cable out and back in.
- The loader's driver: the same code also runs as a standalone test app (an HTTP status page on
  the Wii); its chip programming is checked against a simulated chip.
- Stack depth (gcc `-fcallgraph-info=su`, with lwIP's function-pointer calls added by hand): a
  `sendto` through lwIP to the USB write needs about 720 bytes, so `so_socket`'s sender threads
  (2 KB each) have room. `SlippiNetworkBroadcast`'s thread has 1 KB and needs about 850 for its
  `sendto`: enough, but the tightest stack on this path.

## Reproducing it

1. Build: `tools/build.sh` as for any SlippWii build (this branch adds no tools or packages).
   The kernel's Makefile also writes `loader/data/rtlnet_code.bin`, which the loader embeds.
2. The SD card needs **SlippWii 1.8.3's own card files** (Slippi 3.7.0's `netplay.gct`, `files/`
   and `patches/`). See *Found along the way* below: a card still holding an older release's
   files plays every online game for one frame.
3. Plug the Realtek adapter into either USB port, cable to the router, start SlippWii. The Wii's
   own connection settings aren't used: the adapter gets its address by DHCP.
4. Diagnostic Log on: `SD:/slippwii/logs` has `rtlnet:` lines (the adapter's IDs, chip and
   version, link, address; after 5 s and every 60 s its frame counts and USB errors).

## Found along the way: a card with an older release's files

The first games on the Wii above ended at frame 1 with *the connection to every opponent ended
in the middle of the game*. It was not the network. The card still had SlippWii's files from a
release before 1.7.0: Slippi 3.6.4's `netplay.gct` (57,576 bytes; 3.7.0's is 58,944) and the
3.6.4 menu files. That code sends 26-byte `0xB0` (online inputs) requests, and the 1.8.3 kernel,
which speaks 3.7.0, reads `p[TXB_IS_LEAVING]` (byte 27) past the end of the request. That byte was
not 0, so the kernel logged *the player leaves the game at frame 1* and ended the game. Putting
1.8.3's card files on the card fixed it.

Two small changes would make this obvious to the next player it happens to (not in this branch):
- The loader knows which Slippi version it was built for, so it could check `netplay.gct`'s size
  and CRC against that version's (or `patches/manifest.txt`'s first line could name the version)
  and say *"the card has an older SlippWii's files: put this release's zip on the card"*.
- `so_exi.c` could compare a `0xB0` request's length with the layout it speaks, and log and refuse
  a mismatch instead of reading past the end.

## Choosing the driver for other adapters

The loader already finds the adapter by itself: it walks `/dev/usb/ven` for a VID/PID in
`rtl_ids[]`, and an adapter it doesn't know leaves everything to IOS as before (so the ASIX
adapters IOS drives keep working unchanged). Growing that into support for most USB adapters:

1. **One detector, several drivers (recommended).** A table of drivers in the loader, each with a
   `match` (VID/PID list, or USB class), a `configure` (the chip programming, run in the loader as
   `rtl_configure` is now) and the kernel half it needs. The loader picks the first match and
   records which in the handoff (`RtlNetHandoff.chip` is already there; a `driver` field would
   join it), and the log says which one ran. Only the kernel side differs per chip, and it is
   small: framing on the bulk pipes (Realtek's 24-byte RX and 8-byte TX descriptors here),
   reading the link, the receive buffer size. lwIP and `rtlk_sock.c` stay shared. Either all kernel
   halves are linked into the 64 KB `.rtlnet` region (it has about 20 KB free), or the loader embeds
   one blob per driver and copies only the matching one, which keeps the region's size whatever
   the number of drivers.
2. **A class driver as the universal fallback.** Many adapters also offer a standard
   configuration: CDC-ECM (class 02, subclass 06) or CDC-NCM (02/0D). The RTL8153 and RTL8156
   have one, as do some newer ASIX chips and many USB-C docks. A CDC-ECM/NCM driver would
   cover adapters nobody has tested, chosen when no vendor driver matches. It needs the loader to
   select that USB configuration (and to check that IOS 58's `/dev/usb/ven` lets it), and NCM's
   framing (NTH/NDP headers) in the kernel half. Vendor drivers stay first because a chip's CDC mode can be
   slower, or not the configuration it starts in.
3. **Which chips next**, by how common they are in cheap adapters: ASIX AX88179/AX88178A (most
   gigabit adapters that aren't Realtek), RTL8156/8156B (2.5 GbE, common in USB-C docks), then
   Microchip LAN7800 and Davicom DM9601 if anyone asks. Linux's and FreeBSD's drivers
   (`ax88179_178a`, `if_axge`, `r8152`, `if_ure`) give the register sequences; FreeBSD's are BSD
   licensed, as `if_ure` was for this one.

Separate builds per chipset would also work, but a player would have to know which chip their
adapter has, and the release would grow by a build each time. Detection costs nothing at runtime,
since it runs once in the loader.

## Not handled yet

- An adapter in its CDC (ECM/NCM) configuration rather than Realtek's own.
- RTL8156 (2.5 GbE) and other chips.
- The adapter unplugged and plugged back in while SlippWii runs (its IOS device id may change).
- *Check for Updates* and Lucky Stats in the loader still use IOS's network (Wi-Fi or ASIX).

# USB LAN adapters: Realtek and ASIX gigabit

IOS's network stack only drives ASIX AX88772 adapters (the Nintendo RVL-015, the Apple A1277 after
its change). This branch also lets SlippWii play online over the two chip families most other USB
adapters are built on. The loader detects which one is plugged in and picks its driver by itself:

| Driver | Chips | Adapters (USB IDs) | On a Wii |
|---|---|---|---|
| Realtek (FreeBSD's `if_ure`) | RTL8152, RTL8153, RTL8153B | Realtek's own and those built on them (TP-Link UE300, Lenovo, Microsoft Surface, Samsung, NVIDIA, D-Link DUB-E1312, Linksys USB3GIGV1, Elecom): `rtl_ids[]` in `loader/source/rtlnet/rtl815x_core.inc` | Played online, no disconnects |
| ASIX (FreeBSD's `if_axge`) | AX88178A, AX88179, AX88179A | ASIX's own and those built on them (Belkin B2B128, D-Link DUB-1312, Lenovo, Sitecom LN-032, Samsung, Toshiba, Cypress GX3, MCT, Allied Telesis AT-UMC200/2000): `ax_ids[]` in `loader/source/rtlnet/ax88179.c` | **Not yet**: tested in simulation only |

An adapter IOS drives (the AX88772, `0b95:7720` and its relatives) is in neither table and stays
IOS's. Without one of these adapters, nothing changes: the paths below never run. (The code keeps
the name `rtlnet` from the first driver.)

## How

| Where | What |
|---|---|
| `common/include/RtlNet.h` | The handoff between loader and kernel (which driver, the adapter's device id, endpoints, MAC address), and the memory both use |
| `loader/source/rtlnet/rtlnet_loader.c` | After the IOS reload, just before the devices close: the detection (below), copies the kernel's network code to `0x92B70000` and writes the handoff at `0x932C3000` |
| `loader/source/rtlnet/rtl815x_core.inc`, `ax88179.c` | Each driver's loader half: its USB IDs, finding the endpoints, powering the chip up, programming the MAC, the RX filter and the PHY |
| `kernel/rtlnet/rtlk.c` | The runtime every driver shares: a bulk-IN receive thread, bulk-OUT sends, a timer thread for lwIP and the link; lwIP 2.2.0 (IPv4, UDP, TCP, DHCP, DNS) |
| `kernel/rtlnet/rtlk_drv.h`, `drv_rtl815x.c`, `drv_ax88179.c` | Each driver's kernel half (`RtlkDriver`): reading the link, finding the frames in a received transfer, the header before a frame to send |
| `kernel/rtlnet/rtlk_sock.c` | IOS's socket requests (`/dev/net/ip/top`) answered with lwIP |
| `kernel/net.c` | `rtlnet_present()` checks the handoff (a driver this kernel has) and the copied code; `NCDInit` then leaves IOS's network alone (`top_fd` is `RTLNET_TOP_FD`), and `NetIoctl` / `NetIoctlv` send `top_fd`'s requests to `kernel/rtlnet` |
| `so_socket.c`, `so_tcp.c` | Their IOS calls on `top_fd` go through `NetIoctl` / `NetIoctlv` |
| `so_platform.c` | `so_net_link` says wired while the adapter carries the network |
| `SlippiMemory.c` | The replay ring is 256 KB smaller, only with such an adapter: lwIP's heap (`0x12DC0000`) |
| `usbstorage.c` | The USB drive's hotplug code leaves the adapter alone, as it does the ASIX AX88772 |

### Detection

The loader lists the USB devices (waiting up to a second for them to appear after the IOS reload,
or 0.3 s when the list has devices but none a driver knows) and offers each device's IDs to every
driver's table. The first device a driver knows is opened and set up by that driver; if the set-up
fails (the chip doesn't answer, no vendor-mode interface), the device is closed again and the next
known device is tried. The handoff names the driver, and the kernel uses that driver's runtime.
The serial log (`rtlnet:` lines) says which devices were seen and which driver ran; the kernel's
log (`SD:/slippwii/logs`, Diagnostic Log on) names the driver and the chip.

### The ASIX driver

Ported from FreeBSD's `if_axge` (BSD licence, Kevin Lo). What the loader does, in order (it is
also the order `tools/rtlnet_tests/loader` checks): power the PHY up and select the clocks
(`axge_chip_init`); for an AX88179A (bcdDevice 2.00 or more), select the firmware mode with the
AX88179's frame layout; read the MAC address; stop receiving; set the address, the pause
thresholds, no checksum offload, the RX filter (ours, broadcast, all multicast; no `RCR_IPE`, so no
padding before frames), no wake-up; a default RX aggregation (if_axge's first entry, as Linux's
driver also sets at reset); the default medium; and the PHY's advertisement (10/100/1000, both
pause bits) with autonegotiation restarted. Different from if_axge: no USB SET_CONFIGURATION before
the power-up (as Linux's driver), no checksum offload (lwIP checks and makes its own), and the PHY
programmed directly rather than through FreeBSD's mii layer.

The kernel's half (`drv_ax88179.c`): the link from the PHY's registers (link and autonegotiation
complete in BMSR; speed, duplex and pause resolved from the advertisements as IEEE 802.3 clauses
28 and 40 say). When a link comes up it writes the medium (speed, duplex, flow control) and the RX
aggregation for that speed and the USB speed, as `axge_miibus_statchg` does. Received transfers
are parsed as `axge_rx_frame` does (frames, then a header per frame, then the count and where the
headers start; newer firmware's dummy headers skipped; frames with CRC or drop flags counted as
errors). A frame to send follows an 8-byte header (its length, then 0). The receive buffer is
32 KB: the largest aggregate the kernel sets is 26 KB (100 Mbps).

### Adding a driver

1. The loader half, in `loader/source/rtlnet/`: a USB ID check, and a set-up that opens the device
   found, finds its bulk endpoints, programs the chip and reads its MAC address (`ax88179.c` is
   the pattern). Add an entry to `drivers[]` in `rtlnet_loader.c` that fills in the handoff.
2. A number for it in `RtlNet.h` (`RTLNET_DRIVER_*`), and the range check in `rtlnet_present()`.
3. The kernel half, `kernel/rtlnet/drv_<name>.c`: an `RtlkDriver` (link, receive, send header;
   `rtlk_drv.h` says what each must do), chosen by its number in `rtlk_start()`.
4. Tests: a chip model in `tools/rtlnet_tests/loader/ldtest.c` with the register sequence the
   driver must make, and the framing in `tools/rtlnet_tests/kernel` (`drvtest.c`, `mocks.c`).

Memory: the kernel's code region had 2 KB left, so `kernel/rtlnet` is linked into a region of its
own (`kernel.ld`, `.rtlnet`, 64 KB at `0x12B70000`, between the disc cache's top and the Triforce DIMM
region; nothing else uses it), built as Thumb at `-Os`, and kept out of `kernel.bin`: the Makefile
writes it to `loader/data/rtlnet_code.bin`, which the loader embeds. With both drivers it is
43.5 KB, leaving 20.5 KB for more drivers. The hooks in the main kernel are small:
with them its code region keeps 3,436 bytes free (`net.o` is built at `-Os` to make that room;
devkitARM r66).

Threads: the receive thread (0x58) hands each frame to lwIP at once; lwIP's timers and the link run on
a thread of their own (0x48). Every lwIP call is made with one lock held; a socket request that waits
(a blocking `recvfrom`, `accept`, a full TCP send window) releases it.

## Tested

- **On a Wii inside SlippWii (2026-12-04), the Realtek driver**: a Wii with only the Homebrew
  Channel, the game on SD, an RTL815x adapter in a USB port (100 Mbps full duplex to the router).
  The adapter's link and a DHCP address arrive within 1.5 s of the online client starting;
  matchmaking (TLS to `matchmaking.slippi.gg`) connects in about 25 ms plus the TLS handshake; the
  connection to the opponent is made through the router's NAT (`NAT cone`); several unranked games
  were played against PC players with no disconnects. That was the single-driver version; the
  driver table changes nothing for a Realtek adapter (the loader test below checks every USB request
  and the handoff are the same as that version's). Not yet measured with `docs/TESTING.md`'s A/B:
  rollbacks, slow frames and the input delay against `main` over the ASIX AX88772.
- **The ASIX driver has not run on a Wii yet.** Everything below is simulation.
- `tools/rtlnet_tests/loader/run.sh` (qemu-ppc, no root): the loader's detection and both drivers
  against simulated chips and a simulated USB bus. The ASIX driver's register sequence, request by
  request, for the AX88179, the AX88179A (its firmware mode), the AX88178A and byte-swapped
  descriptors; every ASIX ID in the table; an AX88772 left to IOS; no devices, or only others; an
  adapter that doesn't answer followed by one that does (the second is used, the first closed);
  both families plugged in (the first is used, the other untouched); an adapter in a CDC
  configuration (configuration 1 selected); a chip without a MAC address. With `OLD_REF` set to the
  single-driver version: a Realtek adapter gets exactly the same 139 USB requests and handoff.
- `tools/rtlnet_tests/kernel/run_drivers.sh` (qemu-ppc, no root): both drivers' kernel halves.
  ASIX receive with older and newer firmware layouts, CRC and drop flags, runts, a count, an offset
  or a length past the end, a full 26 KB aggregate; the ASIX link at every speed and duplex, with
  and without pause, on USB 1.1, 2 and 3, a partner without autonegotiation, a USB error then a
  retry; both send headers; Realtek receive.
- `tools/rtlnet_tests/kernel/run.sh` (root, a TAP device): `kernel/rtlnet`, lwIP and SlippWii's own
  `net.c`, `so_socket.c` and `so_tcp.c`, built for big-endian PowerPC and run under qemu-ppc against
  a simulated adapter, with Linux and dnsmasq on the other side; once with each driver's framing:
  DHCP, DNS, a 70 KB TCP echo (`so_tcp`), 200 datagrams through `so_socket` with none lost, 50
  ping-pongs, a TCP server with `poll` and `accept` (console mirroring's), a LAN broadcast, a refused
  connection, the cable out and back in (for ASIX, the medium and aggregation reprogrammed for the
  new link's speed); and a handoff naming a driver the kernel lacks, refused.
- Stack depth (gcc `-fcallgraph-info=su`, with lwIP's function-pointer calls added by hand): a
  `sendto` through lwIP to the USB write needs about 720 bytes, so `so_socket`'s sender threads
  (2 KB each) have room. `SlippiNetworkBroadcast`'s thread has 1 KB and needs about 850 for its
  `sendto`: enough, but the tightest stack on this path. The ASIX link check runs on the timer
  thread (4 KB) and adds about 90 bytes before its USB request.

## Reproducing it

1. Build: `tools/build.sh` as for any SlippWii build (this branch adds no tools or packages).
   The kernel's Makefile also writes `loader/data/rtlnet_code.bin`, which the loader embeds.
2. The SD card needs **SlippWii 1.8.3's own card files** (Slippi 3.7.0's `netplay.gct`, `files/`
   and `patches/`). See *Found along the way* below: a card still holding an older release's
   files plays every online game for one frame.
3. Plug the adapter into either USB port, cable to the router, start SlippWii. The Wii's own
   connection settings aren't used: the adapter gets its address by DHCP.
4. Diagnostic Log on: `SD:/slippwii/logs` has `rtlnet:` lines (the driver, the adapter's IDs, chip
   and version, link, address; after 5 s and every 60 s its frame counts and USB errors).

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

## Not handled yet

- The ASIX driver on a Wii: someone with an AX88179 adapter needs to play a few games with
  Diagnostic Log on.
- A class driver for adapters no vendor driver knows: CDC-ECM (class 02, subclass 06) or CDC-NCM
  (02/0D), which many newer chips and USB-C docks also offer. It needs the loader to select that USB
  configuration (and IOS 58's `/dev/usb/ven` to allow it) and NCM's framing (NTH/NDP headers) in the
  kernel half. Vendor drivers would stay first: a chip's CDC mode can be slower, or not the one it
  starts in.
- RTL8156 / RTL8156B (2.5 GbE, common in USB-C docks) and other chips (Microchip LAN7800,
  Davicom DM9601) if anyone asks.
- The adapter unplugged and plugged back in while SlippWii runs (its IOS device id may change).
- *Check for Updates* and Lucky Stats in the loader still use IOS's network (Wi-Fi or the AX88772).

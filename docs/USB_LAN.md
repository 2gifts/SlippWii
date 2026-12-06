# USB LAN adapters: Realtek and ASIX

IOS's network stack only drives ASIX AX88772 adapters (the Nintendo RVL-015, the Apple A1277 after
its change). This branch also lets SlippWii play online over the two chip families most other USB
adapters are built on. The loader detects which one is plugged in and picks its driver by itself:

| Driver | Chips | Adapters (USB IDs) | On a Wii |
|---|---|---|---|
| Realtek (FreeBSD's `if_ure`) | RTL8152 (and its version 0x4800), RTL8153, RTL8153B | Realtek's own and those built on them (TP-Link UE300 and UE200, Cable Matters 202013, Lenovo, Microsoft Surface, Samsung, NVIDIA, D-Link DUB-E1312, Linksys USB3GIGV1, Elecom): `rtl_ids[]` in `loader/source/rtlnet/rtl815x_core.inc` | Played online (an RTL8152, 100 Mbps), no disconnects |
| Realtek, 2.5 GbE | RTL8156, RTL8156B | `0bda:8156` (most USB-A 2.5G adapters: Cable Matters 202485, Sabrent, RIITOP; USB-C ones too) | **Not yet**: simulation only |
| Realtek, as an RTL8152 | CoreChips SR9900 | `0fe6:9900` (cheap no-name 10/100 dongles); one that shows up as its driver CD (`0fe6:9910`) is switched to its network mode first | **Not yet**: simulation only |
| ASIX (FreeBSD's `if_axge`) | AX88178A, AX88179, AX88179A/B | ASIX's own and those built on them (Amazon Basics, TP-Link UE306, UGREEN 20256, Plugable USB3-E1000, Belkin B2B128, D-Link DUB-1312, Lenovo, Sitecom LN-032, Samsung, Toshiba, Cypress GX3, MCT, Allied Telesis AT-UMC200/2000): `ax_ids[]` in `loader/source/rtlnet/ax88179.c` | **Not yet**: simulation only |
| ASIX, native mode (Linux's AX88179A-family driver) | AX88772D, AX88772E | `0b95:1790` with bcdDevice 3.00 (UGREEN's 10/100 adapter, sold "not for Wii") | **Not yet**: simulation only |

Two gigabit adapters (their chips weren't recorded: each is a Realtek RTL8153/8153B or an ASIX
AX88179/179A/B, the only gigabit chips the loader takes) also play online on a Wii, since the
reads were cut to 16 KB ("16 KB reads", below); before, they passed DHCP but lost most of what they
received.

An adapter IOS drives (the AX88772/AX88772B, `0b95:7720` / `0b95:772b`: Plugable USB2-E100, the
older UGREEN and Nintendo 10/100 adapters) is in no table and stays IOS's. Without one of these adapters, nothing changes: the paths below never run. (The code keeps
the name `rtlnet` from the first driver.)

## How

| Where | What |
|---|---|
| `common/include/RtlNet.h` | The handoff between loader and kernel (which driver, the adapter's device id, endpoints, MAC address), and the memory both use |
| `loader/source/rtlnet/rtlnet_loader.c` | After the IOS reload, just before the devices close: the detection (below, with the SR9900's CD-mode switch), copies the kernel's network code to `0x92B70000` and writes the handoff at `0x932C3000` |
| `loader/source/rtlnet/rtl815x_core.inc`, `ax88179.c` | Each driver's loader half: its USB IDs, finding the endpoints, powering the chip up, programming the MAC, the RX filter and the PHY |
| `kernel/rtlnet/rtlk.c` | The runtime every driver shares: a bulk-IN receive thread, bulk-OUT sends, a timer thread for lwIP and the link; lwIP 2.2.0 (IPv4, UDP, TCP, DHCP, DNS) |
| `kernel/rtlnet/rtlk_drv.h`, `drv_rtl815x.c`, `drv_ax88179.c` | Each driver's kernel half (`RtlkDriver`): reading the link (and setting the chip up for it), finding the frames in a received transfer, the header and padding of a frame to send. Four entries: RTL815x, RTL8156 (the same framing, its own link), AX88179, AX88179A-family native (the AX88772D/E) |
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

A second round looks through the devices again (waiting up to 5 s for an adapter to appear) in
two cases: the SR9900 switch ran (below), or an adapter that failed to set up has left the bus
(some chips reset themselves when their configuration is selected, and come back as a new
device).
The serial log (`rtlnet:` lines) says which devices were seen and which driver ran; the kernel's
log (`SD:/slippwii/logs`, Diagnostic Log on) names the driver and the chip on the link-up line and
with every minute's counts, and shows the first received transfer a driver found an error in (its
length, first 24 and last 16 bytes).

### 16 KB reads

Every bulk-IN read is 16 KB at most (`RTLK_RX_XFER_MAX` in `kernel/rtlnet/lwipopts.h`,
`RTL_RX_XFER_MAX` in the loader's Realtek code), and every chip's RX aggregation is set to fit it.
FreeBSD and Linux read 20 to 48 KB at a time. On the Wii, with two gigabit adapters (32 KB reads),
nearly every received transfer had an error, while an RTL8152 (16 KB reads, as FreeBSD sets) worked:
one adapter got a DHCP address but lost most of the rest (the TLS handshake to matchmaking took 10
to 15 s or failed, DNS answers went missing), the other got no DHCP answer at all. The explanation
that fits both: IOS's `/dev/usb/ven` doesn't end a read over 16 KB at the device's short packet (as
Linux's usbfs once split such reads into 16 KB parts), so the next transfer lands 16 KB into the
buffer and is lost with the read. A Realtek aggregate (a header before each frame) still gives its
first frames; an ASIX aggregate (its header is its last 4 bytes) gives nothing. With 16 KB reads
both adapters play online. SlippWii's own USB storage code never reads more than 16 KB
either. What it costs: more reads per second at gigabit rates, which Slippi's few hundred packets a
second don't come near. The test mocks fail any read over 16 KB.

### The ASIX driver

Ported from FreeBSD's `if_axge` (BSD licence, Kevin Lo). What the loader does, in order (it is
also the order `tools/rtlnet_tests/loader` checks): power the PHY up and select the clocks
(`axge_chip_init`); for an AX88179A (bcdDevice 2.00 or more), select the firmware mode with the
AX88179's frame layout; read the MAC address; stop receiving; set the address, the pause
thresholds, no checksum offload, the RX filter (ours, broadcast, all multicast; no `RCR_IPE`, so no
padding before frames), no wake-up; a default RX aggregation (if_axge's first entry, as Linux's
driver also sets at reset, its size cut to fit 16 KB reads); the default medium; and the PHY's advertisement (10/100/1000, both
pause bits) with autonegotiation restarted. Different from if_axge: no USB SET_CONFIGURATION before
the power-up (as Linux's driver), no checksum offload (lwIP checks and makes its own), and the PHY
programmed directly rather than through FreeBSD's mii layer.

The kernel's half (`drv_ax88179.c`): the link from the PHY's registers (link and autonegotiation
complete in BMSR; speed, duplex and pause resolved from the advertisements as IEEE 802.3 clauses
28 and 40 say). When a link comes up it writes the medium (speed, duplex, flow control) and the RX
aggregation for that speed and the USB speed, as `axge_miibus_statchg` does. Received transfers
are parsed as `axge_rx_frame` does (frames, then a header per frame, then the count and where the
headers start; newer firmware's dummy headers skipped; frames with CRC or drop flags counted as
errors). A frame to send follows an 8-byte header (its length, then 0). Every aggregation entry
has if_axge's timers and gap but a size of 0x0c, at most 14 KB (an aggregate is at most size + 2
KB: Linux reads `1024 * (size + 2)` bytes), so that an aggregate fits the 16 KB reads (below);
if_axge's sizes go up to 0x18, 26 KB.

### The AX88772D/E (native mode)

The AX88772D/E is a 10/100 chip built like the AX88179A: the same USB ID (`0b95:1790`, told apart
by bcdDevice 3.00), the same firmware. FreeBSD knows nothing of it; its driver here follows the
Linux driver for the AX88179A family ("ax88179_178a: Add support for AX88179A-based chips" by
Birger Koblitz, v21, in net-next's testing tree in December 2026; tested by its author with a
UGREEN CR110, an AX88772E, among others). That driver runs the family in its *native* firmware
mode, with a frame layout of its own, so the AX88772D gets a kernel runtime of its own
(`rtlk_drv_ax88179a`). The Linux code is GPL-2.0-or-later, as this project is.

The loader (`native_bind`, `native_reset` in `ax88179.c`, in Linux's order; the test checks it
request by request): the chip version and firmware (logged; their reads may fail), the native
firmware mode, the eFuse reloaded, the MAC address, the PHY powered; then the PHY powered again,
auto-detach, the MAC's bulk-out, DMA, VLAN and pause settings, the address, no checksum offload,
the RX filter (ours, broadcast, all multicast), the default medium (no gigabit mode), EEE off, and
the PHY's advertisement (10/100 and both pause bits; never 1000, which the AX88772D's PHY may
claim) with autonegotiation restarted. The AX88179A/B (bcdDevice 2.00) keeps FreeBSD's way (its
AX88179 frame layout), which FreeBSD and Linux's mainline driver both use.

The kernel's half: the link from the PHY as for the AX88179 (gigabit never read or resolved); when
a link comes up, `ax88179a_mac_link_up`'s programming in its order: receiving stopped, the pause
and CDC settings for 10 or 100 Mbps, the RX aggregation for the link and USB speed (Linux's
AX88772D table), the medium, receiving started, the MAC paths ready. A received transfer is the
frames, each padded to 8 bytes, then an 8-byte descriptor per frame, then an 8-byte header (the
count and where the descriptors start); every length and offset is checked as Linux's
`ax88179a_rx_fixup` does, and frames the chip marks dropped or not received OK are skipped. A frame
to send follows an 8-byte descriptor and is padded to 8 bytes, with 8 more (marked to drop) when
the transfer would be a whole number of packets.

### The RTL8156 / RTL8156B

FreeBSD's `if_ure` drives them with the RTL8153B's steps plus their own (chip versions 0x7020,
0x7030, 0x7400, 0x7410), and so does this port: the extra writes in the chip's init and reset, the
flow control and FIFO settings, the RX aggregation (sized to the 16 KB the reads use, below, not
if_ure's 48 KB), 2.5G added to the advertisement, and, when the link comes up, RX/TX on and
`MAC_PWR_CTRL4` set for 2.5G or not (`ure_link_state`; the kernel's RTL8156 entry does it). One
step comes from Linux's `r8156_init` instead: a PHY still in its external init gets two bits
cleared; if_ure means to do the same but its test uses `&` for `&&`, so it never runs there. The
frame layout is the RTL8153's. The test reads the whole request sequence against if_ure.

### The SR9900

Linux's `r8152` driver drives the CoreChips SR9900 (`0fe6:9900`) as an RTL8152 (a patch from June
2026 adds only its ID, reporting wire speed with no loss), so here it's one more ID in the Realtek
table; the chip's version register then picks the RTL8152 steps. Some SR9900s first show up as a
CD drive (`0fe6:9910`) with their Windows driver. Their maker's tool switches them with the vendor
SCSI command `E0h`; the loader sends that command in a USB mass storage command block to the CD's
bulk OUT endpoint, and looks for the adapter again. (The switch is from a description of the
Windows tool, not tested on a chip.) Also from Linux: an RTL8152 reporting version 0x4800, which
`r8152` treats exactly as 0x4c10, is taken as one.

### Adding a driver

1. The loader half, in `loader/source/rtlnet/`: a USB ID check, and a set-up that opens the device
   found, finds its bulk endpoints, programs the chip and reads its MAC address (`ax88179.c` is
   the pattern). Add an entry to `drivers[]` in `rtlnet_loader.c` that fills in the handoff.
2. A number for it in `RtlNet.h` (`RTLNET_DRIVER_*`; move `RTLNET_DRIVER_LAST`, which
   `rtlnet_present()` checks).
3. The kernel half, `kernel/rtlnet/drv_<name>.c`: an `RtlkDriver` (link, receive, send header and
   padding; `rtlk_drv.h` says what each must do), chosen by its number in `rtlk_start()`.
4. Tests: a chip model in `tools/rtlnet_tests/loader/ldtest.c` with the register sequence the
   driver must make, and the framing in `tools/rtlnet_tests/kernel` (`drvtest.c`, `mocks.c`).

Memory: the kernel's code region had 2 KB left, so `kernel/rtlnet` is linked into a region of its
own (`kernel.ld`, `.rtlnet`, 64 KB at `0x12B70000`, between the disc cache's top and the Triforce DIMM
region; nothing else uses it), built as Thumb at `-Os`, and kept out of `kernel.bin`: the Makefile
writes it to `loader/data/rtlnet_code.bin`, which the loader embeds. With all four entries it is
44.7 KB (45,728 bytes), leaving 19.3 KB for more drivers. The hooks in the main kernel are small:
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
- **The ASIX driver, the AX88772D/E's native mode, the RTL8156(B) and the SR9900 have not run on a
  Wii yet.** Everything below is simulation.
- `tools/rtlnet_tests/loader/run.sh` (qemu-ppc, no root): the loader's detection and both drivers
  against simulated chips and a simulated USB bus. The ASIX driver's register sequence, request by
  request, for the AX88179, the AX88179A (its firmware mode), the AX88178A and byte-swapped
  descriptors; every ASIX ID in the table; an AX88772 left to IOS; no devices, or only others; an
  adapter that doesn't answer followed by one that does (the second is used, the first closed);
  both families plugged in (the first is used, the other untouched); an adapter in a CDC
  configuration (configuration 1 selected); a chip without a MAC address. The AX88772D/E's native
  bring-up request by request in Linux's order, also when its firmware version can't be read; the
  RTL8156 (0x7020, 0x7030) and RTL8156B (0x7400, 0x7410): the handoff and the registers their own
  steps leave (the request sequence was read against if_ure); an RTL8152 with version 0x4800; the
  SR9900's ID; an SR9900 CD switched (the command block checked byte by byte) and the adapter that
  comes back set up, or never coming back (nothing, after the wait); an adapter that leaves the bus
  when its configuration is selected (set up when it's back). With `OLD_REF=54494b9` (the
  single-driver version): a Realtek adapter of each chip version that version knew (0x4c00 to
  0x6010) gets exactly the same USB requests and handoff as there.
- `tools/rtlnet_tests/kernel/run_drivers.sh` (qemu-ppc, no root): both drivers' kernel halves.
  ASIX receive with older and newer firmware layouts, CRC and drop flags, runts, a count, an offset
  or a length past the end, a 26 KB aggregate (more than the chip now makes); the ASIX link at every speed and duplex, with
  and without pause, on USB 1.1, 2 and 3, a partner without autonegotiation, a USB error then a
  retry; the send headers and padding; Realtek receive. The AX88772D's native receive (bad frames
  skipped; a count, an offset or a length that disagree; a 24 KB aggregate), its send header and
  padding for every frame length from 60 to 1536, and its link-up programming in Linux's order at
  each speed, duplex and USB speed (its gigabit registers never read); the RTL8156's link (2.5G and
  1000, the registers written, a USB error then a retry).
- `tools/rtlnet_tests/kernel/run.sh` (root, a TAP device; lwIP's own asserts are on in this build,
  `RTLK_LWIP_ASSERTS`, and any that fails fails the run): `kernel/rtlnet`, lwIP and SlippWii's own
  `net.c`, `so_socket.c` and `so_tcp.c`, built for big-endian PowerPC and run under qemu-ppc against
  a simulated adapter, with Linux and dnsmasq on the other side; once with each driver's framing:
  DHCP, DNS, a 70 KB TCP echo (`so_tcp`), 200 datagrams through `so_socket` with none lost, 50
  ping-pongs, a TCP server with `poll` and `accept` (console mirroring's), a LAN broadcast, a refused
  connection, the cable out and back in (for ASIX, the medium and aggregation reprogrammed for the
  new link's speed); with an AX88179, an RTL8153, an AX88772D in native mode (frames marked to drop
  in the aggregates; 100 Mbps, then 10) and an RTL8156 (2.5G, then 1000); and a handoff naming a
  driver the kernel lacks, refused.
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

- Which chips the two working gigabit adapters have (the kernel's log now names it), and the
  AX88772D/E, the RTL8156(B) and the SR9900 on a Wii: someone with each needs to play a few games
  with Diagnostic Log on.
- The AX88279 (2.5G, bcdDevice 4.00) is taken as an AX88179A, as FreeBSD does; untested anywhere.
  The RTL8156B's version 0x7420, the RTL8153C (0x6400) and the RTL8157/8159 aren't supported (no
  FreeBSD support to port).
- A class driver for adapters no vendor driver knows: CDC-ECM (class 02, subclass 06) or CDC-NCM
  (02/0D), which many newer chips and USB-C docks also offer. It needs the loader to select that USB
  configuration (and IOS 58's `/dev/usb/ven` to allow it) and NCM's framing (NTH/NDP headers) in the
  kernel half. Vendor drivers would stay first: a chip's CDC mode can be slower, or not the one it
  starts in.
- Other chips (Microchip LAN7800, Davicom DM9601) if anyone asks.
- The adapter unplugged and plugged back in while SlippWii runs (its IOS device id may change).
- *Check for Updates* and Lucky Stats in the loader still use IOS's network (Wi-Fi or the AX88772).

## Which adapters people buy

What the best-selling USB-A adapters on Amazon US (December 2026) are built on, as their makers or
users report: Amazon Basics USB 3.0 gigabit (AX88179), TP-Link UE306 (AX88179, or AX88179B in its
version 2), UGREEN USB 3.0 gigabit (AX88179), TP-Link UE300 (RTL8153), TP-Link UE200 (RTL8152B),
Cable Matters 202013 (RTL8153), Plugable USB3-E1000 (AX88179/AX88179B), UGREEN 10/100 (AX88772D;
the older one, AX88772, is IOS's), Plugable USB2-E100 (AX88772, IOS's), most USB-A 2.5G adapters
(RTL8156B). BENFEI's doesn't name its chip.

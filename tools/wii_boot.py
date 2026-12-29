"""Boot a Slippi Nintendont build on the Wii over the network, straight into
Melee: no SD card swap.

The Homebrew Channel accepts programs over TCP 4299 (the wiiload protocol)
while it is on screen. Nintendont takes its whole configuration as argv[1]
(a NIN_CFG, as USB Loader GX passes it); with the auto-boot bit set it skips
its menu and starts the game in that configuration.

    python tools/wii_boot.py                 # loader.dol from the last build
    python tools/wii_boot.py --wii-ip 192.168.1.50 --dol path/to/boot.dol
    python tools/wii_boot.py --menu          # the loader's menu, as from the SD card

The configuration starts from a copy of the SD card's /slippwii_nincfg.bin
(tools/wii_boot.py --save-cfg E: stores one in build/).
"""
import argparse
import os
import shutil
import socket
import struct
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DOL = ROOT / 'Nintendont/loader/loader.dol'
BASE_CFG = ROOT / 'build/nincfg-base.bin'
# Tests: the loader's launch argument that runs its check of the disc image unattended (no B to skip it, no A after
# an unknown image's notice: Nintendont/loader/source/slippwii.c), and how much longer a boot may be unheard while
# the loader checks an image whose check its card has not cached (every online boot): the MD5 alone took about 3.7
# minutes on lanes 2 and 4 (J1213-029), the SHA-1 now read with it adds to that (not yet measured); cached, nothing.
HASH_DISC_ARG = 'slippwii-hash-disc-then-boot'
DISC_HASH_S = 480
DEFAULT_WII = os.environ.get('SLIPPWII_WII_IP')  # or --wii-ip
WIILOAD_PORT = 4299
ARGV0 = b'sd:/apps/Slippi Nintendont C online test/boot.dol'

NIN_MAGIC = 0x01070CF6
NIN_VERSIONS = (0x0E, 0x0F)  # the loader brings an older one up to date
NIN_CFG_AUTO_BOOT = 1 << 10


def autoboot_cfg(base):
    """The NIN_CFG with the auto-boot bit set (the game path stays as is)."""
    magic, version, config = struct.unpack('>3I', base[:12])
    if magic != NIN_MAGIC or version not in NIN_VERSIONS:
        raise ValueError(f'not a Nintendont config we know (magic {magic:#x}, version {version:#x})')
    return base[:8] + struct.pack('>I', config | NIN_CFG_AUTO_BOOT) + base[12:]


def wiiload_packet(dol, args):
    """The wiiload 0.5 stream: header, zlib-compressed program, arguments."""
    packed = zlib.compress(dol, 6)
    header = b'HAXX' + bytes([0, 5]) + struct.pack('>H', len(args)) + struct.pack('>II', len(packed), len(dol))
    return header + packed + args


def check_dol_layout(dol):
    """Refuse to send a Nintendont loader DOL whose BSS lands on a proven boot-hang offset."""
    if len(dol) >= 0xE0:
        bss, size = struct.unpack_from('>II', dol, 0xD8)
        end = bss + size
        if (bss & 0x3FF) == 0x60 or (end & 0xFFF) == 0xB00:
            raise ValueError(
                f'refusing to boot unsafe loader DOL layout: BSS {bss:#x}+{size:#x} -> end {end:#x} '
                f'(end&0xFFF={end & 0xFFF:#x}; rebuild with tools/build.sh BSS guard)'
            )


def boot(wii_ip, dol_path, cfg_path, timeout=10, menu=False, first_arg=None):
    """Sends the loader to the Homebrew Channel. `first_arg`: a test's launch argument for the loader, before
    the settings (e.g. "slippwii-update-then-boot=...", Nintendont/loader/source/main.c)."""
    dol = Path(dol_path).read_bytes()
    check_dol_layout(dol)
    if menu:
        args = b'sd:/apps/SlippWii/boot.dol\0'  # no settings passed: the loader reads its own and shows its menu
    else:
        firsts = [first_arg] if isinstance(first_arg, str) else first_arg or []
        args = ARGV0 + b'\0' + b''.join(a.encode() + b'\0' for a in firsts) + autoboot_cfg(Path(cfg_path).read_bytes()) + b'\0'
    data = wiiload_packet(dol, args)
    with socket.create_connection((wii_ip, WIILOAD_PORT), timeout=timeout) as s:
        s.sendall(data)
    return len(dol)


def handed_over(wii_ip, timeout_s=15):
    """Did the Homebrew Channel start what it was sent? Its port closes when it does."""
    end = time.time() + timeout_s
    while time.time() < end:
        try:
            with socket.create_connection((wii_ip, WIILOAD_PORT), timeout=1.5):
                pass
        except OSError:
            return True
        time.sleep(1)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--wii-ip', default=DEFAULT_WII, help="the Wii's address (default: $SLIPPWII_WII_IP)")
    ap.add_argument('--dol', default=str(DEFAULT_DOL))
    ap.add_argument('--cfg', default=str(BASE_CFG), help='NIN_CFG to start from')
    ap.add_argument('--menu', action='store_true', help="open the loader's menu instead of starting Melee")
    ap.add_argument('--save-cfg', metavar='SD', help='copy SD:/slippwii_nincfg.bin to build/ and exit')
    args = ap.parse_args()
    if args.save_cfg:
        BASE_CFG.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Path(args.save_cfg.rstrip('\\/') + '/') / 'slippwii_nincfg.bin', BASE_CFG)
        print(f'saved {BASE_CFG}')
        return 0
    if not args.wii_ip:
        ap.error('--wii-ip is needed (or set SLIPPWII_WII_IP)')
    try:
        size = boot(args.wii_ip, args.dol, args.cfg, menu=args.menu)
    except OSError as e:
        print(f'could not reach the Homebrew Channel at {args.wii_ip}:{WIILOAD_PORT} ({e}).')
        print('Is the Wii on the Homebrew Channel screen, with its network icon lit?')
        return 1
    print(f'sent {Path(args.dol).name} ({size} bytes) to {args.wii_ip}: '
          + ("the menu should open" if args.menu else 'Melee should start') + ' in a few seconds')
    return 0


if __name__ == '__main__':
    sys.exit(main())

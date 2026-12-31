#!/usr/bin/env python3
"""Compares tools/fast_anim's code with the game's own, to the bit, on a PC.

    python tools/fast_anim/test/run.py --iso Melee.iso [--tracks N] [--random N]

The game's code and its fighters' animations are read from the disc image (NTSC 1.02); both versions run in
a small PowerPC interpreter (ppc_test.c). Needs the toolchain and a C compiler (CC, or pip install ziglang).
Nothing of the game is kept but in build/fast_anim.
"""
import argparse
import os
import random
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / 'build/fast_anim'
sys.path.insert(0, str(ROOT / 'tools'))
import pic_code  # noqa: E402

AT = 0x81000000  # where the new code goes for the test


def game(iso):
    """(the game's memory as loaded, {file name: (offset, size)})"""
    iso.seek(0)
    if iso.read(8) != b'GALE01\0\2':
        sys.exit('not an NTSC 1.02 disc image')
    iso.seek(0x420)
    dol, fst, fst_size = struct.unpack('>3I', iso.read(12))
    iso.seek(dol)
    h = iso.read(0x100)
    mem = bytearray(0x1000000)
    for i in range(18):
        at, to, size = (struct.unpack_from('>I', h, 4 * (i + 18 * k))[0] for k in range(3))
        if size:
            iso.seek(dol + at)
            mem[to - 0x80000000:to - 0x80000000 + size] = iso.read(size)
    iso.seek(fst)
    t = iso.read(fst_size)
    count = struct.unpack_from('>I', t, 8)[0]
    files = {}
    for i in range(1, count):
        kind, at, size = struct.unpack_from('>3I', t, 12 * i)
        if not kind >> 24:
            s = 12 * count + (kind & 0xFFFFFF)
            files[t[s:t.index(b'\0', s)].decode('ascii', 'replace')] = (at, size)
    return mem, files


def tracks(data):
    """The figure animations in a fighter's PlXxAJ.dat: HSD archives one after the other, each with one
    tree: its frames, how many tracks each joint has, the tracks."""
    at = 0
    while at + 0x20 <= len(data):
        size, body, relocs, public = struct.unpack_from('>4I', data, at)
        if not size or at + size > len(data) or body > size:
            break
        d = data[at + 0x20:at + 0x20 + body]
        if public:
            tree = struct.unpack_from('>I', data, at + 0x20 + body + 4 * relocs)[0]
            _, _, frames, nodes, track = struct.unpack_from('>IIfII', d, tree)
            n = 0
            while d[nodes] != 0xFF:
                n += d[nodes]
                nodes += 1
            for i in range(n):
                length, _, kind, value, slope, _, keys = struct.unpack_from('>HHBBBBI', d, track + 12 * i)
                assert keys + length <= len(d) and kind < 32, 'not a track'
                yield struct.pack('>IHBBI', length, min(int(frames), 300), value, slope, 0) + d[keys:keys + length]
        at = (at + size + 31) & ~31


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--iso', default=os.environ.get('SLIPPWII_ISO'), required=not os.environ.get('SLIPPWII_ISO'))
    ap.add_argument('--tracks', type=int, default=12000, help="how many of the fighters' tracks, picked at random (0: all)")
    ap.add_argument('--random', type=int, default=20000, help='how many tracks with random keys')
    args = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    with open(args.iso, 'rb') as iso:
        mem, files = game(iso)
        found = []
        for name, (at, size) in sorted(files.items()):
            if len(name) == 10 and name.startswith('Pl') and name.endswith('AJ.dat'):  # (PlXxDViWaitAJ.dat: another layout)
                iso.seek(at)
                found += tracks(iso.read(size))
    if args.tracks and len(found) > args.tracks:
        print(f'{len(found)} tracks on the disc, {args.tracks} of them picked')
        found = random.Random(1).sample(found, args.tracks)
    (OUT / 'mem.bin').write_bytes(mem)
    (OUT / 'tracks.bin').write_bytes(b''.join(found))
    code, syms = pic_code.build(HERE.parent / 'entry.s', [HERE.parent / 'fobj.c'], size=True)  # (as build_online_boot.py)
    (OUT / 'fobj.bin').write_bytes(code)
    frames = [0x10000 - (w & 0xFFFF) for w in struct.unpack(f'>{len(code) // 4}I', code) if w >> 16 == 0x9421]
    if frames != [168, 168]:
        sys.exit(f"the stack frames are {frames} bytes, not the game's 168: change FRAME in fobj.c")
    print(f'the new code: {len(code)} bytes')
    cc = os.environ.get('CC', '').split() or [sys.executable, '-m', 'ziglang', 'cc']
    exe = OUT / 'ppc_test.exe'
    subprocess.run([*cc, '-O2', '-ffp-contract=off', '-fno-sanitize=all', '-w',
                    '-I', ROOT / 'Nintendont/kernel/slippi_online/tests/shim', '-I', ROOT / 'Nintendont/kernel/slippi_online',
                    '-o', exe, HERE / 'ppc_test.c'], check=True)
    sys.exit(subprocess.run([exe, OUT / 'mem.bin', OUT / 'fobj.bin', f'{AT:x}', OUT / 'tracks.bin', str(args.random)]).returncode)


if __name__ == '__main__':
    main()

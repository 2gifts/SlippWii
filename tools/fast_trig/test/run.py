#!/usr/bin/env python3
"""Compares tools/fast_trig's sinf and cosf with the game's own, to the bit, on a PC.

    python tools/fast_trig/test/run.py --iso Melee.iso [--count N]

Both run in a small PowerPC interpreter (tools/ppc/interp.h): any bits, a joint's angles, small ones, and those
about every eighth of a turn. Needs the toolchain and a C compiler (CC, or pip install ziglang).
"""
import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / 'build/fast_trig'
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT / 'tools/fast_anim/test')]
from build_online_boot import assemble  # noqa: E402
from run import game  # noqa: E402  (tools/fast_anim/test/run.py)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--iso', default=os.environ.get('SLIPPWII_ISO'), required=not os.environ.get('SLIPPWII_ISO'))
    ap.add_argument('--count', type=int, default=40_000_000, help='how many angles')
    ap.add_argument('--source', type=Path, default=HERE.parent / 'trig.s')
    ap.add_argument('--out', type=Path, default=OUT)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    with open(args.iso, 'rb') as iso:
        (args.out / 'mem.bin').write_bytes(game(iso)[0])
    code = assemble(args.source)
    (args.out / 'trig.bin').write_bytes(code)
    print(f'the new code: {len(code)} bytes')
    cc = os.environ.get('CC', '').split() or [sys.executable, '-m', 'ziglang', 'cc']
    exe = args.out / 'trig_test.exe'
    subprocess.run([*cc, '-O2', '-ffp-contract=off', '-fno-sanitize=all', '-w', '-I', ROOT / 'Nintendont/kernel/slippi_online/tests/shim', '-I', ROOT / 'Nintendont/kernel/slippi_online',
                    '-o', exe, HERE / 'trig_test.c'], check=True)
    parts = max(1, (os.cpu_count() or 2) // 2)
    with ThreadPoolExecutor(parts) as pool:
        done = list(pool.map(lambda k: subprocess.run([exe, args.out / 'mem.bin', args.out / 'trig.bin', '81000000', str(k),
                                                       str(parts), str(args.count)], capture_output=True, text=True), range(parts)))
    bad = [r for r in done if r.returncode or not r.stdout.startswith('ok')]
    for r in bad[:3]:
        print(r.stdout.strip() or r.stderr.strip(), r.returncode)
    if bad:
        sys.exit('FAILED')
    print(f'ok: {sum(int(r.stdout.split()[1]) for r in done)} sines and cosines, the same to the bit')


if __name__ == '__main__':
    main()

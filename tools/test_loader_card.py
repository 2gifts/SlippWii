"""Runs the loader's check of Melee's memory card file (SlippWii_CheckCard in
Nintendont/loader/source/slippwii.c) on a PC, with files in a folder for the SD card: only a card of
another size than SlippWii's is asked about, and it is moved, never deleted or written over.

    python tools/test_loader_card.py [--cc gcc] [-v]
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

LOADER = Path(__file__).resolve().parents[1] / 'Nintendont/loader'
CARD = 'SLIPPWII.raw'
SIZE = 512 * 1024
# (name, the files before, the button, the exit code, the files after); a file is (size, its first byte)
CASES = [
    ('no card yet', {}, '', 0, {}),
    ("SlippWii's own", {CARD: (SIZE, 1)}, '', 0, {CARD: (SIZE, 1)}),
    ("Nintendont's, 251 blocks, A", {CARD: (4 * SIZE, 1)}, 'A', 0, {CARD + '.bak': (4 * SIZE, 1)}),
    ("Nintendont's, 251 blocks, B", {CARD: (4 * SIZE, 1)}, 'B', 3, {CARD: (4 * SIZE, 1)}),
    ('older ones moved before', {CARD: (4 * SIZE, 3), CARD + '.bak': (9, 1), CARD + '.bak2': (9, 2)}, 'A', 0,
     {CARD + '.bak': (9, 1), CARD + '.bak2': (9, 2), CARD + '.bak3': (4 * SIZE, 3)}),
    ('empty', {CARD: (0, 0)}, 'A', 0, {CARD + '.bak': (0, 0)}),
    ('cut short', {CARD: (SIZE - 1, 1)}, 'A', 0, {CARD + '.bak': (SIZE - 1, 1)}),
    ("GALE.raw is Nintendont's", {'GALE.raw': (4 * SIZE, 1)}, '', 0, {'GALE.raw': (4 * SIZE, 1)}),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--cc', default='gcc')
    ap.add_argument('-v', action='store_true', help='print every screen')
    args = ap.parse_args()
    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'card_host.exe'
        host, source = LOADER / 'tests/host', LOADER / 'source'
        subprocess.run([*args.cc.split(), '-Wall', '-Werror', '-O1', '-DSW_NO_MAIN', '-I', str(host / 'include'),
                        '-I', str(host), '-I', str(LOADER / 'include'), '-I', str(source), str(host / 'loader_stubs.c'),
                        str(host / 'card_main.c'), *(str(source / f) for f in (
                            'slippwii.c', 'accounts.c', 'storage.c', 'vcdiff.c', 'hsd_links.c', 'disc_check.c', 'md5.c',
                            'sha1.c')), '-o', str(exe)], check=True)
        for i, (name, before, button, code, after) in enumerate(CASES):
            saves = Path(tmp) / str(i) / 'saves'
            saves.mkdir(parents=True)
            for f, (size, first) in before.items():
                (saves / f).write_bytes(bytes([first]) * min(size, 1) + bytes(max(size - 1, 0)))
            res = subprocess.run([str(exe), 'sd:/saves/' + CARD], capture_output=True, text=True,
                                 env=dict(os.environ, SW_SD=str(saves.parent), SW_ANSWERS=button))
            if args.v:
                print(res.stdout)
            got = {f.name: (f.stat().st_size, (f.read_bytes() or b'\0')[0]) for f in saves.iterdir()}
            ok = res.returncode == code and got == after
            print(('ok   ' if ok else 'FAIL ') + name)
            if not ok:
                print(f'  exit {res.returncode}, files {got}\n{res.stdout}{res.stderr}')
                failures += 1
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

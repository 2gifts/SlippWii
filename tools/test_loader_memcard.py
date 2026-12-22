"""Runs the loader's RestoreMemCard (Nintendont/loader/source/MemCardRestore.c) on a PC, against a
fake SD card folder. The kernel saves the memory card as GALE.tmp, then renames GALE.raw to
GALE.bak and GALE.tmp to GALE.raw (kernel/GCNCard.c). Whichever step a power cut stops, the loader
must leave a complete card or none (it makes a blank one then), never throw away the player's save.
The loader's FatFS calls are stand-ins (Nintendont/loader/tests/host/).

    python tools/test_loader_memcard.py [--cc gcc]
"""
import argparse
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOADER = ROOT / 'Nintendont/loader'

OLD = b'the save before the last' * 100
NEW = b'the last save' * 100
HALF = b'half a save'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--cc', default='gcc')
    args = ap.parse_args()
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        exe = tmp / 'memcard_host.exe'
        host = LOADER / 'tests/host'
        subprocess.run([*shlex.split(args.cc), '-Wall', '-Werror', '-O1', '-std=gnu89', '-DSW_NO_MAIN',
                        '-I', str(host / 'include'), '-I', str(host), '-I', str(LOADER / 'include'),
                        str(host / 'loader_stubs.c'), str(host / 'memcard_main.c'),
                        str(LOADER / 'source/MemCardRestore.c'),
                        str(LOADER / 'source/accounts.c'), str(LOADER / 'source/storage.c'),  # (the stand-ins call into these)
                        '-o', str(exe)], check=True)
        cards = 0

        def run(files, card='GALE.raw', ok=True, **env):
            """A fake SD card with saves/ holding files (name -> bytes); RestoreMemCard on
            saves/<card>, which must return ok; what saves/ holds after."""
            nonlocal cards
            cards += 1
            sd = tmp / f'sd{cards}'
            saves = sd / 'saves'
            saves.mkdir(parents=True)
            for name, data in files.items():
                (saves / name).write_bytes(data)
            res = subprocess.run([str(exe), f'sd:/saves/{card}'], env=dict(os.environ, SW_SD=str(sd), **env),
                                 capture_output=True, text=True)
            if res.returncode != 0:
                raise AssertionError(f'exit {res.returncode}\n{res.stdout}{res.stderr}')
            if res.stdout.strip() != str(int(ok)):
                raise AssertionError(f'returned {res.stdout.strip()}, want {int(ok)}')
            return {p.name: p.read_bytes() for p in saves.iterdir()}

        def case(title, files, want, card='GALE.raw', **how):
            nonlocal failures
            try:
                got = run(files, card, **how)
                if got != want:
                    raise AssertionError(f'saves/ holds {sorted(got)}, want {sorted(want)}'
                                         + ('' if sorted(got) != sorted(want) else ' (a file with other bytes)'))
                print(f'ok   {title}')
            except AssertionError as e:
                failures += 1
                print(f'FAIL {title}: {e}')

        # The power cut at each step of a save, and the ordinary cases.
        case('a card, nothing else: left as it is', {'GALE.raw': NEW}, {'GALE.raw': NEW})
        case('a card and its previous save: both kept', {'GALE.raw': NEW, 'GALE.bak': OLD},
             {'GALE.raw': NEW, 'GALE.bak': OLD})
        case('cut while writing GALE.tmp: the half save goes, the card stays',
             {'GALE.raw': OLD, 'GALE.tmp': HALF}, {'GALE.raw': OLD})
        case('cut before the old GALE.bak was deleted: the half save goes, both cards stay',
             {'GALE.raw': OLD, 'GALE.bak': OLD, 'GALE.tmp': NEW}, {'GALE.raw': OLD, 'GALE.bak': OLD})
        case('cut between the two renames: GALE.bak is put back, the unfinished GALE.tmp goes',
             {'GALE.bak': OLD, 'GALE.tmp': NEW}, {'GALE.raw': OLD})
        case('GALE.raw taken away by the player: GALE.bak does not come back in its place',
             {'GALE.bak': OLD}, {'GALE.bak': OLD})
        case('no card at all: nothing made (GenerateMemCard makes a blank card)', {}, {})
        case('only a GALE.tmp: removed, no card made', {'GALE.tmp': HALF}, {})
        # A drive error: nothing is thrown away, and the loader stops rather than make a blank card.
        case('GALE.bak can not be put back: both files stay for the next start',
             {'GALE.bak': OLD, 'GALE.tmp': NEW}, {'GALE.bak': OLD, 'GALE.tmp': NEW}, ok=False, SW_RENAME_FAILS='1')
        case('GALE.tmp can not be read: both files stay for the next start',
             {'GALE.bak': OLD, 'GALE.tmp': NEW}, {'GALE.bak': OLD, 'GALE.tmp': NEW}, ok=False, SW_OPEN_FAILS='.tmp')
        # Another game's card, and Nintendont's shared cards, are left alone.
        case("another card's files are not touched", {'GALE.bak': OLD, 'GALE.tmp': HALF, 'GALJ.tmp': HALF, 'ninmem.raw': NEW},
             {'GALE.raw': OLD, 'GALJ.tmp': HALF, 'ninmem.raw': NEW})

    print('all passed' if not failures else f'{failures} failed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

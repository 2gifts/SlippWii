"""The pad record of a run: for every poll of every game, whether the game played the controller's
answer a console plays, and each poll where it did not.

    python tools/sweep/pad_record.py RUN_DIR_OR_LOG [...] [--all]

The run needs `--kernel test_pad_record=1` (so_suggest.h, SoPadRecord) and a real controller's
inputs in the game: `--hands-off` (the bot plays only the menus) or `--human`. With the bot's own
inputs every poll is "neither": the bot writes the game's pad after the controller was read.

A console asks the controller twice a refresh. The kernel takes both answers: the one at the game's
read, which a tournament console plays, and the one between two reads, 8.3 ms older. Each poll is
one of:

  same     the game's pad is the answer at its read;
  before   it is the answer between the reads instead: the game played the older answer, which is
           8.3 ms more input delay for that input (the fault 1.8.0 fixed, docs/INPUT_DELAY.md);
  neither  it is neither answer: not this controller's input, or a fault;
  unknown  the kernel has no sample of the answer at the read (a rollback ran over it).

An input that is the same in both answers counts as "same": only a change tells them apart, so
"before" counts changes that reached the game a poll late. The exit code is 1 when a game has a
"before" or a "neither" poll, so a batch script can stop on it.

The kernel logs the first 200 "before" and "neither" polls of a game (unknown ones are only counted):
  pad: FRAME KIND(+ or -: the answer between taken or not) | the answer's two words | the answer as a pad |
       the answer between | the game's pad
"""
import argparse
import re
import sys
from pathlib import Path

GAME = re.compile(r'exi: the game: mode (\d+), stage (\d+), teams \d+, delay (\d+)')
TOTAL = re.compile(r'game pad record: (\d+) polls: the answer at the read (\d+), the answer before (\d+), '
                   r'neither (\d+), not sampled (\d+)')
PAD = re.compile(r'pad: (-?\d+) ([sbou])([+-]) \| ([0-9a-f]{8}) ([0-9a-f]{8}) \| ([0-9a-f]{16}) \| ([0-9a-f]{16}) \| ([0-9a-f]{16})')
KINDS = {'b': 'before', 'o': 'neither', 'u': 'unknown'}
# The 8 input bytes the game sends (slippi-ssbm-asm's TriggerSendInput): buttons, the two sticks, the triggers
BUTTONS = [(0, 0x01, 'A'), (0, 0x02, 'B'), (0, 0x04, 'X'), (0, 0x08, 'Y'), (0, 0x10, 'Start'),
           (1, 0x01, 'Left'), (1, 0x02, 'Right'), (1, 0x04, 'Down'), (1, 0x08, 'Up'), (1, 0x10, 'Z'), (1, 0x20, 'R'),
           (1, 0x40, 'L')]
AXES = [(2, 'stick x'), (3, 'stick y'), (4, 'C x'), (5, 'C y'), (6, 'L'), (7, 'R')]


def log_of(path):
    path = Path(path)
    return path / 'wii.log' if path.is_dir() else path


def differs(a, b):
    """What differs between two pads, in words."""
    out = [name for i, bit, name in BUTTONS if (a[i] ^ b[i]) & bit]
    for i, name in AXES:
        if a[i] != b[i]:
            va, vb = (a[i], b[i]) if i >= 6 else (a[i] - 256 * (a[i] > 127), b[i] - 256 * (b[i] > 127))
            out.append(f'{name} {va}>{vb}')
    return ', '.join(out) or 'nothing'


def read(path):
    games, cur = [], None
    for line in log_of(path).read_text(errors='replace').splitlines():
        m = GAME.search(line)
        if m:
            cur = dict(stage=int(m.group(2)), delay=int(m.group(3)), lines=[], total=None)
            games.append(cur)
            continue
        if cur is None:
            continue
        m = PAD.search(line)
        if m:
            cur['lines'].append(dict(frame=int(m.group(1)), kind=m.group(2), sampled=m.group(3) == '+',
                                     words=(m.group(4), m.group(5)), answer=bytes.fromhex(m.group(6)),
                                     between=bytes.fromhex(m.group(7)), pad=bytes.fromhex(m.group(8))))
            continue
        m = TOTAL.search(line)
        if m:
            cur['total'] = tuple(int(g) for g in m.groups())
    return games


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('logs', nargs='+')
    ap.add_argument('--all', action='store_true', help='every poll the kernel logged, not the first 12 of a game')
    args = ap.parse_args()
    bad = recorded = 0
    for log in args.logs:
        run = Path(log).name if Path(log).is_dir() else Path(log).parent.name
        for n, g in enumerate(read(log), 1):
            if g['total'] is None:
                print(f'{run} game {n}: no pad record (a build without test_pad_record=1, a game without rollback, '
                      f'or one that did not end)')
                continue
            recorded += 1
            polls, same, before, other, unknown = g['total']
            verdict = 'ok' if not before and not other else "NOT the console's answer in every poll"
            print(f'{run} game {n} (stage {g["stage"]}, delay {g["delay"]}): {polls} polls: same {same}, before {before}, '
                  f'neither {other}, unknown {unknown}: {verdict}')
            if other > polls // 2:
                print("    most polls are neither answer: the bot's inputs, not a controller's (run with --hands-off)")
            elif before or other:
                bad += 1
            for x in g['lines'] if args.all else g['lines'][:12]:
                print(f'    frame {x["frame"]}: {KINDS[x["kind"]]}: the game had {x["pad"].hex()}, the answer at its read '
                      f'{x["answer"].hex()} ({x["words"][0]} {x["words"][1]}; differs in {differs(x["answer"], x["pad"])}), '
                      + (f'the answer between {x["between"].hex()}' if x['sampled'] else
                         'the answer between not sampled (so it may be that one)'))
            if len(g['lines']) >= 200:
                print('    (the kernel logs the first 200 of a game)')
    if not recorded:
        sys.exit('no "game pad record" line: was the run made with --kernel test_pad_record=1?')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()

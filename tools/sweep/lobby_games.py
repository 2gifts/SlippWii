"""The Wii's side of lobby.py runs, a line a game: what decides whether four players fit at 1:1 (docs/FOUR_PLAYERS.md).

    python tools/sweep/lobby_games.py RUN [RUN ...]

dl      the delay frames the game was played at
slow    polls over 20 ms apart: in all, and from frame 84 (players move)
late    pictures late while level (rb dir's overruns): each one frame shown twice and the next left out. `at`: their frames:loops,ms of work
step    the pad's read: 0 the console's, 1 a controller answer (8.3 ms) earlier from some frame on, to the end
behind  frames drawn a refresh behind
work    ms of a refresh's work with no frame run again / one / two (the engine's rb p), and refreshes over 16.7 ms
pages   a savestate's pages, ms to save, ms to load
PCs     the three PCs' mean rollback depth against the Wii, and among themselves (Slippi's rule, by the relay)
"""
import re
import sys
from pathlib import Path

RUNS = Path(__file__).resolve().parents[2] / 'build/sweep/runs'


def late_at(line):
    """rb la's words (rollback.c, T_LATE_AT): frame:loops,ms of work"""
    out = ''
    for w in re.findall(r'\b[0-9a-f]{5,8}\b', line.split('| earl')[0]):
        v = int(w, 16)
        out += f' {v >> 12}:{v >> 8 & 15},{(v & 255) * .128:.0f}'
    return out


def one(run):
    run = next((p for p in (Path(run), RUNS / run) if p.is_dir()), Path(run))
    report = (run / 'report.md').read_text('utf-8', 'replace') if (run / 'report.md').exists() else ''
    stages = [(m.group(2), int(m.group(4))) for m in re.finditer(r'^\| (\d+) \| ([^|]*?) \| ([^|]*) \| (\d*) ?\|', report, re.M) if m.group(4)]
    net = re.search(r'\(net ([^)]*)\)', report)
    first, others = [], []
    for m in re.finditer(r'^\| Dolphin \d \| (.*) \|$', report, re.M):
        cells = [c.strip() for c in m.group(1).split('|')]
        for j, c in enumerate(cells):
            v = re.match(r'([\d.]+), (\d+) of', c)
            if v:
                (first if j == 0 else others).append(float(v.group(1)))
    match = re.search(r'(\d+) replays compared[^:]*: (\d+) match', report)
    print(f'{run.name}  net {net.group(1) if net else "?"}  replays {match.group(2) + "/" + match.group(1) if match else "?"}'
          + (f'  PCs {sum(first) / len(first):.2f} against the Wii, {sum(others) / max(1, len(others)):.2f} among them' if first else '')
          + ('  FAILED ' + (run / 'failure.txt').read_text().strip()[:110] if (run / 'failure.txt').exists() else ''))
    log = (run / 'wii.log').read_text('utf-8', 'replace') if (run / 'wii.log').exists() else ''
    parts = re.split(r'^.*exi: this game (?=rolls back|waits)', log, flags=re.M)[1:]
    for i, g in enumerate(parts):
        def f(pat, default='-', group=1):
            m = re.search(pat, g)
            return m.group(group) if m else default
        over = re.search(r'game over: (\d+) frames in \d+ ms \((\d+) at.*?waited (\d+) frames', g)
        slow = [int(x) for line in re.findall(r'game slow polls \(frame:ms\):(.*)', g) for x in re.findall(r'(\d+):\d+', line)]
        dirs = re.search(r'dir (\d+)/(\d+)/(\d+)/(\d+)/(\d)(\d)', g)
        work = re.search(r'rb p (\d+)/(\d+)/(\d+) (\d+)/(\d+)/(\d+)\s*\|?\s*(?:(\d+)/(\d+)/(\d+) )?', g)
        cap = re.search(r'pg=(\d+)/\d+ t=(\d+)/\d+', g)
        load = re.search(r'rb ld=(\d+) pg=(\d+)/\d+ t=(\d+)/\d+', g)
        w = work.groups() if work else ()
        print(f'  {i + 1} {(stages[i][0] if i < len(stages) else "?")[:17]:17} dl {f("delay (\\d+), debt")}'
              f' {over.group(1) + "f waited " + over.group(3) if over else "no end":18}'
              f' slow {f("game pacing: (\\d+) polls")}/{sum(x >= 84 for x in slow)}'
              + (f' late {dirs.group(2)} step {dirs.group(5)}>{dirs.group(6)} behind {dirs.group(3)}' if dirs else '')
              + (f' at{late_at(f("rb la(.*)", ""))}' if 'rb la' in g else '')
              + (f' | work {int(w[1]) / 1000:.1f}/{int(w[4]) / 1000:.1f}/{int(w[7] or 0) / 1000:.1f} ms x {w[0]}/{w[3]}/{w[6]} over {w[2]}+{w[5]}+{w[8]}' if w else '')
              + (f' | {cap.group(1)} pg save {int(cap.group(2)) / 60750:.1f}' if cap else '')
              + (f' load {int(load.group(3)) / 60750:.1f}' if load else '')
              + f' m1 {f("m1=(\\d+)")} differ {f("compared with the opponent.s, (\\d+) differ")}'
              + (' WAITS' if g.startswith('waits') else ''))


if __name__ == '__main__':
    for r in sys.argv[1:]:
        one(r)

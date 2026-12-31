"""Reads a player's SlippWii logs folder (or a .zip of it) and says what each problem report shows.

    python tools/triage.py PATH [--all]

PATH: the `slippwii/logs` folder from the SD card, a zip of it, or one log file (a streamed
`wii.log` too). Prints reports.txt (every problem
this card has seen), then for each report file: its verdict, the console's setup and this boot's
counts, the games in it, and every known signature it holds with what it means and what to ask for
next (docs/TROUBLESHOOTING.md has the same table). --all: every line a signature matched, not the
first few.

It also says how each game in a file played ("feel"), from the numbers every build logs at a game's
end: the delay and the ping, the game's speed, frames waited, polls that came late, rollbacks and
their depth, how often the picture's timing was moved to stay level, and the timing step. A "!"
marks what a player could have felt. What no log holds: frames shown twice (only a test build
counts them), and the sound.

The files are data from a player's console: nothing in them is run or followed.
"""
import argparse
import io
import re
import sys
import zipfile
from pathlib import Path

# (name, pattern, what it means, what to do or ask next). Checked on every line of a file.
SIGNATURES = [
    ('sd-read-failed', r'disc: a read failed',
     "The SD card failed to read part of the game image (1.8.1+ tries again).",
     'A card wearing out or a bad copy: copy the game to another card; if it repeats, replace the card.'),
    ('archive-panic', r'PANIC \(HSD_Panic\) lbarchive\.c',
     'Melee loaded a file that was garbage: before 1.8.1, the sign of a failed SD read.',
     'Look for sd-read-failed lines before it; ask for the version (1.8.1 fixed the crash).'),
    ('disc-slow', r'di: a command took (\d+) ms',
     'A disc command took over half a second, including time waiting for the filesystem lock.',
     'Through 1.8.4 check for a replay opening just after the stall. Also check card-write-slow.'),
    ('replay-overflow', r'replay: read error 3,',
     'The file writer fell behind and the replay buffer wrapped. This game has an incomplete file.',
     'Check pending bytes and longest write before this line, then whether the next game saved.'),
    ('replay-open-slow', r'replay: open took (\d+) ms \(result (\d+)\)',
     'Opening the replay took at least half a second.',
     'Check whether the game continued and the replay finished saving. Result 13 means no valid FAT volume.'),
    ('lost-at-start', r'exi: already disconnected on the first input poll',
     'The connection was gone when gameplay began.',
     'Check disc timing and peer events before the first poll. Frame 61 is the earliest loss report.'),
    ('enet-timeout', r'enet: peer (\d+) timed out, unacknowledged for (\d+) ms',
     'Local ENet timed out waiting for an acknowledgement.',
     'Check the UDP error runs and the time since the last receive.'),
    ('enet-disconnect', r'enet: peer (\d+) sent disconnect',
     'The peer sent an explicit disconnect packet.',
     'Check for a final connection loss. Duplicate connections can close during normal play.'),
    ('udp-reopen', r'socket: reopening after repeated send/receive errors (-?\d+)/(-?\d+)',
     'Both directions failed on the previous socket.',
     'Check the next bind and matchmaking result.'),
    ('card-write-slow', r"the card's writes \d+ \(the longest (\d{3,}) ms\)",
     'A write to the SD card took over a tenth of a second this boot.',
     'A slow card. Since 1.8.1 no write happens in a match; before it, a write could hitch a game.'),
    ('crash', r'CRASH: exception (\d+) at ([0-9a-f]{8})',
     "The game crashed (a PowerPC exception): the address is the instruction's.",
     'Look the address up in the symbols (melee decomp, or the codes in so_exi.c post_mortem lines).'),
    ('panic', r'PANIC \((HSD_Panic|OSPanic)\) (\S+)',
     "One of Melee's own checks failed.", 'The file and line say which; lbarchive.c is a bad file load.'),
    ('hang', r'the game has hung: no pad poll for (\d+) ms',
     'The game stopped for good in a match (no poll for 5 s).',
     "The 'where:' and 'di:' lines before it say what the kernel was doing; a hang in the game's own code shows nothing there."),
    ('freeze', r'the game has stopped: no pad poll for (\d+) ms',
     'The game stopped for over a second in a match.',
     "Read the 'where:', 'di:', 'fs lock:' and 'prefetch' lines right after it (see freeze-where)."),
    ('freeze-where', r'where: threads (.*), the net one (\d+) ms ago; game (.*); network: received (\d+)',
     "Where each kernel thread last was during a stop, the game's main thread, the network's counts.",
     "A net thread long ago: it was stuck (a card write before 1.8.1, or IOS); 'fs lock: held from' names the holder."),
    ('fs-lock-held', r'fs lock: held from ([0-9a-f]+)',
     "The SD card's lock was held during a stop: the disc's reads wait for it.",
     'The address is the holder (kernel.elf symbols): a log write, the prefetch, a settings save.'),
    ('desync', r'exi: checksum differs at frame (-?\d+)',
     "The Wii's game and an opponent's went different ways (Slippi's checksums).",
     "Ask for both sides' replays of the game; 'as Slippi sees them: N hard' > 0 ends the game (DESYNC DETECTED)."),
    ('opponent-silent', r'no input from (the opponent|player \d+) for 7 s',
     "An opponent's inputs stopped coming for 7 s: the game gave it up.",
     "The opponent's side or the line between: ask whether they saw the Wii freeze, and for their Dolphin log."),
    ('network-silent', r'NETWORK SILENT',
     "Nothing came from the network for 3 s in a match: the Wii's own network was lost.",
     'Cable, adapter or router: ask how the Wii is connected (a splitter or a loose cable did this in the lab).'),
    ('connection-ended', r'np: no connection left with player (\d+)',
     'The connection to a player ended (it left, or timed out).', 'With freeze lines before it: the freeze lost it.'),
    ('connect-failed', r'REPORT connect: (.*)',
     'A search or a connection failed before any game.', 'The text is what the player saw; see the table in docs/TROUBLESHOOTING.md.'),
    ('wifi', r'Online needs a wired LAN adapter',
     'The Wii was not on a wired adapter: SlippWii plays online wired only.', 'A USB LAN adapter is needed.'),
    ('update-required', r'online is locked until SlippWii is updated|Update SlippWii to play online again',
     "Slippi's servers no longer take this SlippWii's Slippi version.", 'Update SlippWii (Check for Updates).'),
    ('unreachable', r'Could not reach the Slippi server',
     "Slippi's matchmaking could not be reached.", "The internet, DNS or a firewall: or Slippi's servers are down."),
    ('peers-timeout', r'Timed out waiting for other players to connect',
     'Matched, but the players could not reach each other.', 'NAT or a firewall on either side.'),
    ('heap-failed', r'allocations failed ([1-9]\d*)',
     "The kernel's heap ran out at some point this boot.", 'Worth a look at the heap peak and what was running.'),
    ('never-started', r'REPORT never-started',
     'A game was set up and never started (stuck on the versus screen).', "The 'di:' and 'fs lock' lines after it."),
    ('frames-ending-early', r'game staying level: \d+ times behind, ([1-9]\d*) of them far enough',
     'The rollback engine ended video frames a line early to catch up with the opponent (a field a line short).',
     'Up to 1.9.1. Some TVs and capture cards lose the picture on it: black fields, a jump up or down '
     '(2026-12-28). A newer version does not do it.'),
    ('dropped', r'REPORT dropped',
     'In a game of four, an opponent was given up after 7 s and the game went on.', 'That player\'s line or console.'),
]

GAME = re.compile(r'game over: (\d+) frames in (\d+) ms .*waited (\d+) frames.*ping (\d+) us')
SETUP = re.compile(r'exi: the game: (.*)')
VERSION = re.compile(r'SlippWii (\S+) on a (\S+), the game on (\S+); loader settings ([0-9a-f]+)')


def read_folder(path):
    """{name: text} of the folder or zip's .txt files, or of one log file."""
    files = {}
    p = Path(path)
    if p.is_file() and not zipfile.is_zipfile(p):
        return {p.name: p.read_text('utf-8', 'replace')}
    if p.is_file() and zipfile.is_zipfile(p):
        with zipfile.ZipFile(p) as z:
            for n in z.namelist():
                if n.lower().endswith('.txt'):
                    files[Path(n).name] = z.read(n).decode('utf-8', 'replace')
    elif p.is_dir():
        for f in sorted(p.glob('*.txt')):
            files[f.name] = f.read_text('utf-8', 'replace')
    else:
        sys.exit(f'{path}: not a folder or a zip')
    return files


FEEL_START = re.compile(r'exi: the game: mode (\d+), stage (\d+), teams (\d+), delay (\d+), (\d+) opp, rb (\d+)')
FEEL_OVER = re.compile(r'game over: (\d+) frames in (\d+) ms \((\d+) at 59\.94 fps\); waited (\d+) frames '
                       r'\((\d+) frames waited, longest (\d+)\), ping (\d+) us')
FEEL_PACING = re.compile(r'game pacing: (\d+) polls over 20 ms apart \(longest (\d+) us\)')
FEEL_SLOW = re.compile(r'game slow polls \(frame:ms\):(.*)')
FEEL_RB = re.compile(r'game rollback: (\d+) frames predicted, (\d+) stalls at the 7-frame limit; time sync skipped (\d+), '
                     r'advanced (\d+)')
FEEL_LEVEL = re.compile(r'game staying level: (\d+) times behind, (\d+) of them (?:far enough|by over)')
FEEL_LOST = re.compile(r'refreshes lost in rollbacks (\d+), made up (\d+)')
FEEL_DEPTH = re.compile(r'game rollback depth needed \(frames 0\.\.8\+\):((?: \d+){9})')
FEEL_ENGINE = re.compile(r'PERF rb w .*?(?: ndg (\d+))?(?: er \S+)? dir \d+/\d+/(\d+)/\d+/(?:\d+/)?([0-9a-f]+)\b')
STEPS = {0: "the console's", 1: '8.3 ms later', 2: 'a refresh later'}


def feel_games(lines):
    """Each game of a log as a dict of its end-of-game numbers (a streamed log cuts lines at 150
    characters, so every field is looked for by itself)."""
    games, g = [], None
    for l in lines:
        m = FEEL_START.search(l)
        if m:
            g = dict(mode=int(m.group(1)), stage=int(m.group(2)), delay=int(m.group(4)), opponents=int(m.group(5)),
                     rollback=int(m.group(6)))
            games.append(g)
            continue
        if g is None:
            continue
        m = FEEL_OVER.search(l)
        if m:
            v = [int(x) for x in m.groups()]
            g.update(frames=v[0], ms=v[1], expected=v[2], waited=v[3], longest_wait=v[5], ping_us=v[6])
        m = FEEL_PACING.search(l)
        if m:
            g.update(late_polls=int(m.group(1)), longest_poll_us=int(m.group(2)))
        m = FEEL_SLOW.search(l)
        if m:
            g['late_at'] = [(int(f), int(ms)) for f, ms in re.findall(r'(\d+):(\d+)', m.group(1))]
        m = FEEL_RB.search(l)
        if m:
            g.update(predicted=int(m.group(1)), limit_stalls=int(m.group(2)), skipped=int(m.group(3)), advanced=int(m.group(4)))
        m = FEEL_LEVEL.search(l)
        if m:
            g.update(behind=int(m.group(1)), lines_short=int(m.group(2)))
        m = FEEL_LOST.search(l)
        if m:
            g.update(lost=int(m.group(1)), made_up=int(m.group(2)))
        m = FEEL_DEPTH.search(l)
        if m:
            g['depth'] = [int(x) for x in m.group(1).split()]
        m = FEEL_ENGINE.search(l)
        if m and 'frames' in g and 'step' not in g:
            g.update(nudges=int(m.group(1) or 0), drawn_behind=int(m.group(2)), step=m.group(3))
    return [g for g in games if 'frames' in g]


def feel_line(g):
    """One line for a game, and whether anything in it could have been felt."""
    marks = []
    speed = g['frames'] / g['expected'] if g['expected'] else 1.0
    out = [f'delay {g["delay"]}', f'ping {g["ping_us"] / 1000:.0f} ms', f'{g["frames"]} frames at {speed:.3f}x']
    if abs(speed - 1) > 0.005:
        marks.append('the speed')
    if not g['rollback']:
        out.append('no rollback (the game waits for inputs)')
    out.append(f'waited {g["waited"]} frames' + (f' (longest {g["longest_wait"]})' if g['waited'] else ''))
    if g['waited']:
        marks.append('waits')
    if 'late_polls' in g:
        text = f'{g["late_polls"]} polls over 20 ms apart (longest {g["longest_poll_us"] / 1000:.1f} ms)'
        late = [(f, ms) for f, ms in g.get('late_at', []) if f >= 84]  # (before frame 84 nobody can move)
        if late:
            text += ' at frames ' + ', '.join(f'{f} ({ms} ms)' for f, ms in late[:6])
        out.append(text)
        if late or (g['late_polls'] and 'late_at' not in g):
            marks.append('late frames')
    if 'depth' in g and g['rollback']:
        d = g['depth']
        rolled, total = sum(d[1:]), sum(d) or 1
        deepest = max((i for i, n in enumerate(d) if n), default=0)
        mean = sum(i * n for i, n in enumerate(d)) / rolled if rolled else 0
        out.append(f'rollbacks on {100 * rolled / total:.1f}% of frames (mean depth {mean:.2f}, deepest {deepest}{"+" if deepest == 8 else ""})')
        if g.get('limit_stalls'):
            out.append(f'{g["limit_stalls"]} halts at the rollback limit')
            marks.append('halts')
    if g.get('lines_short'):
        out.append(f'the picture moved a line to stay level {g["lines_short"]} times')
        marks.append('short lines')
    if g.get('lost'):
        out.append(f'{g["lost"]} refreshes lost in rollbacks, {g.get("made_up", 0)} made up')
    if 'step' in g and len(g['step']) not in (2, 8):  # (two digits: builds from 2026-12-25 on)
        out.append('timing not in the log (its line was cut short)')
    elif 'step' in g:
        # (the engine's dir field: the step the game began at and ended at, a hex digit each; tools/sweep/ruler.py)
        ended, began = int(g['step'][-1], 16) & 3, int(g['step'][-2:-1] or g['step'][-1], 16) & 3
        text = f'timing {STEPS.get(ended, ended)}'
        if began != ended:
            text += f' (began at {STEPS.get(began, began)})'
            marks.append('the timing changed in the game')
        elif ended:
            marks.append('the timing')
        out.append(text)
    return ('! ' if marks else '  ') + ', '.join(out) + (f'  [{"; ".join(marks)}]' if marks else '')


def file_number(name):
    m = re.search(r'-(\d+)\.txt$', name)
    return int(m.group(1)) if m else 0


def triage(name, text, show_all):
    lines = text.splitlines()
    print(f'\n## {name}')
    if lines:
        print(f'  {lines[0]}')
    for l in lines[1:6]:
        if l.startswith('VERDICT') or l.startswith('this boot:') or VERSION.search(l):
            print(f'  {l.strip()}')
    games = [GAME.search(l) for l in lines]
    games = [g for g in games if g]
    setups = [SETUP.search(l).group(1) for l in lines if SETUP.search(l)]
    if setups:
        print(f'  games set up: {len(setups)}; the last: {setups[-1][:150]}')
    felt = feel_games(lines)
    if felt:
        print(f'  feel, a game a line ({len(felt)} games; "!": something a player could have felt):')
        for g in felt if show_all else felt[-8:]:
            print(f'    {feel_line(g)}')
        if not show_all and len(felt) > 8:
            print(f'    ... {len(felt) - 8} earlier games (--all)')
    else:
        for g in games[-5:]:
            frames, ms, waited, ping = (int(x) for x in g.groups())
            print(f'  game: {frames} frames in {ms / 1000:.1f} s, waited {waited} frames, ping {ping / 1000:.0f} ms')
    found = {}
    for i, l in enumerate(lines):
        for sig, pat, _, _ in SIGNATURES:
            if re.search(pat, l):
                found.setdefault(sig, []).append((i + 1, l.strip()))
    if not found:
        print('  no known signature: read the lines around the verdict by hand')
    for sig, pat, meaning, nxt in SIGNATURES:
        if sig not in found:
            continue
        hits = found[sig]
        print(f'  [{sig}] x{len(hits)}: {meaning}')
        print(f'      next: {nxt}')
        for n, l in (hits if show_all else hits[:3]):
            print(f'      line {n}: {l[:180]}')
        if not show_all and len(hits) > 3:
            print(f'      ... {len(hits) - 3} more (--all)')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('path')
    ap.add_argument('--all', action='store_true')
    args = ap.parse_args()
    files = read_folder(args.path)
    print(f'# SlippWii logs: {len(files)} files')
    if 'reports.txt' in files:
        print('\n## reports.txt (every problem this card has seen, oldest first)')
        for l in files['reports.txt'].splitlines():
            print(f'  {l}')
    else:
        print('\n(no reports.txt: written by 1.8.1 and later)')
    if 'newest.txt' in files:
        print(f"\nnewest: {files['newest.txt'].splitlines()[0] if files['newest.txt'] else ''}")
    reports = [n for n in files if n not in ('reports.txt', 'newest.txt', 'number.txt')]
    for name in sorted(reports, key=lambda n: (-('log-' in n), file_number(n))):
        triage(name, files[name], args.all)


if __name__ == '__main__':
    main()

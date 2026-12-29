"""tools/sweep/ruler.py BATCH.txt [--no-decode]: the ruler's table, 1.8.1 against the candidate (and its arms), per configuration.

Each run: the picture's odd steps (decode_marker.py) split at about frame 300 (picture 125) (start / play) and per minute of play,
the kernel's slow polls in play, the PC's rollbacks a minute and their depth (score.py), games at the console's
timing to their end (the engine's dir field, step 0), desyncs.
"""
import json
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNS = ROOT / 'build/sweep/runs'


def run_stats(run, decode=True):
    d = RUNS / run
    log = (d / 'wii.log').read_text(errors='replace')
    s = {'run': run}
    frames = [int(x) for x in re.findall(r'game over: (\d+) frames', log)]
    s['games'] = len(frames)
    s['min'] = sum(max(0, f - 84) for f in frames) / 3596
    slow = re.findall(r'game slow polls \(frame:ms\):(.*)', log)
    s['slow_play'] = sum(1 for line in slow for f, _ in re.findall(r'(\d+):(\d+)', line) if int(f) >= 84)
    s['desync'] = len(re.findall(r'- DESYNC', log))
    steps = re.findall(r'(?:earl (\d+)\b.*)? dir \d+/\d+/\d+/\d+/(?:\d+/)?([0-9a-f]+)\b', log)
    # The timing step a game ended at. "rb w"'s dir field is the last of a 63-character line: in a game with long
    # numbers before it the field lost its last digits (39 of b137's 183 games), and its last character is then
    # not the step. Builds from 2026-12-01 on say it again in "rb sh" (ended/began); for older ones only a whole
    # field (8 digits; 2 from 2026-12-25 on) is read, and the others are counted apart as unread. A read 15 ms before the retrace (earl,
    # at the game's end) is step 1's, whatever the field shows.
    said = re.findall(r'rb sh \d+/\d+ \d+/\d+ \d+ (\d+)/\d+', log)
    if said:
        s['step0'], s['steps'], s['step_unread'] = sum(1 for x in said if x == '0'), len(said), 0
    else:
        whole = [(earl, x) for earl, x in steps if len(x) in (2, 8)]
        s['step0'], s['steps'] = sum(1 for earl, x in whole if x[-1] == '0' and earl != '15000'), len(whole)
        s['step_unread'] = len(steps) - len(whole)
    moved = re.findall(r' er \d+/\d+/\d+/(\d+)', log)
    s['er_moved'] = sum(int(x) for x in moved)
    sh = re.findall(r'rb sh (\d+)/(\d+) (\d+)/(\d+) (\d+)', log)
    s['sh'] = [tuple(int(x) for x in t) for t in sh]
    # the Wii's own count of frames shown again or skipped in play, less a game's last frames (GAME!'s freeze)
    s['ndg'] = sum(int(x) for x in re.findall(r' ndg (\d+)', log))
    ev = [(int(f), int(g), int(k)) for f, g, k in re.findall(r'rb ev (\d+) (\d+)/(\d+)', log)]
    s['ev'] = ev
    if ev:
        # Each game's rb sh / rb ev lines follow its "game over" line. Builds from 2026-11-24 on store an event's
        # frame in the game's own count (rb ev's first == rb sh's last): drop only events in that game's last 30
        # frames (or past it). Older builds stored the engine's count, which runs ahead: compare with every game's length.
        ends = set(frames)
        real, length, first, sh_last, exact = 0, None, True, None, False
        for line in log.splitlines():
            m = re.search(r'game over: (\d+) frames', line)
            if m:
                length, first, sh_last = int(m.group(1)), True, None
                continue
            m = re.search(r'rb sh \d+/\d+ \d+/\d+ (\d+)', line)
            if m:
                sh_last = int(m.group(1))
                continue
            m = re.search(r'rb ev (\d+) (\d+)/(\d+)', line)
            if not m:
                continue
            f, g, k = (int(x) for x in m.groups())
            if first:
                exact = length is not None and sh_last == f
                first = False
            # (a game's frames shown can run past its "game over" count: 2397 against 2383 in a game a desync ended)
            end = (f > length - 30) if exact else any(0 <= e - f < 30 for e in ends)
            if not end:
                real += (g - 1 if g > 1 else 0) + (k - 1 if k > 1 else 0)
        s['real'] = real
    elif sh:
        s['real'] = sum(t[2] + t[3] for t, f in zip(s['sh'], frames) if not (t[2] + t[3] and t[4] >= f - 30))
    else:
        s['real'] = None
    pq = re.findall(r' pq (\d+)/(\d+)', log)
    s['pq'] = (max([int(a) for a, b in pq] or [0]), sum(int(b) for a, b in pq)) if pq else None
    sc = subprocess.run([sys.executable, str(ROOT / 'tools/sweep/score.py'), run], capture_output=True, text=True,
                        cwd=ROOT).stdout
    m = re.search(r'PC (\d+) rollbacks/min, depth ([\d.]+)', sc)
    s['pc'] = int(m.group(1)) if m else None
    s['depth'] = float(m.group(2)) if m else None
    s['odd_start'] = s['odd_play'] = None
    if decode and (d / 'capture.mkv').exists():
        out = subprocess.run([sys.executable, str(ROOT / 'tools/sweep/decode_marker.py'), str(d)], capture_output=True,
                             text=True, cwd=ROOT).stdout.strip().splitlines()
        try:
            j = json.loads(out[-1])
            ev = j.get('first_not_in_record', [])
            if j.get('card') == 'gv-usb2':  # (every field: the card's own count in frames, uncapped)
                s['odd_start'], s['odd_play'] = j['card_start'], j['card_play']
                s['odd_at'] = [(e[0], e[1]) for e in j['events_play'] if e[1] >= 300]
            else:
                # (decode_marker's second field is the picture in the game's stretch, 25 a second: a game frame is
                # about 2.4 pictures' worth; the start is frames under 300, so pictures under 125)
                s['odd_start'] = sum(1 for e in ev if e[1] < 125)
                s['odd_play'] = len(ev) - s['odd_start']
                s['odd_at'] = [(e[0], int(e[1] * 2.4)) for e in ev if e[1] >= 125]
            s['odd_total'] = j.get('off_rhythm_steps')	# (the list above is the first 12 only)
            s['card_slips'] = j.get('card_slips')
        except Exception:
            pass
    return s


def main():
    batch = Path(sys.argv[1])
    decode = '--no-decode' not in sys.argv
    rows = []
    for line in batch.read_text().splitlines():
        m = re.match(r'(\S+) rc (\d+) (\d{8}-\d{6})', line)
        if m:
            rows.append((m.group(1), int(m.group(2)), m.group(3)))
    by_cfg = defaultdict(dict)
    for tag, rc, run in rows:
        cfg, arm = tag.rsplit('_', 1) if '_' in tag else (tag, '-')	# (a run with no arm: a census, a one-off)
        if not (RUNS / run / 'wii.log').exists():
            continue
        st = run_stats(run, decode)
        st['rc'] = rc
        by_cfg[cfg][arm] = st
        print(f'{tag:20} {run} games {st["games"]} min {st["min"]:4.1f} odd total {st.get("odd_total")} start/play {st["odd_start"]}/{st["odd_play"]} '
              f'slow {st["slow_play"]} step0 {st["step0"]}/{st["steps"]} (unread {st["step_unread"]}) PC {st["pc"]} d{st["depth"]} desync {st["desync"]} '
              f'REAL {st["real"]} ndg {st["ndg"]} er_moved {st["er_moved"]} pq {st["pq"]} sh {st["sh"]} {st.get("odd_at", "")}', flush=True)
    print()
    print('| Configuration | Arm | Odd steps, start | Odd steps in play (a minute) | Slow polls in play | Games at console timing | PC rb/min (depth) | Desync |')
    print('|---|---|---|---|---|---|---|---|')
    for cfg, arms in by_cfg.items():
        # (the usual arms first, then any other a batch names: 'mir', 'plain', ...)
        for arm in [a for a in ('main', 'cand', 'er0', 'fix') if a in arms] + sorted(set(arms) - {'main', 'cand', 'er0', 'fix'}):
            st = arms[arm]
            rate = f'{st["odd_play"]} ({st["odd_play"] / st["min"]:.2f})' if st['odd_play'] is not None and st['min'] else '-'
            print(f'| {cfg} | {arm} | {st["odd_start"]} | {rate} | {st["slow_play"]} | {st["step0"]} of {st["steps"]}{" (" + str(st["step_unread"]) + " unread)" if st["step_unread"] else ""} | '
                  f'{st["pc"]} ({st["depth"]}) | {st["desync"]} |')


if __name__ == '__main__':
    main()

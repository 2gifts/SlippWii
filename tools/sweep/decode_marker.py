"""What really reached the screen: decodes the frame marker RB_TRACE draws (rollback.c, tr_marker)
from a capture of the Wii's video output (run_sweep.py --capture), and compares it with what the
game's own record says it showed.

    python tools/sweep/decode_marker.py RUN_DIR [--still out.png]

The capture card takes one field out of every two refreshes and drops every sixth of those, so
steady play reads steps of 2 frames between pictures, and 4 where it dropped one. A frame shown
twice makes the steps odd until the jump that follows. So this is a sample of the screen, not every
refresh: a hold of one refresh is seen about half the time, longer ones nearly always. Its use is
that it can't be fooled by the game's own bookkeeping: odd steps the record has no event for are
something the record doesn't see. The marker standing still for several pictures is out of play
(a pause, the end of a game), and doesn't count.

The card's clock runs a little fast against the Wii's video: about 180 s into a capture and then
every 8001 pictures (320 s), whatever is playing, it takes the same Wii frame twice (one picture's
step of 0 between normal steps; the pictures differ by analog noise, so it's a fresh sample). Those
holds are the card's, not the screen's (found 2026-11-08: all six captures checked sit on that
lattice), and are listed apart as card slips.

All of the above is the old card's (capture_card.py: av2usb, 25 pictures a second).

The GV-USB2 (from 2026-12-13, capture.json says which card made a capture) sees every field: each
59.94 Hz picture is a weave in which exactly one field is new, the even and the odd rows in turn. The
marker is read from the new field's rows only, so steady play steps 1 frame a field, a frame shown
twice is a step of 0 and a frame never shown a step of 2. Every refresh is seen, so the count is the
screen's, not a sample: on 2026-12-13 (run 20261213-135913, 83 ms at 1 delay frame, 4 games) the
card's frames held and skipped matched the Wii's own "rb sh" exactly, game by game, before frame 300
and after, and each of the 5 events "rb ev" lists was within 3 frames of one the card saw. The card's own count, in the Wii's units (frames held + frames skipped), is card_countdown
(frames under 84), card_start (84-300) and card_play (300 on), with every event in events_play. The
card's own faults are set apart and their steps left out: a picture in play with no new field
(card_slips; a still screen outside play is only pictures_unchanged), a field it lost (parity_breaks,
the same field's rows new twice in a row), a whole picture it lost (card_drops: both fields new) and
a marker read wrong (misreads: a step of 60 or more, the engine's own bound). Out of play is the
marker standing still for half a second (30 fields) or more, and so is a game's last 30 frames (its
end, GAME!'s freeze, as the ruler's REAL; at_a_game_end counts what it held). The comparison with the record is per
game and window ("rb sh": frames under 300, after), and event by event for the first 6 events after
300 that "rb ev" lists (its fourth field, frames shown, within 4 frames of the card's).
A capture by a card this doesn't know is not read: nothing on stdout, exit non-zero, and the farm
keeps its video ("capture not decoded").
"""
import argparse
import json
import re
import shutil
import subprocess
from collections import Counter
from pathlib import Path

import numpy as np

import capture_card

W, H = 720, 480
X0, STEP, ROWS = 86, 28.1, list(range(30, 44))	# where the card puts tr_marker's blocks
GV_X0, GV_STEP, GV_TOP = 81, 28.0, 32	# the GV-USB2's: rows 32-47, 16 lines, 8 in each field (12-13 still)
GV_FOOT = 416	# and the same marker near the foot (builds from 2026-12-26)
GV_STILL = 30	# fields of a marker standing still: out of play (a pause, a game's end)
FFMPEG = shutil.which('ffmpeg') or str(next(Path.home().glob(
    'AppData/Local/Microsoft/WinGet/Packages/Gyan.FFmpeg*/ffmpeg-*/bin/ffmpeg.exe')))


def frames(path):
    p = subprocess.Popen([FFMPEG, '-v', 'quiet', '-i', str(path), '-f', 'rawvideo', '-pix_fmt', 'gray', '-'],
                         stdout=subprocess.PIPE)
    while True:
        raw = p.stdout.read(W * H)
        if len(raw) < W * H:
            return
        yield np.frombuffer(raw, np.uint8).reshape(H, W)


def read_marker(img, x0=X0, step=STEP, rows=None):
    """The frame number's low 8 bits, or None where no marker is on the picture. `rows`: the picture's rows
    that hold the marker (the old card's by default)."""
    rows = img[ROWS[0]:ROWS[-1] + 1] if rows is None else rows
    means = [rows[:, int(x0 + i * step) + 6:int(x0 + (i + 1) * step) - 6].mean() for i in range(10)]
    if means[0] < 170 or means[1] > 90:
        return None
    if any(90 <= m <= 170 for m in means[2:]):
        return None
    gray = 0
    for m in means[2:]:
        gray = gray << 1 | int(m > 128)
    value = 0
    while gray:
        value ^= gray
        gray >>= 1
    return value


def nudge_stops(run_dir):
    """Per game, the frames where the Wii stopped ending frames a line early. The card's sampling
    changes phase about 10-13 frames later, which reads as a pair of odd steps with no repeat in
    the record, and doesn't happen in a run without nudges. Listed apart, not counted as stutter;
    what a real display does there is a hand check."""
    log = run_dir / 'wii.log'
    if not log.exists():
        log = run_dir / 'watch.log'
    text = subprocess.run(['python', str(Path(__file__).parents[1] / 'rollback/trace_view.py'), str(log), '--events'],
                          capture_output=True, text=True, encoding='utf-8', errors='replace').stdout
    return [[int(m) for m in re.findall(r'(?m)^\s+(\d+)\s+[\d.]+s frames stop ending a line early', g)]
            for g in re.split(r'(?m)^(?==== game)', text)[1:]]


def record_events(run_dir):
    """The game's own record: per game, the frames it says it showed twice, and where play ended."""
    log = run_dir / 'wii.log'
    if not log.exists():
        log = run_dir / 'watch.log'
    text = subprocess.run(['python', str(Path(__file__).parents[1] / 'rollback/trace_view.py'), str(log), '--events'],
                          capture_output=True, text=True, encoding='utf-8', errors='replace').stdout
    games = []
    for g in re.split(r'(?m)^(?==== game)', text)[1:]:
        games.append([int(m) for m in re.findall(r'frame (\d+) shown again', g)])
    return games


CARD_SLIP_PERIOD = 8001	# pictures between the card's own repeated samples
CARD_SLIP_FIRST = range(4300, 4900)	# where the first one landed in every capture checked


def card_slips(holds):
    """Of the one-picture holds (global picture numbers), those that are the card's: a whole number
    of periods (within 3 pictures) from another hold, or where the first slip lands."""
    def on(a, b):
        k = round((b - a) / CARD_SLIP_PERIOD)
        return k and abs(b - a - k * CARD_SLIP_PERIOD) <= 3
    lattice = {h for h in holds if any(on(h, o) for o in holds if o != h)}
    if not lattice:
        lattice = {h for h in holds if h % CARD_SLIP_PERIOD in CARD_SLIP_FIRST}
    if lattice:	# the lattice's other places
        base = min(lattice)
        lattice |= {h for h in holds if abs((h - base) - round((h - base) / CARD_SLIP_PERIOD) * CARD_SLIP_PERIOD) <= 3}
    return lattice


class OtherCard(ValueError):
    """The capture is by a card this decoder doesn't know."""


def record_counts(run_dir):
    """The Wii's own record per game (marker builds): "rb sh"'s (held, skipped) in the first 300 frames shown and after,
    and the events after 300 that the "rb ev" lines after it list (frames shown, refreshes up, frames moved on)."""
    log = run_dir / 'wii.log'
    if not log.exists():
        log = run_dir / 'watch.log'
    text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
    games, length = [], None
    for line in text.splitlines():
        m = re.search(r'game over: (\d+) frames', line)
        if m:
            length = int(m.group(1))
            continue
        m = re.search(r'rb sh (\d+)/(\d+) (\d+)/(\d+)', line)
        if m:
            a, b, c, d = (int(x) for x in m.groups())
            games.append({'start': (a, b), 'after': (c, d), 'events': [], 'length': length})
            length = None
            continue
        m = re.search(r'rb ev \d+ (\d+)/(\d+) \d+ (\d+)', line)
        if m and games:
            g, d, shown = (int(x) for x in m.groups())
            games[-1]['events'].append((shown, g, d))
    return games


def field_reads(path):
    """Per picture of a GV-USB2 capture: ('E' or 'O' for the field that is new, '-' for none, 'B' for both, the
    marker in that field's rows or None, the one near its foot)."""
    prev = None
    for img in frames(path):
        if prev is not None:
            a, b = img.astype(np.int16), prev.astype(np.int16)
            de, do = np.abs(a[0::2] - b[0::2]).mean(), np.abs(a[1::2] - b[1::2]).mean()
            new = 'E' if de > 0.05 >= do else 'O' if do > 0.05 >= de else 'B' if de > 0.05 else '-'
            par = 0 if de >= do else 1
            yield (new, *(read_marker(img, GV_X0, GV_STEP, img[top + par:top + 16:2].astype(float))
                          for top in (GV_TOP, GV_FOOT)))
        else:
            yield 'B', None, None
        prev = img


def summarize_fields(run_dir):
    """The GV-USB2's capture: every field's frame, against the Wii's own count (module docstring). (--still is the
    old card's: for this one, ffmpeg -ss T -i capture.mkv -frames:v 1 still.png.)"""
    return count_fields(field_reads(run_dir / 'capture.mkv'), record_counts(run_dir))


def count_fields(reads, record):
    """The count from field_reads' (new field, marker) per picture and record_counts' record (PC-testable)."""
    pictures = unread = unchanged = slips = breaks = drops = torn = 0
    games, cur, miss, last_new = [], [], 0, None
    for new, v, *foot in reads:
        pictures += 1
        playing = bool(cur) and not miss
        if new == '-':
            # Nothing new: a still screen (between games, a menu), or the card giving the same picture again (a
            # slip: its clock against the Wii's, about once in 35,000 pictures on 12-13, out of play both times).
            # A slip uses up no field (the next picture brings the other field, as if it weren't there), so it is
            # left out; in play it is counted.
            unchanged += 1
            slips += playing
            continue
        broke = new in 'EO' and new == last_new and playing  # (out of play a still screen can hide the order)
        breaks += broke
        dropped = new == 'B' and playing  # (both fields new: the card lost a whole picture)
        drops += dropped
        broke = broke or dropped
        last_new = new if new in 'EO' else last_new
        if v is None:
            unread += 1
            miss += 1
            if miss >= GV_STILL and cur:
                games.append(cur)
                cur = []
            continue
        miss = 0
        torn += playing and not broke and bool(foot) and foot[0] is not None and foot[0] != v
        cur.append((v, broke))
    if cur:
        games.append(cur)
    games = [g for g in games if len(g) > 300]
    per_game, events, in_play, misreads, ends = [], [], 0, 0, 0
    for gi, g in enumerate(games):
        steps, good = [], g[0][0]
        for v, broke in g[1:]:
            step = (v - good) & 255
            if step >= 60:  # (a marker read wrong: dropped whole, the next step taken from the last good read)
                misreads += 1
                continue
            steps.append((step, broke))
            good = v
        still = set()
        k = 0
        while k < len(steps):
            if steps[k][0] == 0:
                j = k
                while j < len(steps) and steps[j][0] == 0:
                    j += 1
                if j - k >= GV_STILL:
                    still.update(range(max(0, k - 2), j + 2))
                k = j
            else:
                k += 1
        rec = record[gi] if gi < len(record) else None
        # (a game's last 30 frames are its end, GAME!'s freeze: left out, as the ruler's REAL leaves them; the game's
        # length is the Wii's "game over" count, else the card's own last frame)
        end = ((rec or {}).get('length') or sum(s for s, _ in steps)) - 30
        at, held, skipped = 0, [0, 0], [0, 0]
        for k, (step, broke) in enumerate(steps):
            at += step
            if k in still or broke:
                continue
            if at > end:
                ends += step != 1
                continue
            in_play += at >= 84
            if step != 1:
                w = 0 if at < 300 else 1
                held[w] += step == 0
                skipped[w] += max(step - 1, 0)
                events.append((gi, at, step))
        mine = [(a, s) for g_, a, s in events if g_ == gi and a >= 300]
        matched = sum(1 for shown, _, _ in (rec['events'] if rec else []) if any(abs(a - shown) <= 4 for a, _ in mine))
        per_game.append({'held': held, 'skipped': skipped,
                         'record_held': [rec['start'][0], rec['after'][0]] if rec else None,
                         'record_skipped': [rec['start'][1], rec['after'][1]] if rec else None,
                         'record_events': len(rec['events']) if rec else None, 'record_events_seen': matched})
    over = under = 0
    excess = []
    for gi, p in enumerate(per_game):
        if p['record_held'] is None:
            continue
        for w in (0, 1):
            card_n = p['held'][w] + p['skipped'][w]
            rec_n = p['record_held'][w] + p['record_skipped'][w]
            over += max(card_n - rec_n, 0)
            under += max(rec_n - card_n, 0)
            if card_n > rec_n:
                excess += [[g, at, step] for g, at, step in events if g == gi and (at >= 300) == bool(w)]
    play = [e for e in events if e[1] >= 84]
    frames_of = lambda evs: sum(1 if s == 0 else s - 1 for _, _, s in evs)  # noqa: E731 (held + skipped)
    return {'card': 'gv-usb2', 'pictures': pictures, 'unread': unread, 'stretches': len(games),
            'minutes_in_play': round(in_play / 59.94 / 60, 2),
            # the card's own count, the Wii's units: frames held + frames skipped
            'card_countdown': frames_of([e for e in events if e[1] < 84]),
            'card_start': frames_of([e for e in play if e[1] < 300]),
            'card_play': frames_of([e for e in play if e[1] >= 300]),
            'off_rhythm_steps': len(play), 'frames_held': sum(e[2] == 0 for e in play),
            'frames_skipped': sum(max(e[2] - 1, 0) for e in play),
            # [game, frame (counted from the game's first marker read), step]: frames, not pictures; uncapped
            'events_play': [list(e) for e in play],
            'off_rhythm_not_in_record': over, 'in_record_not_seen': under,
            'first_not_in_record': excess[:12], 'after_a_nudge': 0,
            'record_events': sum(g['record_events'] or 0 for g in per_game),
            'record_events_seen': sum(g['record_events_seen'] for g in per_game),
            'card_slips': slips, 'parity_breaks': breaks, 'card_drops': drops, 'misreads': misreads,
            # pictures whose foot is another frame than their top (a frame buffer written while it was shown)
            'torn': torn, 'at_a_game_end': ends,
            'pictures_unchanged': unchanged, 'games': per_game, 'record_games': len(record)}


def summarize(run_dir, still=None):
    run_dir = Path(run_dir)
    card = capture_card.info(run_dir / 'capture.mkv')
    if card['card'] == 'gv-usb2':
        return summarize_fields(run_dir)
    if card['card'] != 'av2usb':
        raise OtherCard(f"capture by {card['card']} ({card['rate']} a second): this decoder doesn't know it")
    pictures = unread = 0
    runs, cur, last = [], [], None
    gidx, gcur = [], []	# each marker's picture number
    for img in frames(run_dir / 'capture.mkv'):
        pictures += 1
        if still and pictures == 3000:
            from PIL import Image
            Image.fromarray(img).save(still)
        v = read_marker(img)
        if v is None:
            unread += 1
            if len(cur) > 100:
                runs.append(cur)
                gidx.append(gcur)
            cur, gcur, last = [], [], None
            continue
        cur.append(v)
        gcur.append(pictures - 1)
    if len(cur) > 100:
        runs.append(cur)
        gidx.append(gcur)
    holds = []
    for r, gi in zip(runs, gidx):
        s = [(r[i] - r[i - 1]) & 255 for i in range(1, len(r))]
        holds += [gi[i + 1] for i in range(2, len(s) - 2)
                  if s[i] == 0 and all(x in (2, 4) for x in s[i - 2:i] + s[i + 1:i + 3])]
    slips = card_slips(holds)
    steps = Counter()
    odd = []
    in_play = 0
    near_nudge = card = 0
    stops = nudge_stops(run_dir)
    for g, r in enumerate(runs):
        s = [min((r[i] - r[i - 1]) & 255, (r[i - 1] - r[i]) & 255) for i in range(1, len(r))]
        at = r[0]
        for i, step in enumerate(s):
            at += step
            if at < 84:	# as the scorecard: from when the players can move
                continue
            # within 8 pictures of the marker standing still: out of play
            near = s[max(i - 8, 0):i + 9]
            if i < 8 or sum(1 for x in near if x == 0) >= 3:
                continue
            steps[step] += 1
            in_play += 1
            if step not in (2, 4):
                if step == 0 and gidx[g][i + 1] in slips:
                    card += 1
                elif any(0 <= at - f <= 25 for f in (stops[g] if g < len(stops) else [])):
                    near_nudge += 1
                else:
                    odd.append((g, i, r[i + 1], step))
    out = {'pictures': pictures, 'unread': unread, 'stretches': len(runs), 'steps_in_play': dict(sorted(steps.items())),
           'minutes_in_play': round(in_play / 25 / 60, 2), 'off_rhythm_steps': len(odd), 'after_a_nudge': near_nudge,
           'card_slips': card}
    events = record_events(run_dir)
    shown = [f & 255 for g in events for f in g]
    unmatched = [o for o in odd if not any(((o[2] - f + 6) & 255) <= 12 for f in shown)]
    out['repeats_in_record'] = sum(len(g) for g in events)
    out['off_rhythm_not_in_record'] = len(unmatched)
    out['first_not_in_record'] = unmatched[:12]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('run_dir')
    ap.add_argument('--still', help='save a captured picture here, for looking at')
    args = ap.parse_args()
    try:
        print(json.dumps(summarize(args.run_dir, args.still)))
    except OtherCard as e:
        raise SystemExit(f'decode_marker: {e}; the video is kept') from None


if __name__ == '__main__':
    main()

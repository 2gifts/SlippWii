"""Every press of a latency run, not its median: which presses took another number of refreshes
than the rest, or were read too early in the refresh, and where in which game.

    python tools/latency/spread.py RUN_DIR_OR_LOG [...] [--all] [--json]

analyze.py's table gives the median and the 10% to 90% range. A player feels the press that is not
like the others: one in a hundred a refresh later reads as lag that comes and goes, and one a
refresh sooner means the game is not the console's either. For each kind of scene (an online game
at a delay, an offline game, the menus) this prints:

  refreshes  how many presses took each number of refreshes from the reading to the picture;
  lead       how long before its refresh the button was first read down: the reading-to-retrace
             time less the whole refreshes in it. A console's later poll of a refresh is 7.8 ms
             before the retrace, so a real controller's press read earlier than that came with the
             poll before (docs/TESTING.md, "The input delay check"). The harness's bot writes its
             pad at the read itself, at any read: a read the engine makes early (an early renewal)
             shows up here with a long lead, which no controller could give. So with the bot the
             early reads are listed and not judged; with the test controller they count;
  odd        each press that took another number of refreshes: its run, game, about which frame,
             the button, and the probe's own numbers for it.

With a controller in the port beside the bot the probe hears of every read twice, and a button the
bot holds can be followed from its second read: it then shows a refresh sooner than a press takes.
Those presses (a reading gap of microseconds) are counted in a note and not judged.

The last line of an online game's group says whether every press took the same number of
refreshes. The exit code is 1 when one did not, so a batch script can stop on it.

The game's frame is an estimate: the probe counts the retraces in play since the game's frame 125
(latency_probe.c), so a frame shown twice before the press moves it by one.
"""
import argparse
import json
import re
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import analyze  # noqa: E402

REFRESH_US = 16683          # 59.94 a second, by the console's timebase
LEAD_MOST_US = 7800         # the console's later poll of a refresh is 7.8 ms before the retrace
GAME_START = re.compile(r'exi: the game: mode (\d+), stage (\d+), teams \d+, delay (\d+)')
GAME_END = re.compile(r'game over: (\d+) frames')
LAT_N = re.compile(r'LAT n=(\d+) ')


def games_of(path):
    """{press number: (game number from 1, 0 before the first; its stage)} and the games' lengths."""
    game, stage, where, lengths = 0, None, {}, {}
    for line in analyze.log_of(path).read_text(errors='replace').splitlines():
        m = GAME_START.search(line)
        if m:
            game, stage = game + 1, int(m.group(2))
            continue
        m = GAME_END.search(line)
        if m:
            lengths[game] = int(m.group(1))
            continue
        m = LAT_N.search(line)
        if m:
            where[int(m.group(1))] = (game, stage)
    return where, lengths


def lead_us(p):
    """From the reading to the next retrace: what is left of `show` after its whole refreshes. The
    probe's `rf` counts the retraces from the reading to the one that showed the frame, so the first
    of them is the lead and the rest are whole."""
    return p['show'] - (p['refreshes'] - 1) * (p['period'] if 15000 < p['period'] < 18000 else REFRESH_US)


def pct(values, q):
    values = sorted(values)
    return values[min(len(values) - 1, int(q * len(values)))]


def describe(p):
    frame = f"about frame {125 + p['retraces']}" if p['retraces'] else 'frame unknown'
    return (f"{p['run']} game {p['game']} (stage {p['stage']}), {frame}: {analyze.BUTTONS.get(p['bit'], hex(p['bit']))}, "
            f"{p['refreshes']} refreshes, reading to retrace {p['show'] / 1000:.2f} ms (lead {p['lead'] / 1000:.2f}), "
            f"drawn {p['copy'] / 1000:.2f} ms after the reading, {p['copies']} frames drawn before it, "
            f"{p['reads']} reads, line {p['vct_r1']} at the reading")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('logs', nargs='+')
    ap.add_argument('--all', action='store_true', help='every odd press, not the first 20 of a group')
    ap.add_argument('--json', action='store_true', help='one JSON object instead of the text')
    args = ap.parse_args()
    groups = defaultdict(list)
    for log in args.logs:
        where, _ = games_of(log)
        run = Path(log).name if Path(log).is_dir() else Path(log).parent.name
        for p in analyze.read(log):
            # (as analyze.py: a first reading, a stalled scene; a press with its own time is kept whatever its gap,
            # since a stall makes that gap long and the stall is what such a press is for)
            if not ((p['gap'] < 100000 or p['age'] is not None) and p['show'] < 500000):
                continue
            p['run'] = run
            p['game'], p['stage'] = where.get(p['n'], (0, None))
            p['lead'] = lead_us(p)
            groups[analyze.group_name(p)].append(p)
    if not groups:
        sys.exit('no LAT lines: was the build made with --latency, and were buttons pressed?')
    out, alike = {}, True
    for name in sorted(groups):
        g = groups[name]
        by = Counter(p['refreshes'] for p in g)
        usual = by.most_common(1)[0][0]
        show = [p['show'] for p in g if p['refreshes'] == usual]
        lead = [p['lead'] for p in g]
        odd = [p for p in g if p['refreshes'] != usual]
        early = [p for p in g if p['lead'] > LEAD_MOST_US]
        real = sum(1 for p in g if p['age'] is not None)  # (the test controller's presses)
        # (the menus and an offline game without the polling drift fix read at any point of the refresh:
        # only an online game's presses are held to one number)
        held = name.startswith('online game')
        out[name] = dict(presses=len(g), refreshes=dict(sorted(by.items())), usual=usual,
                         show_ms=[round(v / 1000, 2) for v in (min(show), pct(show, 0.01), statistics.median(show),
                                                               pct(show, 0.99), max(show))],
                         lead_ms=[round(v / 1000, 2) for v in (min(lead), statistics.median(lead), max(lead))],
                         early_reads=len(early), test_controller=real,
                         odd=[dict(run=p['run'], game=p['game'], stage=p['stage'], frame=125 + p['retraces'] if p['retraces'] else None,
                                   button=analyze.BUTTONS.get(p['bit'], hex(p['bit'])), refreshes=p['refreshes'],
                                   show_us=p['show'], lead_us=p['lead'], copy_us=p['copy'], copies=p['copies'],
                                   reads=p['reads'], line=p['vct_r1']) for p in odd],
                         held=held)
        # (a controller in the port beside the bot: the probe is told of every read twice, the controller's
        # answer at PADRead's end and then the bot's pad (autoplay.c, tell_probe). The first resets what the
        # probe holds as the port's buttons, so a button the bot still holds a read later reads as pressed
        # anew, and can be followed from its second read: a press that shows a refresh sooner than it took.)
        # Such a press has a reading gap of microseconds. b137's latency run (20261130-223816): 86 presses told
        # twice, 9 of them a refresh sooner; 173 not, none sooner; b125's (no controller in): none of 250.
        twice = [p for p in g if p['gap'] < 1000 and p['age'] is None] if held else []
        doubled = bool(twice)
        false_odd = [p for p in odd if p in twice and p['refreshes'] < usual]
        out[name]['told_twice'] = len(twice)
        out[name]['odd_told_twice'] = len(false_odd)
        if real == len(g):  # the test controller: from the press itself, not from the reading
            total = [p['show'] + p['age'] for p in g]
            out[name]['press_ms'] = [round(v / 1000, 2) for v in (min(total), statistics.median(total), max(total))]
        if args.json:
            continue
        print(f'## {name}: {len(g)} presses')
        if real == len(g):
            t = out[name]['press_ms']
            print(f'  the press itself to the retrace (ms): least {t[0]}, median {t[1]}, most {t[2]} '
                  f'(a spread of up to a controller poll, 8.3 ms, is the press falling between two polls)')
        print('  refreshes from the reading to the picture: ' + ', '.join(f'{k}: {v}' for k, v in sorted(by.items())))
        s = out[name]['show_ms']
        print(f'  reading to retrace at {usual} refreshes (ms): least {s[0]}, 1% {s[1]}, median {s[2]}, 99% {s[3]}, most {s[4]}')
        ld = out[name]['lead_ms']
        print(f'  the reading before its refresh (ms): least {ld[0]}, median {ld[1]}, most {ld[2]}; '
              f'{len(early)} over {LEAD_MOST_US / 1000}'
              + ('' if not early else ' (the test controller: an older answer played)' if real == len(g) else
                 " (the bot's pad taken at an early read: not a controller's timing)"))
        if odd:
            per_game = Counter((p['run'], p['game']) for p in odd)
            print(f'  {len(odd)} not like the rest, in {len(per_game)} games: '
                  + ', '.join(f'{r} game {n}: {c}' for (r, n), c in sorted(per_game.items())))
            for p in odd if args.all else odd[:20]:
                print('    ' + describe(p))
            if not args.all and len(odd) > 20:
                print(f'    ... {len(odd) - 20} more (--all)')
        if doubled and not args.json:
            print(f'  NOTE: {len(twice)} presses have a reading gap under a millisecond: a controller was in the port '
                  f'beside the bot, and the probe was told of each read twice. A button the bot holds can then be '
                  f'followed from its second read and show a refresh sooner: {len(false_odd)} of the {len(odd)} odd '
                  f'presses are of that kind, and are not judged. Run the bot with the port empty.')
        if held and len(odd) > len(false_odd):
            alike = False
        if held:
            odd = [p for p in odd if p not in false_odd]
            print(f'  {"EVERY PRESS ALIKE" if not odd else "NOT ALIKE"}: {len(g) - len(false_odd) - len(odd)} of {len(g) - len(false_odd)} at {usual} refreshes')
        print()
    if args.json:
        print(json.dumps(dict(alike=alike, groups=out)))
    sys.exit(0 if alike else 1)


if __name__ == '__main__':
    main()

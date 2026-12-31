"""PC test of the GV-USB2's decode (decode_marker.py count_fields): what each kind of picture counts as.

A GV-USB2 picture brings one new field, the even and the odd rows in turn; field_reads gives each picture's new
field ('E', 'O', '-' none, 'B' both) and the marker in it. This feeds count_fields made-up games and checks that:
  - steady play (one frame a field) counts nothing, and its minutes come from 59.94 fields a second;
  - a frame shown twice counts 1 held, a frame never shown 1 skipped, in the Wii's units, split as the record splits
    them (before frame 84, 84-300, 300 on) and compared with "rb sh" and "rb ev" per game;
  - the card's own faults count apart and move nothing: a repeated picture (card_slips), a lost field
    (parity_breaks), a lost picture (card_drops), a misread marker (misreads);
  - the marker standing still for half a second (a pause) is out of play.

    python tools/sweep/test_decode_fields.py
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import decode_marker as dm  # noqa: E402


def game(n, holds=(), skips=(), slip_at=(), break_at=(), drop_at=(), misread_at=(), pause_at=None):
    """Pictures of one game of n frames, then 40 pictures without a marker (the game's end). holds/skips: frames
    shown twice / never shown; the faults: before the frame given."""
    out, par, f = [], 'E', 0
    while f < n:
        if f in slip_at:
            out.append(('-', None))
        if f in drop_at:  # (the card lost a whole picture: the next one has both fields new, two frames on)
            f += 1
            out.append(('B', f & 255))
            f += 1
            continue
        if f in break_at:  # (a field lost: its turn used up, so the next field seen has the last one's rows, two on)
            f += 1
            par = 'O' if par == 'E' else 'E'
            continue
        if f in misread_at:
            out.append((par, (f + 128) & 255))
            par = 'O' if par == 'E' else 'E'
        if f == pause_at:
            for _ in range(60):
                out.append((par, f & 255))
                par = 'O' if par == 'E' else 'E'
        out.append((par, f & 255))
        par = 'O' if par == 'E' else 'E'
        if f in holds:
            out.append((par, f & 255))
            par = 'O' if par == 'E' else 'E'
        f += 2 if f + 1 in skips else 1
    return out + [(par if i % 2 == 0 else ('O' if par == 'E' else 'E'), None) for i in range(40)]


def rec(start=(0, 0), after=(0, 0), events=()):
    return {'start': start, 'after': after, 'events': list(events)}


def main():
    fails = []

    def check(name, got, want):
        if got != want:
            fails.append(f'{name}: {got} (want {want})')

    o = dm.count_fields(game(3000), [rec()])
    check('steady: nothing counted', (o['off_rhythm_steps'], o['card_start'], o['card_play'], o['parity_breaks']),
          (0, 0, 0, 0))
    check('steady: minutes in play', o['minutes_in_play'], round((2999 - 30 - 84 + 1) / 59.94 / 60, 2))  # (84 to the end's 30)

    o = dm.count_fields(game(3000, holds={50, 150, 1000}, skips={200, 2000, 2500}),
                        [rec((2, 1), (1, 2), [(1000, 2, 1), (2000, 1, 2), (2500, 1, 2)])])
    check('countdown, start, play', (o['card_countdown'], o['card_start'], o['card_play']), (1, 2, 3))
    check('held, skipped in play', (o['frames_held'], o['frames_skipped']), (2, 3))
    check('= the record', (o['off_rhythm_not_in_record'], o['in_record_not_seen']), (0, 0))
    check('rb ev seen one for one', (o['record_events'], o['record_events_seen']), (3, 3))

    o = dm.count_fields(game(3000, holds={1000}), [rec()])
    check('the card sees one the record lacks', (o['off_rhythm_not_in_record'], o['first_not_in_record']), (1, [[0, 1000, 0]]))
    o = dm.count_fields(game(3000), [rec((0, 0), (1, 0), [(1000, 2, 1)])])
    check('the record has one the card lacks', (o['in_record_not_seen'], o['record_events_seen']), (1, 0))

    o = dm.count_fields(game(3000, slip_at={500}, break_at={700}, drop_at={900}, misread_at={1100}), [rec()])
    check('card faults counted', (o['card_slips'], o['parity_breaks'], o['card_drops'], o['misreads']), (1, 1, 1, 1))
    check('card faults are no stutter', (o['card_start'], o['card_play']), (0, 0))

    o = dm.count_fields(game(3000, holds={2985}, skips={2990}), [rec()])
    check("a game's last 30 frames are its end", (o['card_play'], o['at_a_game_end']), (0, 2))
    r = rec()
    r['length'] = 2500  # (the Wii's "game over" count rules where the end is)
    o = dm.count_fields(game(3000, holds={2400, 2600}), [r])
    check("the end from the Wii's game over", (o['card_play'], o['at_a_game_end']), (1, 1))

    o = dm.count_fields(game(3000, pause_at=1500), [rec()])
    check('a pause is out of play', (o['card_play'], o['off_rhythm_steps']), (0, 0))

    o = dm.count_fields(game(3000) + game(3000, holds={400}), [rec(), rec((0, 0), (1, 0))])
    check('two games, each its own record', (o['stretches'], o['off_rhythm_not_in_record'], o['events_play']),
          (2, 0, [[1, 400, 0]]))

    for f in fails:
        print('FAIL:', f)
    print('PASS' if not fails else f'{len(fails)} FAILED')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()

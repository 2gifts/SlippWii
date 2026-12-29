"""analyze.py's levels(): the delays a row's presses were shown at. Run: python tools/latency/test_levels.py"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from analyze import levels, played  # noqa: E402


def check(name, got, want):
    ok = got == want
    print(f'{name}: {"PASS" if ok else "FAIL"} {got}' + ('' if ok else f' (want {want})'))
    return ok


def main():
    ok = True
    # one delay: every press the same
    ok &= check('one level', levels([40.4] * 100 + [40.5] * 3), [[40.4, 103]])
    # the 60 ms run of 12-09: two games at step 0, two at step 1, with a few presses in between that chained the two
    # into one in the first version (cut at gaps over 3 ms); the refresh count calls all of these 3
    bridged = [40.4] * 48 + [48.4] * 61 + [42.8, 43.0, 43.8, 43.8, 45.6, 46.2, 50.0, 50.0]
    got = levels(bridged)
    ok &= check('two levels bridged', [lv[0] for lv in got[:2]], [48.4, 40.4])
    ok &= check('the rest apart', got[-1][0], None)
    # a stall's lone presses are no level of their own
    ok &= check('stall presses apart', levels([57.1] * 40 + [140.2, 210.9, 296.0]), [[57.1, 40], [None, 3]])
    # a level needs 3 presses and 5% of the row
    ok &= check('too few for a level', levels([40.4] * 100 + [48.4] * 4), [[40.4, 100], [None, 4]])
    ok &= check('enough for a level', levels([40.4] * 50 + [48.4] * 5), [[40.4, 50], [48.4, 5]])
    ok &= check('nothing', levels([]), [])
    # next to an extra read: by the read that plays it, whichever read saw it first; one truly off stays off
    def press(gap, show):
        return dict(gap=gap, show=show)
    steady = [press(16683, 40400)] * 20
    ok &= check('seen by the extra read', levels(played(steady + [press(10000, 40400 + 6683)] * 3)), [[40.4, 23]])
    ok &= check('by the read after it', levels(played(steady + [press(6683, 40400)] * 3)), [[40.4, 23]])
    ok &= check('one a refresh late', levels(played(steady + [press(10000, 57083 + 6683)] * 3)), [[40.4, 20], [57.1, 3]])
    ok &= check('no regular read', len(played([press(9000, 48000)])), 1)
    print('levels:', 'all PASS' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())

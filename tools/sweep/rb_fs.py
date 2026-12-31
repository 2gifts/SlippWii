"""Reads the marker build's "rb fs" lines (rollback.c, fs_check): does a load give the fighters back
the state their frame started with?

    python tools/sweep/rb_fs.py RUN_DIR [RUN_DIR ...]
    python tools/sweep/rb_fs.py --fr RUN_DIR GAME FRAME|all     (the shield-hitlag records, "rb fr")

For each game: loads that gave back the newest start of their frame (ok), an older timeline's (stale),
or neither (other); captures that matched the start of the frame they were taken in; the words that
differed; and each difference kept (the first 8 a game), by name.

The self-check: "rb fc" holds the newest start the engine kept at the game's end, ports 1 and 2's action,
x and stick x. The game's frame counter runs on after the game ends with the fighters still, so it is
matched against the Wii's replay's last frames, and the frame that matches is printed.

"rb fu" (ring-check): UCF's pad ring (rollback.c, codeset_bounds) at each load against its frame's start, by
a sum. "rb fk": the codeset's 512-byte chunks (the ring left out) that changed in play, with their offset
from the codeset's start and how many of the chunk's visits (one chunk a loop) found it changed. If none does, the offsets in fs_off are wrong and nothing
else here can be trusted."""
import glob
import os
import re
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import slp_compare as s  # noqa: E402

NAMES = ['action', 'x'] + ['%s%d.%s' % (k, n, a) for k in ('lstick', 'cstick') for n in range(3) for a in 'xy'] + \
        ['trigger0', 'trigger1', 'trigger2', 'held0', 'held1', 'held2', 'pressed', 'released',
         'timers 670-673', 'timers 674-677', 'timers 678-67b', 'timers 67c-67f', 'timers 680-683', 'timers 684-687',
         'hitlag', 'flags 2218', 'flags 221c', 'flags 2224']
FIGHTER = ['P1', 'P1 Nana', 'P2', 'P2 Nana']
KIND = {0: 'capture', 1: 'load, stale', 3: 'load'}
FLOATS = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 28}


def val(i, v):
    if i in FLOATS:
        return '%.4f' % struct.unpack('>f', struct.pack('>I', v))[0]
    return '%08x' % v


def games(log):
    out, cur = [], None
    for line in open(log, errors='replace'):
        m = re.search(r'rb f([smxcruk]) ?(.*)', line)
        if not m:
            continue
        w = m.group(2).replace('|', ' ').split()
        if m.group(1) == 's':
            cur = {'fs': [int(x) for x in w], 'fx': [], 'fr': []}
            out.append(cur)
        elif cur is not None and m.group(1) == 'm':
            cur['fm'] = [int(x, 16) for x in w]
        elif cur is not None and m.group(1) == 'x':
            cur['fx'].append([int(x, 16) for x in w])
        elif cur is not None and m.group(1) == 'r':
            cur['fr'].append([int(x, 16) for x in w])
        elif cur is not None and m.group(1) == 'u':
            cur['fu'] = [int(x) for x in w]
        elif cur is not None and m.group(1) == 'k':
            cur['fk'] = [int(w[0])] + [int(x, 16) for x in w[1:]]
        elif cur is not None and m.group(1) == 'c':
            cur['fc'] = [int(x, 16) for x in w]
    return out


def selfcheck(slp, fc):
    _, a = s.index(slp)
    frame, off = fc[0], fc[1] - (1 << 32) if fc[1] >> 31 else fc[1]
    want = [(fc[2], fc[3], fc[4]), (fc[5], fc[6], fc[7])]
    hits = []
    last = max(k[0] for k in a if k[1] == 0x38)
    for f in range(last, last - 8, -1):
        d = f
        ok = True
        for port in (0, 1):
            pre, post = a.get((f, 0x37, port, 0)), a.get((f, 0x38, port, 0))
            if pre is None or post is None:
                ok = False
                break
            act, x, st = want[port]
            if s.field(post, 0x08, 2, '>H') != act & 0xFFFF or \
               struct.pack('>f', s.field(post, 0x0A, 4, '>f')) != struct.pack('>I', x):
                # action and x only: the stick may move after the game ends (b120: 22 of 105 games)
                ok = False
                break
        if ok:
            hits.append(d)
    return hits


def f32(v):
    return struct.unpack('>f', struct.pack('>I', v))[0]


def show_fr(g, around):
    """the shield-hitlag records near frame `around` (the game's frame, as "rb fr" has it)"""
    for r in g['fr']:
        if around is None or abs(r[0] - around) <= 12:
            k, kind = r[1] >> 4, r[1] & 15
            print('  fr %5d %-7s %-6s x %8.2f stick %7.4f last %7.4f slot2 %7.4f timer670 %3d allow_sdi %d flags2218 %08x' % (
                r[0], FIGHTER[k], ('load' if kind & 1 else '') + ('pass' if kind & 2 else '') or 'start', f32(r[2]), f32(r[3]), f32(r[4]),
                f32(r[5]), r[6] >> 24, r[7] >> 13 & 1, r[7]))


def main():
    if len(sys.argv) > 2 and sys.argv[1] == '--fr':
        # --fr RUN GAME FRAME: the records near a frame (FRAME: the game's, or "all")
        g = games(os.path.join(sys.argv[2], 'wii.log'))[int(sys.argv[3]) - 1]
        show_fr(g, None if sys.argv[4] == 'all' else int(sys.argv[4]))
        return
    for run in sys.argv[1:]:
        slps = sorted(glob.glob(os.path.join(run, 'wii-replays', '*.slp')))
        for n, g in enumerate(games(os.path.join(run, 'wii.log'))):
            ok, stale, other, noslot, csame, cnone, cdiff, nrec, offc, offl = (g['fs'] + [0] * 10)[:10]
            print('%s game %d: loads %d ok, %d stale, %d other, %d with no start kept; captures %d same, %d differing, %d with none'
                  % (os.path.basename(run), n + 1, ok, stale, other, noslot, csame, cdiff, cnone))
            if 'fc' in g and n < len(slps):
                hits = selfcheck(slps[n], g['fc'])
                print('  self-check against %s: %s' % (os.path.basename(slps[n]),
                      "the start kept at the end (game frame %d) is the end of the replay's frame %s" % (g['fc'][0], hits)
                      if hits else 'NO MATCH: the offsets cannot be trusted'))
            for kind, masks in (('captures', g.get('fm', [0] * 8)[:4]), ('loads', g.get('fm', [0] * 8)[4:])):
                for k, m in enumerate(masks):
                    if m:
                        print('  %s, %s differed in: %s' % (kind, FIGHTER[k], ', '.join(NAMES[i] for i in range(32) if m >> i & 1)))
            if 'fu' in g:
                print("  UCF's ring at loads: %d ok, %d stale, %d other, %d with no start kept; captures differing %d" % tuple(g['fu'][:5]))
            if 'fk' in g:
                # (from ring-check's second commit the size of the codeset follows the count)
                k = g['fk']
                sized = len(k) > 1 and k[1] < 0x100000  # (a chunk's entry is its offset << 12: far larger)
                print('  codeset chunks changed in play: %d%s%s' % (k[0], ' (codeset 0x%x bytes)' % k[1] if sized else '', ''.join(
                    ' | +0x%x: %d' % (v >> 12, v & 0xFFF) for v in k[2 if sized else 1:])))
            print('  %d shield-hitlag records kept (rb fr; --fr RUN GAME FRAME to read them)' % len(g['fr']))
            for r in g['fx']:
                kind, k, frame = r[0] >> 28, r[0] >> 24 & 15, r[0] & 0xFFFFFF
                i1, i2 = r[2] >> 8 & 0xFF, r[2] & 0xFF
                txt = '%s %s -> %s' % (NAMES[i1], val(i1, r[3]), val(i1, r[4]))
                if i2 != 0xFF:
                    txt += ', %s %s -> %s' % (NAMES[i2], val(i2, r[5]), val(i2, r[6]))
                print('  %s of game frame %d (Slippi %d), %s: %s (kept start -> now)' % (KIND.get(kind, kind), frame, r[7] - (1 << 32) if r[7] >> 31 else r[7], FIGHTER[k], txt))


if __name__ == '__main__':
    main()

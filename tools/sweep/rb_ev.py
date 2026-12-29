"""Decodes a marker build's 'rb ev' lines (rollback.c, rb_trace_hook): each frame shown again or
skipped in play, with the 4 passes before it and the one running at that refresh.

    python tools/sweep/rb_ev.py build/sweep/runs/RUN-ID/wii.log [...]

A line: 'rb ev N g/d LINE SHOWN' and 9 words. N: frames shown this game; g: refreshes the frame
before stayed up (2: shown twice); d: how far the frame moved on (2: one skipped); LINE: the video
line at the flip; SHOWN: the low 16 bits of the logic frame put up. Then 4 passes, oldest first, two
words each: loops << 24 | where its pad was read in the refresh (128 us units) << 16 | its us from the
read to its end; the input wait's us << 16 | the low 16 bits of the logic frame it ended on. A pass's
record is written when the next pass starts, and with the early poll the next frame's input wait comes
before that start: the wait printed on a row is the next row's frame's. Last, the
pass running at the refresh: loops << 24 | where it started << 16 | its us so far.

For each event it marks the pass whose frame was shown (its frame == SHOWN). A pass's "end" is where in
the refresh its game work ended (HSD_PerfSetTotalTime); the frame still has its drawing to do, so the
deadline is the frame's drawn (HSD_VIDrawDoneXFB), not this end: a '!' only marks a pass over a field.
(Builds before 43f78e0 write the pad queue and direct_is where the frame is now, and no running pass.)

Builds with the 'rb ef' line add, after each event, the 4 frames copied last: when the copy to a frame
buffer was asked for (HSD_VICopyXFBAsync, the CPU's part done) and when it was drawn (the GPU's), in ms
from the last retrace (negative: before it; field -1 is the refresh before). The frame shown is marked '>'.
"""
import re
import sys

FIELD_MS = 16.683
EF_MS = 244 / 60750.0   # rb ef's unit: 244 timebase ticks (60.75 MHz), about 4 us


def pass_words(r0, r1):
    return {'loops': r0 >> 24, 'start': ((r0 >> 16) & 0xFF) * 0.128, 'busy': (r0 & 0xFFFF) / 1000,
            'wait': (r1 >> 16) / 1000, 'frame': r1 & 0xFFFF}


def fmt(p):
    end = p['start'] + p['busy']
    return '%dL read %4.1f work %4.1f end %5.1f%s wait %4.1f fr %d' % (
        p['loops'], p['start'], p['busy'], end, '!' if p['busy'] > FIELD_MS else ' ', p['wait'], p['frame'])


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def frames(words, shown):
    rows = []
    for i in range(4):
        a, b = words[2 * i], words[2 * i + 1]
        drawn = None if (b >> 16) == 0x7FFF else s16(b >> 16) * EF_MS
        rows.append((s16(a & 0xFFFF) * EF_MS, a >> 16, drawn))
    for copy, f, drawn in sorted(rows):
        if drawn is None:
            d = '  not drawn'
        else:
            d = 'drawn %6.1f (field %d), gpu %4.1f' % (drawn, drawn // FIELD_MS, drawn - copy)
        print('   %s fr %5d copy %6.1f (field %d), %s' % ('>' if f == shown else ' ', f, copy, copy // FIELD_MS, d))


def main():
    for path in sys.argv[1:]:
        text = open(path, encoding='utf-8', errors='replace').read()
        for m in re.finditer(r'rb ev (\d+) (\d+)/(\d+) (\d+) (\d+) ((?:[0-9a-f]{8}[ |]*){9})'
                             r'(?:\n\S+ PERF rb ef ((?:[0-9a-f]{8}[ |]*){8}))?', text):
            n, g, d, line, shown = (int(x) for x in m.groups()[:5])
            w = [int(x, 16) for x in re.findall(r'[0-9a-f]{8}', m.group(6))]
            passes = [pass_words(w[2 * i], w[2 * i + 1]) for i in range(4)]
            run = w[8]
            print('%s: shown %d, frame %d, %d/%d at line %d' % (path[-40:], n, shown, g, d, line))
            for p in passes:
                print('   %s %s' % ('>' if p['frame'] == shown else ' ', fmt(p)))
            print('   running: %dL started %4.1f, %4.1f ms so far' % (run >> 24, ((run >> 16) & 0xFF) * 0.128,
                                                                      (run & 0xFFFF) / 1000))
            if not any(p['frame'] == shown for p in passes):
                print('   (the frame shown is no finished pass\'s: the running one, or older)')
            if m.group(7):
                frames([int(x, 16) for x in re.findall(r'[0-9a-f]{8}', m.group(7))], shown)


if __name__ == '__main__':
    main()

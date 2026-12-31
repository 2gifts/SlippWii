"""PC test of the bot's presses on the clock (autoplay.c clock_press, run_sweep.py --clock-presses).

Compiles clock_press, with the bot's structs, for the PC against a time base the test sets, and reads it the way
the Wii does: a PADRead every half refresh, the probe's decoding of the six analog values
(tools/latency/analyze.py inband_age_us). It checks that:
  - every read of a held press returns its true age (to the 16 us unit) and its number;
  - each press is held 20 to 100 ms and the next starts 2.5 to 3.3 s after it (the probe is free again by then);
  - a console whose fresh controller answers come once a refresh (the menus), or 7 to 17 ms apart (an online
    game, measured on 20261208-033220), with no stall, reads every press: none missing;
  - a press that falls wholly inside a stall (no reads) is never returned, and its number is missing from the
    presses seen: the sign analyze.py counts as lost;
  - the settings sit where build_autoplay.py writes them (0xCA on) and the bot fits its 0x200 bytes.

    python tools/sweep/test_clock_press.py
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'latency'))
import analyze  # noqa: E402

SRC = ROOT / 'tools' / 'sweep' / 'autoplay' / 'autoplay.c'
TB_MS = 60750
HALF = 16.6834 / 2  # ms between two PADReads


def extract():
    """The parts of autoplay.c clock_press needs, for a PC: the types, B_LEFT, the two time constants and it."""
    c = SRC.read_text()
    types = re.search(r'typedef unsigned char u8;.*?\} Pad;', c, re.S).group(0)
    bot = re.search(r'typedef struct \{\n\t/\* filled in by build_autoplay\.py \*/.*?\} Bot;', c, re.S).group(0)
    defines = '\n'.join(re.findall(r'^#define (?:B_LEFT|TB_MS|TB_16US) .*$', c, re.M))
    fn = re.search(r'^static void clock_press\(Bot \*b, Pad \*o\)\n\{.*?^\}', c, re.S | re.M).group(0)
    return types, bot, defines, fn


HARNESS = r'''
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
%(types)s
#define MAGIC 0x4155544Fu
#define PLAN_MAX 64
%(bot)s
%(defines)s
static u32 fake_tb;
static u32 time_base(void) { return fake_tb; }
%(fn)s
int main(int argc, char **argv)
{
	/* argv: reads as "t_ms" lines on stdin; prints per read: t_ms button sx sy cx cy l r */
	static Bot b;
	char line[64];
	printf("offsets %%zu %%zu %%zu %%zu %%zu %%zu %%zu\n", offsetof(Bot, hands_off), offsetof(Bot, clock),
	       offsetof(Bot, clock_n), offsetof(Bot, clock_at), offsetof(Bot, clock_len), offsetof(Bot, clock_rng),
	       sizeof(Bot));
	b.seed = 7;
	b.clock = 1;
	while (fgets(line, sizeof line, stdin)) {
		double t = atof(line);
		Pad o = {0};
		fake_tb = (u32)(unsigned long long)(1000000.0 + t * TB_MS);	/* (wraps every 70.7 s, as the Wii's does) */
		clock_press(&b, &o);
		printf("%%.3f %%u %%d %%d %%d %%d %%u %%u %%u %%u %%u\n", t, o.button, o.sx, o.sy, o.cx, o.cy, o.l, o.r,
		       b.clock_n, b.clock_at, b.clock_len);
	}
	return 0;
}
'''


def build(tmp):
    types, bot, defines, fn = extract()
    src = Path(tmp) / 'clock.c'
    src.write_text(HARNESS % dict(types=types, bot=bot, defines=defines, fn=fn))
    exe = Path(tmp) / 'clock.exe'
    r = subprocess.run([sys.executable, '-m', 'ziglang', 'cc', '-O1', '-o', str(exe), str(src)],
                       capture_output=True, text=True)
    if r.returncode:
        sys.exit('compile failed:\n' + r.stderr[-2000:])
    return exe


def run(exe, times):
    r = subprocess.run([str(exe)], input=''.join(f'{t:.4f}\n' for t in times), capture_output=True, text=True,
                       check=True)
    lines = r.stdout.splitlines()
    offsets = [int(x) for x in lines[0].split()[1:]]
    reads = []
    for l in lines[1:]:
        f = l.split()
        t, button = float(f[0]), int(f[1])
        ib = bytes(int(x) & 0xFF for x in f[2:8])
        reads.append(dict(t=t, held=bool(button & 1), ib=ib, n=int(f[8]), at=int(f[9]), len=int(f[10])))
    return offsets, reads


def presses_seen(reads):
    """Per press number (mod 16) as the probe would take it: the first read with the button down."""
    seen, prev = [], False
    for r in reads:
        if r['held'] and not prev:
            seen.append(r)
        prev = r['held']
    return seen


def main():
    fails = []
    with tempfile.TemporaryDirectory() as tmp:
        exe = build(tmp)
        # 1. a steady console: a read every half refresh for 60 s
        times = [i * HALF for i in range(int(60000 / HALF))]
        offsets, reads = run(exe, times)
        hands_off, clock, clock_n, clock_at, clock_len, clock_rng, size = offsets
        if (hands_off, clock, clock_n, clock_at, clock_len, clock_rng) != (0xC9, 0xCA, 0xCB, 0xCC, 0xD0, 0xD4):
            fails.append(f'offsets {offsets}: build_autoplay.py writes clock at 0xCA, the state follows at 0xCB-0xD7')
        if size > 0x200:
            fails.append(f'the Bot is {size:#x} bytes, glue.s reserves 0x200')
        held = [r for r in reads if r['held']]
        bad = 0
        for r in held:
            age = analyze.inband_age_us(r['ib'])
            # the press began at clock_at (ticks from the test's 1000000 origin)
            true_us = ((int(1000000 + r['t'] * TB_MS) - r['at']) % 2**32) / TB_MS * 1000
            if age is None or abs(age - true_us) > 16:
                bad += 1
        if bad or not held:
            fails.append(f'steady: {bad} of {len(held)} held reads decode to a wrong age')
        seen = presses_seen(reads)
        nums = [16 + (r['n'] & 15) for r in seen]
        if [r['ib'][4] for r in seen] != nums:
            fails.append('steady: a press carries another number than its own')
        if any((b - a) % 16 != 1 for a, b in zip(nums, nums[1:])):
            fails.append(f'steady: numbers not consecutive: {nums[:20]}')
        starts = [r['t'] for r in seen]
        gaps = [b - a for a, b in zip(starts, starts[1:])]
        if not gaps or min(gaps) < 2500 - HALF or max(gaps) > 3300 + HALF:
            fails.append(f'steady: presses {min(gaps):.0f} to {max(gaps):.0f} ms apart (2500 to 3300)')
        lens = [r['len'] / TB_MS for r in seen]
        if min(lens) < 20 or max(lens) > 100:
            fails.append(f'steady: holds {min(lens):.0f} to {max(lens):.0f} ms (20 to 100)')
        print(f'steady: {len(seen)} presses in 60 s, {len(held)} reads held, ages exact, numbers consecutive, '
              f'gaps {min(gaps):.0f}-{max(gaps):.0f} ms, holds {min(lens):.0f}-{max(lens):.0f} ms')

        # 1b. fresh answers once a refresh, and 7 to 17 ms apart, for 10 minutes each: every press read
        import random
        rnd = random.Random(7)
        for name, step in (('once a refresh', lambda: 16.6834 + rnd.uniform(-0.3, 0.3)),
                           ('7 to 17 ms apart', lambda: rnd.uniform(7.0, 16.8))):
            ts, t = [], rnd.uniform(0, 16.68)
            while t < 600000:
                ts.append(t)
                t += step()
            _, r1 = run(exe, ts)
            s1 = presses_seen(r1)
            made = sum(1 for a, b in zip(r1, r1[1:]) if b['n'] != a['n']) + (1 if r1[-1]['held'] else 0)
            miss = sum((b['ib'][4] - a['ib'][4]) % 16 - 1 for a, b in zip(s1, s1[1:]))
            if miss or len(s1) < made:
                fails.append(f'reads {name}: {miss} numbers missing, {len(s1)} presses read of {made}')
            print(f'reads {name}: {len(s1)} presses in 10 minutes, every one read, {miss} missing')

        # 2. the same console with a stall of 150 ms over the 5th press (no reads from 40 ms before it)
        s0 = seen[4]['t'] - 40
        stalled = [t for t in times if not s0 <= t < s0 + 150]
        _, reads2 = run(exe, stalled)
        seen2 = presses_seen(reads2)
        nums2 = [r['ib'][4] for r in seen2]
        missing = sum((b - a) % 16 - 1 for a, b in zip(nums2, nums2[1:]))
        if missing != 1 or len(seen2) != len(seen) - 1:
            fails.append(f'stall: {missing} numbers missing, {len(seen2)} presses seen of {len(seen)} (1 lost)')
        print(f'stall over press 5: {len(seen2)} presses seen, {missing} number missing')

        # 3. a stall of 40 ms that starts inside a press of 70 ms or more: it is returned late, with its true age
        p = next(r for r in seen[7:] if r['len'] / TB_MS >= 70)
        s0 = p['t'] + 1
        late = [t for t in times if not s0 <= t < s0 + 40]
        _, reads3 = run(exe, late)
        after = [r for r in reads3 if r['t'] >= s0 + 40 and r['held'] and r['n'] == p['n']]
        if after:
            age = analyze.inband_age_us(after[0]['ib'])
            true_us = ((int(1000000 + after[0]['t'] * TB_MS) - after[0]['at']) % 2**32) / TB_MS * 1000
            if abs(age - true_us) > 16:
                fails.append(f'late: age {age} us, true {true_us:.0f}')
            print(f'stall inside a press of {p["len"] / TB_MS:.0f} ms: read again after it with age {age / 1000:.1f} ms')
        else:
            fails.append('late: the press held through the stall was never read after it')

        # 4. analyze.py's count, from the probe's reports of scenario 2: one press never read (the stall), and
        # one more read and never played (taken out of the reports, the probe's timeout counted after it)
        reports, timeouts = [], 0
        for i, r in enumerate(seen2):
            if i == 10:
                timeouts += 1
                continue
            age = analyze.inband_age_us(r['ib'])
            reports.append(dict(ib=r['ib'], age=age, gap=age + 4000, show=33000, retraces=100 + i,
                                timeouts=timeouts, log='x', scene=0x08000002, delay=1, clock=True))
        c = analyze.clock_summary(reports)['online game, delay 1, presses on the clock']
        if (c['presses'], c['shown'], c['lost_unread'], c['lost_unplayed'], c['ages_wrong']) !=                 (len(seen2) + 1, len(seen2) - 1, 1, 1, 0):
            fails.append(f'analyze: {c}')
        reports[3]['gap'] = reports[3]['age'] - 500  # (an age the read before it contradicts: the instrument's error)
        if analyze.clock_summary(reports)['online game, delay 1, presses on the clock']['ages_wrong'] != 1:
            fails.append('analyze: an age over the gap before it not counted')
        print(f'analyze.py: {c["presses"]} presses, {c["shown"]} shown, {c["lost_unread"]} never read, '
              f'{c["lost_unplayed"]} read and never played')
    for f in fails:
        print('FAIL:', f)
    print('PASS' if not fails else f'{len(fails)} FAILED')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()

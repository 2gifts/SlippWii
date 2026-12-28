"""FEASIBILITY ONLY: checks rf_report.c's exact f32 decimals against Python (PC build at argv[1])."""
import random, struct, subprocess, sys
from decimal import Decimal
random.seed(4)
pats = [0, 0x80000000, 1, 0x7F7FFFFF, 0x3F800000, 0x43163333, 0x4F7FFFFF, 0x4F800000, 0x00800000, 0x7F800000, 0x7FC00000]
pats += [random.getrandbits(32) for _ in range(20000)]
pats += [struct.unpack('>I', struct.pack('>f', random.uniform(0, 999)))[0] for _ in range(20000)]
p = subprocess.run([sys.argv[1]], input=''.join(f'{x:08x}\n' for x in pats), capture_output=True, text=True)
lines = p.stdout.splitlines()
bad = checked = refused = 0
for x, line in zip(pats, lines):
    got = line.split()[1]
    f = struct.unpack('>f', struct.pack('>I', x))[0]
    want_ok = f == f and abs(f) != float('inf') and abs(f) < 2 ** 32
    if got == 'ERR':
        refused += 1
        bad += want_ok
        continue
    checked += 1
    if Decimal(got) != Decimal(f) or float(got) != f:
        bad += 1
        print('MISMATCH', hex(x), got)
print(f'{checked} exact, {refused} refused (inf, NaN, 2^32 and over), {bad} wrong')
print(lines[-1][:400])
sys.exit(1 if bad else 0)

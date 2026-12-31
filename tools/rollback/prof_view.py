"""Where a game's frames spend their time: the profiler's samples ("rb f", build_online_boot.py --rollback-prof), by function.

    python tools/rollback/prof_view.py RUN/wii.log SYMBOLS [GAME]

SYMBOLS: the Melee decompilation's symbols.txt for GALE01 ("name = .text:0x80003100; // type:function size:0x..."). A
sample is a 256-byte piece of code, shared out by the bytes each function has in it. Addresses it does not know (the
codes, the engine) are named by region.
"""
import re
import sys

log, symbols = open(sys.argv[1], encoding='utf-8', errors='replace').read(), sys.argv[2]
funcs = sorted((int(m[2], 16), int(m[3], 16), m[1]) for m in re.finditer(
    r'^(\S+) = \.\w+:0x([0-9A-Fa-f]+);.*?type:function.*?size:0x([0-9A-Fa-f]+)', open(symbols, encoding='utf-8').read(), re.M))
games = []
for line in log.splitlines():
    m = re.search(r'PERF rb f\b(.*)', line)
    if m:
        if not games or games[-1][1]:
            games.append([{}, False])
        for a, n in re.findall(r'([0-9a-f]{6,8}):(\d+)', m[1]):
            games[-1][0][int(a, 16)] = games[-1][0].get(int(a, 16), 0) + int(n)
    elif 'PERF rb w' in line and games:
        games[-1][1] = True
only = int(sys.argv[3]) if len(sys.argv) > 3 else None
for g, (pieces, _) in enumerate(games, 1):
    if only and g != only:
        continue
    total, by = sum(pieces.values()), {}
    for a, n in pieces.items():
        near = [(max(0, min(a + 256, s + z) - max(a, s)), name) for s, z, name in funcs if s < a + 256 and s + z > a]
        near = near or [(1, f'{a & 0xFFFF0000:08x} (codes or the engine)')]
        for z, name in near:
            by[name] = by.get(name, 0) + n * z / sum(z for z, _ in near)
    print(f'game {g}: {total} samples in the pieces listed')
    for name, n in sorted(by.items(), key=lambda x: -x[1])[:45]:
        print(f'  {100 * n / total:5.1f}%  {name}')

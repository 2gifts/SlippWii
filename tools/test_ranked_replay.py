"""Task 11's cases (docs/RANKED_PLAN.md): Ranked's replay capture and upload body
(Nintendont/kernel/slippi_online/so_replay_reader.c, so_ranked_replay.c, so_gzip.c: the stream compressed
as it is read, into the RAM pool, the body assembled around it at the PUT) built for this PC as tests/replay_tool.c, checked with Python's zlib and task 03's decoder of the
PUT body (tools/sweep/ranked_fake.py unwrap_raw, Slippi's queue.rs add_slp_header_and_footer).

    python tools/test_ranked_replay.py [--cc "python -m ziglang cc"] [--replays DIR_OR_SLP ...]

1. so_gzip (raw DEFLATE) on inputs made to strain it (nothing, one byte, zeros, random bytes, every byte
   value, Fibonacci-weighted symbols that need Huffman's length limits): zlib gives each back exactly.
2. Real games through a simulated ring: Wii replays (.slp; by default up to five from the harness's
   runs, the longest and Ice Climbers ones among them; skipped when there are none) with their Game
   Start given a test set's match ID, game and tiebreak indices (a tiebreak among them). Direct
   writes, the engine's batched ones, a ring that wraps many times, BD before and after 0x39, all
   pending at once, a reader that falls a ring behind. Every body that comes out is exactly
   gzip(wrapper(the game's raw events)), and only those games come out whose stream was whole.
3. The PUT's 10,000,000 bytes: a game whose body would pass it refused, no body; with the limit set to
   one game's exact body, that body kept, and one byte less refused.

Reads the replays only. The output names cases and numbers, never a path, a name or a code.
"""
import argparse
import os
import random
import shlex
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/sweep'))
import ranked_fake as rf  # noqa: E402

SRC = ROOT / 'Nintendont/kernel/slippi_online'
RUNS = ROOT / 'build/sweep/runs'	# the harness's runs, in the checkout that runs it
MATCH = b'mode.ranked-local-test'
GS_MATCH_ID, GS_GAME, GS_TIEBREAK = 0x2BE, 0x2F1, 0x2F5	# SendGameInfo.asm, from the 0x36 command byte

failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")
    return ok


def build(cc, out):
    exe = out / 'replay_tool.exe'
    cmd = shlex.split(cc) + ['-std=gnu99', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                             '-fsanitize=undefined', '-fsanitize-trap=undefined',
                             f'-I{SRC / "tests/shim"}', f'-I{SRC / "tests"}', f'-I{SRC}',
                             str(SRC / 'tests/replay_tool.c'),
                             str(SRC / 'so_gzip.c'), str(SRC / 'so_replay_reader.c'),
                             str(SRC / 'so_ranked_replay.c'), '-o', str(exe)]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode:
        print(p.stdout + p.stderr)
        sys.exit('test_ranked_replay: the tool does not build')
    return exe


def raw_of(slp):
    """The raw events of a .slp, or None."""
    d = slp.read_bytes()
    i = d.find(b'raw[$U#l')
    if i < 0:
        return None
    n = struct.unpack('>I', d[i + 8:i + 12])[0]
    raw = d[i + 12:i + 12 + n]
    return raw if len(raw) == n and raw[:1] == b'\x35' else None


def commands(raw):
    """The stream's commands by its own 0x35 table: (offset, command, length)."""
    sizes = {0x35: raw[1]}
    for k in range(2, raw[1] + 1, 3):
        sizes[raw[k]] = struct.unpack('>H', raw[k + 1:k + 3])[0]
    at = 0
    while at < len(raw):
        n = sizes[raw[at]] + 1
        yield at, raw[at], n
        at += n


def with_identity(raw, game, tiebreak):
    """The raw events with the Game Start given the test set's identity (its size checked)."""
    b = bytearray(raw)
    for at, cmd, n in commands(raw):
        if cmd == 0x36:
            if n < GS_TIEBREAK + 4:
                return None
            b[at + GS_MATCH_ID:at + GS_MATCH_ID + 51] = MATCH.ljust(51, b'\0')
            b[at + GS_GAME:at + GS_GAME + 4] = struct.pack('>I', game)
            b[at + GS_TIEBREAK:at + GS_TIEBREAK + 4] = struct.pack('>I', tiebreak)
            return bytes(b)
    return None


def is_ice_climbers(raw):
    for at, cmd, n in commands(raw):
        if cmd == 0x36:
            return any(raw[at + 0x65 + 0x24 * p] == 14 for p in range(4))
    return False


def pick_replays(paths, want=5):
    """Up to `want` usable Wii replays: the longest, Ice Climbers ones, then any."""
    found = []
    for p in paths:
        p = Path(p)
        found += sorted(p.rglob('*.slp')) if p.is_dir() else [p]
    wii = [f for f in found if 'wii' in f.name.lower()] or found
    wii.sort(key=lambda f: f.stat().st_size, reverse=True)
    usable = []
    for f in wii[:300]:
        raw = raw_of(f)
        if raw is not None and with_identity(raw, 1, 0) is not None:
            usable.append(raw)
    ics = [r for r in usable if is_ice_climbers(r)]
    picked = usable[:2] + [r for r in ics if r not in usable[:2]][:2]
    rest = [r for r in usable[len(usable) // 2:] if r not in picked]	# (and shorter ones)
    return (picked + rest)[:want]


def run_capture(exe, tmp, games, ring=0x280000, guard=0x10000, batch=0x4000, every=1, limit=rf.UPLOAD_LIMIT,
                seed=1, pool=0x2000000):
    """games: [(raw, game, tiebreak, bd)]. {index: body or None}, the reader's numbers. pool: the RAM pool's
    bytes (the Wii's is 4,653,056; by default one that every case's games fit, none given back here)."""
    work = Path(tempfile.mkdtemp(dir=tmp))
    specs = []
    for i, (raw, gi, tb, bd) in enumerate(games):
        f = work / f'g{i}.raw'
        f.write_bytes(raw)
        specs.append(f'{f}:{gi}:{tb}:{bd}')
    p = subprocess.run([str(exe), 'capture', str(work), hex(ring), hex(guard), hex(batch), str(every), str(limit),
                        str(seed)] + specs, capture_output=True, text=True, timeout=600,
                       env=dict(os.environ, REPLAY_TOOL_POOL=str(pool)))
    if p.returncode:
        check(f'the tool ran (exit {p.returncode})', False)
        return {}, {}
    out, stats = {}, {}
    for line in p.stdout.splitlines():
        w = line.split()
        if w[0] == 'game':
            out[int(w[1])] = (work / f'{w[1]}.gz').read_bytes() if w[2] == 'ready' else None
        elif w[0] == 'reader':
            stats = {w[k]: int(w[k + 1]) for k in range(1, len(w) - 1, 2)}
    return out, stats


def body_is(body, raw):
    """The body is one whole gzip member of exactly Slippi's wrapper around raw, in the limit."""
    if body is None or len(body) > rf.UPLOAD_LIMIT:
        return False
    d = zlib.decompressobj(16 + 15)
    data = d.decompress(body) + d.flush()
    if not d.eof or d.unused_data:
        return False
    got, problem = rf.unwrap_raw(data)
    return problem is None and got == raw and data == rf.wrap_raw(raw)


def gzip_cases(exe, tmp):
    print('  a. so_gzip against zlib')
    rnd = random.Random(11)
    fib = [1, 1]
    while len(fib) < 18:
        fib.append(fib[-1] + fib[-2])
    block = [bytes([i]) * fib[i] for i in range(18)]
    fibo = b''
    for _ in range(40):
        syms = list(b''.join(block))
        rnd.shuffle(syms)
        fibo += bytes(syms)
    cases = {
        'nothing': b'',
        'one byte': b'\x35',
        'zeros (1 MB)': bytes(1 << 20),
        'random bytes (300 KB)': rnd.randbytes(300_000),
        'every byte value, repeated': bytes(range(256)) * 300,
        'Fibonacci-weighted symbols': fibo,
        'short repeats': b''.join(rnd.choice([b'abc', b'abd', b'\x00\x01\x02\x03', b'xyzzy']) for _ in range(60_000)),
    }
    for name, data in cases.items():
        src, dst = tmp / 'gz.in', tmp / 'gz.out'
        src.write_bytes(data)
        p = subprocess.run([str(exe), 'gz', str(src), str(dst)], capture_output=True, text=True)
        ok = p.returncode == 0
        if ok:
            out = dst.read_bytes()
            d = zlib.decompressobj(-15)
            back = d.decompress(out) + d.flush()
            ok = d.eof and not d.unused_data and back == data
            name += f' ({len(data)} -> {len(out)} bytes)'
        check(name, ok)


def real_cases(exe, tmp, replays):
    print('  b. Real games through the ring')
    if not replays:
        print('  skip (no Wii replays: give --replays, or run where the harness\'s runs are)')
        return
    raws = [r for r in replays]
    print(f'  {len(raws)} replays, {sum(map(len, raws))} raw bytes, the longest {max(map(len, raws))}, '
          f'{sum(map(is_ice_climbers, raws))} with Ice Climbers')
    ids = [(1, 0), (2, 0), (2, 1), (2, 2), (3, 0), (1, 0)]
    games = [(with_identity(r, *ids[i % len(ids)]), *ids[i % len(ids)], 'ab'[i % 2]) for i, r in enumerate(raws)]

    def all_whole(label, **kw):
        out, st = run_capture(exe, tmp, games, **kw)
        good = sum(body_is(out.get(i), g[0]) for i, g in enumerate(games))
        check(f'{label}: {good} of {len(games)} bodies exact, reader {st}', good == len(games))

    all_whole('direct writes, a 2.5 MiB ring, read as it comes', batch=0)
    all_whole('batched writes (up to 0x4000), BD before and after 0x39', batch=0x4000, seed=7)
    all_whole('a 256 KiB ring wrapping, read every 4 writes', ring=0x40000, guard=0x4000, batch=0x800, every=4)
    ring = 1 << (sum(map(len, raws)) + 0x10000).bit_length()
    all_whole(f'every game pending at once (a {ring >> 20} MiB ring read at the end)', ring=ring, every=10 ** 9)

    # Behind by more than a ring: those games are lost, nothing partial comes out of any game, and a
    # short game after them, still whole in the ring, is read from its latched start.
    late = games + [(synthetic_game(150, 3, 0, seed=5), 3, 0, 'a')]
    out, st = run_capture(exe, tmp, late, ring=0x100000, guard=0x4000, batch=0x1000, every=6000)
    wrong = sum(out.get(i) is not None and not body_is(out.get(i), g[0]) for i, g in enumerate(late))
    lost = sum(out.get(i) is None for i in range(len(late)))
    check(f'a reader falling a ring behind: {lost} games lost, {len(late) - lost} exact, none partial, reader {st}',
          wrong == 0 and lost > 0 and st.get('overruns', 0) > 0 and st.get('resyncs', 0) > 0
          and body_is(out.get(len(late) - 1), late[-1][0]))

    # A BD for a game naming another game, or none: no body.
    g = [(games[0][0], 1, 0, 'a'), (games[1 % len(games)][0], 2, 0, '-')]
    out, st = run_capture(exe, tmp, g)
    check('a game with no BD has no body', out.get(1) is None and body_is(out.get(0), g[0][0]))


def synthetic_game(messages, game=1, tiebreak=0, seed=3):
    """A game of random 0x10 messages (incompressible), with the test set's identity."""
    rnd = random.Random(seed)
    table = bytes([0x35, 10, 0x36, 0x03, 0x3C, 0x39, 0x00, 0x06, 0x10, 0x02, 0x04])
    gs = bytearray(rnd.randbytes(829))
    gs[0] = 0x36
    gs[GS_MATCH_ID:GS_MATCH_ID + 51] = MATCH.ljust(51, b'\0')
    gs[GS_GAME:GS_GAME + 4] = struct.pack('>I', game)
    gs[GS_TIEBREAK:GS_TIEBREAK + 4] = struct.pack('>I', tiebreak)
    return table + bytes(gs) + b''.join(b'\x10' + rnd.randbytes(516) for _ in range(messages)) + b'\x39' + bytes(6)


def limit_case(exe, tmp):
    print('  c. The PUT\'s limit')
    raw = synthetic_game(10_000_000 // 517 + 10)
    out, _ = run_capture(exe, tmp, [(raw, 1, 0, 'a')], ring=0x2000000)
    check(f'{len(raw)} random raw bytes: refused, no body', 0 in out and out[0] is None)
    small = synthetic_game(4000)
    out, _ = run_capture(exe, tmp, [(small, 1, 0, 'a')], ring=0x2000000)
    check(f'{len(small)} random raw bytes: under the limit, exact', body_is(out.get(0), small))
    if out.get(0) is not None:
        exact = len(out[0])
        out, _ = run_capture(exe, tmp, [(small, 1, 0, 'a')], ring=0x2000000, limit=exact)
        check(f'the limit at its body ({exact} bytes): kept, exact', body_is(out.get(0), small))
        out, _ = run_capture(exe, tmp, [(small, 1, 0, 'a')], ring=0x2000000, limit=exact - 1)
        check(f'the limit one byte under it: refused, no body', 0 in out and out[0] is None)


def run_all(cc='python -m ziglang cc', replays=None):
    """For tools/test_ranked.py: the number of failures."""
    global failures
    failures = 0
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        exe = build(cc, tmp)
        gzip_cases(exe, tmp)
        real_cases(exe, tmp, pick_replays(replays if replays is not None else ([RUNS] if RUNS.is_dir() else [])))
        limit_case(exe, tmp)
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--cc', default=os.environ.get('CC', 'python -m ziglang cc'))
    ap.add_argument('--replays', nargs='*', default=None, help='.slp files or folders of them (read only)')
    a = ap.parse_args()
    n = run_all(a.cc, a.replays)
    print(f'{n} failures' if n else 'all passed')
    sys.exit(1 if n else 0)


if __name__ == '__main__':
    main()

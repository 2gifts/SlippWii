"""Local Ranked tests (docs/RANKED_PLAN.md). Everything stays on this PC and its LAN: a local test
launches only once preflight() finds that no place the Wii's test build or a test Slippi Dolphin
can send to (matchmaking, STUN, the users/profile REST host, GraphQL at internal.slippi.gg, a replay
upload, Dolphin's own fallbacks, the Wii's log) leaves the test network, and that both play as
dummy accounts. Nothing here contacts any server.

    python tools/test_ranked.py --local-only [--dolphin-src DIR] [--mm-exe so_pc_lobby_mm.exe]

--local-only runs the offline matrix: the gate against fixtures that must pass and fixtures that
must be refused (a missing patch, a missing root, a hostile redirect, an absent dummy identity),
and, when Slippi Dolphin 3.7.0 is at --dolphin-src, the gate against a patched copy of its two
binaries in a temporary folder, and, when tests/pc/build.sh's so_pc_lobby_mm.exe is at --mm-exe, the
fake matchmaking server's Ranked scenarios (tools/test_ranked_mm.py), and when its so_pc_http.exe is
there (--http-exe, by default beside --mm-exe), the kernel's HTTPS client against the fake services
and hostile servers (tools/test_ranked_http.py), and the replay capture and its upload body against
zlib and real Wii replays when there are any (tools/test_ranked_replay.py, --cc, --replays), and the
Ranked bot's plan, the harness's Ranked sets and gate, and its scorer (tools/sweep/test_ranked_bot.py), and
whole sets played by two kernel clients built as test builds (tools/test_ranked_sets.py, so_pc_ranked.exe beside
--mm-exe). Later Ranked tasks add their
cases here. The kernel's own side of
the gate (so_config_not_local, so_user_is_dummy) is tested by its unit tests
(Nintendont/kernel/slippi_online/tests/run_tests.sh).

Output names settings and files only: never an account's values, a path of this PC or an address.
"""
import argparse
import contextlib
import io
import json
import os
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/sweep'))
sys.path.insert(0, str(ROOT / 'tools'))
import dolphin_copy  # noqa: E402
import run_sweep  # noqa: E402
import test_ranked_bot  # noqa: E402  (task 17: the Ranked bot's plan, the harness's sets and gate, the scorer)
import test_ranked_fake  # noqa: E402  (task 03: the fake Slippi services and their oracle)
import test_ranked_http  # noqa: E402  (task 10: the kernel's HTTPS client against the fakes)
import test_ranked_mm  # noqa: E402
import test_ranked_replay  # noqa: E402  (task 11: the replay capture and its upload body)
import test_ranked_sets  # noqa: E402  (task 16: whole sets, two kernel clients, the fake services)


def preflight(settings, dolphins, env, fake=None):
    """What would leave the test network: [] when a local Ranked test may launch. settings: the Wii's
    compiled-in test settings as run_sweep.py writes them ('\\n'-separated); dolphins: the test
    Slippi Dolphin copies; env: the environment they are started with; fake: the fake Slippi
    services (tools/sweep/ranked_fake.py), whose API, profile and upload URLs the clients are given."""
    problems = [f'Wii: {p}' for p in run_sweep.not_local(settings)]
    for i, d in enumerate(dolphins, 1):
        problems += [f'Dolphin {i}: {p}' for p in dolphin_copy.audit(d)]
    problems += [f'Dolphin: {p}' for p in dolphin_copy.env_not_local(env)]
    problems += [f'fake services: {p}' for p in (fake.not_local() if fake else [])]
    return problems


def refuse_unless_local(settings, dolphins, env):
    """The gate every launching Ranked test calls first: exits, saying what, unless all is local."""
    problems = preflight(settings, dolphins, env)
    if problems:
        sys.exit('test_ranked: refusing to launch, not local only: ' + '; '.join(problems))


# ---- the offline matrix ---------------------------------------------------------------------

# What run_sweep.py compiles in (build()), with this PC at a private address.
PC = '192.168.50.7'
ROOT_KEY = '04' + '11' * 64
GOOD = (f'mm_url=wss://{run_sweep.NEXT_HOST}:{run_sweep.TLS_PORT}/v1/queue\\ntest_mm_addr={PC}\\n'
        f'test_tls_root={ROOT_KEY}\\nstun_hosts={PC}:3478,{PC}:3479\\n'
        f'log_host={PC}:51450\\ntest_control=1\\nlocal_port=41234\\nlan_ip=127.0.0.2\\n')
GOOD_ENV = {'SLIPPI_MM_URL': 'ws://127.0.0.1:8080/v1/queue'}
# Planted in hostile fixtures: none may reach the output.
CANARIES = ('CANARY-PLAY-KEY-7f3a', 'CANARY-UID-9b2c', 'CNRY#913')
failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")


def refused(what, problems, expect):
    """A fixture that must be refused, for the reason named."""
    check(f'refused: {what}', any(expect in p for p in problems))
    for p in problems:
        print(f'       {p}')


def fake_dolphin(folder, unpatch=None, user='dummy'):
    """Slippi Dolphin 3.7.0's two binaries as far as the gate sees them (every network name they hold,
    each once), patched as dolphin_copy.make(ranked=True) patches a copy; unpatch: one name put back.
    user: 'dummy', 'none' or 'real' (an account that is not a test's)."""
    folder.mkdir(parents=True)
    names = {'Slippi Dolphin.exe': [n + b'\0' for n in dolphin_copy.NEXT_STUN_NAMES],
             'slippi_rust_extensions.dll': []}
    for file, old, _ in dolphin_copy.NEXT_PATCHES + dolphin_copy.RANKED_PATCHES:
        names[file].append(old + b'\0')
    for file, parts in names.items():
        (folder / file).write_bytes(b'\0MZ\0' + b'\0\0\0'.join(parts) + b'\0end')
    dolphin_copy.patch_next(folder, '127.0.0.1', ranked=True)
    if unpatch:
        file, old, new = unpatch
        path = folder / file
        path.write_bytes(path.read_bytes().replace(new, old, 1))
    if user != 'none':
        account = ({'uid': 'local-test-uid-peer', 'playKey': 'dummy-play-key-peer', 'connectCode': 'PEER#002'}
                   if user == 'dummy' else
                   {'uid': CANARIES[1], 'playKey': CANARIES[0], 'connectCode': CANARIES[2]})
        (folder / 'User/Slippi').mkdir(parents=True)
        (folder / 'User/Slippi/user.json').write_text(json.dumps(account), encoding='utf-8')
    return folder


def fake_server(mm_exe):
    global failures
    print('7. The fake matchmaking server\'s Ranked scenarios (tools/test_ranked_mm.py)')
    if not mm_exe.exists():
        print('  skip (no so_pc_lobby_mm.exe at --mm-exe: Nintendont/kernel/slippi_online/tests/pc/build.sh makes it)')
        return
    failures += test_ranked_mm.run_all(mm_exe)


def http_client(http_exe):
    global failures
    print('8. The kernel\'s HTTPS client against the fakes (tools/test_ranked_http.py)')
    if not http_exe.exists():
        print('  skip (no so_pc_http.exe at --http-exe: Nintendont/kernel/slippi_online/tests/pc/build.sh makes it)')
        return
    failures += test_ranked_http.run_all(http_exe)


def replay_capture(cc, replays):
    global failures
    print('9. The replay capture and upload body (tools/test_ranked_replay.py)')
    failures += test_ranked_replay.run_all(cc, replays)


def whole_sets(exe_dir):
    global failures
    print('10. Whole Ranked sets: two kernel clients as test builds, faults a phase each (tools/test_ranked_sets.py)')
    if not (exe_dir / 'so_pc_ranked.exe').exists():
        print('  skip (no so_pc_ranked.exe beside --mm-exe: Nintendont/kernel/slippi_online/tests/pc/build.sh makes it)')
        return
    failures += test_ranked_sets.run_all(exe_dir)


def matrix(tmp, dolphin_src):
    good = fake_dolphin(tmp / 'good')

    print('1. All local: the gate lets it launch')
    check('the harness\'s settings, patched copies, local service', preflight(GOOD, [good, good], GOOD_ENV) == [])
    check('a later line the kernel turns down keeps the local one before it',
          run_sweep.not_local(GOOD + 'test_mm_addr=0x7f.0.0.1\\nstun_hosts=' + 'x' * 120 + '\\n') == [])

    print('2. A missing patch: a name Slippi Dolphin would look up')
    for i, (file, old, new) in enumerate(dolphin_copy.NEXT_PATCHES + dolphin_copy.RANKED_PATCHES):
        name = old.decode()
        refused(f'{name} unpatched', dolphin_copy.audit(fake_dolphin(tmp / f'unpatched-{i}', (file, old, new))),
                'still names')
    stun = dolphin_copy.NEXT_STUN_NAMES[0]
    refused(f'{stun.decode()} unpatched', dolphin_copy.audit(fake_dolphin(
        tmp / 'unpatched-stun', ('Slippi Dolphin.exe', stun + b'\0', b'127.0.0.1'.ljust(len(stun) + 1, b'\0')))), 'still names')
    shouty = tmp / 'upper'
    shutil.copytree(good, shouty)
    (shouty / 'Slippi Dolphin.exe').write_bytes((shouty / 'Slippi Dolphin.exe').read_bytes()
                                                + 'MATCHMAKING.SLIPPI.GG'.encode('utf-16-le'))
    refused('a name in capitals, in UTF-16', dolphin_copy.audit(shouty), 'still names')
    missing = tmp / 'no-dll'
    shutil.copytree(good, missing)
    (missing / 'slippi_rust_extensions.dll').unlink()
    refused('a copy without its Rust extension', dolphin_copy.audit(missing), 'no slippi_rust_extensions.dll')
    refused('the Dolphin started without SLIPPI_MM_URL (its default is Slippi\'s)', dolphin_copy.env_not_local({}), 'SLIPPI_MM_URL')

    print('3. A missing root: the Wii\'s secure service trusted by the real roots only')
    refused('no test_tls_root', run_sweep.not_local(GOOD.replace(f'test_tls_root={ROOT_KEY}\\n', '')), 'test_tls_root')
    refused('a test_tls_root the kernel turns down', run_sweep.not_local(
        GOOD.replace(f'test_tls_root={ROOT_KEY}', 'test_tls_root=04zz')), 'test_tls_root')
    refused('a bad test_tls_root after a good one (the kernel unsets it)', run_sweep.not_local(
        GOOD + 'test_tls_root=04zz\\n'), 'test_tls_root')

    print('4. A hostile redirect')
    hostile = {
        'mm_url to Slippi\'s matchmaking (a --kernel line after the harness\'s)': ('mm_url=wss://matchmaking.slippi.gg/v1/queue', 'mm'),
        'mm_url to Slippi\'s, in capitals': ('mm_url=wss://MatchMaking.SLIPPI.gg/v1/queue', 'mm'),
        'mm_host to Slippi\'s ENet service': ('mm_host=mm.slippi.gg', 'mm'),
        'test_mm_addr to a public address': ('test_mm_addr=8.8.8.8', 'test_mm_addr'),
        'test_mm_addr to 0.0.0.0': ('test_mm_addr=0.0.0.0', 'test_mm_addr'),
        'an address in the URL\'s user part': (f'mm_url=wss://127.0.0.1@{run_sweep.NEXT_HOST}/v1/queue', 'mm_url'),
        'mm_host (3.6.4\'s retired service) at a LAN address: no service': (f'mm_host={PC}', 'mm_url'),
        'mm_host a name: no service': ('mm_host=localhost', 'mm_url'),
        'STUN to Google\'s': (f'stun_hosts={PC}:3478,stun.l.google.com:19302', 'stun_hosts'),
        'STUN to a public address': (f'stun_hosts={PC}:3478,1.1.1.1:3478', 'stun_hosts'),
        'the log sent to a public address': ('log_host=203.0.113.9:51450', 'log_host'),
        'a line longer than the kernel reads': ('mm_url=' + 'a' * 300, 'longer'),
        'a C escape hiding a second line (octal)': ('test_spike_ms=0\\012mm_url=wss://matchmaking.slippi.gg/v1/queue',
                                                    'backslash'),
        'a C escape hiding a second line (hex)': ('test_spike_ms=0\\x0amm_host=mm.slippi.gg', 'backslash'),
    }
    for what, (line, expect) in hostile.items():
        refused(what, run_sweep.not_local(GOOD + line + '\\n'), expect)
    refused('3.6.4\'s retired ENet service alone, at a LAN address (no service)',
            run_sweep.not_local(f'mm_host={PC}\\nstun_hosts=\\nlog_host={PC}:51450\\n'), 'mm_url')
    refused('a URL with a name and no address for it', run_sweep.not_local(
        GOOD.replace(f'test_mm_addr={PC}\\n', '')), 'test_mm_addr')
    refused('no log_host of the test\'s own (the card\'s would be used)', run_sweep.not_local(
        GOOD.replace(f'log_host={PC}:51450\\n', '')), 'log_host')
    refused('the release\'s settings (nothing compiled in)', run_sweep.not_local(''), 'mm')
    for url in ('wss://matchmaking.slippi.gg/v1/queue', 'ws://matchmaking.slippi.zz/v1/queue', 'ws://8.8.8.8:8080/v1/queue',
                'ws://127.0.0.1@evil.example/v1/queue', 'http://127.0.0.1:8080/v1/queue'):
        refused(f'SLIPPI_MM_URL={url}', dolphin_copy.env_not_local({'SLIPPI_MM_URL': url}), 'SLIPPI_MM_URL')
    refused('a Ranked copy whose STUN names become a public address', dolphin_copy.ranked_not_local(tmp, '8.8.8.8'),
            'mm_host is not')
    refused('a Ranked copy whose STUN names become a name', dolphin_copy.ranked_not_local(tmp, 'evil.example'),
            'mm_host is not')
    refused('a Ranked copy that gives matchmaking a public LAN address', dolphin_copy.ranked_not_local(tmp, '127.0.0.1', '8.8.4.4'),
            'lan_ip is not')
    refused('the whole gate, with one hostile line', preflight(GOOD + 'test_mm_addr=8.8.8.8\\n', [good], GOOD_ENV), 'Wii: ')

    print('5. An absent dummy identity')
    refused('no user.json in the copy', dolphin_copy.audit(fake_dolphin(tmp / 'nouser', user='none')), 'account')
    refused('an account that is not a dummy', dolphin_copy.audit(fake_dolphin(tmp / 'realuser', user='real')), 'account')
    bad = tmp / 'badjson'
    shutil.copytree(good, bad)
    (bad / 'User/Slippi/user.json').write_text('{"uid": "local-test-uid-x", "playKey": ', encoding='utf-8')
    refused('a user.json that does not parse', dolphin_copy.audit(bad), 'account')

    test_ranked_fake.run(tmp / 'fake', check, refused, dolphin_src)
    test_ranked_bot.run(tmp / 'bot', check, refused)

    print('6. Slippi Dolphin 3.7.0 itself')
    if not (dolphin_src / 'Slippi Dolphin.exe').exists():
        print('  skip (no Slippi Dolphin 3.7.0 at --dolphin-src: docs/NEXT_SLIPPI.md says where it comes from)')
        return
    pinned = dolphin_copy.ranked_not_local(dolphin_src, '127.0.0.1', PC)
    check('it is the release the names were found in (sha256), with local addresses', pinned == [])
    for p in pinned:
        print(f'       {p}')
    real = tmp / 'real'
    real.mkdir()
    for file in ('Slippi Dolphin.exe', 'slippi_rust_extensions.dll'):
        shutil.copy(dolphin_src / file, real / file)
    shutil.copytree(good / 'User', real / 'User')
    names = dolphin_copy.audit(real)
    check('unpatched, the gate finds its names (Slippi\'s, STUN, Dolphin\'s)', len(names) >= 8)
    sweep = tmp / 'real-sweep'
    shutil.copytree(real, sweep)
    dolphin_copy.patch_next(sweep, '127.0.0.1')
    refused('patched as a sweep\'s copy is (NEXT_PATCHES alone)', dolphin_copy.audit(sweep), 'still names')
    dolphin_copy.patch_next(real, '127.0.0.1', ranked=True)
    left = dolphin_copy.audit(real)
    check('patched as a Ranked copy: nothing left', left == [])
    for p in left:
        print(f'       {p}')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--local-only', action='store_true', required=True,
                    help='the offline matrix (the only mode so far; no test of Ranked contacts a server)')
    ap.add_argument('--dolphin-src', type=Path, default=dolphin_copy.NEXT_SRC,
                    help='Slippi Dolphin 3.7.0, for its real binaries (default: the one the harness copies)')
    ap.add_argument('--mm-exe', type=Path, default=test_ranked_mm.DEFAULT_EXE,
                    help="tests/pc/build.sh's so_pc_lobby_mm.exe, for the fake server's Ranked scenarios")
    ap.add_argument('--http-exe', type=Path, default=None,
                    help="tests/pc/build.sh's so_pc_http.exe (default: beside --mm-exe)")
    ap.add_argument('--cc', default=os.environ.get('CC', 'python -m ziglang cc'),
                    help='a C compiler for this PC, for the replay capture\'s test tool')
    ap.add_argument('--replays', nargs='*', default=None,
                    help='Wii replays (.slp or folders) for the replay capture (default: build/sweep/runs if any)')
    args = ap.parse_args()
    out = io.StringIO()
    with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(out):
        matrix(Path(tmp), args.dolphin_src)
        fake_server(args.mm_exe)
        http_client(args.http_exe or args.mm_exe.with_name('so_pc_http.exe'))
        replay_capture(args.cc, args.replays)
        whole_sets(args.mm_exe.parent)
        text = out.getvalue()
        leaks = [c for c in CANARIES if c in text] + (['a path of this PC'] if tmp in text or str(Path.home()) in text else [])
    print(text, end='')
    check('no account value or path of this PC in the output', not leaks)
    print(f'{failures} failures' if failures else 'all passed')
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()

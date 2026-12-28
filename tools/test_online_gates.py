"""The rules SlippWii keeps as a guest on Slippi's servers, tested on the PC build of the
Wii's online client (Nintendont/kernel/slippi_online/tests/pc/build.sh) against the local
fake matchmaking service (so_pc_lobby_mm.exe, Slippi's WebSocket service without TLS, and
tools/sweep/stun_fake.py). Nothing here talks to Slippi's servers.

  the version gate   a server that turns the client's version away, naming a newer one, as
                     Slippi's does: the client keeps that version on the card and searches
                     no more, at this start or the next, until it speaks that version
  wired only         a console on Wi-Fi sends no search
  the client's name  the forms SO_CLIENT_NAME_MODE has ready reach the server
  3.6.4's service    a stale config that names its server the old way (mm_host), retired,
                     searches nowhere: never Slippi's service with a test's account

    python tools/test_online_gates.py [--exe so_pc_selftest.exe]
"""
import argparse
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# (not the sweeps' 43113, 8080, 3478: a farm lane may be running)
PORT, WS_PORT, STUN_PORTS = 43213, 8213, (3678, 3679)
VERSION, NEWER = '3.7.0', '3.7.1'
USER = ('{"uid": "local-test-uid-wii", "playKey": "dummy-play-key-wii", "connectCode": "WIIT#001", '
        '"displayName": "Test Wii", "latestVersion": "3.7.0"}')
STORED = 'test-slippi-version.txt'  # a test server's: never the file a real console reads
SERVICE = [f'mm_url=ws://127.0.0.1:{WS_PORT}/v1/queue', 'test_mm_addr=127.0.0.1',
           'stun_hosts=' + ','.join(f'127.0.0.1:{n}' for n in STUN_PORTS)]
failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")


def run(exe, folder, settings, seconds=7, latest=None, service=SERVICE):
    """One start of the client in `folder` (its card): (the client's log, the server's).
    latest: the server turns versions under that one away and names it."""
    (folder / 'config.ini').write_text('\n'.join(
        ['user_path=/slippwii/test-user.json', *service, f'app_version={VERSION}', 'selftest=1',
         'selftest_code=PEER#002', 'boot_quiet_s=0', *settings]) + '\n', encoding='utf-8')
    (folder / 'test-user.json').write_text(USER, encoding='utf-8')
    mm_log, log = folder / 'fake_mm.log', folder / 'client.log'
    with open(mm_log, 'w') as mf, open(log, 'w') as lf:
        mm = subprocess.Popen([str(exe.with_name('so_pc_lobby_mm.exe')), str(PORT), '--ws-port', str(WS_PORT),
                               '--seconds', str(seconds + 10)] + (['--latest', latest] if latest else []),
                              stdout=mf, stderr=subprocess.STDOUT)
        stun = subprocess.Popen([sys.executable, '-u', str(ROOT / 'tools/sweep/stun_fake.py'), *map(str, STUN_PORTS)],
                                stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        time.sleep(0.5)
        client = subprocess.Popen([str(exe), str(folder), str(seconds)], stdout=lf, stderr=subprocess.STDOUT)
        try:
            client.wait(seconds + 5)
        except subprocess.TimeoutExpired:
            client.kill()
        for p in (mm, stun):
            p.terminate()
            p.wait()
    return (log.read_text(encoding='utf-8', errors='replace'), mm_log.read_text(encoding='utf-8', errors='replace'))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--exe', default=str(Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc/so_pc_selftest.exe'))
    args = ap.parse_args()
    exe = Path(args.exe)
    if not exe.exists():
        sys.exit(f'{exe} not found: run Nintendont/kernel/slippi_online/tests/pc/build.sh')
    with tempfile.TemporaryDirectory() as tmp:
        card = Path(tmp)
        joins = lambda mm: mm.count('<- join (WebSocket): WIIT#001')
        stored = card / STORED

        print("1. The server takes the client's version: a search goes out, nothing is locked")
        log, mm = run(exe, card, [])
        check('a join reached the server', joins(mm) == 1)
        check(f'its version is {VERSION}', f'appVersion {VERSION}, ' in mm)
        check('not locked', 'online is locked' not in log)
        check('nothing kept on the card', not stored.exists())

        print(f"2a. The server turns versions under {NEWER} away, naming it")
        log, mm = run(exe, card, [], latest=NEWER)
        check('the join was sent, once', joins(mm) == 1)
        check("the server's version was read", f"server's latest version is {NEWER}" in log or f'at version {NEWER}' in log)
        check('online is locked', f'Slippi is at version {NEWER} and this SlippWii speaks {VERSION}: online is locked' in log)
        check('the version is on the card', stored.exists() and stored.read_text().strip() == NEWER)

        print('2b. The next start, the server as before: locked from the card, and no join at all')
        log, mm = run(exe, card, ['test_latest_keep=1'], latest=NEWER)
        check('locked at start-up', 'online is locked' in log)
        check('no join was sent', joins(mm) == 0)
        check('the search was refused here', 'Update SlippWii to play online again' in log)

        print(f'2c. A client that speaks {NEWER} (an updated SlippWii), the same card: it searches again')
        log, mm = run(exe, card, ['test_latest_keep=1', f'app_version={NEWER}'], latest=NEWER)
        check('not locked', 'online is locked' not in log)
        check(f'a join reached the server, as {NEWER}', joins(mm) == 1 and f'appVersion {NEWER}, ' in mm)

        print("3. A test's leftover on the card does not lock a later test (it is read only when asked)")
        log, mm = run(exe, card, [])
        check('not locked, a join sent', 'online is locked' not in log and joins(mm) == 1)

        print('4. Wired only: a console on Wi-Fi sends no search')
        log, mm = run(exe, card, ['test_wifi=1'])
        check('refused, and said so', 'Wi-Fi: online is refused' in log)
        check('no join was sent', joins(mm) == 0)

        print("5. The client's name, as build metadata after the version (off unless Slippi asks for it)")
        log, mm = run(exe, card, ['test_client_name=2'])
        check('the server saw it', f'appVersion {VERSION}+slippwii.' in mm)
        print("6. The client's name, as a key of its own")
        log, mm = run(exe, card, ['test_client_name=1'])
        check('the join was taken, its version plain', joins(mm) == 1 and f'appVersion {VERSION}, ' in mm)

        print("7. Slippi 3.6.4's service is retired: a stale test config that names its server the old way")
        log, mm = run(exe, card, [], service=['mm_host=127.0.0.1', f'mm_port={PORT}'])
        check('no service, said so', 'no matchmaking service (mm_url is empty)' in log)
        check('nothing reached any server', joins(mm) == 0 and '<- create-ticket' not in mm)
        check('the client did not crash', 'selftest: no match' in log)
    print('PASS' if not failures else f'FAIL: {failures} checks')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

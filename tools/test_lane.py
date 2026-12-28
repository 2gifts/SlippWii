"""The farm's lanes (tools/sweep/lane.py): lane 1 keeps every port and address the harness always used, so its
test builds are the ones it always made; lanes 1 to 4 share no port; a run stops only its own processes.

    python tools/test_lane.py
"""
import importlib
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/sweep'))
failures = 0


def check(what, ok):
    global failures
    print(('  ok    ' if ok else '  FAIL  ') + what)
    failures += not ok


def load(**env):
    for k in ('SLIPPWII_LANE', 'SLIPPWII_RUNS', 'SLIPPWII_RUN_NAME', 'SLIPPWII_SHARED_STUN'):
        os.environ.pop(k, None)
    os.environ.update(env)
    import lane
    return importlib.reload(lane)


def main():
    print('1. No lane set: the harness as it always was')
    l1 = load()
    check('not a farm run', not l1.FARM and l1.LANE == 1 and not l1.SHARED_STUN)
    check('ports 43113, 51450, 51500, 51600, 8080, 8443',
          (l1.MM_PORT, l1.LOG_PORT, l1.PC_PORT, l1.STANDIN_PORT, l1.WS_PORT, l1.TLS_PORT) == (43113, 51450, 51500, 51600, 8080, 8443))
    check("the relay's address 127.0.0.2", l1.LOOPBACK == '127.0.0.2')
    check("runs in this checkout's build/sweep/runs, named by the time",
          l1.RUNS == ROOT / 'build/sweep/runs' and len(l1.run_name()) == 15 and '-L' not in l1.run_name())

    print('2. Lanes 1 to 4 share no port and no address')
    used = {}
    for n in range(1, 5):
        ln = load(SLIPPWII_LANE=str(n))
        for p in (ln.MM_PORT, ln.MM_PORT + 1, ln.LOG_PORT, ln.PC_PORT, ln.STANDIN_PORT, ln.WS_PORT, ln.TLS_PORT):
            used.setdefault(p, []).append(n)
        check(f'lane {n}: a farm run, its own loopback address {ln.LOOPBACK}', ln.FARM and ln.LANE == n
              and ln.LOOPBACK.startswith('127.') and (n == 1) == (ln.LOOPBACK == '127.0.0.2'))
        check(f'lane {n}: its run folders marked -L{n}' if n > 1 else 'lane 1: its run folders unmarked',
              ln.run_name().endswith(f'-L{n}') if n > 1 else '-L' not in ln.run_name())
    check('no port on two lanes', all(len(v) == 1 for v in used.values()))
    check("none is the PC tests' matchmaking port (43213) or the lobby's Dolphins' (51700, 51900)",
          not set(used) & {43213, 51700, 51900})
    check('none is a STUN port (shared: 3478, 3479, 19302)', not set(used) & {3478, 3479, 19302})
    check('four different loopback addresses', len({load(SLIPPWII_LANE=str(n)).LOOPBACK for n in range(1, 5)}) == 4)

    print("3. A lane's processes")
    l2 = load(SLIPPWII_LANE='2')
    here = str(ROOT).replace('/', os.sep)
    sep = '\\'
    check('a helper from this checkout is its own', l2.mine(f'"python.exe" -u {here}{sep}tools{sep}wii_mirror.py --wii-ip x'))
    check("one from another checkout is not (even one whose path starts like this one's)",
          not l2.mine(f'python.exe -u {here}-other{sep}tools{sep}wii_mirror.py')
          and not l2.mine('python.exe C:/elsewhere/tools/net_relay.py'))
    check("nor one from another checkout whose run folder is in this one's build/ (SLIPPWII_RUNS)",
          not l2.mine(f'python.exe -u C:/elsewhere/tools/sweep/tls_front.py --dir "{here}{sep}build{sep}sweep{sep}runs{sep}x-L3"'))
    check('a matchmaking server on its ports is its own',
          l2.mine_by_port(f'so_pc_lobby_mm.exe {l2.MM_PORT} --ws-port {l2.WS_PORT} --order A,B'))
    check("lane 1's server is not lane 2's", not l2.mine_by_port(f'so_pc_lobby_mm.exe {l2.port(43113, 1)} --ws-port {l2.port(8080, 1)}'))

    print('4. The farm names the folder and the place')
    ln = load(SLIPPWII_LANE='3', SLIPPWII_RUNS='C:/farm/runs', SLIPPWII_RUN_NAME='20261209-120000-L3', SLIPPWII_SHARED_STUN='1')
    check('its folder and name', ln.RUNS == Path('C:/farm/runs') and ln.run_name() == '20261209-120000-L3')
    check('the shared STUN responder', ln.SHARED_STUN)
    load()
    print('PASS' if not failures else f'FAIL: {failures} checks')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

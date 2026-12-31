"""Two Wiis against each other, by themselves: both play this checkout's build with a bot, through a simulated
connection (net_relay.py). Everything stays on this PC and the LAN: the fake matchmaking server, dummy accounts.

    python tools/sweep/two_wiis.py --lanes 2,4 --wii-ips IP,IP --net 31,4 [--delay 1,1] [--rounds 4]

Each Wii has a run folder of its own (NAME-A and NAME-B, read like any run's) and logs to its own lane's port; the
relay's files are in A's. B's checksums are A's opponent's: "game checksums" in either log says if they agree.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
CODES = ['WIIT#001', 'PEER#002']
PORTS = [41234, 41235]  # each Wii's own, and where the relay is it for the other


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--lanes', default='2,4', help='the two farm lanes, held (farm.py hold)')
    ap.add_argument('--wii-ips', required=True)
    ap.add_argument('--net', default='31,4', help='DELAY[,JITTER[,LOSS]], as run_sweep.py')
    ap.add_argument('--delay', default='1,1', help="each Wii's delay frames")
    ap.add_argument('--rounds', type=int, default=4)
    ap.add_argument('--seed', type=int, default=41)
    ap.add_argument('--lras-s', type=int, default=120)
    ap.add_argument('--timeout-min', type=int, default=30)
    ap.add_argument('--latency', action='store_true', help='the probe and the bot\'s clocked presses in both builds')
    ap.add_argument('--build-only', action='store_true', help='the builds alone, to play later with --skip-build')
    ap.add_argument('--skip-build', help='the NAME of an earlier run: its builds')
    args = ap.parse_args()
    lanes, ips = [int(n) for n in args.lanes.split(',')], args.wii_ips.split(',')
    os.environ['SLIPPWII_LANE'] = str(lanes[0])  # (before run_sweep is read: lane.py)
    os.environ['SLIPPWII_SHARED_STUN'] = '1'
    sys.path.insert(0, str(HERE))
    sys.path.insert(0, str(HERE.parent))
    import lane
    import run_sweep as rs
    ip, name = rs.pc_ip(), args.skip_build or time.strftime('%Y%m%d-%H%M%S') + '-W'
    dirs = [lane.RUNS / f'{name}{s}' for s in 'AB']
    delays = args.delay.split(',')
    for k, d in enumerate(dirs):
        if args.skip_build:
            break
        plan = rs.make_plan(args.rounds, 0)
        plan = [p if k == 0 else (p[1], p[0], p[2]) for p in plan]
        d.mkdir(parents=True)
        (d / 'plan.json').write_text(json.dumps(plan))
        o = ['--wii-ip', ips[k], '--rollback', '0', '--no-profiler', '--no-delay-buttons', '--net', args.net,
             '--seed', str(args.seed + 40 * k), '--lras-s', str(args.lras_s)]
        for kv in (f'delay={delays[k]}', f'selftest_code={CODES[1 - k]}', f'lan_ip={ip}', f'local_port={PORTS[k]}'):
            o += ['--kernel', kv]
        if args.latency:
            o += ['--latency', '--clock-presses']
        a = rs.parser().parse_args(o)
        a.next = True
        rs.TEST_DEFINES = f'#define SO_TEST_CODE "{CODES[k]}"\n#define SO_TEST_UID "local-test-uid-{CODES[k]}"\n'
        rs.LOG_PORT, rs.TLS_PORT = lane.port(51450, lanes[k]), lane.port(8443, lanes[k])
        rs.build(d, plan, a, ip)
    if args.build_only:
        print(f'built: {name}')
        return
    procs = [rs.start('fake_mm', [rs.LOBBY_MM, rs.MM_PORT, '--ws-port', rs.WS_PORT, '--order', f'{CODES[1]},{CODES[0]}',
                                  '--external-ip', '10.0.0.1'], dirs[0]),
             rs.start_relay(dirs[0], f'{ip}:{PORTS[0]}', f'{ips[0]}:{PORTS[0]}', f'{ip}:{PORTS[1]}', f'{ips[1]}:{PORTS[1]}',
                            args.net)]
    for k, d in enumerate(dirs):
        env = dict(os.environ, SLIPPWII_LANE=str(lanes[k]))
        procs.append(rs.start('tls_front', [sys.executable, '-u', HERE / 'tls_front.py', '--dir', d, '--listen',
                                            lane.port(8443, lanes[k]), '--backend', f'127.0.0.1:{rs.WS_PORT}', '--host',
                                            rs.NEXT_HOST], d, env=env))
        procs.append(rs.start('watch', [sys.executable, '-u', HERE.parent / 'online_selftest.py', 'watch', '--boot', '--dol',
                                        d / 'loader-sweep.dol', '--first-arg', 'slippwii-files-root=/slippwii-next', '--wii-ip',
                                        ips[k], '--timeout', args.timeout_min * 60], d, env=env))
    print(f'two Wiis: {name}, {args.rounds} rounds', flush=True)
    failure, done, last, end = None, None, time.time(), time.time() + args.timeout_min * 60
    try:
        while time.time() < end:
            lines = [rs.wii_lines(d) for d in dirs]
            n = [sum('game over:' in l for l in ls) for ls in lines]
            if n != done:
                done, last = n, time.time()
                print(f'{time.strftime("%H:%M:%S")} games over: {n[0]} and {n[1]}', flush=True)
            bad = [f'{"AB"[k]}: {l}' for k, ls in enumerate(lines) for l in ls if rs.FAILURES.search(l)]
            if bad:
                failure = bad[0]
                break
            if min(n) >= args.rounds:
                break
            if time.time() - last > args.lras_s + 360:
                failure = 'no game ended for a long time (stuck?)'
                break
            time.sleep(5)
        else:
            failure = 'timed out'
        time.sleep(5)
    finally:
        for k in (0, 1):
            rs.WII_PORT = PORTS[k]
            rs.send_exit(ips[k])
        time.sleep(3)
        for p, log in procs:
            if p.poll() is None:
                p.terminate()
            log.close()
    print('FAILED: ' + failure if failure else 'done')
    for k, d in enumerate(dirs):
        lines = rs.wii_lines(d)
        (d / 'wii.log').write_text('\n'.join(lines) + '\n', encoding='utf-8')
        print(f'{"AB"[k]}: back at the Homebrew Channel after {rs.wait_hbc(ips[k])} s')
        for l in lines:
            if re.search(r'the game: |game (over|checksums|rollback:|slow polls|staying level|second packet|rollback depth)|steer|DESYNC|direct:', l):
                print('   ', l[:260])


if __name__ == '__main__':
    main()

"""Whole Ranked sets on this PC (docs/RANKED_PLAN.md, task 16): two kernel clients built for Windows as a
Ranked test build (tests/pc/build.sh's so_pc_ranked.exe: fake Melee driving the EXI device) play sets
against each other through the fake matchmaking server's Ranked fixtures (so_pc_lobby_mm.exe), behind
local TLS (tools/sweep/tls_front.py) and STUN stand-ins (tools/sweep/stun_fake.py), and report them to
the fake Slippi services (tools/sweep/ranked_fake.py, a live script), whose oracle holds each seat's
events, game reports and uploads to the other's. Then the faults, a phase each.

    python tools/test_ranked_sets.py [--exe-dir DIR] [--only NAME ...] [--keep]

Only dummy accounts; only 127.0.0.1; fixed ports in the block PC tests use (tools/online_selftest.py's
+250: never a farm lane's, never 51450 or 3478/3479). The output names scenarios and counts, never an
account's values, a match ID, a URL or a path of this PC.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/sweep'))
import ranked_fake as rf  # noqa: E402
import score_ranked  # noqa: E402
import tls_front  # noqa: E402

# (the +250 block of tools/online_selftest.py's pc runs, ten on: no lane's, no other PC test's)
MM_ENET, MM_WS, MM_TLS, API_PORT, STUN = 43373, 8340, 8703, 8713, (3738, 3739)
SEAT_PORTS = (41871, 41872)
RELAY_LAN = ('127.0.0.3', '127.0.0.4')  # (run_set relay: each seat's LAN address as the other is told it)
MM_HOST = 'matchmaking.slippwii.test'
SEATS = [{'uid': 'local-test-uid-wii', 'playKey': 'dummy-play-key-wii', 'connectCode': 'WIIT#001',
          'displayName': 'Test Wii', 'latestVersion': '3.7.0'},
         {'uid': 'local-test-uid-peer', 'playKey': 'dummy-play-key-peer', 'connectCode': 'PEER#002',
          'displayName': 'Test Peer', 'latestVersion': '3.7.0'}]
RANKED_FILES = ('GameSetup.dat', 'GameSetup_gui.dat', 'SlippiCSS.dat', 'SlippiCSS_gui.dat', 'MnMaAll.usd')
GCT = bytes.fromhex('00d0c0de00d0c0de') + bytes.fromhex('0400000000000000') + bytes.fromhex('f000000000000000')

failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")
    return ok


def seat_dir(run, i, root, extra=()):
    d = run / f'seat{i + 1}'
    (d / 'files').mkdir(parents=True)
    for name in RANKED_FILES:
        (d / 'files' / name).write_bytes(bytes([0x5A]) * 64)
    (d / 'netplay.gct').write_bytes(GCT)
    (d / 'test-user.json').write_text(json.dumps(SEATS[i]), encoding='utf-8')
    (d / 'config.ini').write_text('\n'.join([
        'user_path=/slippwii/test-user.json', 'delay=2', 'selftest=0', 'rollback=1', 'boot_quiet_s=0',
        f'local_port={SEAT_PORTS[i]}',
        # (fake Melee speaks Slippi 3.6.4's EXI layouts: its 0xB0 and 0xB3; 3.7.0's are the Wii job's to cover)
        'app_version=3.6.4',
        f'mm_url=wss://{MM_HOST}:{MM_TLS}/v1/queue', 'test_mm_addr=127.0.0.1', f'test_tls_root={root}',
        'stun_hosts=' + ','.join(f'127.0.0.1:{p}' for p in STUN),
        'test_api_addr=127.0.0.1', f'ranked_api_url=https://{rf.API_HOST}:{API_PORT}/graphql',
        f'ranked_users_url=https://{rf.USERS_HOST}:{API_PORT}/user', *extra, '']), encoding='utf-8')
    return d


def run_set(exe_dir, run, spec, faults=None, mm_args=(), env=None, seat_specs=None, timeout=240, kill=None,
            linger=8, direct=False, extra=(), seat_extra=((), ()), relay=False):
    """One set: both seats play `spec` (or seat_specs[i]); returns (exit codes, the oracle's report, logs).
    relay: the seats play through tools/sweep/net_relay.py (A seat 1, B seat 2), as run_sweep.py --net: each is
    told the other's LAN address (RELAY_LAN), which the relay holds; its lines in relay.log."""
    run.mkdir(parents=True)
    root = tls_front.make_chain(run / 'tls', MM_HOST, 'ec', quiet=True)
    stop = threading.Event()
    threading.Thread(target=tls_front.serve, args=(run / 'tls', MM_TLS, ('127.0.0.1', MM_WS)), kwargs={'stop': stop},
                     daemon=True).start()
    fake = rf.RankedFake(rf.LiveScript(tuple(rf.Seat(uid=s['uid'], play_key=s['playKey'], connect_code=s['connectCode'])
                                              for s in SEATS)),
                         run / 'fake', faults or {}, '127.0.0.1', API_PORT, root_folder=run / 'tls',
                         tls_dir=run / 'tls-ranked')
    logs = {n: open(run / f'{n}.log', 'w', encoding='utf-8') for n in ('mm', 'stun', 'seat1', 'seat2', 'relay')}
    if relay:
        mm_args = (*mm_args, '--external-ip', '10.0.0.1')
        seat_extra = tuple((*seat_extra[i], f'lan_ip={RELAY_LAN[i]}') for i in range(2))
    procs = []
    codes = [None, None]
    try:
        fake.start()
        procs.append(subprocess.Popen([str(exe_dir / 'so_pc_lobby_mm.exe'), str(MM_ENET), '--ws-port', str(MM_WS),
                                       '--order', f"{SEATS[0]['connectCode']},{SEATS[1]['connectCode']}",
                                       *[a for s in SEATS for a in ('--ranked-fixture', f"{s['uid']},{s['playKey']},{s['connectCode']}")],
                                       *mm_args], stdout=logs['mm'], stderr=subprocess.STDOUT))
        procs.append(subprocess.Popen([sys.executable, '-u', str(ROOT / 'tools/sweep/stun_fake.py'), *map(str, STUN)],
                                      stdout=logs['stun'], stderr=subprocess.STDOUT))
        if relay:
            procs.append(subprocess.Popen([sys.executable, '-u', str(ROOT / 'tools/sweep/net_relay.py'),
                                           *[a for i in range(2) for a in (f'{RELAY_LAN[i]}:{SEAT_PORTS[i]}',
                                                                           f'127.0.0.1:{SEAT_PORTS[i]}')],
                                           '--delay', '5'], stdout=logs['relay'], stderr=subprocess.STDOUT))
        time.sleep(1.0)
        seats = []
        for i in range(2):
            d = seat_dir(run, i, root, (*extra, *seat_extra[i]))
            e = dict(os.environ, SO_PC_RANKED_LINGER_S=str(linger), **((env or [{}, {}])[i]))
            s = (seat_specs or [spec, spec])[i]
            if direct:  # (a release's kernel: Ranked refused, then Direct against the other seat's code)
                text = (d / 'config.ini').read_text(encoding='utf-8').replace('rollback=1', 'rollback=0')
                (d / 'config.ini').write_text(text + f"selftest_code={SEATS[1 - i]['connectCode']}\n", encoding='utf-8')
                # (lockstep, and no pad check: the game's checks are written for the 3DS fork's fake peer)
                cmd = [str(exe_dir / 'so_pc_game.exe'), str(d), '600', str(timeout // 4), '--any-pads']
            else:
                cmd = [str(exe_dir / 'so_pc_ranked.exe'), str(d), '0', str(timeout // 4), '--ranked', s]
            seats.append(subprocess.Popen(cmd,
                                          stdout=logs[f'seat{i + 1}'], stderr=subprocess.STDOUT, env=e))
            time.sleep(0.3)
        if kill:
            kill(run, seats)
        for i, p in enumerate(seats):
            try:
                codes[i] = p.wait(timeout)
            except subprocess.TimeoutExpired:
                p.kill()
                codes[i] = 'timeout'
        report = fake.oracle.report()
        fake.oracle.save(run / 'oracle.json', report, finished=True)
    finally:
        stop.set()
        fake.stop()
        for p in procs:
            if p.poll() is None:
                p.kill()
                p.wait()
        for f in logs.values():
            f.close()
    return codes, report


def seat_log(run, i):
    return (run / f'seat{i + 1}.log').read_text(encoding='utf-8', errors='replace')


def exit_ms(run):
    for line in seat_log(run, 0).splitlines():
        if 'exited in ' in line:
            return int(line.split('exited in ')[1].split()[0])
    return None


def played(spec):
    """The plays of a set spec as (game, tiebreak, winner index or -1)."""
    out, game, tb, wins = [], 1, 0, [0, 0]
    for w in spec.split(','):
        winner = -1 if w == 'T' else int(w) - 1
        out.append((game, tb, winner))
        if winner < 0:
            tb += 1
        else:
            wins[winner] += 1
            game, tb = game + 1, 0
        if 2 in wins:
            break
    return out


def statuses(spec):
    s = ['connecting']
    for g, tb, _ in played(spec):
        if not tb:
            s += [f'game_setup_{g}', f'game_start_{g}']
    return s + ['normal_completion']


def full_set(exe_dir, base, name, spec):
    print(f'set {name} ({spec})')
    run = base / name
    codes, rep = run_set(exe_dir, run, spec)
    check('both seats finished', codes == [0, 0])
    check(f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])
    sets = rep.get('sets', [])
    if not check('one set learned', len(sets) == 1):
        return
    st = sets[0]
    plays = played(spec)
    got = [(g['index'], g['tiebreak'], g['winner']) for g in st['games']]
    check(f'the games played as scripted ({got})', got == plays)
    check('each game reported by both seats', all(g['reported_by'] == [0, 1] for g in st['games']))
    for seat in ('0', '1'):
        check(f'P{int(seat) + 1}: every status in order', st['statuses'].get(seat) == statuses(spec))
        check(f'P{int(seat) + 1}: one terminal, normal', st['terminal'].get(seat) == 'normal_completion')
    # the uploads: each seat's raw events, as its fake Melee wrote them into the ring
    kept = run / 'fake' / 'uploads'
    for i in range(2):
        same = 0
        for g, tb, _ in plays:
            mine = run / f'seat{i + 1}' / f'ranked-{g}-{tb}.raw'
            up = kept / f'set1-P{i + 1}-g{g}-t{tb}.raw'
            same += mine.exists() and up.exists() and mine.read_bytes() == up.read_bytes()
        check(f'P{i + 1}: {same} of {len(plays)} replays uploaded byte for byte', same == len(plays))
    check('isoHash equal on both seats (empty: no image on a PC)', st['iso_hash_empty'])
    for i in range(2):
        log = seat_log(run, i)
        check(f'P{i + 1}: the rank looked up (E3 answered)', 'E3 status 1,' in log)
        check(f'P{i + 1}: no play key in its log', SEATS[i]['playKey'] not in log)
    return rep


def poor_quality(run, codes, rep):
    sets = rep.get('sets', [])
    first = sets[0] if sets else {}
    logs = [seat_log(run, i) for i in range(2)]
    started = ['connecting', 'game_setup_1', 'game_start_1']

    def uploads_in_play(log):
        """Upload lines logged while a game was on (between a game's start and its end or the set's end)."""
        on, bad = False, 0
        for ln in log.splitlines():
            if 'game_start_' in ln and ': sent' in ln:
                on = True
            elif 'did not finish' in ln or 'reported (winner' in ln:
                on = False
            elif on and re.search(r"replay (uploaded|not uploaded)|PUT ", ln):
                bad += 1
        return bad
    # the reasons on the wire, as Slippi Dolphin would get them (net_relay.py: A seat 1, B seat 2): an ENet
    # DISCONNECT sent again until acked keeps its sequence number, so each is counted once
    wire = set(re.findall(r'relay: disconnect (A->B|B->A) data (\d+) \(seq (\d+)\)',
                          (run / 'relay.log').read_text(encoding='utf-8', errors='replace')))
    ones = sorted((d, q) for d, v, q in wire if v == '1')
    return [
        ('both seats played on to the second set', codes == [0, 0]),
        (f'on the wire: one ENet DISCONNECT with data 1, seat 1 to seat 2 ({ones})', len(ones) == 1 and ones[0][0] == 'A->B'),
        ('no "lost" problem report on either seat (an ending meant, not a lost connection)',
         not any('REPORT lost' in log for log in logs)),
        ('two sets learned', len(sets) == 2),
        ('seat 1: its statuses, then poor_performance once, then abnormal_completion (%s, %s)' % (
            first.get('statuses', {}).get('0'), first.get('terminal', {}).get('0')),
         first.get('statuses', {}).get('0') == started + ['poor_performance', 'abnormal_completion']
         and first.get('terminal', {}).get('0') == 'abnormal_completion'),
        ('seat 2 (the receiver): no poor_performance of its own, abnormal_completion (%s, %s)' % (
            first.get('statuses', {}).get('1'), first.get('terminal', {}).get('1')),
         first.get('statuses', {}).get('1') == started + ['abnormal_completion'] and first.get('terminal', {}).get('1') == 'abnormal_completion'),
        ('one poor_performance reached the services in all', sum(
            st.get('statuses', {}).get(k, []).count('poor_performance') for st in sets for k in ('0', '1')) == 1),
        ('seat 1 judged once at frame 270 and sent reason 1; it ended no other match',
         logs[0].count('the match ends for poor connection quality') == 1
         and 'quality: frame 270: Ranked: the match ends' in logs[0]),
        ('seat 2 received reason 1 once and judged nothing itself',
         len(re.findall(r'np: \S+ disconnected \(reason 1\)', logs[1])) == 1
         and 'the match ends for poor connection quality' not in logs[1]),
        ('each seat: game 1 did not finish, the next set\'s two games reported', all(
            log.count('did not finish') == 1 and log.count('reported (winner') == 2 for log in logs)),
        ('the second set normal on both seats', len(sets) == 2 and sets[1].get('terminal') == {
            '0': 'normal_completion', '1': 'normal_completion'}),
        ('no upload while a game was on', all(uploads_in_play(log) == 0 for log in logs)),
        (f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])]


def poor_quality_both(run, codes, rep):
    """Both seats judge at the same frame (the case of run 20261215-122305-L2, the Wii and the PC at 1320): each
    either judges or is told first; every reason 1 reported at most once a seat, both games ended, nothing hangs."""
    sets = rep.get('sets', [])
    first = sets[0] if sets else {}
    logs = [seat_log(run, i) for i in range(2)]
    judged = [log.count('the match ends for poor connection quality') for log in logs]
    told = [len(re.findall(r'np: \S+ disconnected \(reason 1\)', log)) for log in logs]
    ppf = [first.get('statuses', {}).get(k, []).count('poor_performance') for k in ('0', '1')]
    return [
        ('both seats played on to the second set', codes == [0, 0]),
        (f'each seat judged at frame 270 or was told first, once ({judged} judged, {told} told)',
         all(j + t >= 1 and j <= 1 for j, t in zip(judged, told))),
        (f'poor_performance as each seat judged ({ppf})', ppf == judged),
        ('no "lost" problem report on either seat', not any('REPORT lost' in log for log in logs)),
        ('set 1 abnormal on both seats, the second normal', len(sets) == 2
         and first.get('terminal') == {'0': 'abnormal_completion', '1': 'abnormal_completion'}
         and sets[1].get('terminal') == {'0': 'normal_completion', '1': 'normal_completion'}),
        ('each seat: game 1 did not finish, the next set\'s two games reported', all(
            log.count('did not finish') == 1 and log.count('reported (winner') == 2 for log in logs)),
        (f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])]


def fault(exe_dir, base, name, spec, expect, **kw):
    print(f'fault {name}')
    run = base / name
    codes, rep = run_set(exe_dir, run, spec, **kw)
    for what, ok in expect(run, codes, rep):
        check(what, ok)


def run_all(exe_dir, only=(), keep=False):
    """Every scenario (or those named in `only`); returns the failures."""
    global failures
    failures = 0
    args = argparse.Namespace(exe_dir=Path(exe_dir), only=list(only), keep=keep)
    base = Path(tempfile.mkdtemp(prefix='ranked-sets-'))
    want = lambda n: not args.only or n in args.only
    try:
        for name, spec in (('2-0', '1,1'), ('2-1', '1,2,2'), ('tie', 'T,1,2,1')):
            if want(name):
                full_set(args.exe_dir, base, name, spec)

        def terminal(seat):
            return lambda rep: (rep.get('sets') or [{}])[0].get('terminal', {}).get(str(seat))

        if want('denied'):
            fault(args.exe_dir, base, 'denied', '1,1', lambda run, codes, rep: [
                ('both seats refused before any set', codes == [1, 1] and not rep.get('sets')),
                ('the player told why', 'matchmaking error' in seat_log(run, 0))],
                mm_args=('--ranked-deny', 'entitlement'), timeout=60)
        if want('direct'):
            # (the release-like build: its Ranked refused at once, Direct as before; the services see nothing)
            fault(args.exe_dir, base, 'direct', '', lambda run, codes, rep: [
                ('both seats: Ranked refused (no FAIL for it), then a 600-frame Direct game', all(
                    'Ranked' not in l for i in range(2) for l in seat_log(run, i).splitlines() if 'FAIL' in l) and all(
                    'game: 600 frames' in seat_log(run, i) for i in range(2))),
                ('no Ranked request reached the services', not rep.get('sets') and not rep['counts'])],
                direct=True, timeout=200)
        if want('two-sets'):
            # (one boot: the second set's search waits for the first's uploads, then a new capture)
            print('set two-sets (1,1 then 2,1,2)')
            run = base / 'two-sets'
            codes, rep = run_set(args.exe_dir, run, '1,1|2,1,2', timeout=300)
            check('both seats played both sets', codes == [0, 0])
            check(f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])
            sets = rep.get('sets', [])
            check('two sets learned, each normal on both seats', len(sets) == 2 and all(
                st['terminal'] == {'0': 'normal_completion', '1': 'normal_completion'} for st in sets))
            check('5 replays uploaded a seat', all(len(list((run / 'fake' / 'uploads').glob(f'set*-P{i}-*'))) == 5
                                                    for i in (1, 2)))
            check('the replay pool lent once a boot (kept across sets)', all(
                seat_log(run, i).count('ranked: the replay pool (pc') == 1 for i in range(2)))
        # The replays are in RAM (the disc cache's top on a Wii): no pool lent, a refusal at once
        if want('pool-none'):
            msg = 'Ranked: not enough memory'
            fault(args.exe_dir, base, 'pool-none', '1,1', lambda run, codes, rep: [
                ('both seats refused, no set', codes[0] != 0 and codes[1] != 0 and not rep.get('sets')),
                (f'the player told: {msg}', all(f'REPORT connect: {msg}' in seat_log(run, i) for i in range(2))),
                ('no request of a set reached the services', not set(rep['counts']) - {'profile answered'})],
                env=[{'SO_PC_RANKED_POOL': 'none'}, {'SO_PC_RANKED_POOL': 'none'}], timeout=60)
        if want('pool-small'):
            # (seat 1's pool, 256 bytes, holds less than one fake game (about 490): each of its replays lost for room, its reports and the set
            # as usual, nothing of it uploaded; seat 2's whole)
            fault(args.exe_dir, base, 'pool-small', '1,2,2', lambda run, codes, rep: [
                ('both seats played the set, normal on both', codes == [0, 0] and len(rep.get('sets', [])) == 1
                 and terminal(0)(rep) == terminal(1)(rep) == 'normal_completion'),
                ('every game reported by both', all(g['reported_by'] == [0, 1] for g in rep['sets'][0]['games'])),
                ('seat 1: 3 replays lost for room (3), none uploaded', seat_log(run, 0).count('replay NOT captured (3)') == 3
                 and not list((run / 'fake' / 'uploads').glob('set*-P1-*'))),
                ('seat 2: 3 replays uploaded', len(list((run / 'fake' / 'uploads').glob('set*-P2-*'))) == 3)],
                env=[{'SO_PC_RANKED_POOL': '256'}, {}])
        if want('discard'):
            # (a farm job's discard arm: test_ranked_discard=1; every replay compressed, nothing kept or uploaded)
            fault(args.exe_dir, base, 'discard', '1,2,2', lambda run, codes, rep: [
                ('both seats played the set, normal on both', codes == [0, 0] and len(rep.get('sets', [])) == 1
                 and terminal(0)(rep) == terminal(1)(rep) == 'normal_completion'),
                ('no PUT, every game reported by both', rep['counts'].get('put', 0) == 0 and all(
                    g['reported_by'] == [0, 1] for g in rep['sets'][0]['games'])),
                ('each seat: 3 replays compressed and discarded (6), no pool lent, the set closed', all(
                    seat_log(run, i).count('replay NOT captured (6)') == 3 and 'ranked: the replay pool (pc' not in
                    seat_log(run, i) and 'ranked: the set is over' in seat_log(run, i) for i in range(2)))],
                extra=('test_ranked_discard=1',))
        if want('capture-off'):
            # (a farm job's control arm: test_ranked_no_capture=1; the set reported, no replay, the set closed)
            fault(args.exe_dir, base, 'capture-off', '1,2,2', lambda run, codes, rep: [
                ('both seats played the set, normal on both', codes == [0, 0] and len(rep.get('sets', [])) == 1
                 and terminal(0)(rep) == terminal(1)(rep) == 'normal_completion'),
                (f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures']),
                ('no PUT, every game reported by both', rep['counts'].get('put', 0) == 0 and all(
                    g['reported_by'] == [0, 1] for g in rep['sets'][0]['games'])),
                ('each seat: 3 replays not captured (capture off), no pool lent, the set closed', all(
                    seat_log(run, i).count('replay NOT captured (4)') == 3 and 'ranked: the set is over' in seat_log(run, i)
                    and 'ranked: the replay pool (pc' not in seat_log(run, i) for i in range(2)))],
                extra=('test_ranked_no_capture=1',))
        if want('watchdog'):
            # (seat 1's game stops sending anything for 8 s in its second play, the console on; the limit 3 s)
            fault(args.exe_dir, base, 'watchdog', '1,1', lambda run, codes, rep: [
                ('the watchdog tripped once', seat_log(run, 0).count('has not moved') == 1),
                ('the hung seat sent abandoned', terminal(0)(rep) == 'abandoned'),
                # (the other seat's fake game plays its frames on without the hung seat's inputs: a PC fake's
                # leniency, not the kernel's; so only that its set closed once)
                ('the other seat\'s set closed with one terminal', terminal(1)(rep) in ('normal_completion',
                                                                                        'abnormal_completion')),
                ('the other seat\'s watchdog did not trip', 'has not moved' not in seat_log(run, 1))],
                env=[{'SO_PC_RANKED_HANG': '2'}, {}], extra=('test_ranked_watch_s=3',), timeout=150)
        if want('cancel'):
            fault(args.exe_dir, base, 'cancel', '1,1', lambda run, codes, rep: [
                ('both searches called off, then a set played', codes == [0, 0] and all(
                    'search called off' in seat_log(run, i) for i in range(2))),
                ('one set, normal on both seats', len(rep.get('sets', [])) == 1 and terminal(0)(rep) == terminal(1)(rep)
                 == 'normal_completion')],
                env=[{'SO_PC_RANKED_CANCEL': '1'}, {'SO_PC_RANKED_CANCEL': '1'}])
        def both_sets(run, codes, rep):
            sets = rep.get('sets', [])
            return [('both seats played both sets (a failure shuts nothing: Slippi Dolphin\'s queue.rs goes on)',
                     codes == [0, 0] and len(sets) == 2),
                    ('the second set: every report from both seats, normal on both',
                     len(sets) == 2 and all(g['reported_by'] == [0, 1] for g in sets[1]['games'])
                     and len(sets[1]['games']) == 2
                     and sets[1].get('terminal') == {'0': 'normal_completion', '1': 'normal_completion'})]

        if want('graphql-error'):
            # the first status refused (a GraphQL error): one attempt, dropped; the next set searched and played
            fault(args.exe_dir, base, 'graphql-error', '1,1|1,1', lambda run, codes, rep: both_sets(run, codes, rep) + [
                ('one seat\'s status refused: failed, not sent again',
                 sum('connecting 0.0: failed' in seat_log(run, i) for i in range(2)) == 1),
                ('the failed status was not sent again', rep['counts'].get('status', 0) <= 4 * len(statuses('1,1'))),
                ('the oracle counts only the refused status missing',
                 all('connecting' not in f or 'missing' in f for f in rep['failures']))],
                faults={'status': ['errors']}, timeout=300)
        if want('game-retry'):
            # game 1's first reports refused twice (HTTP 500, then GraphQL errors): sent again, the same payload, and
            # stored; nothing missing, the next set as ever
            fault(args.exe_dir, base, 'game-retry', '1,1|1,1', lambda run, codes, rep: both_sets(run, codes, rep) + [
                ('two failed attempts said, then sent', sum(seat_log(run, i).count('ranked: game report 1.0: attempt ')
                                                            for i in range(2)) == 2
                 and all('ranked: game report 1.0: failed' not in seat_log(run, i) for i in range(2))),
                (f'the oracle: no failures (the resends identical, at most 5) ({"; ".join(rep["failures"][:3])})',
                 not rep['failures'])],
                faults={'game': ['http500', 'errors']}, timeout=300)
        if want('game-exhausted'):
            # nine refusals of the first game reports: one seat's (of two, five attempts each at most) exhausted:
            # dropped, its replay not uploaded; the set and the next one go on
            fault(args.exe_dir, base, 'game-exhausted', '1,1|1,1', lambda run, codes, rep: both_sets(run, codes, rep) + [
                ('one seat\'s game 1 report failed after five attempts, the other\'s sent',
                 sum('ranked: game report 1.0: failed' in seat_log(run, i) for i in range(2)) == 1
                 and sum(seat_log(run, i).count('ranked: game report 1.0: attempt ') for i in range(2)) == 8),
                (f'the oracle: no failure; game 2 taken after the dropped game 1 ({"; ".join(rep["failures"][:3])})',
                 not rep['failures'] and rep['sets'][0]['counts'].get('game report after one given up') == 1)],
                faults={'game': ['http500'] * 9}, timeout=300)
        if want('status-denied'):
            # HTTP 403 on a status: denied, nothing more of the set sent by that seat, Ranked shut until restart
            fault(args.exe_dir, base, 'status-denied', '1,1|1,1', lambda run, codes, rep: [
                ('one seat\'s status denied', sum('connecting 0.0: denied' in seat_log(run, i) for i in range(2)) == 1),
                ('that seat refused the next search at once', any(
                    'client: searching -> error' in seat_log(run, i) for i in range(2))),
                ('the other seat\'s statuses all stored, its search admitted again',
                 sum(seat_log(run, i).count('ranked: admitted') for i in range(2)) == 3)],
                faults={'status': ['http403']}, timeout=200)
        if want('upload-failure'):
            fault(args.exe_dir, base, 'upload-failure', '1,1', lambda run, codes, rep: [
                ('the set played and reported', codes == [0, 0] and all(
                    g['reported_by'] == [0, 1] for g in rep['sets'][0]['games'])),
                ('one upload refused, one PUT each (no retry)', rep['counts'].get('put', 0) <= 4)],
                faults={'put': ['http500']})
        if want('long-url'):
            # (uploadUrls of 2400 characters, near the kernel's limit (2560): uploaded as any; the log says the length,
            # never the URL)
            fault(args.exe_dir, base, 'long-url', '1,1', lambda run, codes, rep: [
                ('the set played and reported, 2 replays uploaded a seat', codes == [0, 0] and not rep['failures'] and all(
                    g['reported_by'] == [0, 1] for g in rep['sets'][0]['games']) and all(
                    len(list((run / 'fake' / 'uploads').glob(f'set*-P{i}-*'))) == 2 for i in (1, 2))),
                (f"each report's uploadUrl logged by its length ({rf.LONG_URL} characters), never the URL", all(
                    seat_log(run, i).count(f"uploadUrl: {rf.LONG_URL} characters\n") == 2
                    and 'X-Goog-Signature' not in seat_log(run, i) for i in range(2)))],
                faults={'game': ['long_url'] * 4})
        if want('huge-url'):
            # (uploadUrls of 3000 characters, over the kernel's limit: no upload, the reports stand, the length logged)
            fault(args.exe_dir, base, 'huge-url', '1,1', lambda run, codes, rep: [
                ('the set played and reported, no PUT', codes == [0, 0] and not rep['failures'] and all(
                    g['reported_by'] == [0, 1] for g in rep['sets'][0]['games']) and not rep['counts'].get('put')),
                (f"each report's uploadUrl said too long ({rf.HUGE_URL} characters), never the URL", all(
                    seat_log(run, i).count(f"uploadUrl: {rf.HUGE_URL} characters, too long: no upload") == 2
                    and 'X-Goog-Signature' not in seat_log(run, i) for i in range(2)))],
                faults={'game': ['huge_url'] * 4})
        if want('idle-upload'):
            # (game 2's PUTs answered 4 s late: the set over, the seat idle with them outstanding; the main loop sleeps
            # online_loop_us then, not its 20 us spin, and 20 us again once they are done)
            def sleeps(run, i):
                return [ln.split('sleeps ', 1)[1] for ln in seat_log(run, i).splitlines() if 'main loop sleeps' in ln]
            fault(args.exe_dir, base, 'idle-upload', '1,1', lambda run, codes, rep: [
                ('the set played, 2 replays uploaded a seat', codes == [0, 0] and all(
                    len(list((run / 'fake' / 'uploads').glob(f'set*-P{i}-*'))) == 2 for i in (1, 2))),
                ("game 2's answer waited for through the set's end (its status), not thrown away", all(
                    "game 2.0's replay uploaded (0)" in seat_log(run, i) for i in range(2))),
                ("when each ended: game 1 before the next game, game 2 after the set", all(
                    re.search(r"game 1\.0's replay uploaded \(0\).*; before the next game$", seat_log(run, i), re.M)
                    and re.search(r"game 2\.0's replay uploaded \(0\).*; after the set$", seat_log(run, i), re.M)
                    for i in range(2))),
                ("each URL's life from its X-Goog-Expires (the fake's 600 s), less 30 s; the URL never logged", all(
                    seat_log(run, i).count("upload URL: 570 s to use it (its X-Goog-Expires, less 30 s)") == 2
                    and 'X-Goog-Signature' not in seat_log(run, i) for i in range(2))),
                ("idle with uploads to make, the main loop's 500 us sleep; 20 us once they are over", all(
                    any(x.startswith("500 us (Ranked's uploads, idle)") for x in sleeps(run, i))
                    and sleeps(run, i)[-1].startswith('20 us (') for i in range(2)))],
                faults={'put': ['ok', 'ok', 'slow:4000', 'slow:4000']})
        if want('answer-hold'):
            # (game 2's PUTs taken whole and answered 15 s late, the set's end status waiting behind them: an
            # event of the set does not cut a PUT, but its answer is waited for 10 s at most
            # (SO_RUP_ANSWER_LIMIT_MS), then given up as its one attempt, not sent again; the status goes)
            def at(run, i, text):
                for ln in seat_log(run, i).splitlines():
                    if text in ln:
                        return float(ln.split('|', 1)[1].split()[0])
                return None

            def held(run, i):
                end, sent = at(run, i, "Ranked: the set's end"), at(run, i, 'ranked: normal_completion')
                return None if end is None or sent is None else sent - end
            fault(args.exe_dir, base, 'answer-hold', '1,1', lambda run, codes, rep: [
                ('the set played, both normal', codes == [0, 0] and terminal(0)(rep) == terminal(1)(rep) == 'normal_completion'),
                ("game 2's upload given up unanswered (-8) after its 10 s, once, and said so", all(
                    seat_log(run, i).count("game 2.0's replay not uploaded (-8)") == 1
                    and seat_log(run, i).count("game 2.0's replay") == 1
                    and seat_log(run, i).count("an upload's answer has not come 10 s after its body: given up") == 1
                    for i in range(2))),
                ('the set\'s end status held about 10 s, not 15 (%s)' % [held(run, i) for i in range(2)], all(
                    held(run, i) is not None and 8 <= held(run, i) <= 13.5 for i in range(2)))],
                faults={'put': ['ok', 'ok', 'slow:15000', 'slow:15000']})
        if want('unreachable-first'):
            # (the first match's opponent never answers: as Slippi Dolphin (SlippiMatchmaking.cpp handleConnecting),
            # each seat gives it up after its 8 s connection attempt and searches again by itself, its set sending
            # nothing past "connecting"; the second match is played)
            def css(run, i):
                return [ln.split('CSS state ', 1)[1] for ln in seat_log(run, i).splitlines() if 'game: CSS state ' in ln]
            fault(args.exe_dir, base, 'unreachable-first', '1,1', lambda run, codes, rep: [
                ('both seats played a set after the unreachable match', codes == [0, 0]),
                ('two matches: the first with only "connecting" from each seat and no terminal, the second normal (%s)'
                 % [(st.get('statuses'), st.get('terminal')) for st in rep.get('sets', [])],
                 len(rep.get('sets', [])) == 2
                 and rep['sets'][0]['statuses'] == {'0': ['connecting'], '1': ['connecting']}
                 and not rep['sets'][0]['terminal'] and not rep['sets'][0]['games']
                 and rep['sets'][1]['terminal'] == {'0': 'normal_completion', '1': 'normal_completion'}),
                ('each seat searched again by itself, once, with no error shown (%s)' % [css(run, i) for i in range(2)], all(
                    seat_log(run, i).count('could not reach the opponent; searching again') == 1
                    and 'matchmaking error' not in seat_log(run, i)
                    and css(run, i)[:3] == ['matchmaking', 'opponent connecting', 'matchmaking']
                    and css(run, i)[-1] == 'connected' for i in range(2))),
                (f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])],
                mm_args=('--ranked-match', 'unreachable-once'))
        if want('search-wait'):
            # (the next set's search straight after the first, whose game 2 PUTs are answered 8 s late: the
            # search waits for them, the online CSS's line (0xE6) said while it does and cleared after)
            fault(args.exe_dir, base, 'search-wait', '1,1|1,1', lambda run, codes, rep: [
                ('both sets played', codes == [0, 0] and len(rep.get('sets', [])) == 2),
                ("each seat: the CSS's upload line shown, then cleared, around the search's wait", all(
                    0 <= seat_log(run, i).find('game: CSS: the upload wait shown')
                    < seat_log(run, i).find("ranked: the search waited")
                    and seat_log(run, i).count('game: CSS: the upload wait shown') == 1
                    and seat_log(run, i).find('game: CSS: the upload wait cleared')
                    > seat_log(run, i).find('game: CSS: the upload wait shown') for i in range(2))),
                ("game 2's uploads stored, not given up", all(
                    seat_log(run, i).count("game 2.0's replay uploaded (0)") >= 1 for i in range(2)))],
                faults={'put': ['ok', 'ok', 'slow:8000', 'slow:8000']},
                linger=3)
        if want('leave'):
            # (an Unranked search straight after the set, game 2's PUTs answered 10 s late: the last set's
            # uploads given up for it, and Ranked's replay pool given back to the disc cache, once)
            fault(args.exe_dir, base, 'leave', '1,1', lambda run, codes, rep: [
                ('the set played, both normal', codes == [0, 0] and terminal(0)(rep) == terminal(1)(rep) == 'normal_completion'),
                ('each seat: the Unranked search, the pool given back once, after the uploads were given up', all(
                    'an Unranked search after the set' in seat_log(run, i)
                    and seat_log(run, i).count('ranked: the replay pool given back to the disc cache') == 1
                    and seat_log(run, i).find("the last set's uploads given up")
                    < seat_log(run, i).find('the replay pool given back') for i in range(2)))],
                faults={'put': ['ok', 'ok', 'slow:10000', 'slow:10000']},
                env=[{'SO_PC_RANKED_THEN_UNRANKED': '1'}, {'SO_PC_RANKED_THEN_UNRANKED': '1'}])
        if want('poor-quality'):
            # (Slippi's match quality verdict on seat 1 only, at its first judged interval (frame 270: the test hook
            # test_quality_frame), in game 1 of 600 frames: as Slippi Dolphin's handleMatchQuality, poor_performance
            # reported once with Dolphin's four fields, reason 1 sent, the game ended by the disconnect, the set
            # abnormal on both seats; seat 2 receives reason 1 and reports nothing of its own (its set ends as
            # Dolphin's does, by Melee's own path); then a second set, normal)
            fault(args.exe_dir, base, 'poor-quality', '1,1|1,1', lambda run, codes, rep: poor_quality(run, codes, rep),
                  env=[{'SO_PC_RANKED_FRAMES': '600'}] * 2, seat_extra=(('test_quality_frame=270',), ()), timeout=300,
                  relay=True)
        if want('poor-quality-both'):
            fault(args.exe_dir, base, 'poor-quality-both', '1,1|1,1', poor_quality_both,
                  env=[{'SO_PC_RANKED_FRAMES': '600'}] * 2,
                  seat_extra=(('test_quality_frame=270',), ('test_quality_frame=270',)), timeout=300, relay=True)
        if want('quality-after-report'):
            # (Melee polls on through GAME! after a game's report: Slippi Dolphin ends the match quality rule at the
            # game's end, so a verdict's frame reached there ends nothing. Run 20261215-173503-L2, set 4: the Wii
            # judged 83 frames after its game 1's report and ended the set between games, its poor_performance
            # refused as no game was on)
            fault(args.exe_dir, base, 'quality-after-report', '1,1', lambda run, codes, rep: [
                ('both seats played the set out, both normal', codes == [0, 0] and len(rep.get('sets', [])) == 1
                 and rep['sets'][0].get('terminal') == {'0': 'normal_completion', '1': 'normal_completion'}),
                ('seat 1 polled past frame 420 after each report and judged nothing there',
                 'the match ends for poor connection quality' not in seat_log(run, 0)
                 and 'disconnected after its report' not in seat_log(run, 0)
                 and 'disconnected after its report' not in seat_log(run, 1)),
                (f'the oracle: no failures ({"; ".join(rep["failures"][:3])})', not rep['failures'])],
                env=[{'SO_PC_RANKED_FRAMES': '300', 'SO_PC_RANKED_AFTER': '200'}] * 2,
                seat_extra=(('test_quality_frame=420',), ()), timeout=300)
        if want('exit-mid-set'):
            fault(args.exe_dir, base, 'exit-mid-set', '1,1', lambda run, codes, rep: [
                ('the exiting seat sent abandoned', terminal(0)(rep) == 'abandoned'),
                ('the exit, abandoned sent, within its 500 ms', exit_ms(run) is not None and exit_ms(run) < 500),
                # (run_sweep.py --ranked-wii-exits' rules on a PC: score_ranked.EXIT_RULES)
                ('nothing but abandoned sent after the exit: no report, status or upload',
                 "the kernel's exit in play 2" in seat_log(run, 0) and not any(
                     score_ranked.AFTER_EXIT.search(l) for l in
                     seat_log(run, 0).split("the kernel's exit in play 2", 1)[-1].splitlines())),
                ('the remaining seat ended the set abnormal', terminal(1)(rep) == 'abnormal_completion')],
                env=[{'SO_PC_RANKED_EXIT': '2'}, {}], timeout=120)
        if want('panic-mid-set'):
            # (Melee's panic in a rollback's frame run again, as in run 20261215-165617-L3: its line names that frame
            # from Melee's and Slippi's own memory, and the engine's; pc_game.c rk_panic)
            where = re.compile(r"PANIC \(HSD_Panic\) mpcoll\.c:1193 from 80388260: +\| Melee's frame 1210; Slippi's "
                               r"frame/finalized/saved 87/85/86, rolling back 1 to 88; engine frames 88")
            fault(args.exe_dir, base, 'panic-mid-set', '1,1', lambda run, codes, rep: [
                ('the panic logged with where it found the game', where.search(seat_log(run, 0)) is not None),
                ('the panicked seat sent abandoned', terminal(0)(rep) == 'abandoned'),
                ('the other seat\'s set closed with one terminal', terminal(1)(rep) in ('normal_completion',
                                                                                        'abnormal_completion'))],
                env=[{'SO_PC_RANKED_PANIC': '2'}, {}], timeout=150)

        def kill_in(phase_text, after_s=0.0):
            def kill(run, seats):
                end = time.time() + 90
                while time.time() < end:
                    if phase_text in seat_log(run, 1):
                        time.sleep(after_s)
                        seats[1].kill()
                        return
                    time.sleep(0.05)
            return kill

        def left_alone(run, codes, rep, statuses_before):
            st = (rep.get('sets') or [{}])[0]
            return [('the remaining seat saw its opponent go', codes[0] == 1 and 'did not finish' in seat_log(run, 0)),
                    ('its events up to then reached the server, in order',
                     st.get('statuses', {}).get('0', [])[:len(statuses_before)] == statuses_before),
                    ('one terminal: abnormal completion', terminal(0)(rep) == 'abnormal_completion')]
        if want('peer-loss-play'):
            # (in game 1, past the frozen pads of its first 77 frames: the opponent's stall, Dolphin's 420
            # passes, ends the game; the watchdog, at its 30 s, does not trip on it)
            fault(args.exe_dir, base, 'peer-loss-play', '1,1', lambda run, codes, rep: left_alone(
                run, codes, rep, ['connecting', 'game_setup_1', 'game_start_1']) + [
                ('the opponent\'s stall dropped it (420 passes)', '421 passes' in seat_log(run, 0)),
                ('no watchdog trip on a stall', 'has not moved' not in seat_log(run, 0))],
                kill=kill_in('game_start_1 1.0: sent', 1.8), timeout=150)
        if want('peer-loss-setup'):
            fault(args.exe_dir, base, 'peer-loss-setup', '1,1', lambda run, codes, rep: left_alone(
                run, codes, rep, ['connecting']), kill=kill_in('Ranked: a set against'), timeout=150)
    finally:
        if args.keep:
            print(f'runs kept in {base.name} (the temporary folder)')
        else:
            shutil.rmtree(base, ignore_errors=True)
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--exe-dir', type=Path, default=Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc')
    ap.add_argument('--only', action='append', default=[])
    ap.add_argument('--keep', action='store_true', help='keep the run folders (their logs hold dummy values only)')
    args = ap.parse_args()
    n = run_all(args.exe_dir, args.only, args.keep)
    print(f'RESULT: {"PASS" if not n else f"FAIL ({n})"}')
    return 1 if n else 0


if __name__ == '__main__':
    sys.exit(main())

"""The fake matchmaking server's Ranked scenarios (docs/RANKED_PLAN.md, task 02), and its other modes
unchanged: Nintendont/kernel/slippi_online/tests/pc/pc_lobby_mm.c (built by tests/pc/build.sh) on
this PC's loopback, driven by a small WebSocket client here that speaks as Slippi Dolphin 3.7.0 does
(slippi-rust-extensions 934f373, matchmaking/src/{client,protocol}.rs). The kernel's own client
plays whole Ranked sets through it as a test build (tools/test_ranked_sets.py); a release's refuses
mode 0 (so_client_find_match) until the release gate.

    python tools/test_ranked_mm.py [--mm-exe PATH]

tools/test_ranked.py --local-only runs these too. Only dummy accounts; only 127.0.0.1; ports picked
free at the start; the output names scenarios, never an account's values or a path of this PC.
"""
import argparse
import base64
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

DEFAULT_EXE = Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc/so_pc_lobby_mm.exe'
SRC = Path(__file__).resolve().parent.parent / 'Nintendont/kernel/slippi_online'
LOOPBACK = '127.0.0.1'

# The two fixtures Ranked admits (the harness's dummy Wii and peer: tools/online_selftest.py) and accounts it must not.
WII = {'uid': 'local-test-uid-wii', 'playKey': 'dummy-play-key-wii', 'connectCode': 'WIIT#001', 'displayName': 'Test Wii'}
PEER = {'uid': 'local-test-uid-peer', 'playKey': 'dummy-play-key-peer', 'connectCode': 'PEER#002', 'displayName': 'Test Peer'}
OTHER = {'uid': 'local-test-uid-other', 'playKey': 'dummy-play-key-other', 'connectCode': 'OTHR#003', 'displayName': 'Other'}
FIXTURES = ['--ranked-fixture', '{uid},{playKey},{connectCode}'.format(**WII),
            '--ranked-fixture', '{uid},{playKey},{connectCode}'.format(**PEER)]
RANKED_STAGES = [2, 3, 8, 28, 31, 32]  # Fountain, Stadium, Yoshi's, Dream Land, Battlefield, Final Destination
VERSION = '3.7.0'

failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")
    return ok


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind)
    s.bind((LOOPBACK, 0))
    port = s.getsockname()[1]
    s.close()
    return port


def code_bytes(code):
    """A connect code as the game's name entry writes it (full-width Shift-JIS), as a Direct search sends it."""
    out = []
    for c in code:
        if c == '#':
            out += [0x81, 0x94]
        elif c.isdigit():
            out += [0x82, 0x4F + int(c)]
        else:
            out += [0x82, 0x60 + ord(c) - ord('A')]
    return out


def join(user, mode, code=(), version=VERSION, port=41234, **extra):
    """A join as client.rs build_join writes it (members in protocol.rs's order)."""
    msg = {'type': 'join', 'user': dict(user), 'search': {'mode': mode, 'connectCode': list(code)},
           'appVersion': version, 'port': port, 'ipAddressLan': f'{LOOPBACK}:{port}',
           'candidates': [{'ip': LOOPBACK, 'port': port, 'type': 'host'}], 'natType': 'unknown'}
    msg.update(extra)
    return json.dumps(msg, separators=(',', ':'))


class Ws:
    """A WebSocket client of the fake server, over plain TCP (tls_front.py is not in the way here)."""

    def __init__(self, port, user_agent=None):
        self.sock = socket.create_connection((LOOPBACK, port), timeout=3)
        key = base64.b64encode(os.urandom(16)).decode()
        head = (f'GET /v1/queue HTTP/1.1\r\nHost: {LOOPBACK}:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                f'Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n')
        if user_agent is not None:
            head += f'User-Agent: {user_agent}\r\n'
        self.sock.sendall((head + '\r\n').encode())
        buf = b''
        while b'\r\n\r\n' not in buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError('closed during the upgrade')
            buf += chunk
        head, self.buf = buf.split(b'\r\n\r\n', 1)
        if not head.startswith(b'HTTP/1.1 101'):
            raise ConnectionError('no upgrade')
        self.closed = False
        self.pending = []

    def send(self, text):
        data = text.encode()
        mask = os.urandom(4)
        n = len(data)
        head = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack('>H', n))
        self.sock.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def frames(self, seconds, until=None):
        """Text frames (str) for `seconds`, or until the server closes (a close frame), or up to and including
        the first message of type `until`; frames read past that are kept for the next call."""
        out, self.pending = self.pending, []
        end = time.time() + seconds
        while True:
            if until:
                for i, f in enumerate(out):
                    if of_type([f], until):
                        self.pending = out[i + 1:] + self.pending
                        return out[:i + 1]
            if self.closed:
                return out
            while len(self.buf) >= 2:
                op, n = self.buf[0] & 0x0F, self.buf[1] & 0x7F
                at = 2
                if n == 126:
                    if len(self.buf) < 4:
                        break
                    n, at = struct.unpack('>H', self.buf[2:4])[0], 4
                if len(self.buf) < at + n:
                    break
                payload, self.buf = self.buf[at:at + n], self.buf[at + n:]
                if op == 0x1:
                    out.append(payload.decode('utf-8', errors='replace'))
                elif op == 0x8:
                    self.closed = True
                    break
            if self.closed:
                continue
            left = end - time.time()
            if left <= 0:
                return out
            self.sock.settimeout(left)
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                return out
            except OSError:
                chunk = b''
            if not chunk:
                self.closed = True
                continue
            self.buf += chunk

    def drop(self):
        self.sock.close()
        self.closed = True


def parsed(frames):
    out = []
    for f in frames:
        try:
            out.append(json.loads(f))
        except ValueError:
            out.append({'type': '(not JSON)'})
    return out


def of_type(frames, kind):
    return [m for m in parsed(frames) if isinstance(m, dict) and m.get('type') == kind]


class Server:
    def __init__(self, exe, args, log_dir, name):
        self.udp, self.tcp = free_port(socket.SOCK_DGRAM), free_port(socket.SOCK_STREAM)
        self.log = log_dir / f'{name}.log'
        self.out = open(self.log, 'w', encoding='utf-8')
        self.proc = subprocess.Popen([str(exe), str(self.udp), '--ws-port', str(self.tcp), *args, '--seconds', '120'],
                                     stdout=self.out, stderr=subprocess.STDOUT)
        end = time.time() + 5
        while time.time() < end:
            if self.proc.poll() is not None:
                raise RuntimeError(f'the server stopped at its start: {self.text()}')
            try:
                socket.create_connection((LOOPBACK, self.tcp), timeout=0.2).close()
                return
            except OSError:
                time.sleep(0.05)
        raise RuntimeError('the server did not open its port')

    def ws(self, user_agent=None):
        return Ws(self.tcp, user_agent)

    def text(self):
        if not self.out.closed:
            self.out.flush()
        return self.log.read_text(encoding='utf-8', errors='replace')

    def stop(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            self.proc.wait(5)
        self.out.close()
        return self.text()


def queue(server, user, mode, code=(), **extra):
    """A connection that joined; (connection, its joined message)."""
    c = server.ws()
    c.send(join(user, mode, code, **extra))
    got = of_type(c.frames(1.0, until='joined'), 'joined')
    return c, (got[0] if got else None)


def no_match(c, seconds=1.2):
    return not of_type(c.frames(seconds), 'match')


def match_of(c, seconds=2.0):
    got = of_type(c.frames(seconds, until='match'), 'match')
    return got[0] if got else None


def players_ok(m, local_uid, host_port=1, stages=RANKED_STAGES):
    """A Ranked assignment as Dolphin's handleMatchmaking reads it, from `local_uid`'s side."""
    ps = m.get('players', [])
    ok = (isinstance(m.get('matchId'), str) and 'mode.ranked' in m['matchId'] and len(ps) == 2
          and [p.get('port') for p in ps] == [1, 2] and len({p.get('uid') for p in ps}) == 2
          and [p.get('uid') for p in ps if p.get('isLocalPlayer')] == [local_uid]
          and m.get('isHost') == (next(p['port'] for p in ps if p.get('isLocalPlayer')) == host_port)
          and all(isinstance(p.get('rank'), dict) for p in ps) and 'items' not in m)
    if stages is None:
        return ok and 'stages' not in m
    return ok and m.get('stages') == stages


def regression(exe, tmp):
    print('a. The other modes as before (no Ranked option given)')
    s = Server(exe, ['--party-size', '4'], tmp, 'regression')
    try:
        a, ja = queue(s, WII, 1)
        b, jb = queue(s, PEER, 1)
        ma, mb = match_of(a), match_of(b)
        check('Unranked: two joins, each acknowledged with a ticket and token',
              bool(ja and jb and ja.get('ticketId') and ja.get('token')))
        check('Unranked: matched, port 1 the host, stages the five of before',
              bool(ma and mb and 'mode.unranked' in ma['matchId'] and ma['isHost'] and not mb['isHost']
                   and ma['stages'] == [3, 8, 28, 31, 32] and 'rank' not in ma['players'][0]))
        a, _ = queue(s, WII, 2, code_bytes(PEER['connectCode']) + [0] * 8)
        b, _ = queue(s, PEER, 2, code_bytes(WII['connectCode']))
        ma = match_of(a)
        check('Direct: by each other\'s codes', bool(ma and 'mode.direct' in ma['matchId'] and match_of(b)))
        team = [dict(WII, uid=f'local-test-uid-t{i}', connectCode=f'TM{i}#00{i}') for i in range(4)]
        cs = [queue(s, u, 3, code_bytes('TEAM#1'))[0] for u in team]
        got = [match_of(c) for c in cs]
        check('Teams: four with the same code', all(m and 'mode.teams' in m['matchId'] and len(m['players']) == 4 for m in got))
        cs = [queue(s, dict(u, uid=u['uid'] + 'p'), 4)[0] for u in team]
        got = [match_of(c) for c in cs]
        check('Party: four in the order they came', all(m and 'mode.party' in m['matchId'] for m in got))
        c = s.ws()
        c.send(join(WII, 0))
        errs = of_type(c.frames(1.0), 'error')
        check('Ranked (mode 0) turned away as before when no fixture is given',
              bool(errs) and errs[0]['error'] == 'Malformed create-ticket (fake server)' and 'latestVersion' not in errs[0])
    finally:
        log = s.stop()
    check('the server\'s log names no play key', all(u['playKey'] not in log for u in (WII, PEER)))
    check('a connection without a User-Agent is taken, and logged as without one', 'user agent (none)' in log)


def ranked(exe, tmp):
    print('b. A Ranked join is checked, and only the two fixtures are admitted')
    s = Server(exe, FIXTURES, tmp, 'ranked')
    try:
        waiting, joined = queue(s, PEER, 0)
        check('a fixture\'s valid join: acknowledged (ticketId, token)', bool(joined and joined.get('ticketId') and joined.get('token')))
        bad = {
            'mode as a string': join(WII, '0'),
            'mode 0.5': join(WII, 0.5),
            'a target code (Direct data left over)': join(WII, 0, code_bytes(PEER['connectCode'])),
            'a target of zero bytes (not empty)': join(WII, 0, [0] * 18),
            'no search connectCode': json.dumps({**json.loads(join(WII, 0)), 'search': {'mode': 0}}),
            'no appVersion': json.dumps({k: v for k, v in json.loads(join(WII, 0)).items() if k != 'appVersion'}),
            'an appVersion that is not a version': join(WII, 0, version='dev'),
            'no displayName': join({k: v for k, v in WII.items() if k != 'displayName'}, 0),
            'an empty uid': join(dict(WII, uid=''), 0),
            'the fixture\'s uid with another play key': join(dict(WII, playKey='dummy-play-key-x'), 0),
            'the fixture\'s uid with another code': join(dict(WII, connectCode='WIIX#009'), 0),
            'a dummy account that is not a fixture': join(OTHER, 0),
            'debug overrides (the FFI never sends them)': join(WII, 0, debug={'mmr': 3000.0}),
            'no port': json.dumps({k: v for k, v in json.loads(join(WII, 0)).items() if k != 'port'}),
        }
        for what, text in bad.items():
            c = s.ws()
            c.send(text)
            fr = c.frames(1.0)
            check(f'turned away: {what}', bool(of_type(fr, 'error')) and not of_type(fr, 'joined') and c.closed)
        c = s.ws()
        c.send('{"type":"join",')
        check('a join that is not JSON: ignored, as before (no ticket)', not of_type(c.frames(1.0), 'joined'))
        check('none of those reached the waiting fixture (no match, no peer)', no_match(waiting, 0.5))
        check('the log has no MATCHED yet', 'MATCHED' not in s.text())
        a = s.ws('SlippWii/1.8.4')
        a.send(join(WII, 0, version=VERSION + '+slippwii.1.8.4'))
        ma, mb = match_of(a), match_of(waiting)
        check('the two fixtures are matched (a version with a SlippWii suffix taken)',
              bool(ma and mb and ma['matchId'] == mb['matchId']))
        check('each side: mode.ranked ID, ports 1 and 2, distinct UIDs, one local (its own), port 1 the host, '
              'rank records, no items, the six stages with Fountain',
              bool(ma and mb and players_ok(mb, PEER['uid']) and players_ok(ma, WII['uid'])))
        a.frames(0.5), waiting.frames(0.5)
        check('the connections are closed after the match, as the service does', a.closed and waiting.closed)
    finally:
        log = s.stop()
    check('the User-Agent sent on the upgrade is recorded', 'user agent "SlippWii/1.8.4"' in log)
    check('the server\'s log names no play key', all(u['playKey'] not in log for u in (WII, PEER, OTHER)))
    check('nor any value of an account that is not a fixture',
          not any(v in log for v in (OTHER['uid'], OTHER['connectCode'], OTHER['displayName'], 'WIIX#009', 'dummy-play-key-x')))

    print('c. Cancel, resume and stale tickets')
    s = Server(exe, FIXTURES, tmp, 'cancel')
    try:
        a, ja = queue(s, WII, 0)
        a.send('{"type":"cancel"}')
        time.sleep(0.3)
        b, _ = queue(s, PEER, 0)
        check('cancel: the partner who comes later is not matched with the cancelled ticket', no_match(b))
        r = s.ws()
        r.send(json.dumps({'type': 'resume', 'ticketId': ja['ticketId'], 'token': ja['token']}))
        fr = r.frames(1.0)
        check('stale: a resume of the cancelled ticket is an error', bool(of_type(fr, 'error')) and not of_type(fr, 'joined'))
        a, ja = queue(s, WII, 0)
        ma = match_of(a)
        check('a new join after the cancel is matched', bool(ma and match_of(b)))
        r = s.ws()
        r.send(json.dumps({'type': 'resume', 'ticketId': ja['ticketId'], 'token': ja['token']}))
        check('stale: a resume of a ticket already matched is an error', bool(of_type(r.frames(1.0), 'error')))

        a, ja = queue(s, WII, 0)
        a.drop()
        time.sleep(0.3)
        r = s.ws()
        r.send(json.dumps({'type': 'resume', 'ticketId': ja['ticketId'], 'token': ja['token'] + 'x'}))
        fr = r.frames(1.0)
        check('stale: a resume with the wrong token is an error', bool(of_type(fr, 'error')) and not of_type(fr, 'joined'))
        r = s.ws('SlippWii/1.8.4-resume')
        r.send(json.dumps({'type': 'resume', 'ticketId': ja['ticketId'], 'token': ja['token']}))
        back = of_type(r.frames(1.0), 'joined')
        check('resume: the same ticket and token are taken back after the connection was lost',
              bool(back and back[0]['ticketId'] == ja['ticketId'] and back[0]['token'] == ja['token']))
        b, _ = queue(s, PEER, 0)
        mr = match_of(r)
        check('resume: the match goes to the resumed connection', bool(mr and players_ok(mr, WII['uid']) and match_of(b)))
    finally:
        log = s.stop()
    check('a resume\'s User-Agent is recorded too', 'user agent "SlippWii/1.8.4-resume"' in log)


def denial(exe, tmp):
    print('d. Denial: no ticket, no match, nothing for the other fixture')
    kinds = {
        'entitlement': (['--ranked-deny', 'entitlement'], None),
        'server': (['--ranked-deny', 'server'], None),
        'server-latest': (['--ranked-deny', 'server-latest=3.7.1'], '3.7.1'),
    }
    for kind, (args, latest) in kinds.items():
        s = Server(exe, FIXTURES + args, tmp, f'deny-{kind}')
        try:
            out = []
            for user in (PEER, WII):
                c = s.ws()
                c.send(join(user, 0))
                out.append((c.frames(1.0), c.closed))
            ok = all(of_type(fr, 'error') and not of_type(fr, 'joined') and not of_type(fr, 'match') and closed
                     for fr, closed in out)
            errs = [of_type(fr, 'error')[0] for fr, _ in out]
            check(f'{kind}: each search ends in one error and a closed connection, no ticket', ok)
            check(f'{kind}: latestVersion {"named" if latest else "absent"}',
                  all(e.get('latestVersion') == latest if latest else 'latestVersion' not in e for e in errs))
        finally:
            log = s.stop()
        check(f'{kind}: no match was made', 'MATCHED' not in log)

    s = Server(exe, FIXTURES + ['--ranked-deny', 'entitlement:' + WII['connectCode']], tmp, 'deny-one')
    try:
        waiting, joined = queue(s, PEER, 0)
        c = s.ws()
        c.send(join(WII, 0))
        fr = c.frames(1.0)
        check('one fixture denied: its search is refused', bool(joined and of_type(fr, 'error') and not of_type(fr, 'joined')))
        rest = parsed(waiting.frames(7.0))  # (status every 3 s)
        check('the waiting fixture gets queue status only, no match naming the denied one',
              bool(rest) and all(m.get('type') == 'status' for m in rest))
    finally:
        log = s.stop()
    check('one fixture denied: no match was made', 'MATCHED' not in log)

    print('e. An old version, across a restart of the server')
    for start in (1, 2):
        s = Server(exe, FIXTURES + ['--latest', '3.7.1'], tmp, f'latest-{start}')
        try:
            c = s.ws()
            c.send(join(WII, 0))
            errs = of_type(c.frames(1.0), 'error')
            check(f'start {start}: 3.7.0 turned away, latestVersion 3.7.1 named',
                  bool(errs) and errs[0].get('latestVersion') == '3.7.1' and c.closed)
            if start == 2:
                c, joined = queue(s, WII, 0, version='3.7.1')
                check(f'start {start}: 3.7.1 is taken', bool(joined))
        finally:
            log = s.stop()
        check(f'start {start}: no match', 'MATCHED' not in log)


def shapes(exe, tmp):
    print('f. What the assignment holds: roles, stages, malformed messages')

    def pair(args, name):
        s = Server(exe, FIXTURES + args, tmp, name)
        try:
            a, _ = queue(s, PEER, 0)
            b = s.ws()
            b.send(join(WII, 0))
            return a.frames(1.5), b.frames(1.5)
        finally:
            s.stop()

    fa, fb = pair(['--host-port', '2'], 'roles')
    ma, mb = (of_type(f, 'match') for f in (fa, fb))
    check('roles swapped: port 2 is the host on both sides',
          bool(ma and mb and players_ok(ma[0], PEER['uid'], host_port=2) and players_ok(mb[0], WII['uid'], host_port=2)))
    fa, fb = pair(['--host-port', '2', '--order', f"{WII['connectCode']},{PEER['connectCode']}"], 'roles-order')
    ma = of_type(fb, 'match')
    check('roles swapped with the order: the second to queue is port 1 and not the host',
          bool(ma and ma[0]['players'][0]['uid'] == WII['uid'] and not ma[0]['isHost']))
    for stages, want in (('empty', []), ('absent', None), ('2,3,8,28,31,32', RANKED_STAGES)):
        fa, _ = pair(['--ranked-stages', stages], f'stages-{stages[:6]}')
        m = of_type(fa, 'match')
        check(f'stages {stages}: {"no stages key" if want is None else want}',
              bool(m) and (('stages' not in m[0]) if want is None else m[0].get('stages') == want))
    fa, _ = pair(['--stages', '3,8'], 'stages-global')
    m = of_type(fa, 'match')
    check('the other modes\' --stages leaves Ranked\'s six', bool(m) and m[0].get('stages') == RANKED_STAGES)
    fa, _ = pair(['--ranked-rank', 'absent'], 'rank-absent')
    m = of_type(fa, 'match')
    check('rank records absent on request', bool(m) and all('rank' not in p for p in m[0]['players']))

    def bad(kind, test):
        fa, fb = pair(['--ranked-match', kind], f'match-{kind}')
        check(f'malformed match ({kind}): both sides get it', test(fa) and test(fb))

    def one(frames):
        """The frames that are not the join's acknowledgement or queue status."""
        return [f for f in frames if not (of_type([f], 'joined') or of_type([f], 'status'))]

    def body(frames):
        m = of_type(frames, 'match')
        return m[0] if m else {}

    bad('not-json', lambda f: len(one(f)) == 1 and parsed(one(f))[0]['type'] == '(not JSON)')
    bad('no-type', lambda f: len(one(f)) == 1 and 'type' not in parsed(one(f))[0] and 'matchId' in parsed(one(f))[0])
    bad('truncated', lambda f: len(one(f)) == 1 and one(f)[0].startswith('{') and parsed(one(f))[0]['type'] == '(not JSON)')
    bad('no-local', lambda f: body(f) and not any(p.get('isLocalPlayer') for p in body(f)['players']))
    bad('two-hosts', lambda f: body(f).get('isHost') is True)
    bad('no-host', lambda f: body(f) and body(f).get('isHost') is False)
    bad('same-uid', lambda f: body(f) and len({p['uid'] for p in body(f)['players']}) == 1)
    bad('illegal-stage', lambda f: body(f) and any(s not in RANKED_STAGES for s in body(f)['stages']))
    bad('dup-key', lambda f: len(one(f)) == 1 and one(f)[0].count('"matchId"') == 2)
    bad('players-not-array', lambda f: body(f) and not isinstance(body(f).get('players'), list))


def refusals(exe, tmp):
    print('g. The server refuses to start Ranked with anything but two distinct dummy fixtures')
    cases = {
        'a fixture that is not a dummy account': ['--ranked-fixture', 'real-uid,real-key,REAL#123'],
        'a dummy uid with a real-looking key': ['--ranked-fixture', 'local-test-uid-a,key,AAAA#1'],
        'a third fixture': FIXTURES + ['--ranked-fixture', '{uid},{playKey},{connectCode}'.format(**OTHER)],
        'the same fixture twice': FIXTURES[:2] * 2,
        'an unknown denial': FIXTURES + ['--ranked-deny', 'paywall'],
        'an unknown malformed match': FIXTURES + ['--ranked-match', 'whatever'],
        'a host port of 3': ['--host-port', '3'],
        'a Ranked option without a fixture': ['--ranked-deny', 'server'],
    }
    for what, args in cases.items():
        p = subprocess.run([str(exe), str(free_port(socket.SOCK_DGRAM)), *args, '--seconds', '1'],
                           capture_output=True, text=True, timeout=10)
        check(f'refused: {what}', p.returncode == 2 and 'real-key' not in p.stdout + p.stderr)


def run_all(exe):
    """All scenarios; the number of failures."""
    global failures
    failures = 0
    # (an exe older than its sources tests code that is gone: a build of 11-29 failed these on 12-12)
    built = exe.stat().st_mtime
    newer = [p for p in (*SRC.glob('*.[ch]'), *SRC.glob('*.inc'), *SRC.glob('enet/**/*.[ch]'),
                         *SRC.glob('tests/shim/*'), *SRC.glob('tests/pc/*')) if p.stat().st_mtime > built]
    if newer:
        check(f'{exe.name} is older than {newer[0].relative_to(SRC).as_posix()}: rebuild it with tests/pc/build.sh', False)
        return failures
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for part in (regression, ranked, denial, shapes, refusals):
            try:
                part(exe, tmp)
            except Exception as e:  # a scenario that breaks is a failure, and the rest still run
                check(f'{part.__name__} ran to its end ({type(e).__name__})', False)
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--mm-exe', type=Path, default=DEFAULT_EXE, help='so_pc_lobby_mm.exe (tests/pc/build.sh)')
    args = ap.parse_args()
    if not args.mm_exe.exists():
        sys.exit('so_pc_lobby_mm.exe not found: build it with Nintendont/kernel/slippi_online/tests/pc/build.sh')
    n = run_all(args.mm_exe)
    print(f'{n} failures' if n else 'all passed')
    sys.exit(1 if n else 0)


if __name__ == '__main__':
    main()

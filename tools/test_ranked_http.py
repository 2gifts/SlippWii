"""Task 10's cases (docs/RANKED_PLAN.md): the kernel's HTTPS client (Nintendont/kernel/slippi_online/so_http.c)
on its real TLS (so_tls.c, BearSSL) and the matchmaking worker, built for this PC as
tests/pc/build.sh's so_pc_http.exe, against local fakes only: task 03's fake Slippi services
(tools/sweep/ranked_fake.py) and small hostile servers here, all on 127.0.0.1 under test roots made
here. No name is looked up (every host is given 127.0.0.1); nothing else is contacted.

    python tools/test_ranked_http.py [--http-exe PATH]

tools/test_ranked.py --local-only runs these too (--http-exe). The output names cases and numbers,
never a key, an account, a URL or a path of this PC.
"""
import argparse
import gzip
import json
import os
import re
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/sweep'))
import ranked_fake as rf  # noqa: E402
import test_ranked_fake as trf  # noqa: E402  (the dummy seats, the set script, the report payloads)
import tls_front  # noqa: E402

DEFAULT_EXE = Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc/so_pc_http.exe'
SRC = ROOT / 'Nintendont/kernel/slippi_online'
VERSION = re.search(r'#define\s+SLIPPWII_VERSION\s+"([^"]+)"', (ROOT / 'Nintendont/common/include/Metadata.h').read_text()).group(1)
UA = f'SlippWii/{VERSION} (slippi: 3.7.0) (o: Wii)'
UNSENT, LOST, REFUSED, INVALID, GQL_ERRORS, BAD = -2300, -2301, -2302, -2303, -2304, -2305
CHACHA_ECDSA, AES256_ECDSA = 0xCCA9, 0xC02C  # (TLS_ECDHE_ECDSA_WITH_..., the fake's chain is P-256)

failures = 0


def check(what, ok):
    global failures
    failures += not ok
    print(f"  {'ok  ' if ok else 'FAIL'} {what}")
    return ok


class Run:
    """One so_pc_http.exe call: its numbers."""

    def __init__(self, exe, tmp, **kw):
        args = [str(exe)] + [f'{k}={v}' for k, v in kw.items()]
        out = subprocess.run(args, capture_output=True, text=True, timeout=120, cwd=tmp).stdout
        self.text = out
        nums = dict(re.findall(r'(\w+) (-?\d+)', out.splitlines()[-1] if out.strip() else ''))
        for k in ('result', 'status', 'length', 'ms', 'graphql', 'tls', 'redirects', 'draws', 'repeats', 'offered',
                  'resumed', 'suite'):
            setattr(self, k, int(nums.get(k, 999999)))
        self.second_job = 'FAIL' in out

    def __repr__(self):
        return f'result {self.result} status {self.status} length {self.length} ms {self.ms} graphql {self.graphql} tls {self.tls}'


# ---- hostile servers ----------------------------------------------------------------------------

class Hostile:
    """A TLS server on 127.0.0.1 whose every connection is `behave(sock, request_head)`; each request's
    head is kept (the PC's own test traffic: dummy values only). Its own root unless root_folder."""

    def __init__(self, folder, behave, name='hostile.slippwii.test', root_folder=None, handshake=True, read_body=True,
                 fresh_ctx=False):
        self.point = tls_front.make_chain(folder, name, 'ec', root_folder=root_folder, quiet=True)
        self.folder, self.fresh_ctx = folder, fresh_ctx
        self.ctx = tls_front.server_context(folder)  # (one context: OpenSSL's session cache resumes by session ID)
        self.behave, self.handshake, self.read_body, self.heads = behave, handshake, read_body, []
        self.reused = []  # per connection: did the handshake resume a session (OpenSSL's own word)
        self.srv = socket.socket()
        if not read_body:  # (a stalled reader: the client's sends must block soon)
            self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        self.srv.bind(('127.0.0.1', 0))
        self.srv.listen(8)
        self.srv.settimeout(0.2)
        self.port = self.srv.getsockname()[1]
        self.stop = threading.Event()
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while not self.stop.is_set():
            try:
                raw, _ = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            threading.Thread(target=self.one, args=(raw,), daemon=True).start()

    def one(self, raw):
        try:
            raw.settimeout(30)
            if not self.handshake:
                time.sleep(20)
                return
            ctx = tls_front.server_context(self.folder) if self.fresh_ctx else self.ctx  # (fresh: no session known)
            s = ctx.wrap_socket(raw, server_side=True)
            self.reused.append(s.session_reused)
            data = b''
            while b'\r\n\r\n' not in data:
                chunk = s.recv(4096)
                if not chunk:
                    return
                data += chunk
            head, rest = data.split(b'\r\n\r\n', 1)
            self.heads.append(head.decode('latin-1'))
            m = re.search(rb'(?i)content-length: *(\d+)', head)
            want = int(m.group(1)) if m and self.read_body else 0
            while len(rest) < want:
                chunk = s.recv(65536)
                if not chunk:
                    return
                rest += chunk
            self.behave(s)
        except (OSError, ssl.SSLError):
            pass
        finally:
            try:
                raw.close()
            except OSError:
                pass

    def close(self):
        self.stop.set()
        self.srv.close()


def drip(text, gap):
    def behave(s):
        for i in range(len(text)):
            s.sendall(text[i:i + 1])
            time.sleep(gap)
    return behave


def send(text, then_wait=0.0):
    def behave(s):
        s.sendall(text)
        time.sleep(then_wait)
    return behave


def endless_head(s):
    s.sendall(b'HTTP/1.1 200 OK\r\n')
    for _ in range(4000):
        s.sendall(b'X-Filler: 0123456789\r\n')


def silent(s):
    time.sleep(20)


OK = b'HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{"data":{}}'


# ---- the cases ----------------------------------------------------------------------------------

def against_fake(exe, tmp):
    print('Task 10: so_http.c against the fake Slippi services')
    P1 = trf.P1
    common = dict(addr='127.0.0.1')

    def status_body(status):
        return json.dumps({'query': rf.OP_STATUS, 'variables': {'report': {
            'matchId': trf.MATCH, 'fbUid': P1.uid, 'playKey': P1.play_key, 'status': status}}})

    def write(name, text):
        p = tmp / name
        p.write_bytes(text if isinstance(text, bytes) else text.encode())
        return p.name

    faults = {'status': ['ok', 'errors', 'redirect', 'chunked', 'fragmented', 'malformed', 'http500', 'errors_with_data',
                         'slow:7000'],
              'game': ['ok', 'lost'], 'put': ['ok']}
    with rf.RankedFake(trf.script(), tmp / 'fake', faults=faults) as f:
        root = f.point
        api = dict(common, host=rf.API_HOST, port=f.port, root=root, target='/graphql', method='post')
        r = Run(exe, tmp, host=rf.USERS_HOST, port=f.port, root=root, target=f'/user/{P1.uid}?additionalFields=chatMessages,rank',
                out='profile.json', **common)
        info = json.loads((tmp / 'profile.json').read_text()) if r.result == 0 else {}
        check('GET the users profile: 200, the whole answer', r.result == 0 and r.status == 200 and info.get('uid') == P1.uid)
        check('the worker took one job and refused a second while it ran', not r.second_job)
        r = Run(exe, tmp, body=write('s1.json', status_body('connecting')), field='reportOnlineMatchStatus', **api)
        check('POST a status: 200, data.reportOnlineMatchStatus true', r.result == 0 and r.graphql == 1)
        r = Run(exe, tmp, body=write('s2.json', status_body('game_setup_1')), field='reportOnlineMatchStatus', **api)
        check('HTTP 200 with GraphQL errors: the errors win', r.result == 0 and r.status == 200 and r.graphql == GQL_ERRORS)
        r = Run(exe, tmp, body=write('s3.json', status_body('game_setup_1')), field='reportOnlineMatchStatus', **api)
        check('a redirect (307): not followed, refused, counted', r.result == REFUSED and r.status == 307 and r.redirects == 1)
        r = Run(exe, tmp, body=write('s4.json', status_body('game_setup_1')), field='reportOnlineMatchStatus', **api)
        check('a chunked answer', r.result == 0 and r.graphql == 1)
        r = Run(exe, tmp, body=write('s5.json', status_body('game_start_1')), field='reportOnlineMatchStatus', **api)
        check('an answer in 7-byte writes (split head)', r.result == 0 and r.graphql == 1)
        r = Run(exe, tmp, body=write('s6.json', status_body('game_setup_2')), field='reportOnlineMatchStatus', **api)
        check('an answer that does not parse: read whole, then not data', r.result == 0 and r.graphql == BAD)
        r = Run(exe, tmp, body=write('s7.json', status_body('game_setup_2')), field='reportOnlineMatchStatus', **api)
        check('HTTP 500: refused, with its status', r.result == REFUSED and r.status == 500)
        r = Run(exe, tmp, body=write('s8.json', status_body('game_setup_2')), field='reportOnlineMatchStatus', **api)
        check('errors next to valid data: the errors win', r.result == 0 and r.graphql == GQL_ERRORS)
        r = Run(exe, tmp, body=write('s9.json', status_body('game_start_2')), field='reportOnlineMatchStatus', time=2000, **api)
        check('an answer slower than the time (2 s): lost, on time', r.result == LOST and 1900 <= r.ms <= 3000)

        game = trf.GAMES[0]
        body = json.dumps({'query': rf.OP_GAME, 'variables': {'report': trf.payload(P1, game)}})
        r = Run(exe, tmp, body=write('g1.json', body), field='reportOnlineGame', out='g1.out', **api)
        url = json.loads((tmp / 'g1.out').read_text())['data']['reportOnlineGame']['uploadUrl'] if r.result == 0 else ''
        check('POST a game report: success and an upload URL', r.result == 0 and r.graphql == 3 and url.startswith('https://'))
        (tmp / 'replay.gz').write_bytes(gzip.compress(rf.wrap_raw(game.raw_for(0))))
        r = Run(exe, tmp, method='put', url=url, put='replay.gz', root=root, time=45000, room=0, **common)
        check('PUT the replay to its signed URL, streamed: taken, the bytes match', r.result == 0 and r.status == 200
              and f.oracle.counts.get('replay matches') == 1)
        check(f'the PUT offered ChaCha20-Poly1305 only and the fake (AES-GCM by its preference) took it ({r.suite:04x})',
              r.suite == CHACHA_ECDSA and f.oracle.counts.get('put over ECDHE-ECDSA-CHACHA20-POLY1305') == 1)
        r = Run(exe, tmp, method='put', url=url, put='replay.gz', root=root, room=0, **common)
        check('a second PUT to the same URL is the server\'s to refuse (403)', r.result == REFUSED and r.status == 403)
        game2 = trf.GAMES[1]
        body = json.dumps({'query': rf.OP_GAME, 'variables': {'report': trf.payload(P1, game2)}})
        r = Run(exe, tmp, body=write('g2.json', body), field='reportOnlineGame', attempts=5, **api)
        check('sent with no answer (lost): ambiguous, and never sent again', r.result == LOST
              and f.oracle.attempts.get((0, (game2.index, game2.tiebreak))) == 1)
        r = Run(exe, tmp, body=write('w.json', status_body('game_start_2')), field='reportOnlineMatchStatus',
                **dict(api, host='other.slippwii.test'))
        check('a certificate for other names: nothing sent (TLS error 56)', r.result == UNSENT and r.tls == 56)
        report = f.finish(seats=(0,))
        fails = report['failures']
        bad = [x for x in fails if x.split(':')[0] in ('host', 'content type', 'http', 'schema', 'key on profile',
                                                       'credential on upload', 'headers', 'redirect followed', 'fake',
                                                       'path', 'signed URL', 'gzip', 'wrapper', 'replay', 'upload size')
               and 'a second PUT' not in x]  # (the one this test sent on purpose)
        check('the fake saw each request under its own name, no credential on the profile or the upload, '
              'no redirect followed, Slippi\'s upload headers', not bad or print(*[f'       {x}' for x in bad], sep='\n'))
        ua = report['user_agent']
        check(f'every request named itself User-Agent: SlippWii/<version> ({sum(ua.values())} requests)',
              set(ua) == {'slippwii'} and sum(ua.values()) >= 14)


def against_no_chacha(exe, tmp):
    print('so_http.c\'s PUT against storage without ChaCha20-Poly1305 (ranked_fake.py refuse_chacha)')
    P1 = trf.P1
    with rf.RankedFake(trf.script(), tmp / 'fake-nochacha', refuse_chacha=True) as f:
        root = f.point
        api = dict(addr='127.0.0.1', host=rf.API_HOST, port=f.port, root=root, target='/graphql', method='post')
        game = trf.GAMES[0]
        (tmp / 'g.json').write_text(json.dumps({'query': rf.OP_GAME, 'variables': {'report': trf.payload(P1, game)}}))
        r = Run(exe, tmp, body='g.json', field='reportOnlineGame', out='g.out', **api)
        check(f'the API name still takes every suite: a game report over {r.suite:04x}', r.result == 0 and r.graphql == 3)
        url = json.loads((tmp / 'g.out').read_text())['data']['reportOnlineGame']['uploadUrl'] if r.result == 0 else ''
        (tmp / 'replay.gz').write_bytes(gzip.compress(rf.wrap_raw(game.raw_for(0))))
        # two PUTs in one process: the second's ChaCha-only hello can't offer the first's AES-GCM session
        # (so_tls.c), and its fallback resumes it; the second PUT to one URL is the fake's to refuse (403)
        r = Run(exe, tmp, method='put', url=url, put='replay.gz', root=root, time=45000, room=0, repeat=2,
                addr='127.0.0.1')
        c = f.oracle.counts
        check(f'refused ChaCha (2 handshakes refused), opened again with every suite: AES-256-GCM ({r.suite:04x}), '
              f'the replay stored, the second PUT\'s fallback resumed the first\'s session ({r.offered}/{r.resumed})',
              c.get('TLS handshake failed') == 2 and c.get('replay matches') == 1 and r.status == 403
              and r.suite == AES256_ECDSA and r.offered == 1 and r.resumed == 1
              and c.get('put over ECDHE-ECDSA-AES256-GCM-SHA384') == 2)
        r = Run(exe, tmp, method='put', host='other.slippwii.test', port=f.port, target=url.split(str(f.port), 1)[-1],
                put='replay.gz', root=root, time=45000, room=0, addr='127.0.0.1')
        check('a certificate for another name: no fallback (TLS error 56), nothing sent',
              r.result == UNSENT and r.tls == 56 and f.oracle.counts.get('TLS handshake failed') == 3)


def against_hostile(exe, tmp):
    print('Task 10: so_http.c against hostile servers')
    n = [0]

    def server(behave, **kw):
        n[0] += 1
        return Hostile(tmp / f'h{n[0]}', behave, **kw)

    def get(h, **kw):
        args = dict(host='hostile.slippwii.test', addr='127.0.0.1', port=h.port, root=h.point, target='/x', method='get')
        args.update(kw)
        return Run(exe, tmp, **args)

    h = server(drip(OK, 0.002))
    r = get(h, out='drip.out')
    check('a head split into 1-byte writes', r.result == 0 and r.length == 11)
    check(f'the request names {UA}, no credential header, Connection: close',
          h.heads and f'\r\nUser-Agent: {UA}' in h.heads[0] and not re.search(r'(?i)authorization|cookie', h.heads[0])
          and 'Connection: close' in h.heads[0])
    h.close()
    h = server(drip(OK, 0.4))
    r = get(h, time=2000)
    check('a slow drip past the time (2 s): lost, on time', r.result == LOST and 1900 <= r.ms <= 3000)
    h.close()
    h = server(send(b'HTTP/1.1 200 OK\r\nContent-Length: 20000\r\n\r\n' + b'x' * 20000))
    r = get(h, room=16384)
    check('a body longer than the room: lost, not cut', r.result == LOST and r.length == 0)
    h.close()
    h = server(endless_head)
    r = get(h)
    check('a head that never ends: lost at 8 KB', r.result == LOST)
    h.close()
    h = server(send(b'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nabcd\r\n', then_wait=10))
    r = get(h, time=1500)
    check('chunks with no last one: lost at the time', r.result == LOST and 1400 <= r.ms <= 2500)
    h.close()
    h = server(send(b'HTTP/1.1 200 OK\r\nContent-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n'))
    r = get(h)
    check('both Content-Length and chunked: lost', r.result == LOST)
    h.close()
    h = server(send(b'HTTP/1.1 302 Found\r\nLocation: /trap\r\nContent-Length: 0\r\n\r\n'))
    r = get(h)
    check('a redirect: refused, its Location never asked for', r.result == REFUSED and r.status == 302 and len(h.heads) == 1)
    h.close()
    h = server(lambda s: None)
    r = get(h, method='post', body='b.json', attempts=5)
    check('the request sent, the connection closed with no answer: lost, sent once', r.result == LOST and len(h.heads) == 1)
    h.close()
    h = server(silent)
    r = get(h, time=10000, cancel=500)
    check('called off while waiting for the answer: lost, in about 0.5 s', r.result == LOST and r.ms < 1500)
    h.close()
    h = server(silent, handshake=False)
    r = get(h, time=10000, cancel=300)
    check('called off during the handshake: nothing sent', r.result == UNSENT and r.ms < 1500)
    r = get(h, time=1000)
    check('a handshake that never ends: nothing sent, on time', r.result == UNSENT and 900 <= r.ms <= 2000)
    h.close()
    other = server(send(OK))
    h = server(send(OK), root_folder=tmp / 'other-root')
    r = get(h, root=other.point)
    check('a certificate under another root: nothing sent (TLS error 62)', r.result == UNSENT and r.tls == 62 and not h.heads)
    r = get(h, root='')
    check('a test certificate with no test root given: nothing sent', r.result == UNSENT and not h.heads)
    other.close()
    h.close()
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
    s.close()
    r = Run(exe, tmp, host='hostile.slippwii.test', addr='127.0.0.1', port=port, target='/x', attempts=3, time=1000)
    check('nobody listening: nothing sent, tried 3 times with 100 and 200 ms between', r.result == UNSENT and r.ms >= 300)
    (tmp / 'big.bin').write_bytes(os.urandom(8_000_000))
    h = server(silent, read_body=False)
    r = get(h, method='put', put='big.bin', room=0, time=2000)
    check('a PUT the server stops reading (8 MB): lost, on time', r.result == LOST and 1900 <= r.ms <= 3000)
    r = get(h, method='put', put='big.bin', room=0, time=30000, cancel=500)
    check('a PUT called off while it streams: lost, in about 0.5 s', r.result == LOST and r.ms < 1500)
    h.close()
    h = server(lambda s: s.sendall(OK))
    r = get(h, method='put', put='big.bin', room=64, time=30000, cancel=300)
    check('a PUT called off while the server takes it all: lost, in about 0.3 s', r.result == LOST and r.ms < 1500)
    h.close()
    r = Run(exe, tmp, url='http://hostile.slippwii.test/x')
    check('a URL that is not https: not even tried', r.result == INVALID)

    # The WebSocket upgrade (so_ws.c) names itself too, before anything of matchmaking.
    h = server(send(b'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n'),
               name='matchmaking.slippwii.test')
    r = Run(exe, tmp, ws=1, host='matchmaking.slippwii.test', addr='127.0.0.1', port=h.port, root=h.point)
    head = h.heads[0] if h.heads else ''
    check(f'the matchmaking WebSocket upgrade names {UA}', r.result == 0 and f'\r\nUser-Agent: {UA}\r\n' in head
          and head.startswith('GET /v1/queue HTTP/1.1\r\nHost: matchmaking.slippwii.test:'))
    h.close()

    # TLS session resumption (so_tls_resume): so_http's requests offer the session of the last full
    # handshake with the same origin; a server that declines gets a full handshake on the same connection.
    h = server(send(OK))
    r = get(h, repeat=4)
    check(f'4 requests to one server: 3 offered and resumed its session ({r.offered}/{r.resumed}; server: {h.reused})',
          r.result == 0 and len(h.heads) == 4 and r.offered == 3 and r.resumed == 3 and h.reused == [False, True, True, True])
    h.close()
    h = server(send(OK), fresh_ctx=True)
    r = get(h, repeat=3)
    check(f'a server that declines every time: each request still answered on its one connection, full handshakes '
          f'({r.offered}/{r.resumed}; server: {h.reused})',
          r.result == 0 and len(h.heads) == 3 and r.offered == 2 and r.resumed == 0 and h.reused == [False] * 3)
    h.close()

    # The pad path's random bits beside handshakes (so_exi.c draws them while the worker works).
    h = server(send(OK))
    r = get(h, rng=12)
    check(f'12 handshakes while another thread draws so_tls_random ({r.draws} draws): all done, no draw repeated',
          r.result == 0 and len(h.heads) == 12 and r.draws > 100 and r.repeats == 0)
    h.close()


def run_all(exe):
    global failures
    failures = 0
    built = exe.stat().st_mtime
    newer = [p for p in (*SRC.glob('*.[ch]'), *SRC.glob('*.inc'), *SRC.glob('tests/pc/*')) if p.stat().st_mtime > built]
    if newer:
        check(f'{exe.name} is older than {newer[0].relative_to(SRC).as_posix()}: rebuild it with tests/pc/build.sh', False)
        return failures
    try:
        import cryptography  # noqa: F401
    except ImportError:
        check('the cryptography package is installed (pip install cryptography)', False)
        return failures
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'b.json').write_text('{"query":"q","variables":{}}')
        for part in (against_fake, against_no_chacha, against_hostile):
            try:
                part(exe, tmp)
            except Exception as e:  # noqa: BLE001  (a case that breaks is a failure; the rest still run)
                check(f'{part.__name__} ran to its end ({type(e).__name__})', False)
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--http-exe', type=Path, default=DEFAULT_EXE, help='so_pc_http.exe (tests/pc/build.sh)')
    args = ap.parse_args()
    if not args.http_exe.exists():
        sys.exit(f'no {args.http_exe.name}: build it with Nintendont/kernel/slippi_online/tests/pc/build.sh')
    n = run_all(args.http_exe)
    print(f'{n} failures' if n else 'all passed')
    sys.exit(1 if n else 0)


if __name__ == '__main__':
    main()

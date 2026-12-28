"""Task 03's cases for tools/test_ranked.py --local-only (docs/RANKED_PLAN.md): the fake Slippi services
of tools/sweep/ranked_fake.py and their per-set oracle, driven over local TLS by a client that does
what Slippi Dolphin 3.7.0's Rust reporter does (slippi-rust-extensions 934f373: slippi-gg-api's
GraphQLBuilder, game-reporter's queue, user's profile and rank fetch), retries and all.

Everything binds to 127.0.0.1 on ports the system picks, so several worktrees can run it at once.
The client connects to that address and checks the fake's certificate against the test's own root
under its .test name: no name is looked up, no proxy is used, nothing else is contacted.

    python tools/test_ranked.py --local-only     (runs these with the rest)
"""
import gzip
import json
import os
import socket
import ssl
import time
from pathlib import Path

import ranked_fake as rf
import tls_front

# Dummy identities only. The oracle's results and the printed output must hold none of these.
P1 = rf.Seat('local-test-uid-p1', 'dummy-play-key-p1', 'Dummy One', 'DUMY#001', rating=1500.0, update_count=12)
P2 = rf.Seat('local-test-uid-p2', 'dummy-play-key-p2', 'Dummy Two', 'DUMY#002', rating=2200.0, update_count=40,
             global_placement=0, regional_placement=7)
MATCH = 'mode.ranked-2026-12-12T00:00:00.00-local-test-0001'
ISO = '3a62f8d8f4d8d5f2a8c5c1e6c9a1b0e2'
SECRETS = (P1.uid, P1.play_key, P2.uid, P2.play_key, MATCH, 'DUMY#001', 'DUMY#002')
SLIPPWII_UA = 'SlippWii/1.8.4'
DOLPHIN_UA = 'SlippiDolphin (b: ishiiruka) (v: 3.7.0) (o: windows)'


def raw_events(seed, size=60000):
    """A game's recording stream as the reporter collects it: 0x35 first, 0x39 last, bytes between."""
    body = bytes((seed * 131 + i * 7 + (i >> 9)) & 0xFF for i in range(size))
    return b'\x35\x0d' + body + b'\x39\x02\x00'


# A 2-1 set with a tie in game 2 (game 2 tiebreak 1 decides it): gameIndex is 1-based, tiebreakIndex
# counts up from 0 on ties (slippi-ssbm-asm Online Scene main.asm, the Ranked set init and VS decide).
GAMES = [rf.Game(1, 0, winner=0, stage=31, raw=raw_events(1)),
         rf.Game(2, 0, winner=-1, method=1, stage=32, raw=raw_events(2)),
         rf.Game(2, 1, winner=1, stage=32, raw=raw_events(3)),
         rf.Game(3, 0, winner=0, stage=8, raw={0: raw_events(4), 1: raw_events(5)})]


def script(**kw):
    args = dict(match_id=MATCH, seats=(P1, P2), iso_hash=ISO, games=GAMES)
    args.update(kw)
    return rf.SetScript(**args)


# ---- a client that behaves as Slippi Dolphin's Rust code does --------------------------------------

class Failed(Exception):
    """A request that Slippi's client would count as failed (its GraphQLError or ureq error)."""


class Client:
    """One seat's reporter. HTTP/1.1 over TLS to the fake's address, verified against the test root
    under the service's name; JSON POSTs as ureq's send_json (Content-Type: application/json), a
    5 s timeout (slippi-gg-api lib.rs default_timeout)."""

    def __init__(self, fake, seat, ua=SLIPPWII_UA, timeout=5.0, follow_redirects=False):
        self.fake, self.seat, self.ua, self.timeout, self.follow = fake, seat, ua, timeout, follow_redirects
        self.ctx = ssl.create_default_context(cafile=str(fake.tls_dir / 'root.pem'))
        self.ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        # (Python 3.13's strict X.509 checks want an Authority Key Identifier, which the test chain,
        # made for the kernel's BearSSL, leaves out)
        self.ctx.verify_flags &= ~getattr(ssl, 'VERIFY_X509_STRICT', 0)
        self.puts = 0

    def request(self, method, url, body=b'', headers=()):
        scheme, rest = url.split('://', 1)
        hostport, _, path = rest.partition('/')
        host, port = hostport.rsplit(':', 1)
        assert scheme == 'https' and host.endswith('.slippwii.test'), 'the test client goes nowhere else'
        head = [f'{method} /{path} HTTP/1.1', f'Host: {hostport}', f'Content-Length: {len(body)}', 'Connection: close']
        if self.ua:
            head.append(f'User-Agent: {self.ua}')
        head += [f'{k}: {v}' for k, v in headers]
        raw = socket.create_connection((self.fake.address, int(port)), timeout=self.timeout)
        try:
            s = self.ctx.wrap_socket(raw, server_hostname=host)
            s.sendall(('\r\n'.join(head) + '\r\n\r\n').encode() + body)
            data = b''
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                data += chunk
        except (OSError, ssl.SSLError) as e:
            raise Failed(f'transport: {type(e).__name__}')
        finally:
            raw.close()
        if b'\r\n\r\n' not in data:
            raise Failed('no response')
        head, body = data.split(b'\r\n\r\n', 1)
        lines = head.decode('latin-1').split('\r\n')
        status = int(lines[0].split()[1])
        hdrs = {k.strip().lower(): v.strip() for k, v in (l.split(':', 1) for l in lines[1:])}
        if hdrs.get('transfer-encoding', '').lower() == 'chunked':
            out = b''
            while True:
                size_line, body = body.split(b'\r\n', 1)
                n = int(size_line.split(b';')[0], 16)
                if n == 0:
                    break
                out, body = out + body[:n], body[n + 2:]
            body = out
        elif 'content-length' in hdrs:
            if len(body) < int(hdrs['content-length']):
                raise Failed('short body')
            body = body[:int(hdrs['content-length'])]
        if status in (301, 302, 303, 307, 308) and self.follow:
            return self.request(method, hdrs['location'], body=b'', headers=headers)
        if status >= 300:  # (ureq: a status of 400 or more is an error; this client follows no redirect)
            raise Failed(f'status {status}')
        return body

    def graphql(self, query, variables, field):
        """slippi-gg-api graphql.rs send/parse: POST {query, variables}; a non-empty `errors` wins over
        any data; then the JSON pointer `field`, which must exist."""
        body = json.dumps({'query': query, 'variables': variables}).encode()
        text = self.request('POST', self.fake.api_url, body, [('Content-Type', 'application/json')])
        try:
            response = json.loads(text)
        except ValueError:
            raise Failed('invalid JSON')
        errors = response.get('errors')
        if isinstance(errors, list) and errors:
            raise Failed('GraphQL errors')
        value = response
        for part in field.strip('/').split('/'):
            if not isinstance(value, dict) or part not in value:
                raise Failed('missing field')
            value = value[part]
        return value

    def report_status(self, status):
        """game-reporter queue.rs report_match_status: one attempt, expects true."""
        try:
            return self.graphql(rf.OP_STATUS, {'report': {'matchId': MATCH, 'fbUid': self.seat.uid,
                                                          'playKey': self.seat.play_key, 'status': status}},
                                '/data/reportOnlineMatchStatus') is True
        except Failed:
            return False

    def game_payload(self, game, seat_index, **override):
        return payload(self.seat, game, **override)

    def report_game(self, report, raw, pause=0.0):
        """queue.rs try_send_next_report: up to five attempts, (attempt x 100 ms) between them
        (pause scales that), success false is a failure; then one PUT if an uploadUrl came back."""
        for attempt in range(1, 6):
            try:
                answer = self.graphql(rf.OP_GAME, {'report': report}, '/data/reportOnlineGame')
                if not isinstance(answer, dict) or not isinstance(answer.get('success'), bool):
                    raise Failed('bad response type')
                if answer['success']:
                    if answer.get('uploadUrl'):
                        self.upload(answer['uploadUrl'], raw)
                    return attempt
            except Failed:
                pass
            time.sleep(attempt * 0.1 * pause)
        return None

    def upload(self, url, raw, wrapper=None, headers=None, encode=None):
        """queue.rs add_slp_header_and_footer + try_upload_replay_data: one PUT, no retry."""
        data = wrapper if wrapper is not None else rf.wrap_raw(raw)
        body = encode(data) if encode else gzip.compress(data)
        self.puts += 1
        try:
            self.request('PUT', url, body, headers if headers is not None else rf.UPLOAD_HEADERS)
            return True
        except Failed:
            return False

    def fetch_rank(self, null_wait=0.01):
        """user rank_fetcher network.rs run_match_result: up to three tries; a null ratingChange waits
        (3 s there, null_wait here) and asks again; the last null is applied as no change."""
        tries = 0
        while True:
            tries += 1
            try:
                answer = self.graphql(rf.OP_RANK, {'request': {'matchId': MATCH, 'fbUid': self.seat.uid,
                                                               'playKey': self.seat.play_key}},
                                      '/data/getRankedMatchPersonalResult')
                participant = answer['participant']
                if participant.get('ratingChange') is None and tries < 3:
                    time.sleep(null_wait)
                    continue
                return tries, participant
            except (Failed, TypeError, KeyError):
                if tries >= 3:
                    return tries, None
                time.sleep(null_wait)

    def profile(self, beta=False):
        """user lib.rs overwrite_from_server: GET {USER_API_URL}{-beta}/{uid}?additionalFields=chatMessages,rank,
        no play key; every field of UserInfoAPIResponse is required."""
        base = self.fake.users_url + ('-beta' if beta else '')
        try:
            info = json.loads(self.request('GET', f'{base}/{self.seat.uid}?additionalFields=chatMessages,rank'))
            for key in ('uid', 'displayName', 'connectCode', 'latestVersion', 'chatMessages', 'rank'):
                info[key]
            info['rank']['ratingOrdinal'], info['rank']['ratingUpdateCount']
            return info
        except (Failed, ValueError, KeyError, TypeError):
            return None


def payload(seat, game, **override):
    """A reportOnlineGame report as game-reporter types.rs GameReportRequestPayload serializes it."""
    players = [{'fbUid': uid, 'slotType': 0 if uid else 3, 'damageDone': 88.5 if uid else 0.0,
                'stocksRemaining': 1 if uid else 0, 'characterId': 2 if uid else 0, 'colorId': 0,
                'startingStocks': 4 if uid else 0, 'startingPercent': 0}
               for uid in (P1.uid, P2.uid, '', '')]
    report = {'fbUid': seat.uid, 'mode': 0, 'players': players, 'isoHash': ISO, 'matchId': MATCH,
              'playKey': seat.play_key, 'gameDurationFrames': 9000, 'gameIndex': game.index,
              'tiebreakIndex': game.tiebreak, 'winnerIdx': game.winner, 'gameEndMethod': game.method,
              'lrasInitiator': game.lras, 'stageId': game.stage}
    report.update(override)
    return report


def play_set(fake, seats=(0, 1), ua=SLIPPWII_UA, games=GAMES, terminal='normal_completion'):
    """Both seats through a whole set as Slippi Dolphin reports it."""
    clients = [Client(fake, (P1, P2)[i], ua) for i in seats]
    for c in clients:
        c.profile()
        c.report_status('connecting')
    for g in games:
        for i, c in zip(seats, clients):
            if g.tiebreak == 0:
                c.report_status(f'game_setup_{g.index}')
                c.report_status(f'game_start_{g.index}')
            c.report_game(c.game_payload(g, i), g.raw_for(i))
    for c in clients:
        c.report_status(terminal)
        c.fetch_rank()
    return clients


# ---- the cases ----------------------------------------------------------------------------------

def dll_missing(dll):
    """What of the fake's copy of Slippi's wire text is not, byte for byte, in Slippi Dolphin 3.7.0's
    slippi_rust_extensions.dll: so the fake is checked against the shipped client, not against itself."""
    texts = [rf.OP_STATUS, rf.OP_GAME, rf.OP_RANK, '/data/reportOnlineMatchStatus', '/data/reportOnlineGame',
             '/data/getRankedMatchPersonalResult', '?additionalFields=chatMessages,rank', '-beta',
             'https://users-rest-dot-slippi.uc.r.appspot.com/user', 'https://internal.slippi.gg/graphql',
             'SlippiDolphin (b: ', 'successuploadUrl']
    texts += [t for h in rf.UPLOAD_HEADERS for t in h]
    return [t.strip()[:40] for t in texts if t.encode() not in dll]


def run(tmp, check, refused, dolphin_src=None):
    """Task 03's cases. tmp: a scratch folder; check/refused: test_ranked.py's reporters; dolphin_src:
    Slippi Dolphin 3.7.0's folder, if there is one, to check the wire text against its DLL."""
    tmp = Path(tmp)
    print('Task 03: the fake Ranked services and their oracle')
    try:
        import cryptography  # noqa: F401  (tls_front makes the certificates with it)
    except ImportError:
        check('the cryptography package is installed (pip install cryptography)', False)
        return
    counter = [0]

    def fake(sc=None, faults=None, **kw):
        counter[0] += 1
        return rf.RankedFake(sc or script(), tmp / f'f{counter[0]}', faults=faults, **kw)

    def fails(f, name):
        return [x for x in f.oracle.report()['failures'] if x.startswith(name)]

    # -- the certificates: one root, more names, the old call unchanged
    from cryptography import x509
    from cryptography.x509.oid import ExtensionOID
    tls_front.make_chain(tmp / 'plain', 'matchmaking.slippwii.test', 'ec', quiet=True)
    sans = lambda d: x509.load_pem_x509_certificates((d / 'chain.pem').read_bytes())[0].extensions.get_extension_for_oid(
        ExtensionOID.SUBJECT_ALTERNATIVE_NAME).value.get_values_for_type(x509.DNSName)
    check('tls_front.make_chain: one name by default, as run_sweep.py has it', sans(tmp / 'plain') == ['matchmaking.slippwii.test'])
    tls_front.make_chain(tmp / 'more', rf.API_HOST, 'ec', names=(rf.USERS_HOST, rf.UPLOAD_HOST), root_folder=tmp / 'plain',
                         quiet=True)
    check('tls_front.make_chain: the fake\'s names under an existing run\'s root',
          sans(tmp / 'more') == [rf.API_HOST, rf.USERS_HOST, rf.UPLOAD_HOST]
          and (tmp / 'more/root.hex').read_text() == (tmp / 'plain/root.hex').read_text())

    # -- the gate: every destination the fake hands out is on this network
    with fake() as f:
        check('the fake\'s destinations are local (API, users, upload URLs)', f.not_local() == [])
        import test_ranked
        check('test_ranked.preflight takes the fake into the gate',
              test_ranked.preflight(test_ranked.GOOD, [], test_ranked.GOOD_ENV, fake=f) == [])
        good_upload = f.upload_url_for_test()
        check('an upload URL it issues passes the gate', rf.url_not_local(good_upload, f.address) == [])
    for what, url, addr in (
            ('an upload URL at a public address', 'https://8.8.8.8:443/ranked-replays/x?s=1', None),
            ('an upload URL naming Google\'s storage', 'https://storage.googleapis.com/slp/x?s=1', '127.0.0.1'),
            ('an upload URL with a name that is looked up', 'https://storage.example.com:9/x', '127.0.0.1'),
            ('a .test name with a public address for it', f'https://{rf.UPLOAD_HOST}:9/x', '203.0.113.9'),
            ('a .test name with no address for it', f'https://{rf.UPLOAD_HOST}:9/x', None),
            ('an address hidden in the user part', f'https://127.0.0.1@{rf.UPLOAD_HOST}:9/x', '127.0.0.1'),
            ('plain HTTP', 'http://127.0.0.1:9/x', None),
            ('a slippi.gg host', 'https://internal.slippi.gg/graphql', '127.0.0.1')):
        refused(what, rf.url_not_local(url, addr), '')
    try:
        rf.RankedFake(script(), tmp / 'public', address='8.8.8.8')
        check('the fake refuses to hand out a public address', False)
    except ValueError:
        check('the fake refuses to hand out a public address', True)

    # -- a whole 2-1 set with a tie, both seats
    with fake() as f:
        clients = play_set(f)
        r = f.finish()
        check('a 2-1 set with a tiebreak, both seats: no failure', r['failures'] == [])
        for k in r['failures']:
            print(f'       {k}')
        check('every game reported and uploaded by both seats (8 reports, 8 PUTs)',
              r['counts'].get('game report stored') == 8 and r['counts'].get('replay matches') == 8)
        check('the statuses each seat sent (connecting, 3 setups, 3 starts, completion)',
              r['counts'].get('status stored') == 16)
        check('the rank lookup and the profile, both seats', r['counts'].get('rank answered') == 2
              and r['counts'].get('profile answered') == 2)
        check('User-Agent SlippWii/<version> recorded on every request', set(r['user_agent']) == {'slippwii'})
        check('the exact operation text of Slippi\'s client recognised', r['counts'].get('operation text exact') == 26)
        info = clients[0].profile()
        check('the profile has every field Slippi\'s client requires', info is not None and len(info['chatMessages']) == 16
              and info['rank']['ratingUpdateCount'] == 12)
        check('the beta path (/user-beta/) answers too', clients[0].profile(beta=True) is not None)
        text = json.dumps(r) + (f.dir / 'oracle.json').read_text()
        check('the stored results hold no UID, key, code, match ID or URL',
              not [s for s in SECRETS if s in text] and 'https://' not in text and 'ranked-replays' not in text)

    with fake() as f:
        play_set(f, ua=DOLPHIN_UA)
        clients = [Client(f, P1, ua=None)]
        clients[0].profile()
        ua = f.finish()['user_agent']
        check('a client naming itself as Slippi Dolphin, or not at all, is recorded so (not yet required)',
              ua.get('slippi-dolphin', 0) > 0 and ua.get('none') == 1 and 'slippwii' not in ua)

    # -- what the oracle rejects
    def one_bad(name, expect, **override):
        with fake() as f:
            c = Client(f, P1)
            c.report_status('connecting')
            ok = c.report_game(c.game_payload(GAMES[0], 0, **override), GAMES[0].raw_for(0))
            got = fails(f, expect)
            check(f'refused: {name}', ok is None and got != [])
            for x in got[:1]:
                print(f'       {x}')

    from test_ranked import CANARIES  # (planted: test_ranked.py's leak check looks for them in the output)
    one_bad('a wrong play key (an unknown account)', 'credentials', playKey=CANARIES[0])
    one_bad('a report from an unknown UID', 'credentials', fbUid=CANARIES[1])
    one_bad('the players\' UIDs swapped', 'player UIDs', players=payload(P1, GAMES[0])['players'][1::-1]
            + [payload(P1, GAMES[0])['players'][2]] * 2)
    one_bad('a stranger in a player slot', 'player UIDs', players=[dict(p, fbUid=CANARIES[1]) if i == 1 else p for i, p in
                                                                    enumerate(payload(P1, GAMES[0])['players'])])
    one_bad('two players instead of four', 'schema', players=payload(P1, GAMES[0])['players'][:2])
    one_bad('a wrong isoHash', 'iso hash', isoHash='0' * 32)
    one_bad('an empty isoHash (the reporter\'s fallback)', 'iso hash', isoHash='')
    one_bad('a wrong winner', 'winner', winnerIdx=1)
    one_bad('a disconnect reported as a win', 'winner', winnerIdx=0, gameEndMethod=7)
    one_bad('another match ID', 'match id', matchId=CANARIES[2])
    one_bad('mode Unranked', 'schema', mode=1)
    one_bad('a winner index out of i8', 'schema', winnerIdx=200)
    one_bad('a float where an integer goes', 'schema', gameIndex=1.0)
    one_bad('an extra field', 'schema', extra=1)
    one_bad('damage that is not a number', 'schema', players=[dict(p, damageDone='88') for p in
                                                              payload(P1, GAMES[0])['players']])

    with fake() as f:
        c = Client(f, P1)
        c.report_status('connecting')
        c.report_game(c.game_payload(GAMES[1], 0), GAMES[1].raw_for(0))
        check('refused: game 2 reported before game 1', fails(f, 'game order') != [])
    with fake(faults={'game': ['false'] * 5}) as f:
        c = Client(f, P1)
        c.report_status('connecting')
        c.report_game(c.game_payload(GAMES[0], 0), GAMES[0].raw_for(0))
        c.report_game(c.game_payload(GAMES[1], 0), GAMES[1].raw_for(0))
        check('game 1\'s report refused (success false) at each of its five attempts, then game 2\'s: in order, the gap '
              'counted (run 20261216-120113)', fails(f, 'game order') == []
              and f.oracle.report()['counts'].get('game report after one given up') == 1)
    with fake() as f:
        c = Client(f, P1)
        c.report_game(c.game_payload(GAMES[0], 0, gameIndex=4, tiebreakIndex=0), b'')
        check('refused: a game that was not played', fails(f, 'game order') != [])
    with fake() as f:
        c = Client(f, P1)
        rep = c.game_payload(GAMES[0], 0)
        c.report_game(rep, GAMES[0].raw_for(0))
        c.report_game(rep, GAMES[0].raw_for(0))
        check('refused: the same report sent again after its success', fails(f, 'duplicate') != [])
        c.report_game(dict(rep, gameDurationFrames=9001), GAMES[0].raw_for(0))
        check('refused: a contradictory report of the same game', fails(f, 'contradictory') != [])
    with fake() as f:
        c = Client(f, P1)
        for s in ('connecting', 'normal_completion', 'normal_completion'):
            c.report_status(s)
        check('refused: a second terminal status', fails(f, 'duplicate terminal') != [])
        c.report_status('abandoned')
        check('refused: a contradictory terminal status', fails(f, 'contradictory terminal') != [])
        c.report_status('game_setup_1')
        check('refused: a status after the set ended', fails(f, 'status order') != [])
    with fake() as f:
        c = Client(f, P1)
        for s in ('connecting', 'game_setup_2'):
            c.report_status(s)
        c.report_status('game_setup_1')
        check('refused: statuses out of order', fails(f, 'status order') != [])
        c.report_status('game_setup_4')
        check('refused: a status for a game that was not played', fails(f, 'status order') != [])
        c.report_status('game_over')
        check('refused: a status Slippi does not have', fails(f, 'unknown status') != [])
    with fake() as f:
        play_set(f, terminal='abnormal_completion')
        check('refused: a terminal status the set does not end with', fails(f, 'terminal') != [])
    with fake(script(games=GAMES[:2], terminal='abnormal_completion')) as f:
        c = Client(f, P1)
        for s in ('connecting', 'game_setup_1', 'game_start_1', 'poor_performance'):
            c.report_status(s)
        for g in GAMES[:2]:
            c.report_game(c.game_payload(g, 0), g.raw_for(0))
        c.report_status('abnormal_completion')
        r = f.finish(seats=(0,))
        check('poor_performance then abnormal_completion: an interrupted set is fine', r['failures'] == [])
        for x in r['failures']:
            print(f'       {x}')
    with fake() as f:
        Client(f, P1).report_status('connecting')
        r = f.finish(seats=(0,))
        check('a set that stops: each missing report and status is named',
              any(x.startswith('missing report') for x in r['failures'])
              and any(x.startswith('missing terminal') for x in r['failures']))
    try:
        rf.SetScript(MATCH, (P1, P2), ISO, GAMES[:1], terminal='normal_completion')
        check('a script whose normal completion has no winner of two games is refused', False)
    except ValueError:
        check('a script whose normal completion has no winner of two games is refused', True)
    with fake() as f:
        c = Client(f, P1)
        c.fetch_rank()
        Client(f, rf.Seat(P1.uid, CANARIES[0])).fetch_rank()
        Client(f, rf.Seat(CANARIES[1], 'x')).profile()
        check('refused: a rank lookup with a wrong key; a profile of an unknown account',
              len(fails(f, 'credentials')) == 3 and fails(f, 'profile') != [])
        try:
            c.request('GET', f'{f.users_url}/{P1.uid}?additionalFields=chatMessages,rank&playKey={P1.play_key}')
        except Failed:
            pass
        check('refused: a play key on the profile request', fails(f, 'key on profile') != [])

    # -- the replay upload
    def upload_case(name, expect, raw=None, **kw):
        with fake() as f:
            c = Client(f, P1)
            url = f.oracle.issue_url_for_test(0, GAMES[0])
            c.upload(url if 'url' not in kw else kw.pop('url')(url), raw if raw is not None else GAMES[0].raw_for(0), **kw)
            got = fails(f, expect)
            check(f'refused: {name}', got != [])
            for x in got[:1]:
                print(f'       {x}')

    upload_case('raw events that differ from the game\'s', 'replay', raw=GAMES[0].raw_for(0)[:-1] + b'\x01')
    upload_case('raw events cut short', 'replay', raw=GAMES[0].raw_for(0)[:-100])
    upload_case('a wrapper with the wrong length', 'wrapper', wrapper=rf.wrap_raw(GAMES[0].raw_for(0))[:11] + b'\0\0\0\1'
                + rf.wrap_raw(GAMES[0].raw_for(0))[15:])
    upload_case('a wrapper without its metadata footer', 'wrapper', wrapper=rf.wrap_raw(GAMES[0].raw_for(0))[:-13])
    upload_case('a body that is not gzip', 'gzip', encode=lambda d: d)
    upload_case('no Content-Encoding: gzip', 'headers', headers=[h for h in rf.UPLOAD_HEADERS if h[0] != 'Content-Encoding'])
    upload_case('a wrong X-Goog-Content-Length-Range', 'headers',
                headers=[(k, '0,20000000' if k.startswith('X-Goog') else v) for k, v in rf.UPLOAD_HEADERS])
    upload_case('a credential on the upload', 'credential on upload', headers=rf.UPLOAD_HEADERS + [('Authorization', 'Bearer x')])
    upload_case('a cookie on the upload', 'credential on upload', headers=rf.UPLOAD_HEADERS + [('Cookie', 'a=b')])
    upload_case('the signed query decoded (%2F made /)', 'signed URL', url=lambda u: u.replace('%2F', '/'))
    upload_case('an upload to a URL never issued', 'signed URL', url=lambda u: u.replace('?', 'x?', 1))
    upload_case('a body over 10,000,000 bytes', 'upload size', raw=os.urandom(10_000_100))
    with fake() as f:
        c = Client(f, P1)
        url = f.oracle.issue_url_for_test(0, GAMES[0])
        first, second = c.upload(url, GAMES[0].raw_for(0)), c.upload(url, GAMES[0].raw_for(0))
        check('refused: a second PUT to one URL', first and not second and fails(f, 'signed URL') != [])
    with fake() as f:
        # (a Wii's PUT stopped mid-body for the next game: the connection closed, nothing answered; the
        # same URL's whole PUT later is its one upload)
        c = Client(f, P1)
        url = f.oracle.issue_url_for_test(0, GAMES[0])
        body = gzip.compress(rf.wrap_raw(GAMES[0].raw_for(0)))
        hostport, _, path = url.split('://', 1)[1].partition('/')
        head = [f'PUT /{path} HTTP/1.1', f'Host: {hostport}', f'Content-Length: {len(body)}', 'Connection: close']
        head += [f'{k}: {v}' for k, v in rf.UPLOAD_HEADERS]
        raw = socket.create_connection((f.address, int(hostport.rsplit(':', 1)[1])), timeout=5)
        try:
            cs = c.ctx.wrap_socket(raw, server_hostname=hostport.rsplit(':', 1)[0])
            cs.sendall(('\r\n'.join(head) + '\r\n\r\n').encode() + body[:len(body) // 2])
            cs.close()
        finally:
            raw.close()
        time.sleep(0.3)
        whole = c.upload(url, GAMES[0].raw_for(0))
        r = f.oracle.report()
        check('a PUT cut short mid-body, then the whole PUT to its URL: taken, no failure',
              whole and r['failures'] == [] and r['counts'].get('request cut short') == 1)

    # -- faults: what the client sees, and that the oracle tells a retry from a duplicate
    def fault_case(name, faults, expect_attempts, puts, extra=None):
        with fake(faults=faults, url_lifetime=60) as f:
            c = Client(f, P1, timeout=0.5)
            attempts = c.report_game(c.game_payload(GAMES[0], 0), GAMES[0].raw_for(0))
            r = f.oracle.report()
            ok = attempts == expect_attempts and c.puts == puts and r['failures'] == []
            ok = ok and (extra(f, r) if extra else True)
            check(f'fault: {name}', ok)
            if not ok:
                print(f'       attempts {attempts}, PUTs {c.puts}, {r["failures"][:2]}')

    fault_case('the answer lost after the report is stored: the resend is a retry', {'game': ['lost']}, 2, 1,
               lambda f, r: r['counts'].get('game report retried') == 1)
    fault_case('HTTP 200 with GraphQL errors', {'game': ['errors']}, 2, 1)
    fault_case('GraphQL errors next to valid data (errors win)', {'game': ['errors_with_data']}, 2, 1)
    fault_case('an empty errors list is success', {'game': ['empty_errors']}, 1, 1)
    fault_case('success false (with a URL): no PUT, then a retry', {'game': ['false']}, 2, 1)
    fault_case('success with no uploadUrl: no PUT and none expected', {'game': ['no_url']}, 1, 0,
               lambda f, r: f.finish(seats=(0,), games=GAMES[:1], statuses=False)['failures'] == [])
    fault_case('malformed JSON', {'game': ['malformed']}, 2, 1)
    fault_case('HTTP 500', {'game': ['http500']}, 2, 1)
    fault_case('slower than the client waits (a timeout, then a retry)', {'game': ['slow:900']}, 2, 1)
    fault_case('the answer in 7-byte fragments', {'game': ['fragmented']}, 1, 1)
    fault_case('the answer chunked', {'game': ['chunked']}, 1, 1)
    fault_case('a redirect is not followed', {'game': ['redirect']}, 2, 1)
    fault_case('five failures: the report is dropped and the oracle says so', {'game': ['http500'] * 5}, None, 0,
               lambda f, r: any(x.startswith('missing report') for x in
                                f.finish(seats=(0,), games=GAMES[:1], statuses=False)['failures']))
    fault_case('an expired upload URL is refused, not counted against the client', {'game': ['expired']}, 1, 1,
               lambda f, r: r['counts'].get('upload expired (injected)') == 1
               and f.finish(seats=(0,), games=GAMES[:1], statuses=False)['failures'] == [])
    with fake(faults={'game': ['redirect']}) as f:
        c = Client(f, P1, follow_redirects=True)
        c.report_game(c.game_payload(GAMES[0], 0), GAMES[0].raw_for(0))
        check('fault: a client that follows a redirect is caught', fails(f, 'redirect followed') != [])
    with fake(faults={'put': ['lost']}) as f:
        c = Client(f, P1)
        c.report_game(c.game_payload(GAMES[0], 0), GAMES[0].raw_for(0))
        check('fault: an upload\'s answer lost: one PUT, stored, no resend', c.puts == 1 and fails(f, '') == [])
    with fake(faults={'status': ['lost', 'false']}) as f:
        c = Client(f, P1)
        check('fault: a status answer lost, then a false one: the client sees both fail',
              not c.report_status('connecting') and not c.report_status('game_setup_1') and fails(f, '') == [])
    with fake(faults={'rank': ['null_change', 'null_change']}) as f:
        tries, p = Client(f, P1).fetch_rank()
        check('fault: ratingChange null twice, then the change', tries == 3 and p and p['ratingChange'] is not None)
    with fake(faults={'rank': ['null_change'] * 3}) as f:
        tries, p = Client(f, P1).fetch_rank()
        check('fault: ratingChange null three times (applied as no change)', tries == 3 and p and p['ratingChange'] is None)
    with fake(faults={'rank': ['missing_field', 'malformed', 'errors']}) as f:
        tries, p = Client(f, P1).fetch_rank()
        check('fault: no participant, malformed, errors: the lookup fails after three', tries == 3 and p is None)
    with fake(faults={'profile': ['missing_field', 'malformed', 'chunked', 'fragmented']}) as f:
        c = Client(f, P1)
        got = [c.profile() is not None for _ in range(4)]
        check('fault: a profile without rank or malformed fails; chunked or fragmented is read', got == [False, False, True, True])

    # -- origins and the attempt bound
    with fake() as f:
        c = Client(f, P1)
        port = f.api_url.rsplit(':', 1)[1].split('/')[0]
        body = json.dumps({'query': rf.OP_RANK, 'variables': {'request': {'matchId': MATCH, 'fbUid': P1.uid,
                                                                          'playKey': P1.play_key}}}).encode()
        c.request('POST', f'https://{rf.UPLOAD_HOST}:{port}/graphql', body, [('Content-Type', 'application/json')])
        check('refused: a keyed GraphQL POST to the upload host\'s name', fails(f, 'host') != [])
        c.request('POST', f.api_url, body)
        check('refused: a GraphQL POST without Content-Type: application/json', fails(f, 'content type') != [])
        check('the oracle file is written as requests arrive (a killed fake leaves it)',
              json.loads((f.dir / 'oracle.json').read_text())['finished'] is False)
        raw = socket.create_connection((f.address, int(port)), timeout=2)
        raw.sendall(b'not TLS\r\n\r\n')
        try:
            raw.recv(100)
        except OSError:
            pass
        raw.close()
        s = c.ctx.wrap_socket(socket.create_connection((f.address, int(port)), timeout=2), server_hostname=rf.API_HOST)
        s.sendall(b'GARBAGE\r\n\r\n')
        s.recv(100)
        s.close()
        time.sleep(0.05)
        r = f.oracle.report()
        check('a failed handshake is counted and an unreadable request is a failure',
              r['counts'].get('TLS handshake failed') == 1 and fails(f, 'http') != [])
    with fake(faults={'game': ['http500'] * 6}) as f:
        c = Client(f, P1)
        c.report_game(c.game_payload(GAMES[0], 0), b'')
        none_yet = fails(f, 'attempts') == []
        c.report_game(c.game_payload(GAMES[0], 0), GAMES[0].raw_for(0))
        check('refused: a sixth attempt at one game (Slippi\'s client makes five), counted though nothing was stored',
              none_yet and fails(f, 'attempts') != [])
    with fake() as f:
        play_set(f, seats=(0,))
        Client(f, P1, ua=None).upload(f.oracle.issue_url_for_test(0, GAMES[0]), GAMES[0].raw_for(0))
        by_op = f.oracle.report()['user_agent_by_operation']
        check('the User-Agent is recorded per operation (an upload without one stands out)',
              by_op.get('put none') == 1 and by_op.get('put slippwii') == 4 and by_op.get('game slippwii') == 4)

    # -- the signed URL's date and life, and a set's first URL given a short life (run_sweep.py --ranked-url-ttl)
    def first_url(f, game=GAMES[0], seat=P1):
        c = Client(f, seat)
        t0 = time.monotonic()
        a = c.graphql(rf.OP_GAME, {'report': c.game_payload(game, 0)}, '/data/reportOnlineGame')
        return c, a['uploadUrl'], time.monotonic() - t0

    with fake(sc=rf.LiveScript((P1, P2)), first_url_ttl={1: '1@300'}) as f:
        c, url, took = first_url(f)
        q = dict(kv.split('=', 1) for kv in url.split('?', 1)[1].split('&'))
        stamp = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())
        check('a short-TTL URL: X-Goog-Expires its life (1), X-Goog-Date its issue (UTC, now), the credential '
              'scope that day', q['X-Goog-Expires'] == '1' and q['X-Goog-Date'][:11] == stamp[:11]
              and f'%2F{q["X-Goog-Date"][:8]}%2F' in q['X-Goog-Credential'])
        check(f'its report answered 300 ms late (the hold: {took:.2f} s)', 0.3 <= took < 2.0)
        _, later, _ = first_url(f, GAMES[1])
        check('a later game\'s URL lives 600 s', 'X-Goog-Expires=600&' in later)
        time.sleep(1.2)
        status = None
        try:
            c.request('PUT', url, gzip.compress(rf.wrap_raw(GAMES[0].raw_for(0))), rf.UPLOAD_HEADERS)
        except Failed as e:
            status = str(e)
        rec = f.oracle.report()
        urls = rec['sets'][0]['urls'] if rec.get('sets') else []
        check('a PUT after its life: refused (400, ExpiredToken), counted, not a failure',
              status is not None and '400' in status and rec['failures'] == []
              and rec['sets'][0]['counts'].get('upload expired (short TTL)') == 1)
        check('the URL record: short, 1 s, expired, its age at the PUT; the later one not sent',
              [(u['short'], u['ttl_s'], u['outcome']) for u in urls] == [(True, 1, 'expired'), (False, 600, None)]
              and urls[0]['put_s'] >= 1.0)
    with fake(sc=rf.LiveScript((P1, P2)), first_url_ttl={1: 120}) as f:
        c, url, _ = first_url(f)
        fin = f.finish(seats=(0,), statuses=False)
        check('a short-TTL URL never used (a client that read its expiry): counted, not a missing upload',
              not [x for x in fin['failures'] if 'missing upload' in x]
              and fin['sets'][0]['counts'].get('upload missed (short TTL)') == 1)
        ok = c.upload(url, GAMES[0].raw_for(0))
        rec = f.oracle.report()['sets'][0]['urls'][0]
        check('within its life: stored, its age recorded', ok and rec['outcome'] == 'stored' and rec['put_s'] < 60)
    for bad in ({1: 0}, {1: 604801}, {1: '120@9000'}, {1: 'x'}):
        try:
            rf.parse_first_url_ttl(bad)
            check(f'a short URL life {bad} refused', False)
        except ValueError:
            check(f'a short URL life {bad} refused', True)

    # -- the wire text against the shipped client
    dll = Path(dolphin_src or '') / 'slippi_rust_extensions.dll'
    if dolphin_src and dll.exists():
        missing = dll_missing(dll.read_bytes())
        check('every operation text, JSON pointer, header and URL the fake expects is in Slippi Dolphin 3.7.0\'s DLL',
              missing == [])
        for m in missing:
            print(f'       not in the DLL: {m!r}')
    else:
        print('  skip (the wire text against Slippi Dolphin 3.7.0\'s DLL: no --dolphin-src)')

    # -- a script file, as the command line takes it
    folder = tmp / 'script'
    folder.mkdir()
    (folder / 'g1.raw').write_bytes(GAMES[0].raw_for(0))
    (folder / 'set.json').write_text(json.dumps({
        'match_id': MATCH, 'iso_hash': ISO, 'terminal': 'abnormal_completion',
        'seats': [{'uid': P1.uid, 'play_key': P1.play_key}, {'uid': P2.uid, 'play_key': P2.play_key}],
        'games': [{'index': 1, 'tiebreak': 0, 'winner': 0, 'stage': 31, 'raw': 'g1.raw'}]}))
    sc = rf.load_script(folder / 'set.json')
    check('a set script read from JSON', sc.games[0].raw_for(1) == GAMES[0].raw_for(0) and sc.seats[1].uid == P2.uid)
    check('the fake prints nothing of an account', True)  # (test_ranked.py's leak check reads all of this output)

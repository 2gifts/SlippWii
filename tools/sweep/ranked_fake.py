"""A local fake of the Slippi services Ranked uses, behind local TLS, with a per-set oracle
(docs/RANKED_PLAN.md, task 03). Nothing here contacts any server: it only listens.

    python tools/sweep/ranked_fake.py --dir RUN_DIR --script SET.json [--address IP] [--listen PORT]
                                      [--root-dir DIR] [--fault OP=KIND ...]

What it serves, each exactly as Slippi Dolphin 3.7.0 asks for it. The source is slippi-rust-extensions
934f373, the `Externals/SlippiRustExtensions` gitlink of Ishiiruka v3.7.0 (07b2d287). The shipped
3.7.0 slippi_rust_extensions.dll holds the same operation texts, JSON pointers, headers and URLs:

- The users REST profile: GET {users}/user/{uid}?additionalFields=chatMessages,rank, or /user-beta/ when
  the client's semver says beta. No play key goes with it. The answer needs every field: uid,
  displayName, connectCode, latestVersion, chatMessages and rank {ratingOrdinal, ratingUpdateCount,
  dailyGlobalPlacement, dailyRegionalPlacement}, the last two optional (user/src/lib.rs, USER_API_URL,
  overwrite_from_server, UserInfoAPIResponse, UserRankInfo).
- GraphQL: a JSON POST of {query, variables}. A non-empty `errors` wins over any data. The answer is
  read at a JSON pointer (slippi-gg-api/src/graphql.rs, GraphQLBuilder::send and parse). The three
  operations are anonymous, so they are told apart by their text (OP_STATUS, OP_GAME, OP_RANK, copied
  byte for byte):
  - reportOnlineMatchStatus (report {matchId, fbUid, playKey, status}) answers a Boolean, read at
    /data/reportOnlineMatchStatus. One attempt (game-reporter/src/queue.rs, report_match_status).
  - reportOnlineGame (report: GameReportRequestPayload) answers {success, uploadUrl}, read at
    /data/reportOnlineGame. Up to five attempts. success false is a failure, and no uploadUrl means no
    PUT (queue.rs try_send_next_report and process_reports; types.rs).
  - getRankedMatchPersonalResult (request {matchId, fbUid, playKey}) answers participant {ordinal,
    dailyGlobalPlacement, dailyRegionalPlacement, ratingUpdateCount, ratingChange}. A null ratingChange
    means "not yet" (user/src/rank_fetcher/network.rs).
- The replay upload: one PUT to the uploadUrl. Its body is gzip of a UBJSON object, {"raw": [$U #l
  <u32 big-endian length> bytes], "metadata": {}}, and it carries Content-Type
  application/octet-stream, Content-Encoding gzip and X-Goog-Content-Length-Range 0,10000000
  (queue.rs add_slp_header_and_footer and try_upload_replay_data). The raw bytes are the game's
  recording events from 0x35 to 0x39 (lib.rs push_replay_data; Ishiiruka EXI_DeviceSlippi.cpp
  DMAWrite).
- Status strings: EXI_DeviceSlippi.h statusIdxMap, plus "abandoned" (~CEXISlippi) and
  "poor_performance" (handleMatchQuality). gameIndex counts from 1 and tiebreakIndex from 0
  (slippi-ssbm-asm Online Scene main.asm, the Ranked set's start and VS decide).

Modelled, because a client's source can't show it: the shape of the signed URL (a Google Cloud
Storage V4 one: X-Goog-Date its signing time, X-Goog-Expires its life in seconds, 600 unless a set's first
game is given a short one: first_url_ttl, run_sweep.py --ranked-url-ttl), what an expired URL answers (400,
ExpiredToken), what the service answers a report it refuses (a
GraphQL error), an unknown profile (404), and the service's duplicate policy. The oracle's own rules
are the stricter ones of RANKED_PLAN.md: one report per game per seat (a resend is accepted only
after an answer that did not arrive clean), one terminal status per seat, games and statuses in order.

The oracle stores sanitized results only (RUN_DIR/oracle.json): check names, counts, and failures
written from a fixed vocabulary ("P1 game 2: ..."). It holds no UIDs, keys, match IDs, URLs or
payloads. A request line is never logged. It records whether each request named itself
`User-Agent: SlippWii/<version>` (the maintainer's choice of identification, not yet required).

A live script ({"live": true, "seats": [...]}: the harness's Ranked games, tools/sweep/run_sweep.py
--ranked-local) names only the two seats: the sets are learned as they are played. Each match ID the
first time it is reported starts a set (numbered in order, never named); each game the first report of
it that is the set's next legal game (game 1; after a tie the same game's next tiebreak; else the next
game), and what that report says (winner, method, stage, players, the ISO hash) is what the other
seat's report is held to. The uploads are kept (the raw events, by set, seat and game, in DIR/uploads)
for tools/sweep/score_ranked.py to compare with the console's own recording; oracle.json then holds,
per set, its games' sanitized fields, each seat's statuses in order, its uploads' sizes, and each upload URL's
life: its TTL, and the seconds from its issue to the PUT's end and what the PUT came to (`urls`).

A set's first game's URL with a short life (first_url_ttl {set: seconds}, optionally held: seconds@ms, the
report's answer held that long after the report is stored, so the URL comes late in the gap after game 1):
the expiry is enforced, and that replay lost to it (a PUT after it, refused 400 ExpiredToken; or no PUT, from
a client that read the expiry) is counted, never a failure: it is the fixture's question, not a fault.

Faults (--fault OP=KIND, repeatable; each request of OP takes the next KIND, `ok` for none; with
fault_user_agent, only the requests whose User-Agent starts with it: run_sweep.py --ranked-fault, the Wii's).
Each fault injected is recorded in order (faults_injected: its operation, kind, set and game or status).
OP is profile, status, game, rank or put:
  slow:MS       answer after MS milliseconds (the report is stored first)
  fragmented    the answer in 7-byte writes
  chunked       the answer with Transfer-Encoding: chunked
  lost          stored, then the connection closed with no answer (an ambiguous delivery)
  http500       HTTP 500, not stored
  http401, http403   HTTP 401 / 403, not stored: an explicit denial (Ranked shut until a restart)
  redirect      HTTP 307 to a trap path; a client that follows it is a failure
  malformed     stored, answered with JSON that does not parse
  errors        HTTP 200 with a GraphQL `errors` list and no data, not stored
  errors_with_data   errors next to valid data (errors win), stored
  empty_errors  `errors: []` next to valid data (a success)
  false         reportOnlineMatchStatus false / success false (its uploadUrl must not be used), not stored
  no_url        success with uploadUrl null
  long_url      an uploadUrl of LONG_URL characters (near the kernel's limit, 2560): uploaded as any
  huge_url      an uploadUrl of HUGE_URL characters (over it): the report stands, no PUT may come to it
  expired       an uploadUrl that has already expired
  null_change   ratingChange null
  missing_field the profile without rank, the rank answer without participant
"""
import argparse
import hashlib
import json
import math
import os
import re
import secrets
import socket
import ssl
import struct
import sys
import threading
import time
import zlib
from collections import Counter
from dataclasses import dataclass, field
from email.utils import formatdate
from pathlib import Path
from urllib.parse import unquote

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dolphin_copy  # noqa: E402  (local_ipv4: the gate's one rule for an address on this network)
import tls_front  # noqa: E402

# The fake's names: .test is reserved (RFC 6761) and never resolves publicly. A client is given the
# fake's address for them, as a test build is for matchmaking (test_mm_addr).
API_HOST, USERS_HOST, UPLOAD_HOST = 'internal.slippwii.test', 'users.slippwii.test', 'storage.slippwii.test'

# The operation texts, byte for byte (queue.rs report_match_status and try_send_next_report,
# rank_fetcher/network.rs fetch_match_result).
OP_STATUS = '''
        mutation ($report: OnlineMatchStatusReportInput!) {
            reportOnlineMatchStatus (report: $report)
        }
    '''
OP_GAME = '''
        mutation ($report: OnlineGameReportInput!) {
            reportOnlineGame (report: $report) {
                success
                uploadUrl
            }
        }
    '''
OP_RANK = '''
        query ($request: OnlineMatchRequestInput!) {
            getRankedMatchPersonalResult(request: $request) {
                participant {
                    ordinal
                    dailyGlobalPlacement
                    dailyRegionalPlacement
                    ratingUpdateCount
                    ratingChange
                }
            }
        }
    '''
OPS = {' '.join(t.split()): (op, t) for op, t in (('status', OP_STATUS), ('game', OP_GAME), ('rank', OP_RANK))}

UPLOAD_HEADERS = [('Content-Type', 'application/octet-stream'), ('Content-Encoding', 'gzip'),
                  ('X-Goog-Content-Length-Range', '0,10000000')]
UPLOAD_LIMIT = 10_000_000
WRAP_HEAD = b'{U\x03raw[$U#l'
WRAP_FOOT = b'U\x08metadata{}}'

TERMINAL = ('normal_completion', 'abnormal_completion', 'abandoned')
STATUSES = (('connecting', 'poor_performance') + TERMINAL + tuple(f'game_setup_{n}' for n in range(1, 8))
            + tuple(f'game_start_{n}' for n in range(1, 8)))

# The fields and their types (game-reporter/src/types.rs GameReportRequestPayload and PlayerReport;
# mode is serde_repr, a number; damageDone is f64; the others as declared there).
GAME_FIELDS = {'fbUid': 'str', 'mode': 'u8', 'players': 'list', 'isoHash': 'str', 'matchId': 'str',
               'playKey': 'str', 'gameDurationFrames': 'u32', 'gameIndex': 'u32', 'tiebreakIndex': 'u32',
               'winnerIdx': 'i8', 'gameEndMethod': 'u8', 'lrasInitiator': 'i8', 'stageId': 'i32'}
PLAYER_FIELDS = {'fbUid': 'str', 'slotType': 'u8', 'damageDone': 'f64', 'stocksRemaining': 'u8',
                 'characterId': 'u8', 'colorId': 'u8', 'startingStocks': 'i64', 'startingPercent': 'i64'}
STATUS_FIELDS = dict.fromkeys(('matchId', 'fbUid', 'playKey', 'status'), 'str')
RANK_FIELDS = dict.fromkeys(('matchId', 'fbUid', 'playKey'), 'str')
RANGES = {'u8': (0, 255), 'i8': (-128, 127), 'u32': (0, 2**32 - 1), 'i32': (-2**31, 2**31 - 1),
          'i64': (-2**63, 2**63 - 1)}

# Answers that reach the client as a clean success; any other leaves the delivery in doubt, so an
# identical resend is a retry, not a duplicate.
CLEAN = (None, 'fragmented', 'chunked', 'empty_errors', 'no_url', 'expired', 'long_url', 'huge_url')
# (a real GCS V4 signed URL is about 1.1 KB: a service account's credential, a 512-hex signature, the object's path.
# The kernel takes up to 2559 characters (so_ranked_job.c URL_MAX); 1.9.0-beta.1 took 1023 and so none of Slippi's)
LONG_URL, HUGE_URL = 2400, 3000
FAULT_OPS = ('profile', 'status', 'game', 'rank', 'put')
FAULT_KINDS = ('ok', 'fragmented', 'chunked', 'lost', 'http500', 'http401', 'http403', 'redirect', 'malformed', 'errors',
               'errors_with_data',
               'empty_errors', 'false', 'no_url', 'expired', 'null_change', 'missing_field', 'long_url', 'huge_url')


def fault_kind_ok(kind):
    """A --fault KIND this fake knows (slow:MS from 0 to 60000 ms)."""
    if kind.startswith('slow:'):
        return kind[5:].isdigit() and int(kind[5:]) <= 60000
    return kind in FAULT_KINDS
HEADER_LIMIT, BODY_LIMIT = 16384, 12_000_000


def wrap_raw(raw):
    """queue.rs add_slp_header_and_footer: the raw events in Slippi's UBJSON wrapper."""
    return WRAP_HEAD + struct.pack('>I', len(raw)) + raw + WRAP_FOOT


def unwrap_raw(data):
    """(raw, None), or (None, what is wrong) for anything but exactly wrap_raw's shape."""
    if not data.startswith(WRAP_HEAD):
        return None, 'the UBJSON header is not Slippi\'s'
    if len(data) < len(WRAP_HEAD) + 4 + len(WRAP_FOOT):
        return None, 'shorter than the wrapper'
    n = struct.unpack('>I', data[len(WRAP_HEAD):len(WRAP_HEAD) + 4])[0]
    end = len(WRAP_HEAD) + 4 + n
    if end + len(WRAP_FOOT) != len(data):
        return None, f'the length field says {n} raw bytes, the body holds {len(data) - len(WRAP_HEAD) - 4 - len(WRAP_FOOT)}'
    if data[end:] != WRAP_FOOT:
        return None, 'the metadata footer is not Slippi\'s'
    return data[len(WRAP_HEAD) + 4:end], None


def url_not_local(url, address):
    """What makes a URL a client is handed (the API, the profile, an uploadUrl) leave the test network:
    [] when it is https to a loopback or private IPv4 address, or to a .test name with such an address
    given for it (never looked up). Names the problem, never the URL."""
    m = re.fullmatch(r'https://([^/?#@\s]+)([/?][^#\s]*)?', url)
    if not m:
        return ['the URL is not a plain https:// address (no user part)']
    hm = re.fullmatch(r'([^:]+)(:[0-9]{1,5})?', m.group(1))
    host = hm.group(1).lower() if hm else ''
    if dolphin_copy.local_ipv4(host):
        return []
    if re.fullmatch(r'([a-z0-9-]+\.)+test', host):
        return [] if address and dolphin_copy.local_ipv4(address) else [
            'the URL names a .test host without an address on this network for it']
    return ['the URL names a host that would be looked up, or an address not on this network']


@dataclass
class Seat:
    """A dummy account in port order (P1 first)."""
    uid: str
    play_key: str
    display_name: str = 'Dummy'
    connect_code: str = 'TEST#000'
    rating: float = 1500.0
    update_count: int = 10
    global_placement: object = None
    regional_placement: object = None
    rating_change: float = 12.5


@dataclass
class Game:
    """One game as the set played it: gameIndex from 1, tiebreakIndex from 0, the signed winner
    (0/1, -1 tie, -2 desync, -3 disconnect), end method, LRAS initiator, stage, and the recording
    events each seat should upload (bytes, or {seat index: bytes}). players: optionally the four
    player entries without fbUid, compared exactly."""
    index: int
    tiebreak: int
    winner: int
    method: int = 2
    lras: int = -1
    stage: int = 31
    raw: object = b''
    players: object = None

    @property
    def key(self):
        return self.index, self.tiebreak

    def raw_for(self, seat):
        return self.raw[seat] if isinstance(self.raw, dict) else self.raw

    def label(self, seat=None):
        who = f'P{seat + 1} ' if seat is not None else ''
        return f'{who}game {self.index}' + (f' tiebreak {self.tiebreak}' if self.tiebreak else '')


@dataclass
class SetScript:
    """What a set should produce: its match, two seats, the ISO hash, the games in order, its end."""
    match_id: str
    seats: tuple
    iso_hash: str
    games: list
    terminal: str = 'normal_completion'
    latest_version: str = '3.7.0'
    statuses: list = field(init=False)

    def __post_init__(self):
        if len(self.seats) != 2 or not all(s.uid for s in self.seats) or self.seats[0].uid == self.seats[1].uid:
            raise ValueError('a set has two seats with distinct UIDs')
        keys = [g.key for g in self.games]
        if len(set(keys)) != len(keys):
            raise ValueError('a game appears twice')
        for prev, g in zip([None] + self.games, self.games):
            if g.tiebreak and not (prev and prev.key == (g.index, g.tiebreak - 1) and prev.winner == -1):
                raise ValueError('a tiebreak follows only a tie of the same game')
        if self.terminal not in TERMINAL:
            raise ValueError('terminal: one of ' + ', '.join(TERMINAL))
        wins = Counter(g.winner for g in self.games if g.winner in (0, 1))
        if self.terminal == 'normal_completion' and max(wins.values(), default=0) < 2:
            raise ValueError('a normal completion needs a winner of two games')
        self.statuses = ['connecting']
        for g in self.games:
            if not g.tiebreak:
                self.statuses += [f'game_setup_{g.index}', f'game_start_{g.index}']

    def game(self, key):
        return next((g for g in self.games if g.key == key), None)


def load_script(path):
    """A SetScript from JSON: {match_id, iso_hash, terminal?, seats: [{uid, play_key, ...}] x2,
    games: [{index, tiebreak, winner, method?, lras?, stage?, raw: FILE or {"0": FILE, "1": FILE}}]},
    FILE relative to the JSON's folder."""
    path = Path(path)
    spec = json.loads(path.read_text(encoding='utf-8'))
    if spec.get('live'):
        return LiveScript(tuple(Seat(**s) for s in spec['seats']))
    read = lambda f: (path.parent / f).read_bytes()
    games = []
    for g in spec['games']:
        raw = g.pop('raw', b'')
        raw = {int(k): read(v) for k, v in raw.items()} if isinstance(raw, dict) else read(raw) if raw else b''
        games.append(Game(raw=raw, **g))
    return SetScript(spec['match_id'], tuple(Seat(**s) for s in spec['seats']), spec['iso_hash'], games,
                     spec.get('terminal', 'normal_completion'), spec.get('latest_version', '3.7.0'))


def no_duplicate_keys(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise ValueError('a key twice')
    return dict(pairs)


def fits(value, kind):
    if kind == 'str':
        return isinstance(value, str)
    if kind == 'list':
        return isinstance(value, list)
    if isinstance(value, bool):
        return False
    if kind == 'f64':
        return isinstance(value, (int, float)) and math.isfinite(value)
    lo, hi = RANGES[kind]
    return isinstance(value, int) and lo <= value <= hi


def schema_problem(obj, fields):
    """None when obj has exactly these fields of these types; else what (field names only)."""
    if not isinstance(obj, dict):
        return 'not an object'
    if set(obj) != set(fields):
        extra, missing = sorted(set(obj) - set(fields)), sorted(set(fields) - set(obj))
        return (f'{len(extra)} unknown field(s)' if extra else 'missing ' + ', '.join(missing))[:120]
    bad = [k for k, kind in fields.items() if not fits(obj[k], kind)]
    return f'{", ".join(bad)} of the wrong type or range' if bad else None


class Reply:
    def __init__(self, status=200, body=b'', ctype='application/json', headers=()):
        self.status, self.body, self.ctype, self.headers = status, body, ctype, list(headers)


def json_reply(obj, status=200):
    return Reply(status, json.dumps(obj).encode())


def errors_reply(op_field, data=None):
    """A GraphQL error as a service answers it, HTTP 200 (the message is the fake's own)."""
    return json_reply({'data': data, 'errors': [{'message': 'refused by the local fake', 'path': [op_field]}]})


class Oracle:
    """The per-set judge. Every handler takes what arrived and the fault injected into its answer,
    records sanitized results, and returns the answer. Thread-safe."""

    def __init__(self, script, url_lifetime=600, clock=time.monotonic):
        self.script, self.url_lifetime, self.clock = script, url_lifetime, clock
        self.lock = threading.RLock()
        self.counts, self.ua, self.ua_by_op, self.failures = Counter(), Counter(), Counter(), []
        self.upload_base = f'https://{UPLOAD_HOST}/ranked-replays/'
        self.status_state, self.status_pos = {}, {0: -1, 1: -1}
        self.status_seen, self.terminal = {0: set(), 1: set()}, {}
        self.games, self.game_pos, self.attempts = {}, {0: -1, 1: -1}, Counter()
        self.urls = {}
        self.first_ttl, self.first_hold_ms = None, 0  # (a live set's first game's URL: LiveOracle's first_url_ttl)
        self.kept, self.keep_dir, self.keep_prefix = {}, None, ''  # (a live set's uploads: LiveOracle)
        self.status_order = {0: [], 1: []}  # (each seat's statuses as stored, for a live set's record)
        self.injected = []  # (the faults injected, in order: note_fault)

    # -- bookkeeping
    def fail(self, check, detail):
        self.failures.append(f'{check}: {detail}')

    def note_request(self, op, headers):
        """Records how the request named itself, per operation: SlippWii/<version>, Slippi Dolphin's
        own user agent, another, or none (the value itself is not kept)."""
        ua = headers.get('user-agent')
        kind = ('none' if ua is None else 'slippwii' if re.fullmatch(r'SlippWii/\S+.*', ua)
                else 'slippi-dolphin' if ua.startswith('SlippiDolphin') else 'other')
        with self.lock:
            self.ua[kind] += 1
            self.ua_by_op[f'{op} {kind}'] += 1

    def count(self, what):
        with self.lock:
            self.counts[what] += 1

    def save(self, path, result=None, finished=False):
        """The results so far to `path` (replaced whole, so a killed fake leaves its last state)."""
        with self.lock:
            out = dict(result or self.report(), finished=finished)
            tmp = Path(path).with_suffix('.tmp')
            tmp.write_text(json.dumps(out, indent=1) + '\n', encoding='utf-8')
            os.replace(tmp, path)

    def arrive(self, body_or_report):
        """Counts one arrival of a game report (any answer), by seat and game; the sixth is a failure
        (Slippi's client makes five attempts: queue.rs MAX_REPORT_ATTEMPTS)."""
        r = body_or_report
        if isinstance(r, (bytes, str)):
            try:
                r = json.loads(r)['variables']['report']
            except (ValueError, TypeError, KeyError):
                return
        with self.lock:
            try:
                seat, key = self.seat_of(r['fbUid'], r['playKey']), (r['gameIndex'], r['tiebreakIndex'])
                hash(key)
            except (TypeError, KeyError):
                return
            if seat is None:
                return
            self.attempts[(seat, key)] += 1
            if self.attempts[(seat, key)] == 6:
                self.fail('attempts', f'P{seat + 1} game {key[0]}' + (f' tiebreak {key[1]}' if key[1] else '')
                          + ': more than five attempts (Slippi\'s client makes five)')

    def seat_of(self, uid, key=None):
        """The seat index whose UID (and key, if given) these are, or None."""
        for i, s in enumerate(self.script.seats):
            if s.uid == uid and (key is None or s.play_key == key):
                return i
        return None

    def secrets_in(self, text):
        return any(v and v in text for s in self.script.seats for v in (s.play_key,))

    def note_fault(self, op, kind, body=None, target=None):
        """A fault injected into an answer, recorded in order (sanitized: its operation, kind and, as far as the
        request says, the game or status it was for; a live run's adds the set: LiveOracle.note_fault)."""
        entry = {'op': op, 'kind': kind}
        try:
            r = json.loads(body)['variables'] if body else {}
            r = r.get('report') or r.get('request') or {}
            if op == 'game':
                entry.update(index=r['gameIndex'], tiebreak=r['tiebreakIndex'])
            elif op == 'status' and r.get('status') in STATUSES:
                entry['status'] = r['status']
        except (ValueError, TypeError, KeyError, AttributeError):
            pass
        with self.lock:
            e = self.urls.get(target) if target else None
            if e is not None and e['game'] is not None:
                entry.update(index=e['game'].index, tiebreak=e['game'].tiebreak)
            self.injected.append(entry)
        return entry

    def put_not_answered(self, target, kind):
        """A PUT the fault answered in the fake's place (http500, redirect): its URL used, nothing stored."""
        with self.lock:
            e = self.urls.get(target)
            if e is not None and not e['used']:
                e['used'], e['outcome'] = True, f'fault {kind}'
                e['put_s'] = round(self.clock() - e['issued'], 3)

    def report(self):
        with self.lock:
            return {'failures': list(self.failures), 'counts': dict(self.counts), 'user_agent': dict(self.ua),
                    'user_agent_by_operation': dict(self.ua_by_op), 'faults_injected': list(self.injected)}

    def url_record(self):
        """Each upload URL handed out for a game, in order: its seat, game, TTL, whether it is the short-TTL
        fixture's, and the seconds from its issue to its PUT's end with what the PUT came to (stored, expired,
        refused), or None for none (sanitized: no URL)."""
        with self.lock:
            return [{'seat': e['seat'], 'index': e['game'].index, 'tiebreak': e['game'].tiebreak, 'ttl_s': e['ttl'],
                     'short': e['short'], 'put_s': e['put_s'], 'outcome': e['outcome']}
                    for e in self.urls.values() if e['kind'] == 'expect' and e['game'] is not None]

    # -- the profile
    def profile(self, target, headers, fault=None):
        with self.lock:
            if self.secrets_in(target) or any(self.secrets_in(v) for v in headers.values()) or 'authorization' in headers:
                self.fail('key on profile', 'the profile request carries a credential (Slippi\'s sends none)')
                return Reply(400, b'')
            m = re.fullmatch(r'/user(-beta)?/([^/?]+)\?(.*)', target)
            seat = self.seat_of(unquote(m.group(2))) if m else None
            if seat is None:
                self.fail('profile', 'a profile of an unknown account or path' if m else 'a path Slippi\'s client does not use')
                return Reply(404, b'')
            if m.group(3) != 'additionalFields=chatMessages,rank':
                self.fail('profile', f'P{seat + 1}: the query is not additionalFields=chatMessages,rank')
                return Reply(400, b'')
            self.counts['profile answered'] += 1
            s = self.script.seats[seat]
            info = {'uid': s.uid, 'displayName': s.display_name, 'connectCode': s.connect_code,
                    'latestVersion': self.script.latest_version, 'chatMessages': [f'Chat {n}' for n in range(1, 17)],
                    'rank': {'ratingOrdinal': s.rating, 'dailyGlobalPlacement': s.global_placement,
                             'dailyRegionalPlacement': s.regional_placement, 'ratingUpdateCount': s.update_count}}
            if fault == 'missing_field':
                del info['rank']
            return json_reply(info)

    # -- GraphQL
    def graphql_op(self, body):
        """Which of the three operations a POST body is, or None."""
        try:
            req = json.loads(body, object_pairs_hook=no_duplicate_keys)
            return OPS[' '.join(req['query'].split())][0]
        except (ValueError, TypeError, KeyError, AttributeError, UnicodeDecodeError):
            return None

    def graphql(self, body, fault=None):
        with self.lock:
            try:
                req = json.loads(body, object_pairs_hook=no_duplicate_keys)
            except (ValueError, UnicodeDecodeError):
                self.fail('schema', 'a GraphQL body that is not JSON (or has a key twice)')
                return errors_reply('body')
            if not (isinstance(req, dict) and set(req) == {'query', 'variables'} and isinstance(req['query'], str)
                    and isinstance(req['variables'], dict)):
                self.fail('schema', 'a GraphQL body that is not exactly {query, variables}')
                return errors_reply('body')
            found = OPS.get(' '.join(req['query'].split()))
            if not found:
                self.fail('operation', 'an operation that is not one of Slippi\'s three')
                return errors_reply('query')
            op, exact = found
            self.counts['operation text exact' if req['query'] == exact else 'operation text reformatted'] += 1
            return {'status': self.status, 'game': self.game, 'rank': self.rank}[op](req['variables'], fault)

    def credentials(self, r, what):
        seat = self.seat_of(r['fbUid'], r['playKey'])
        if seat is None:
            self.fail('credentials', f'{what} from an unknown account or with a wrong key')
        return seat

    def status(self, variables, fault):
        field_ = 'reportOnlineMatchStatus'
        r = variables.get('report') if set(variables) == {'report'} else None
        problem = schema_problem(r, STATUS_FIELDS)
        if problem:
            self.fail('schema', f'a status report: {problem}')
            return errors_reply(field_)
        seat = self.credentials(r, 'a status report')
        if seat is None:
            return errors_reply(field_)
        who, st = f'P{seat + 1}', r['status']
        if r['matchId'] != self.script.match_id:
            self.fail('match id', f'{who}: a status report for another match')
            return errors_reply(field_)
        if st not in STATUSES:
            self.fail('unknown status', f'{who}: a status Slippi does not have')
            return errors_reply(field_)
        if fault == 'errors':
            return errors_reply(field_)
        if fault == 'false':
            return json_reply({'data': {field_: False}})
        self.store_status(seat, who, st, fault)
        return self.answer(field_, True, fault)

    def store_status(self, seat, who, st, fault):
        prev = self.status_state.get((seat, st))
        if prev is not None:
            if prev == 'uncertain':
                self.counts['status retried'] += 1
                self.status_state[(seat, st)] = 'ok' if fault in CLEAN else 'uncertain'
            else:
                self.fail('duplicate terminal' if st in TERMINAL else 'duplicate status', f'{who}: {st} sent again')
            return
        if st in TERMINAL:
            if seat in self.terminal:
                self.fail('contradictory terminal', f'{who}: {st} after {self.terminal[seat]}')
                return
            self.terminal[seat] = st
            if self.script.terminal and st != self.script.terminal:
                self.fail('terminal', f'{who}: {st}, the set ends with {self.script.terminal}')
        elif seat in self.terminal:
            self.fail('status order', f'{who}: {st} after {self.terminal[seat]}')
            return
        elif st != 'poor_performance':
            expected = self.script.statuses
            if st not in expected:
                self.fail('status order', f'{who}: {st}, for a game that was not played')
                return
            pos = expected.index(st)
            if pos <= self.status_pos[seat]:
                self.fail('status order', f'{who}: {st} after {expected[self.status_pos[seat]]}')
                return
            self.status_pos[seat] = pos
            self.status_seen[seat].add(pos)
        self.status_state[(seat, st)] = 'ok' if fault in CLEAN else 'uncertain'
        self.counts['status stored'] += 1
        self.status_order[seat].append(st)

    def answer(self, field_, value, fault):
        data = {field_: value}
        if fault == 'errors_with_data':
            return json_reply({'data': data, 'errors': [{'message': 'injected', 'path': [field_]}]})
        if fault == 'empty_errors':
            return json_reply({'data': data, 'errors': []})
        return json_reply({'data': data})

    def game(self, variables, fault):
        field_ = 'reportOnlineGame'
        r = variables.get('report') if set(variables) == {'report'} else None
        problem = schema_problem(r, GAME_FIELDS)
        if not problem and r['mode'] != 0:
            problem = 'mode is not 0 (Ranked)'
        if not problem and len(r['players']) != 4:
            problem = f'{len(r["players"])} players, not four'
        if not problem:
            problem = next((f'player {i + 1}: {p}' for i, p in enumerate(schema_problem(q, PLAYER_FIELDS)
                                                                         for q in r['players']) if p), None)
        if problem:
            self.fail('schema', f'a game report: {problem}')
            return errors_reply(field_)
        self.arrive(r)
        seat = self.credentials(r, 'a game report')
        if seat is None:
            return errors_reply(field_)
        who = f'P{seat + 1}'
        game = self.script.game((r['gameIndex'], r['tiebreakIndex']))
        label = game.label(seat) if game else f'{who} game {r["gameIndex"]} tiebreak {r["tiebreakIndex"]}'
        bad = []
        if r['matchId'] != self.script.match_id:
            bad.append(('match id', f'{label}: a report for another match'))
        if r['isoHash'] != self.script.iso_hash:
            bad.append(('iso hash', f'{label}: the isoHash is ' + ('empty' if not r['isoHash'] else 'not the set\'s')))
        if game is None:
            bad.append(('game order', f'{label}: a game that was not played'))
        else:
            uids = [p['fbUid'] for p in r['players']]
            if uids != [self.script.seats[0].uid, self.script.seats[1].uid, '', '']:
                bad.append(('player UIDs', f'{label}: the players\' UIDs are not the set\'s in port order, then two empty'))
            got = (r['winnerIdx'], r['gameEndMethod'], r['lrasInitiator'])
            if got != (game.winner, game.method, game.lras):
                bad.append(('winner', f'{label}: winner {got[0]} by method {got[1]} (LRAS {got[2]}), the game had '
                                      f'winner {game.winner} by method {game.method} (LRAS {game.lras})'))
            if r['stageId'] != game.stage:
                bad.append(('stage', f'{label}: stage {r["stageId"]}, the game was on {game.stage}'))
            if game.players is not None and [{k: v for k, v in p.items() if k != 'fbUid'} for p in r['players']] != game.players:
                bad.append(('players', f'{label}: the player entries are not the game\'s'))
        for check, detail in bad:
            self.fail(check, detail)
        if bad:
            return errors_reply(field_)
        if fault in ('errors', 'false'):  # (refused: nothing stored)
            if fault == 'errors':
                return errors_reply(field_)
            return json_reply({'data': {field_: {'success': False, 'uploadUrl': self.new_url(seat, game, 'forbidden')}}})
        key = (seat, game.key)
        digest = hashlib.sha256(json.dumps(r, sort_keys=True).encode()).hexdigest()
        prev = self.games.get(key)
        if prev:
            if prev['digest'] != digest:
                self.fail('contradictory', f'{label}: a second report that differs from the first')
                return errors_reply(field_)
            if prev['state'] == 'ok':
                self.fail('duplicate', f'{label}: sent again after its success')
                return errors_reply(field_)
            self.counts['game report retried'] += 1
        else:
            pos = self.script.games.index(game)
            # (a game skipped is one this seat tried and gave up: queue.rs drops a report after five attempts and
            # sends the next; one never tried, or a report going back, is out of order)
            skipped = self.script.games[self.game_pos[seat] + 1:pos]
            if pos <= self.game_pos[seat] or any(not self.attempts[(seat, g.key)] for g in skipped):
                before = self.script.games[self.game_pos[seat]].label() if self.game_pos[seat] >= 0 else 'none'
                self.fail('game order', f'{label}: reported after {before}')
                return errors_reply(field_)
            if skipped:
                self.counts['game report after one given up'] += 1
            self.game_pos[seat] = pos
            self.games[key] = {'digest': digest}
            self.counts['game report stored'] += 1
        self.games[key]['state'] = 'ok' if fault in CLEAN else 'uncertain'
        short = self.first_ttl is not None and game.key == (1, 0) and fault in CLEAN
        url = None if fault == 'no_url' else self.new_url(seat, game, 'too_long' if fault == 'huge_url' else 'expect',
                                                           delivered=fault in CLEAN, expired=fault == 'expired',
                                                           ttl=self.first_ttl if short else None,
                                                           length=LONG_URL if fault == 'long_url' else
                                                           HUGE_URL if fault == 'huge_url' else None)
        if fault == 'huge_url':
            self.counts['too-long URL issued'] += 1
        reply = self.answer(field_, {'success': True, 'uploadUrl': url}, fault)
        if short and url and not prev:
            self.counts['short-TTL URL issued'] += 1
            reply.hold_ms = self.first_hold_ms  # (RankedFake.handle: the answer held, the report stored)
        return reply

    def new_url(self, seat=None, game=None, kind='expect', delivered=True, expired=False, ttl=None, length=None):
        """An uploadUrl shaped as a Google Cloud Storage V4 signed URL (modelled, as long as a real one: a service
        account's credential, a 512-hex signature, a long object path; about 1110 characters), with %2F, %3D and +
        in its query so a client that rewrites it is caught. Registered under its exact path and query.
        Signed now: X-Goog-Date the issue time (UTC) and the credential's scope that day, X-Goog-Expires its
        life (ttl seconds, a short-TTL fixture's; else url_lifetime), enforced from now. length: the whole URL
        padded to that many characters (long_url, huge_url)."""
        token, signature = secrets.token_hex(16), secrets.token_hex(256)
        life = self.url_lifetime if ttl is None else ttl
        stamp = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())
        target = (f'/ranked-replays/{stamp[:8]}/mode.ranked-{secrets.token_hex(40)}/{token}/'
                  f'game-replay-{secrets.token_hex(16)}.slp?X-Goog-Algorithm=GOOG4-RSA-SHA256'
                  f'&X-Goog-Credential=slippwii-test-replay-uploader%40slippwii-test-project-000000.iam.'
                  f'gserviceaccount.com%2F{stamp[:8]}%2Fauto%2Fstorage%2Fgoog4_request'
                  f'&X-Goog-Date={stamp}&X-Goog-Expires={life}'
                  f'&X-Goog-SignedHeaders=content-encoding%3Bcontent-type%3Bhost%3Bx-goog-content-length-range'
                  f'&X-Goog-Signature={signature}&x-slippwii-test=a+b%3Dc')
        base = self.upload_base.rstrip('/').rsplit('/ranked-replays', 1)[0]
        if length is not None:
            pad = length - len(base) - len(target) - len('&x-pad=')
            target += '&x-pad=' + 'p' * max(pad, 0)
        if seat is not None:
            now = self.clock()
            self.urls[target] = {'seat': seat, 'game': game, 'kind': kind, 'delivered': delivered, 'used': False,
                                 'injected': expired, 'short': ttl is not None, 'ttl': life, 'issued': now,
                                 'expires': now + (-1 if expired else life), 'put_s': None, 'outcome': None}
        return base + target

    def issue_url_for_test(self, seat, game):
        with self.lock:
            return self.new_url(seat, game)

    def rank(self, variables, fault):
        field_ = 'getRankedMatchPersonalResult'
        r = variables.get('request') if set(variables) == {'request'} else None
        problem = schema_problem(r, RANK_FIELDS)
        if problem:
            self.fail('schema', f'a rank lookup: {problem}')
            return errors_reply(field_)
        seat = self.credentials(r, 'a rank lookup')
        if seat is None:
            return errors_reply(field_)
        if r['matchId'] != self.script.match_id:
            self.fail('match id', f'P{seat + 1}: a rank lookup for another match')
            return errors_reply(field_)
        if fault == 'errors':
            return errors_reply(field_)
        self.counts['rank answered'] += 1
        s = self.script.seats[seat]
        result = {'participant': {'ordinal': s.rating, 'dailyGlobalPlacement': s.global_placement,
                                  'dailyRegionalPlacement': s.regional_placement, 'ratingUpdateCount': s.update_count,
                                  'ratingChange': None if fault == 'null_change' else s.rating_change}}
        if fault == 'missing_field':
            result = {}
        return self.answer(field_, result, fault)

    # -- the upload
    def put(self, target, headers, body, fault=None):
        with self.lock:
            entry = self.urls.get(target)
            if entry is None:
                self.fail('signed URL', 'a PUT to a URL that was not issued, or with its path or query changed')
                return Reply(403, b'', 'application/xml')
            seat, game = entry['seat'], entry['game']
            label = game.label(seat)
            if entry['used']:
                self.fail('signed URL', f'{label}: a second PUT to one URL')
                return Reply(403, b'', 'application/xml')
            entry['used'] = True
            if entry['kind'] == 'forbidden':
                self.fail('upload', f'{label}: a PUT to the URL of an answer with success false')
                return Reply(403, b'', 'application/xml')
            if entry['kind'] == 'too_long':
                self.fail('upload', f'{label}: a PUT to a URL longer than the client can hold')
                return Reply(403, b'', 'application/xml')
            entry['put_s'], entry['outcome'] = round(self.clock() - entry['issued'], 3), 'refused'
            if self.clock() > entry['expires']:
                entry['outcome'] = 'expired'
                if entry['injected']:
                    self.counts['upload expired (injected)'] += 1
                elif entry['short']:
                    self.counts['upload expired (short TTL)'] += 1  # (the fixture's question: counted, not a failure)
                else:
                    self.fail('upload expired', f'{label}: the PUT came after the URL expired')
                return Reply(400, b'<Error><Code>ExpiredToken</Code></Error>', 'application/xml')
            if any(h in headers for h in ('authorization', 'cookie', 'proxy-authorization')) or any(
                    self.secrets_in(v) or any(s.uid in v for s in self.script.seats) for v in headers.values()):
                self.fail('credential on upload', f'{label}: the PUT carries a credential, a cookie or an account')
                return Reply(403, b'', 'application/xml')
            wrong = [k for k, v in UPLOAD_HEADERS if headers.get(k.lower()) != v]
            if wrong:
                self.fail('headers', f'{label}: {", ".join(wrong)} missing or not Slippi\'s')
                return Reply(403, b'', 'application/xml')
            if len(body) > UPLOAD_LIMIT:
                self.fail('upload size', f'{label}: {len(body)} bytes, over the URL\'s 10000000')
                return Reply(400, b'<Error><Code>EntityTooLarge</Code></Error>', 'application/xml')
            try:
                d = zlib.decompressobj(16 + zlib.MAX_WBITS)
                data = d.decompress(body, 4 * UPLOAD_LIMIT)
                if d.unconsumed_tail or not d.eof or d.unused_data:
                    raise ValueError
            except (zlib.error, ValueError):
                self.fail('gzip', f'{label}: the body is not one whole gzip stream')
                return Reply(400, b'', 'application/xml')
            raw, problem = unwrap_raw(data)
            if problem:
                self.fail('wrapper', f'{label}: {problem}')
                return Reply(200, b'')
            entry['outcome'] = 'stored'
            want = game.raw_for(seat)
            if want is None:  # (a live set's game: kept for the scorer, whose reference is the console's recording)
                self.kept[(seat, game.key)] = len(raw)
                self.counts['replay kept'] += 1
                if self.keep_dir is not None:
                    self.keep_dir.mkdir(parents=True, exist_ok=True)
                    (self.keep_dir / f'{self.keep_prefix}P{seat + 1}-g{game.index}-t{game.tiebreak}.raw').write_bytes(raw)
            elif raw == want:
                self.counts['replay matches'] += 1
            else:
                at = next((i for i, (a, b) in enumerate(zip(raw, want)) if a != b), min(len(raw), len(want)))
                self.fail('replay', f'{label}: the raw events differ at offset {at} of {len(raw)} (the game\'s are {len(want)})')
            return Reply(200, b'')

    def trap(self):
        with self.lock:
            self.fail('redirect followed', 'a client followed a redirect')
        return Reply(404, b'')

    # -- the end of a set
    def finish(self, seats=(0, 1), games=None, statuses=True, path=None):
        """report() plus what is missing for these seats: a report of each game, one terminal status,
        the statuses in order with no gap (all of them for a normal completion), an upload for each
        URL handed out clean. Saves the result to `path` when given."""
        with self.lock:
            out = self.report()
            extra = []
            for seat in seats:
                for g in (games if games is not None else self.script.games):
                    if (seat, g.key) not in self.games:
                        extra.append(f'missing report: {g.label(seat)}')
                if statuses:
                    seen, expected = self.status_seen[seat], self.script.statuses
                    # (a live set's match dropped at the CSS, no game reported by anyone: Slippi's codes report a
                    # set's completion from GameSetup and the VS scene only, so the matchmaking's connecting is all
                    # there is; a script's games are owed)
                    dropped = seen == {0} and expected[0] == 'connecting' and not self.script.games
                    if seat not in self.terminal and not dropped:
                        extra.append(f'missing terminal: P{seat + 1} sent no completion or abandonment')
                    need = len(expected) if self.terminal.get(seat) == 'normal_completion' else len(seen)
                    gaps = [expected[i] for i in range(need) if i not in seen]
                    if gaps:
                        extra.append(f'missing status: P{seat + 1} sent no {gaps[0]}')
            for e in self.urls.values():
                if (e['seat'] in seats and e['kind'] == 'expect' and e['delivered'] and not e['injected']
                        and not e['used']):
                    if e['short']:  # (a client that read its expiry may rightly not send it: counted, once)
                        if not e.get('missed'):
                            e['missed'] = True
                            self.counts['upload missed (short TTL)'] += 1
                            out['counts'] = dict(self.counts)
                    else:
                        extra.append(f'missing upload: {e["game"].label(e["seat"])}')
            out['failures'] += extra
        if path:
            self.save(path, out, finished=True)
        return out


# ---- live sets (the harness's Ranked games) ---------------------------------------------------------

@dataclass
class LiveScript:
    """A live script: the two seats in port order, the sets learned as they are played (see the top)."""
    seats: tuple


class LiveSet(SetScript):
    """One set of a live run: its match ID, its seats; its ISO hash and games as their first reports
    say. Its statuses are every one Slippi has, in order (a game's set-up and start come before its
    report); played() is what the games played ask for."""

    def __init__(self, match_id, seats):  # (no dataclass check: nothing is known yet)
        self.match_id, self.seats, self.iso_hash, self.games = match_id, seats, None, []
        self.terminal, self.latest_version = None, '3.7.0'
        self.statuses = ['connecting'] + [f'game_{k}_{n}' for n in range(1, 8) for k in ('setup', 'start')]

    def next_key(self):
        if not self.games:
            return 1, 0
        last = self.games[-1]
        return (last.index, last.tiebreak + 1) if last.winner == -1 else (last.index + 1, 0)

    def learn(self, r):
        """The game a report is for, added when it is the set's next one (an unknown key otherwise is left
        for the oracle to call out of order)."""
        if self.iso_hash is None:
            self.iso_hash = r['isoHash']
        key = (r['gameIndex'], r['tiebreakIndex'])
        if self.game(key) is None and key == self.next_key():
            self.games.append(Game(key[0], key[1], r['winnerIdx'], r['gameEndMethod'], r['lrasInitiator'], r['stageId'],
                                   raw=None, players=[{k: v for k, v in q.items() if k != 'fbUid'} for q in r['players']]))

    def played(self):
        return ['connecting'] + [s for g in self.games if not g.tiebreak for s in (f'game_setup_{g.index}',
                                                                                   f'game_start_{g.index}')]


def parse_first_url_ttl(spec):
    """{set number: (seconds, hold ms)} from {set: seconds} or {set: 'seconds@hold_ms'} (None: {}). The hold is
    at most 3000 ms: the client's game report attempt has 5 s (so_ranked_job.c GAME_MS), its TLS setup included;
    a later answer is a timeout the client tries again, and this answer is a clean one (a resend its duplicate)."""
    out = {}
    for k, v in (spec or {}).items():
        ttl, _, hold = str(v).partition('@')
        ttl, hold = int(ttl), int(hold or 0)
        if not (1 <= ttl <= 604800 and 0 <= hold <= 3000):
            raise ValueError('a short URL life is 1 to 604800 s, its hold 0 to 3000 ms')
        out[int(k)] = (ttl, hold)
    return out


class LiveOracle:
    """The oracle of a live run: one Oracle a set, by match ID, and one for what belongs to no set (the
    profile, requests that name no match). Its record (save) numbers the sets in the order they began."""

    def __init__(self, script, url_lifetime=600, clock=time.monotonic, keep_dir=None, first_url_ttl=None):
        self.seats, self.url_lifetime, self.clock = script.seats, url_lifetime, clock
        self.keep_dir = Path(keep_dir) if keep_dir else None
        self.first_url_ttl = parse_first_url_ttl(first_url_ttl)
        self.base = Oracle(LiveSet('', script.seats), url_lifetime, clock)
        self.lock, self.sets = self.base.lock, {}

    # what belongs to no set
    def note_request(self, op, headers):
        self.base.note_request(op, headers)

    def count(self, what):
        self.base.count(what)

    def fail(self, check, detail):
        self.base.fail(check, detail)

    def graphql_op(self, body):
        return self.base.graphql_op(body)

    def profile(self, target, headers, fault=None):
        return self.base.profile(target, headers, fault)

    def trap(self):
        return self.base.trap()

    def note_fault(self, op, kind, body=None, target=None):
        """Oracle.note_fault in the set the request is of, its number added; the run's list in order (the base's)."""
        o = (self.set_for(body) if op in ('status', 'game', 'rank') and body
             else self.put_set(target) if op == 'put' else None)
        if o is None:
            return self.base.note_fault(op, kind, body, target)
        entry = o.note_fault(op, kind, body, target)
        with self.lock:
            entry['set'] = next(n for n, x in enumerate(self.sets.values(), 1) if x is o)
            self.base.injected.append(entry)
        return entry

    def put_set(self, target):
        with self.lock:
            return next((o for o in self.sets.values() if target in o.urls), None)

    def put_not_answered(self, target, kind):
        o = self.put_set(target)
        if o is not None:
            o.put_not_answered(target, kind)

    def set_for(self, body):
        """The set a GraphQL body's matchId names (begun now if new, when it is Ranked's and a seat's own),
        or None."""
        try:
            req = json.loads(body, object_pairs_hook=no_duplicate_keys)
            r = req['variables'].get('report') or req['variables'].get('request')
            match = r['matchId']
            known = any(s.uid == r['fbUid'] and s.play_key == r['playKey'] for s in self.seats)
        except (ValueError, TypeError, KeyError, AttributeError, UnicodeDecodeError):
            return None
        with self.lock:
            if match not in self.sets and isinstance(match, str) and match.startswith('mode.ranked') and known:
                o = Oracle(LiveSet(match, self.seats), self.url_lifetime, self.clock)
                o.lock, o.upload_base = self.lock, self.base.upload_base
                o.keep_dir, o.keep_prefix = self.keep_dir, f'set{len(self.sets) + 1}-'
                o.first_ttl, o.first_hold_ms = self.first_url_ttl.get(len(self.sets) + 1, (None, 0))
                self.sets[match] = o
            o = self.sets.get(match)
            if o is not None and self.graphql_op(body) == 'game' and not schema_problem(r, GAME_FIELDS):
                o.script.learn(r)
            return o

    def arrive(self, body):
        o = self.set_for(body)
        (o or self.base).arrive(body)

    def graphql(self, body, fault=None):
        o = self.set_for(body)
        return (o or self.base).graphql(body, fault)

    def put(self, target, headers, body, fault=None):
        with self.lock:
            o = next((o for o in self.sets.values() if target in o.urls), self.base)
        return o.put(target, headers, body, fault)

    @property
    def upload_base(self):
        return self.base.upload_base

    @upload_base.setter
    def upload_base(self, value):
        self.base.upload_base = value
        for o in self.sets.values():
            o.upload_base = value

    def new_url(self, *args, **kw):
        return self.base.new_url(*args, **kw)

    def report(self):
        """Sanitized: per set (by number), its games' fields, each seat's statuses in order, its terminal,
        its uploads' sizes, and the failures; no match ID (a digest's head of it), UID, key or URL."""
        with self.lock:
            out = self.base.report()
            out['sets'] = []
            for n, o in enumerate(self.sets.values(), 1):
                r = o.report()
                out['failures'] += [f'set {n}: {f}' for f in r['failures']]
                out['sets'].append({
                    'set': n, 'iso_hash_empty': not o.script.iso_hash, 'counts': r['counts'],
                    # (a digest's head of its match ID, as score_ranked.recording's: sets matched to recordings)
                    'match': hashlib.sha256(o.script.match_id.encode()).hexdigest()[:12],
                    'games': [{'index': g.index, 'tiebreak': g.tiebreak, 'winner': g.winner, 'method': g.method,
                               'lras': g.lras, 'stage': g.stage, 'players': g.players,
                               'reported_by': [s for s in (0, 1) if (s, g.key) in o.games],
                               'uploaded_bytes': {str(s): o.kept[(s, g.key)] for s in (0, 1) if (s, g.key) in o.kept}}
                              for g in o.script.games],
                    'statuses': {str(s): list(o.status_order[s]) for s in (0, 1)},
                    'terminal': {str(s): o.terminal[s] for s in (0, 1) if s in o.terminal},
                    'urls': o.url_record()})
            return out

    def save(self, path, result=None, finished=False):
        with self.lock:
            out = dict(result or self.report(), finished=finished)
            tmp = Path(path).with_suffix('.tmp')
            tmp.write_text(json.dumps(out, indent=1) + '\n', encoding='utf-8')
            os.replace(tmp, path)

    def finish(self, seats=(0, 1), games=None, statuses=True, path=None):
        """report() plus, per set and seat, what its games played ask for and did not come: a report and an
        upload of each game, the statuses of each game played in order, one terminal status."""
        with self.lock:
            found = []
            for n, o in enumerate(self.sets.values(), 1):
                # (the games played ask for a prefix of every status in order, the positions the oracle
                # stored them at: so Oracle.finish holds a normal completion to all of them, another end
                # to those up to its last)
                every, o.script.statuses = o.script.statuses, o.script.played()
                r = o.finish(seats, games, statuses)
                o.script.statuses = every
                found += [f'set {n}: {f}' for f in r['failures']]
            out = self.report()  # (after: a set's finish counts what it found)
            out['failures'] += [f for f in found if f not in out['failures']]
        if path:
            self.save(path, out, finished=True)
        return out


# ---- the server ---------------------------------------------------------------------------------

class BadRequest(Exception):
    pass


def read_request(s):
    """(method, target, {lower-case header: value}, body) of one HTTP/1.1 request, within limits."""
    data = b''
    while b'\r\n\r\n' not in data:
        chunk = s.recv(4096)
        if not chunk:
            raise BadRequest('closed')
        data += chunk
        if len(data) > HEADER_LIMIT:
            raise BadRequest('headers too long')
    head, rest = data.split(b'\r\n\r\n', 1)
    lines = head.decode('latin-1').split('\r\n')
    parts = lines[0].split(' ')
    if len(parts) != 3 or not parts[2].startswith('HTTP/1.'):
        raise BadRequest('request line')
    headers = {}
    for line in lines[1:]:
        k, sep, v = line.partition(':')
        if not sep or k.strip().lower() in headers:
            raise BadRequest('header')
        headers[k.strip().lower()] = v.strip()

    def more(n):
        nonlocal rest
        while len(rest) < n:
            chunk = s.recv(65536)
            if not chunk:
                raise BadRequest('short body')
            rest += chunk
        out, rest = rest[:n], rest[n:]
        return out

    if headers.get('transfer-encoding', '').lower() == 'chunked':
        body = b''
        while True:
            while b'\r\n' not in rest:
                rest += s.recv(4096) or b'\r\n'  # (a closed stream ends the size line, then fails below)
            size, rest = rest.split(b'\r\n', 1)
            n = int(size.split(b';')[0] or b'x', 16)
            if len(body) + n > BODY_LIMIT:
                raise BadRequest('body too long')
            body += more(n + 2)[:n] if n else b''
            if n == 0:
                more(2)
                break
    else:
        n = int(headers.get('content-length', '0') or 0)
        if n > BODY_LIMIT:
            raise BadRequest('body too long')
        body = more(n)
    return parts[0], parts[1], headers, body


REASONS = {200: 'OK', 307: 'Temporary Redirect', 400: 'Bad Request', 403: 'Forbidden', 404: 'Not Found',
           500: 'Internal Server Error'}


def encode_reply(reply, chunked=False):
    head = [f'HTTP/1.1 {reply.status} {REASONS.get(reply.status, "Status")}', f'Content-Type: {reply.ctype}',
            f'Date: {formatdate(usegmt=True)}', 'Connection: close'] + [f'{k}: {v}' for k, v in reply.headers]
    body = reply.body
    if chunked:
        head.append('Transfer-Encoding: chunked')
        half = len(body) // 2
        body = b''.join(b'%x\r\n%s\r\n' % (len(p), p) for p in (body[:half], body[half:]) if p) + b'0\r\n\r\n'
    else:
        head.append(f'Content-Length: {len(body)}')
    return ('\r\n'.join(head) + '\r\n\r\n').encode() + body


class RankedFake:
    """The three services on one TLS port (one certificate for API_HOST, USERS_HOST and UPLOAD_HOST,
    under the run's test root), the oracle behind them, and the faults to inject.
    address: the address clients are given for the fake's names (loopback or private only);
    root_folder: where the test root's key is, to share a run's (tls_front.make_chain).
    refuse_chacha: the storage name (UPLOAD_HOST) refuses ChaCha20-Poly1305 (a handshake failure, as a server
    without it): the Wii's PUT offers only ChaCha first (so_http.c) and falls back to every suite. The API
    and profile names take it either way. Each PUT counts the suite it came over ('put over <cipher>')."""

    def __init__(self, script, folder, faults=None, address='127.0.0.1', port=0, bind=None,
                 url_lifetime=600, root_folder=None, tls_dir=None, chain='ec', first_url_ttl=None,
                 fault_user_agent=None, refuse_chacha=False):
        if not dolphin_copy.local_ipv4(address):
            raise ValueError('the fake hands out an address on this network only')
        self.dir, self.address, self.bind, self.port = Path(folder), address, bind or address, port
        self.tls_dir, self.root_folder, self.chain = Path(tls_dir or self.dir / 'tls'), root_folder, chain
        self.faults = {op: list(kinds) for op, kinds in (faults or {}).items()}
        self.fault_user_agent = fault_user_agent
        self.refuse_chacha = refuse_chacha
        self.oracle = (LiveOracle(script, url_lifetime, keep_dir=self.dir / 'uploads', first_url_ttl=first_url_ttl)
                       if isinstance(script, LiveScript) else Oracle(script, url_lifetime))
        self.stopping = threading.Event()
        self.srv = None

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.stop()

    def start(self):
        self.dir.mkdir(parents=True, exist_ok=True)
        self.point = tls_front.make_chain(self.tls_dir, API_HOST, self.chain, names=(USERS_HOST, UPLOAD_HOST),
                                          root_folder=self.root_folder, quiet=True)
        self.ctx = tls_front.server_context(self.tls_dir)
        # (one context for the three names, AES-GCM first by its preference; the Wii's PUT offers ChaCha only)
        storage = tls_front.server_context(self.tls_dir, ciphers='ECDHE+AESGCM') if self.refuse_chacha else None

        def sni(sock, name, ctx):  # (kept on the connection for check_origin)
            sock.slippwii_sni = name
            if storage and name == UPLOAD_HOST:
                sock.context = storage
        self.ctx.sni_callback = sni
        self.srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.srv.bind((self.bind, self.port))
        self.srv.listen(16)
        self.srv.settimeout(0.2)
        self.port = self.srv.getsockname()[1]
        self.api_url = f'https://{API_HOST}:{self.port}/graphql'
        self.users_url = f'https://{USERS_HOST}:{self.port}/user'
        self.upload_base = f'https://{UPLOAD_HOST}:{self.port}/ranked-replays/'
        self.oracle.upload_base = self.upload_base
        threading.Thread(target=self.accept, daemon=True).start()
        return self

    def stop(self):
        self.stopping.set()
        if self.srv:
            self.srv.close()

    def not_local(self):
        """What the clients are given that leaves the test network ([] when nothing)."""
        urls = (('the API URL', self.api_url), ('the profile URL', self.users_url),
                ('the upload URLs', self.oracle.new_url()))
        return [f'{what}: {p}' for what, url in urls for p in url_not_local(url, self.address)]

    def upload_url_for_test(self):
        return self.oracle.new_url()


    def finish(self, seats=(0, 1), games=None, statuses=True):
        return self.oracle.finish(seats, games, statuses, self.dir / 'oracle.json')

    def faulted(self, headers):
        """Whether this request takes the next fault: every request, or with fault_user_agent only those whose
        User-Agent starts with it (run_sweep.py --ranked-fault: SlippWii/, the Wii's; Slippi Dolphin's never)."""
        return self.fault_user_agent is None or headers.get('user-agent', '').startswith(self.fault_user_agent)

    def next_fault(self, op):
        kinds = self.faults.get(op)
        kind = kinds.pop(0) if kinds else None
        return None if kind in (None, 'ok') else kind

    def accept(self):
        while not self.stopping.is_set():
            try:
                raw, _ = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            threading.Thread(target=self.handle, args=(raw,), daemon=True).start()

    def handle(self, raw):
        """One request, one answer. Nothing about the request is printed (its line holds UIDs and tokens)."""
        try:
            raw.settimeout(10)
            try:
                s = self.ctx.wrap_socket(raw, server_side=True)
            except (OSError, ssl.SSLError):
                self.oracle.count('TLS handshake failed')
                return
            try:
                method, target, headers, body = read_request(s)
            except BadRequest as e:
                if str(e) == 'short body':
                    # (the client closed it mid-body: a Wii's PUT stopped for the next game, made whole again
                    # later to the same URL; cloud storage keeps nothing of a request cut short)
                    self.oracle.count('request cut short')
                    return
                with self.oracle.lock:
                    self.oracle.fail('http', 'a request the fake could not read (its line, headers, length or chunks)')
                s.sendall(encode_reply(Reply(400, b'')))
                return
            except ValueError:
                with self.oracle.lock:
                    self.oracle.fail('http', 'a request the fake could not read (its line, headers, length or chunks)')
                s.sendall(encode_reply(Reply(400, b'')))
                return
            graphql = method == 'POST' and target == '/graphql'
            op = ('profile' if method == 'GET' and re.match(r'/user(-beta)?/', target)
                  else self.oracle.graphql_op(body) if graphql
                  else 'put' if method == 'PUT' and target.startswith('/ranked-replays/')
                  else 'trap' if target.startswith('/redirected') else None)
            self.oracle.note_request(op or 'other', headers)
            if op == 'put':
                self.oracle.count(f'put over {s.cipher()[0]}')
            self.check_origin(op, graphql, headers, getattr(s, 'slippwii_sni', None))
            fault = self.next_fault(op) if op not in (None, 'trap') and self.faulted(headers) else None
            if fault:
                self.oracle.note_fault(op, fault, body if op in ('status', 'game', 'rank') else None,
                                       target if op == 'put' else None)
            if op == 'game' and fault in ('redirect', 'http500', 'http401', 'http403'):
                self.oracle.arrive(body)  # (an attempt, though nothing is stored)
            if op == 'put' and fault in ('redirect', 'http500', 'http401', 'http403'):
                self.oracle.put_not_answered(target, fault)  # (tried, nothing stored: not a URL left unused)
            if fault == 'redirect':
                host = UPLOAD_HOST if op == 'put' else API_HOST
                reply = Reply(307, b'', headers=[('Location', f'https://{host}:{self.port}/redirected')])
            elif fault in ('http500', 'http401', 'http403'):
                reply = Reply(int(fault[4:]), b'')
            elif op == 'profile':
                reply = self.oracle.profile(target, headers, fault)
            elif op in ('status', 'game', 'rank'):
                reply = self.oracle.graphql(body, fault)
            elif method == 'POST' and target == '/graphql':
                reply = self.oracle.graphql(body)  # (records what is wrong with it)
            elif op == 'put':
                reply = self.oracle.put(target, headers, body, fault)
            elif op == 'trap':
                reply = self.oracle.trap()
            else:
                with self.oracle.lock:
                    self.oracle.fail('path', 'a request to a path no Slippi service has')
                reply = Reply(404, b'')
            if fault == 'lost':
                return
            if fault == 'malformed':
                reply.body = reply.body[:max(1, len(reply.body) // 2)] + b'"'  # (cut inside, so it does not parse)
            if fault and fault.startswith('slow:'):
                time.sleep(int(fault[5:]) / 1000)
            if getattr(reply, 'hold_ms', 0):
                time.sleep(reply.hold_ms / 1000)  # (a short-TTL fixture's URL, late in the gap: parse_first_url_ttl)
            data = encode_reply(reply, chunked=fault == 'chunked')
            if fault == 'fragmented':
                for i in range(0, len(data), 7):
                    s.sendall(data[i:i + 7])
                    time.sleep(0.0005)
            else:
                s.sendall(data)
        except (OSError, ssl.SSLError):
            pass
        except Exception as e:  # noqa: BLE001  (never a traceback: it could hold a payload)
            with self.oracle.lock:
                self.oracle.fail('fake', f'the fake failed on a request ({type(e).__name__})')
        finally:
            raw.close()
            self.oracle.save(self.dir / 'oracle.json')

    def check_origin(self, op, graphql, headers, sni):
        """Each service under its own name: the TLS name (SNI) and Host the client used must be the
        service's (API_HOST for GraphQL, USERS_HOST for the profile, UPLOAD_HOST for an upload), and
        a GraphQL POST is JSON (ureq's send_json sets Content-Type: application/json)."""
        host = API_HOST if graphql else {'profile': USERS_HOST, 'put': UPLOAD_HOST}.get(op)
        with self.oracle.lock:
            if host and (headers.get('host') not in (host, f'{host}:{self.port}') or sni != host):
                self.oracle.fail('host', f'a request for the {"API" if graphql else op} under another name (Host or TLS name)')
            if graphql and headers.get('content-type', '').split(';')[0].strip() != 'application/json':
                self.oracle.fail('content type', 'a GraphQL POST without Content-Type: application/json')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0],
                                 epilog=__doc__[__doc__.index('Faults'):], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dir', required=True, type=Path, help='the run folder (certificates in DIR/tls-ranked, results in DIR/oracle.json)')
    ap.add_argument('--script', required=True, type=Path, help='the set script (load_script)')
    ap.add_argument('--address', default='127.0.0.1', help='the address the clients reach the fake at (on this network)')
    ap.add_argument('--bind', help='the address to listen on (default --address)')
    ap.add_argument('--listen', type=int, default=8444)
    ap.add_argument('--root-dir', type=Path, help='the folder of the run\'s test root (default DIR/tls, as tls_front.py makes it)')
    ap.add_argument('--url-lifetime', type=int, default=600, help='seconds an uploadUrl is valid')
    ap.add_argument('--fault', action='append', default=[], metavar='OP=KIND')
    ap.add_argument('--chain', default='ec', choices=['rsa', 'ec'], help='the certificate chain\'s shape (tls_front.py)')
    args = ap.parse_args()
    faults = {}
    for f in args.fault:
        op, _, kind = f.partition('=')
        faults.setdefault(op, []).append(kind)
    fake = RankedFake(load_script(args.script), args.dir, faults, args.address, args.listen, args.bind,
                      args.url_lifetime, args.root_dir or args.dir / 'tls', args.dir / 'tls-ranked', args.chain)
    with fake:
        problems = fake.not_local()
        if problems:
            sys.exit('ranked_fake: refusing, not local only: ' + '; '.join(problems))
        print(f'test_tls_root={fake.point}', flush=True)
        print(f'ranked_fake: listening on TCP {fake.port} (API, profile and upload); Ctrl-C ends the set', flush=True)
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            pass
    result = fake.finish()
    print(f'ranked_fake: {len(result["failures"])} failures; counts {result["counts"]}; user agents {result["user_agent"]}')
    for f in result['failures']:
        print(f'  {f}')


if __name__ == '__main__':
    main()

"""Scores a Ranked run of the harness (tools/sweep/run_sweep.py --ranked-local; tests only): each game
in the order played, by its set, game index and tiebreak index, against the end its plan scripted.

    python tools/sweep/score_ranked.py RUN_DIR        (writes RUN_DIR/ranked.json, prints the section)
    python tools/sweep/score_ranked.py RUN_DIR --against BASELINE_RUN_DIR
                                                      (--ranked-pc-quits: the Wii's set against Slippi Dolphin's)

What a game is held to:
- The Wii's own recording (its replay stream, mirrored: wii-replays): the game and tiebreak index in its
  Game Start are the plan's, its match is its set's (one per set, another for the next set), and the
  winner Slippi's rules give it (slippi-ssbm-asm Online Scene main.asm SinglesDetermineWinner: a game
  ended on stocks is won by the one left, both out is a tie; on the timer the stocks, then the lower
  percent; else a tie) is the scripted one, on stocks for a decisive game and on the timer for a tie.
- Slippi Dolphin's recording of the same game (dolphin-replays): the same winner. (Frame by frame the two
  are compared by run_sweep.py's report, as in every run.)
- What the fake Slippi services received from the Wii (ranked_fake.py's live record, RUN/ranked-fake):
  a report of the game whose winner, end method, stage and port order agree with the recording; its
  upload, whose raw events (decoded from the gzip and UBJSON wrapper: the fake keeps them) are the
  recording's byte for byte; the set's statuses in order (connecting, game_setup_N and game_start_N for
  each game but a tiebreak, then normal_completion); and the fake's own failures.
- When each of the Wii's uploads ended (upload_timing): in the gap after its game (before the next play's start
  in the Wii's log), later, or not at all, and how: refused as expired (the fake's 400 ExpiredToken), lost to a
  short-TTL fixture (run_sweep.py --ranked-url-ttl: counted, never a problem); none may end in play (between a
  play's start and its report: a problem); the waits of a Ranked search for the last set's uploads, as the kernel
  logs them; and, from the fake's clock, whether it would have missed a URL that lived HYPOTHETICAL_TTL_S
  (or the fixture's TTL): the age of its URL at the PUT's end.
- Slippi's match quality rule (quality()): each game, which side's rule ended it (the Wii's log; each Slippi
  Dolphin's, the --baseline stand-in's too), at what frame, the reasons 1 the Wii was told, the debt as the Wii
  logged it and as the relay's passes give it for the PC players (match_quality.py). Such a game is held to
  that end, not its script: its set ends there, with poor_performance from the Wii only on its own verdict
  and an abnormal completion, and the bots' next game is a new set's first (as_played). What the Wii reported
  of it is shown beside Slippi Dolphin's own report, not judged.
- Faults injected into the Wii's requests (run_sweep.py --ranked-fault; RUN/ranked-fault.json and the fake's
  faults_injected): each held to what it legitimately causes (FAULT_RULES): a status refused and not stored
  (one attempt), a game report given up only after five failed attempts, a replay not uploaded, a rank answer
  missing, Ranked off for the boot only after a denial (401 or 403; the run then ends at the next search). Each
  consequence accepted is counted; a fault requested that never fired, Ranked turned off with no denial to explain
  it, or a search after a denial are problems. Everything else the
  fake flags (a redirect followed, a PUT to a refused report's URL, a report sent again after a clean answer,
  a sixth attempt) stays a problem, as do a hang, a crash, a desync and an upload in play.
- The PC's quit (run_sweep.py --ranked-pc-quits; RUN/ranked-pc-quit.json): the PC's Slippi Dolphin killed in a
  game's play or its GameSetup, the run ended once the remaining side searched again. The plan is judged up to the
  quit; the quit's set is held to what Slippi's code sends from the remaining seat (QUIT_RULES), on a Wii run from
  the fake's record, on a --baseline run from the stand-in's log; --against sets a Wii run's beside its baseline's.
- Slippi Dolphin's reports are marked unverified: its copy's API names are patched to names that never
  resolve and its client trusts only the real roots, so they cannot reach the fake (docs/RANKED_PLAN.md:
  the host oracle covers the requests themselves).

The Wii is port 2 in these runs (the fake matchmaking server's --order puts Slippi Dolphin first, as the
host). Nothing here prints an account, a match ID or a path of this PC.
"""
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import slp_compare  # noqa: E402

GS_MATCH_ID, GS_GAME, GS_TIEBREAK = 0x2BE, 0x2F1, 0x2F5  # Game Start (SendGameInfo.asm), from the 0x36 command byte
METHOD_TIME, METHOD_GAME, METHOD_LRAS = 1, 2, 7
STAGE_NAMES = {2: 'Fountain of Dreams', 3: 'Pokemon Stadium', 8: "Yoshi's Story", 28: 'Dream Land', 31: 'Battlefield',
               32: 'Final Destination'}
WII = 1  # the Wii's port index
SCRIPTED_WINNER = {'W': WII, 'L': 1 - WII, 'T': -1, 'G': 1 - WII, 'H': WII, 'B': -1}
# Ranked's ledge grab limit (run_sweep.py --ranked-sets G, H, B: a tie's game, idle to the timer, the Wii's player,
# the PC's or both over the limit at its end, the count set by both bots, not earned: autoplay.c ledge_over). Slippi's
# rule (SinglesDetermineWinner, VSSceneDecide_Ranked; docs/RANKED_PLAN.md "Scoring"): a game the timer ended (method 1)
# is lost by the sole player over 45 grabs; else stocks, then the lower percent; else a tie. The recording keeps no
# ledge count: its own winner by stocks and percent is a tie; the reports (the fake's, each Slippi Dolphin's log)
# carry the rule's winner. What each counts as in the set:
LEDGE_GAMES = 'GHB'
CREDIT = {'W': 'W', 'L': 'L', 'T': 'T', 'G': 'L', 'H': 'W', 'B': 'T'}  # (run_sweep.RANKED_CREDIT)
# upload_timing's "would have missed at a TTL of": the run's short TTL (ranked-url-ttl.json), else this
HYPOTHETICAL_TTL_S = 120
LINE = re.compile(r'^(\d+\.\d+) (.*)$')
UPLOAD_LINE = re.compile(r"ranked: game (\d+)\.(\d+)'s replay (uploaded|not uploaded|stopped for the next game)"
                         r"(?:, again later)? \((-?\d+)\)")
SEARCH_WAIT_LINE = re.compile(r"ranked: the search waited (\d+) ms for the last set's uploads")
REPORT_LINE = re.compile(r'ranked: game report (\d+)\.(\d+): sent')
# the game's end as the kernel took it (so_exi.c, the BD command): the play is over whatever becomes of its report
GAME_END_LINE = re.compile(r'exi: Ranked: game (\d+) \(tiebreak (\d+)\), method -?\d+: its report queued')
# What a fault injected into the Wii's answers (run_sweep.py --ranked-fault) legitimately causes, by the
# Wii's code, which follows Slippi Dolphin's queue (docs/RANKED_ARCH.md): one attempt at a status (STATUS_MS),
# logged and dropped when it fails; a game report up to SO_RKJ_GAME_ATTEMPTS attempts of GAME_MS each, the same
# payload resent after any answer but a clean success (so_rkj_retry_ms), between games only, then given up
# (its slot failed, its replay not uploaded) and the set goes on; only a denial (HTTP 401 or 403: so_rkj_outcome
# DENIED) turns Ranked off until a restart (so_rkj_admit: "Ranked is off until SlippWii restarts"), and the
# denied set's later reports are not sent; one PUT, never resent (so_rup_upload).
# Slippi Dolphin's reporter (slippi-rust-extensions game-reporter queue.rs, pinned 934f373d:
# try_send_next_report, process_reports) resends a game report on any error or success false, up to 5
# attempts 100/200/300/400 ms apart; a status is one attempt, logged and dropped (report_match_status); an
# upload one PUT (try_upload_replay_data); no uploadUrl, no PUT. The fake allows either: a resend after an
# answer that was not clean, at most 5; a resend after a clean one is its 'duplicate' failure.
STATUS_MS, GAME_MS = 5000, 5000  # so_ranked_job.c: one status attempt's time, one game report attempt's
GAME_ATTEMPTS = 5  # so_ranked_job.h SO_RKJ_GAME_ATTEMPTS (queue.rs: five)
DENIALS = ('http401', 'http403')
FAULT_RULES = {
    # kind: (stored by the fake, what the Wii makes of a status or game report so answered)
    'http500': (False, 'failed'), 'redirect': (False, 'failed (never followed)'), 'errors': (False, 'failed'),
    'false': (False, 'failed (its uploadUrl never used)'),
    'lost': (True, 'failed (delivery unknown)'), 'malformed': (True, 'failed (delivery unknown)'),
    'errors_with_data': (True, 'failed (errors win)'),
    'http401': (False, 'failed: denied, Ranked off until a restart'),
    'http403': (False, 'failed: denied, Ranked off until a restart'),
    'fragmented': (True, 'sent'), 'chunked': (True, 'sent'), 'empty_errors': (True, 'sent'),
    'no_url': (True, 'sent, no upload'), 'expired': (True, 'sent, its upload refused or not sent'),
    'null_change': (True, 'sent'), 'missing_field': (True, 'sent'),
}


def wii_fails(op, kind):
    """Whether a fault on op fails the Wii's attempt at a status or game report: 'yes', 'no', or 'maybe' (a slow
    answer within 1.5 s of the attempt's time: the TLS handshake's share decides). A failed status is dropped; a
    failed game report is tried again, up to GAME_ATTEMPTS; a denial ends that set's reports and Ranked."""
    if op not in ('status', 'game'):
        return 'no'  # (a rank lookup's answer or a PUT's: no slot)
    if kind.startswith('slow:'):
        ms, limit = int(kind[5:]), STATUS_MS if op == 'status' else GAME_MS
        return 'yes' if ms >= limit else 'maybe' if ms >= limit - 1500 else 'no'
    return 'yes' if FAULT_RULES.get(kind, (True, 'sent'))[1].startswith('failed') else 'no'


def fault_effects(d, oracle):
    """The faults of a --ranked-fault run (None for another run): what was requested and injected, and what each
    excuses, keyed by the fake's set number: statuses not stored {set: {status}}, game reports not stored and
    uploads lost {(set, index, tiebreak)} (a report counted per game: lost only once GAME_ATTEMPTS attempts at it
    failed, none of them stored, or after a denial), and the set denied (from that fault on, nothing more of it
    is sent)."""
    path = d / 'ranked-fault.json'
    if not path.exists():
        return None
    run = json.loads(path.read_text())
    injected = (oracle or {}).get('faults_injected', [])
    fx = {'requested': run['requested'], 'injected': injected, 'ended_early': run.get('ended_early'),
          'statuses': {}, 'reports': set(), 'uploads': set(), 'accepted': [], 'denied': None}
    tries = {}  # (set, index, tiebreak): [attempts failed, any stored]
    for f in injected:
        op, kind, n = f['op'], f['kind'], f.get('set')
        stored = kind.startswith('slow:') or FAULT_RULES.get(kind, (True,))[0]
        if kind in DENIALS and op in ('status', 'game') and fx['denied'] is None:
            fx['denied'] = n
        if op == 'status' and not stored and 'status' in f:
            fx['statuses'].setdefault(n, set()).add(f['status'])
        elif op == 'game' and 'index' in f:
            key = (n, f['index'], f['tiebreak'])
            t = tries.setdefault(key, [0, False])
            t[0] += wii_fails(op, kind) != 'no'
            t[1] |= stored
            if kind in DENIALS or (t[0] >= GAME_ATTEMPTS and not t[1]):
                fx['reports'].add(key)
            if kind in DENIALS or t[0] >= GAME_ATTEMPTS or wii_fails(op, kind) == 'maybe' or kind in ('no_url', 'expired'):
                fx['uploads'].add(key)
        elif op == 'put' and 'index' in f:
            fx['uploads'].add((n, f['index'], f['tiebreak']))
    return fx


def denied_set(fx, n):
    """Whether the fake's set n is the one a denial cut short: what it lacks after the denial is never sent."""
    return fx is not None and fx['denied'] is not None and n == fx['denied']


def judge_faults(fx, plan, played, oracle, problems):
    """The run's faults against the Wii's Ranked switch: a denial (HTTP 401 or 403 to a status or game report)
    turns Ranked off (the next search refused: run_sweep.py ended the run there), and nothing else does: a failed
    status or a game report given up leaves Ranked on. Returns the plan to judge: up to the last set played when
    the run ended so."""
    plan_no = {st.get('set'): i + 1 for i, st in enumerate((oracle or {}).get('sets', [])) if st.get('set')}
    last = plan[min(len(played), len(plan)) - 1][4] if played and plan else 0
    denials = [plan_no.get(f.get('set'), f.get('set')) or 0 for f in fx['injected']
               if f['kind'] in DENIALS and f['op'] in ('status', 'game')]
    if fx['ended_early']:
        if not any(s <= last for s in denials):
            problems.append(f'the Wii turned Ranked off after {len(played)} games with no denial (only a 401 or 403 '
                            f'does: so_rkj_admit) ({fx["ended_early"]["line"]})')
        plan = [p for p in plan if p[4] <= last]
    later = [s for s in denials if s and s < last]
    if later:
        problems.append(f'set {later[0]}: a report or status denied (401 or 403), and Ranked searched again '
                        f'(so_rkj_admit turns it off until a restart)')
    fired = {}
    for f in fx['injected']:
        fired[f['op']] = fired.get(f['op'], 0) + 1
    for op, kinds in fx['requested'].items():
        want = sum(k != 'ok' for k in kinds)
        if fired.get(op, 0) < want:
            line = f'{want - fired.get(op, 0)} of the {want} {op} faults requested never fired'
            if fx['ended_early']:
                fx['accepted'].append(line + ' (the run ended when a denial turned Ranked off)')
            else:
                problems.append(line)
    return plan


# What the remaining seat sends of the set when its opponent vanishes (run_sweep.py --ranked-pc-quits), by Slippi's
# code (docs/RANKED_PLAN.md section 3, read from Ishiiruka 3.7.0 and slippi-ssbm-asm; Setup is Scenes/Ranked/GameSetup.c):
# - in GameSetup: its status game_setup_G was sent at the scene's load (Setup minor_load), then InputsThink, once not
#   isConnected, sends REPORT_SET_COMPLETE with end_mode 1 (EXI handleCompleteSet: abnormal_completion) and shows the
#   disconnect. A killed peer is silent: SlippiNetplay.cpp sets no ENet timeout (ENet's own, 5 to 30 s, drops it), and
#   HandleOpponentStep's own wait (the step's timer, grace and wait) ends in TerminateConnection (CLEANUP_CONNECTION):
#   either way isConnected goes false and InputsThink sends the same abnormal completion (slippi-ssbm-c
#   Scenes/Ranked/GameSetup.c, read 2026-12-16). Game G is never played, so never reported (no BD), and no
#   game_start_G.
# - in play: game_start_G was sent at the play's start (InitOnlinePlay.asm); the game ends on the disconnect (or plays
#   on, Slippi's own case: score_ranked.played_on) and is reported like every played game (EXI handleReportGame: one
#   BD a game, an interrupted one too: end method 7, winner -3 when the disconnect is displayed); then
#   VSSceneDecide_Ranked, disconnected, ends the set abnormally (FN_ReportSetCompletion: abnormal_completion). A
#   second abnormal can come from GamePrepSceneDecide: the fake holds a seat to one terminal.
# The winner and end method of game G are shown beside Slippi Dolphin's, not judged: they depend on where in the game
# the kill landed. Slippi Dolphin logs no connecting (the matchmaking's) and not its completion's mode.
# Slippi Dolphin 3.7.0 itself, in the Wii's seat (run 20261216-114404, a quit in set 1 game 2's setup): game_setup_1,
# game_start_1, game 1's report, game_setup_2, then "Reporting set completion" twice, 0.8 s apart, about 8 s after the
# kill. That record is the truth the stand-in is held to: its completion once or twice. The Wii sends the second as
# the same terminal and its set takes it as a repeat (so_ranked.c terminal: SO_RANKED_DUP, nothing sent), so the fake
# sees one abnormal_completion from it (it holds a seat to one terminal); --against counts the stand-in's two as one.
QUIT_RULES = 'docs/RANKED_PLAN.md section 3; GameSetup.c InputsThink, VSSceneDecide_Ranked, EXI handleReportGame'


def one_completion(statuses):
    """A stand-in's statuses with a repeated last completion counted once (Slippi Dolphin 3.7.0 logs two)."""
    out = list(statuses)
    while len(out) > 1 and out[-1] == out[-2] == 'completion':
        out.pop()
    return out


# The Wii's player leaving mid-set (run_sweep.py --ranked-wii-exits), the mirror of the PC's quit, by Slippi's code:
# - the leaving side: Slippi Dolphin's ~CEXISlippi (Ishiiruka 3.7.0, 07b2d287, EXI_DeviceSlippi.cpp:230-239), at the
#   emulation's stop, reports abandoned once, synchronously (slippi-rust-extensions 934f373d ffi exi.rs
#   slprs_exi_device_report_match_status, background false: game-reporter lib.rs report_match_status, one attempt),
#   while the matchmaking result is a mode.ranked match (after 0xBA cleanup it is not), logging "Exit during
#   in-progress ranked game". Nothing else follows: the device is destroyed. The Wii's kernel does the same at its
#   active exit (so_client_stop: so_exi_ranked_stop, so_ranked_on_exit: abandoned once while the set is live,
#   unterminated and not cleaned up; so_rkj_stop: abandoned only, within STOP_MS of the exit's 500 ms; the peer
#   disconnected): the set's statuses up to the exit, then abandoned; no game report or upload after the request
#   (the game in play is never reported: no BD; the set's earlier replays go between games when
#   there is time, else after the set: one not yet uploaded is lost with the exit, counted, not a problem).
# - the Wii back at the Homebrew Channel within run_sweep.wait_hbc's 2 minutes of the request.
# - the PC Dolphin that remains ends the set as against a PC that left (QUIT_RULES), and the same as in the --baseline
#   run's (--against: the stand-in closed by its window, not killed).
EXIT_RULES = ('Ishiiruka 3.7.0 EXI_DeviceSlippi.cpp ~CEXISlippi; game-reporter lib.rs report_match_status; '
              'so_client_stop, so_ranked_on_exit')
BACK_S = 120  # run_sweep.wait_hbc
EXIT_LINE = 'exit: the PC asked to go back to the Homebrew Channel'
AFTER_EXIT = re.compile(r"ranked: (?:game report \d+\.\d+: sent|(?!abandoned )\w+ \d+\.\d+: sent|game \d+\.\d+'s replay uploaded)")


def pc_quit(d):
    """The run's quit record: the PC's (--ranked-pc-quits) or the Wii's exit (--ranked-wii-exits, leaver 'wii')."""
    for name in ('ranked-pc-quit.json', 'ranked-wii-exit.json'):
        if (d / name).exists():
            return json.loads((d / name).read_text())
    return None


def quit_expected(plan, q):
    """The remaining seat's statuses and reported games (index, tiebreak) of the quit's set, by QUIT_RULES."""
    before = [(p[5], p[6]) for p in plan[:q['play']] if p[4] == q['set']]
    if q['when'] == 'play':
        games = before + [(q['game'], 0)]
        return {'statuses': expected_statuses(games)[:-1] + ['abnormal_completion'], 'reports': games}
    return {'statuses': expected_statuses(before)[:-1] + [f'game_setup_{q["game"]}', 'abnormal_completion'],
            'reports': before}


def standin_set(d, set_no, name='opponent-online.log'):
    """The stand-in's (a --baseline run's Wii seat) statuses and game reports of its set_no-th match that reached
    GameSetup (a match dropped at the CSS logs none), from its log (name: dolphin-online.log for the PC Dolphin's).
    Its abandonment at its close is logged as "Exit during in-progress ranked game" (~CEXISlippi): 'abandoned'."""
    log = d / name
    sets = []
    for line in (log.read_text(encoding='utf-8', errors='replace').splitlines() if log.exists() else ()):
        if 'Match ID:' in line:
            sets.append({'statuses': [], 'reports': []})
        elif sets:
            m = re.search(r'Reporting match status update: \S+, Status: (\w+)', line)
            r = DOLPHIN_REPORT_LINE.search(line)
            if m:
                sets[-1]['statuses'].append(m.group(1))
            elif 'Reporting set completion' in line:
                sets[-1]['statuses'].append('completion')
            elif 'Exit during in-progress ranked game' in line:
                sets[-1]['statuses'].append('abandoned')
            elif r:
                sets[-1]['reports'].append([int(r.group(2)), int(r.group(3)), int(r.group(4)), int(r.group(6))])
    sets = [s for s in sets if s['statuses']]
    return sets[set_no - 1] if set_no <= len(sets) else {'statuses': [], 'reports': []}


def judge_quit(d, oracle, plan, q, problems):
    """The quit's set as the remaining seat sent it, against QUIT_RULES: {quit, expected, record}."""
    if q.get('leaver') == 'wii':
        return judge_exit(d, oracle, plan, q, problems)
    want = quit_expected(plan, q)
    if oracle is not None:  # (the Wii's seat: what the fake took)
        sets = oracle.get('sets', [])
        st = sets[q['set'] - 1] if q['set'] <= len(sets) else {'statuses': {}, 'games': []}
        record = {'statuses': st['statuses'].get(str(WII), []),
                  'reports': [[g['index'], g['tiebreak'], g['winner'], g['method']] for g in st['games']
                              if WII in g['reported_by']]}
        who, want_statuses = 'the Wii', want['statuses']
    else:  # (the stand-in, Slippi Dolphin in the Wii's seat: its log)
        record = standin_set(d, q['set'])
        who = 'the stand-in (Slippi Dolphin)'
        want_statuses = [s for s in want['statuses'] if s != 'connecting'][:-1] + ['completion']
    label = f'the PC\'s quit in set {q["set"]} game {q["game"]}\'s {q["when"]}'
    if q.get('late'):  # (the harness's, not the remaining side's: what it then sent is no answer to this quit)
        problems.append(f'{label}: the harness killed the PC Dolphin too late (game {q["game"]} already '
                        f'{"over" if q["when"] == "play" else "started"}): not the quit asked')
    elif not q.get('killed'):
        problems.append(f'{label} never came (its trigger never showed in the PC Dolphin\'s log)')
    elif not q.get('recovered'):
        problems.append(f'{label}: {q.get("remaining", "the remaining side")} did not search Ranked again')
    elif (record['statuses'] if oracle is not None else one_completion(record['statuses'])) != want_statuses:
        problems.append(f'{label}: {who} sent the statuses {", ".join(record["statuses"]) or "none"}; Slippi\'s code '
                        f'sends {", ".join(want_statuses)} ({QUIT_RULES})')
    got = [tuple(r[:2]) for r in record['reports']]
    if q.get('killed') and sorted(got) != sorted(want['reports']):
        problems.append(f'{label}: {who} reported the games {got or "none"}; Slippi\'s code reports {want["reports"]}')
    return {'quit': q, 'expected': want, 'record': record}


def judge_exit(d, oracle, plan, q, problems):
    """--ranked-wii-exits: the leaving side's set against EXIT_RULES (the Wii's from the fake and its log, the
    stand-in's from its log), and the PC Dolphin's, which remains, against QUIT_RULES: {quit, expected, record,
    opponent: {expected, record}}."""
    before = [(p[5], p[6]) for p in plan[:q['play']] if p[4] == q['set']]
    pc_want = quit_expected(plan, q)
    want = {'statuses': pc_want['statuses'][:-1] + ['abandoned'], 'reports': before}
    label = f'the Wii player\'s exit in set {q["set"]} game {q["game"]}\'s {q["when"]}'
    if oracle is not None:
        sets = oracle.get('sets', [])
        st = sets[q['set'] - 1] if q['set'] <= len(sets) else {'statuses': {}, 'games': []}
        record = {'statuses': st['statuses'].get(str(WII), []),
                  'reports': [[g['index'], g['tiebreak'], g['winner'], g['method']] for g in st['games']
                              if WII in g['reported_by']]}
        who, want_statuses = 'the Wii', want['statuses']
    else:
        record = standin_set(d, q['set'])
        who, want_statuses = 'the stand-in (Slippi Dolphin)', [s for s in want['statuses'] if s != 'connecting']
    log = d / 'wii.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    at = next((i for i, l in enumerate(lines) if EXIT_LINE in l), None)
    after = [l for l in lines[at:] if AFTER_EXIT.search(l)] if at is not None else []
    if q.get('late'):
        problems.append(f'{label}: the exit came too late (game {q["game"]} already '
                        f'{"over" if q["when"] == "play" else "started"}): not the exit asked')
    elif not q.get('killed'):
        problems.append(f'{label} never came (its trigger never showed in the logs)')
    else:
        if record['statuses'] != want_statuses:
            problems.append(f'{label}: {who} sent the statuses {", ".join(record["statuses"]) or "none"}; Slippi Dolphin '
                            f'sends {", ".join(want_statuses)} ({EXIT_RULES})')
        if sorted(tuple(r[:2]) for r in record['reports']) != sorted(before):
            problems.append(f'{label}: {who} reported the games {[tuple(r[:2]) for r in record["reports"]] or "none"}; '
                            f'expected {before} (none after the exit)')
        if oracle is not None and at is None:
            problems.append(f'{label}: the Wii\'s log never shows the exit request ("{EXIT_LINE}")')
        problems += [f'{label}: after the exit request the Wii sent: {l.strip()}' for l in after]
        if q.get('forced'):
            problems.append(f'{label}: the stand-in did not close by its window in time: killed (no abandonment of its own)')
        if oracle is not None and (q.get('back_s') is None or q['back_s'] > BACK_S):
            problems.append(f'{label}: the Wii was not back at the Homebrew Channel within {BACK_S} s of the request '
                            f'({q.get("back_s")})')
        if not q.get('recovered'):
            problems.append(f'{label}: the PC Dolphin did not search Ranked again')
    opp = standin_set(d, q['set'], 'dolphin-online.log')
    opp_want = {'statuses': [s for s in pc_want['statuses'] if s != 'connecting'][:-1] + ['completion'],
                'reports': pc_want['reports']}
    if q.get('killed') and not q.get('late'):
        if one_completion(opp['statuses']) != opp_want['statuses']:
            problems.append(f'{label}: the PC Dolphin sent the statuses {", ".join(opp["statuses"]) or "none"}; against a '
                            f'PC that left it sends {", ".join(opp_want["statuses"])} ({QUIT_RULES})')
        if sorted(tuple(r[:2]) for r in opp['reports']) != sorted(opp_want['reports']):
            problems.append(f'{label}: the PC Dolphin reported the games {[tuple(r[:2]) for r in opp["reports"]] or "none"}; '
                            f'against a PC that left it reports {opp_want["reports"]}')
    return {'quit': q, 'expected': want, 'record': record, 'opponent': {'expected': opp_want, 'record': opp}}


def against(wii, base):
    """A Wii run's quit set beside its --baseline run's (the same quit): the differences, as problems."""
    a, b = wii.get('pc_quit'), base.get('pc_quit')
    if not a or not b:
        return ['--against: a run without --ranked-pc-quits']
    qa, qb = a['quit'], b['quit']
    if (qa['set'], qa['game'], qa['when'], qa.get('leaver', 'pc')) != (qb['set'], qb['game'], qb['when'],
                                                                       qb.get('leaver', 'pc')):
        return ['--against: the two runs\' quits differ']
    if qa.get('leaver') == 'wii':  # (the leaving sides, then the PC Dolphin that remains in each)
        out = []
        norm = [s for s in a['record']['statuses'] if s != 'connecting']
        if norm != b['record']['statuses']:
            out.append(f'the Wii, leaving, sent {", ".join(norm)} (connecting left out); Slippi Dolphin leaving the same '
                       f'seat sent {", ".join(b["record"]["statuses"])}')
        oa, ob = a['opponent']['record'], b['opponent']['record']
        if one_completion(oa['statuses']) != one_completion(ob['statuses']):
            out.append(f'the PC Dolphin sent {", ".join(oa["statuses"])} against the Wii leaving; '
                       f'{", ".join(ob["statuses"])} against Slippi Dolphin leaving')
        if sorted(tuple(r[:2]) for r in oa['reports']) != sorted(tuple(r[:2]) for r in ob['reports']):
            out.append(f'the PC Dolphin reported the games {[r[:2] for r in oa["reports"]]} against the Wii leaving; '
                       f'{[r[:2] for r in ob["reports"]]} against Slippi Dolphin leaving')
        return out
    norm = [('completion' if s.endswith('_completion') else s) for s in a['record']['statuses'] if s != 'connecting']
    out = []
    if norm != one_completion(b['record']['statuses']):
        out.append(f'the Wii sent {", ".join(norm)} (connecting left out, its terminal as "completion"); Slippi Dolphin '
                   f'in the same seat sent {", ".join(b["record"]["statuses"])}')
    if sorted(tuple(r[:2]) for r in a['record']['reports']) != sorted(tuple(r[:2]) for r in b['record']['reports']):
        out.append(f'the Wii reported the games {[r[:2] for r in a["record"]["reports"]]}; Slippi Dolphin '
                   f'{[r[:2] for r in b["record"]["reports"]]}')
    return out


UNVERIFIED = ("Slippi Dolphin's reports: unverified (its copy's API names are patched to names that never resolve, "
              'and it trusts only the real roots: they cannot reach the fake)')
# Slippi's match quality rule ending a match (quality()): the Wii's own verdict and debt (so_exi.c), the reason
# it was told (so_netplay.c: an address in the line, never printed), Slippi Dolphin's verdict and its game
# reports (EXI_DeviceSlippi.cpp handleMatchQuality, handleReportGame; its SLIPPI_ONLINE log: dolphin_copy.py)
WII_PLAY_LINES = ('exi: this game rolls back from frame', 'exi: this game waits for inputs')
WII_VERDICT_LINE = re.compile(r'quality: frame (-?\d+): Ranked: the match ends for poor connection quality')
WII_DEBT_LINE = re.compile(r'quality: frame (-?\d+): debt \+(-?\d+) to (-?\d+) ')
WII_REASON_1 = re.compile(r'np: \S+ disconnected \(reason 1\)')
DOLPHIN_VERDICT_LINE = re.compile(r'Match terminated due to poor performance on frame (-?\d+)')
RELAY_DISCONNECT_LINE = re.compile(r'relay: disconnect (A->B|B->A) data (\d+) \(seq (\d+)\)')
DOLPHIN_REPORT_LINE = re.compile(r'Frames: (-?\d+), GameIdx: (\d+), TiebreakIdx: (\d+), WinnerIdx: (-?\d+), StageId: '
                                 r'(\d+), GameEndMethod: (\d+)')


def raw_of(slp):
    """The raw events of a .slp (0x35 to 0x39), or None."""
    d = Path(slp).read_bytes()
    i = d.find(b'raw[$U#l')
    if i < 0:
        return None
    n = struct.unpack('>I', d[i + 8:i + 12])[0]
    raw = d[i + 12:i + 12 + n] if n else d[i + 12:]  # (0: a recording not closed, as slp_compare reads it)
    return raw if raw[:1] == b'\x35' else None


def winner_of(method, stocks, percent):
    """SinglesDetermineWinner for ports 0 and 1: the winner's index, or -1 (a tie)."""
    if method == METHOD_GAME:
        alive = [p for p in (0, 1) if stocks[p] > 0]
        return alive[0] if len(alive) == 1 else -1
    if method == METHOD_TIME:
        if stocks[0] != stocks[1]:
            return 0 if stocks[0] > stocks[1] else 1
        if int(percent[0]) != int(percent[1]):
            return 0 if int(percent[0]) < int(percent[1]) else 1
    return -1


def report_winner(rec, opponent_left):
    """The winner the Wii's report of a game should carry, from its recording. As the recording's own winner
    (SinglesDetermineWinner), but -3 for a game its opponent left: Slippi's code (the same in Slippi Dolphin)
    writes -3 over the winner once its DISCONNECTED was shown (slippi-ssbm-asm Online/Core/InitOnlinePlay.asm,
    "Change winner idx to -3 if disconnect detected"), and ends that game by LRAS in the leaver's name. The
    recording holds no sign of the disconnect: its end is method 7 (LRAS), the initiator the opponent's port,
    and the Wii's log saw its opponent go (opponent_left)."""
    if opponent_left and rec['method'] == METHOD_LRAS and rec['lras'] == 1 - WII:
        return -3
    return rec['winner']


def recording(slp):
    """What a recording shows: its set's match (a digest's head: equal or not, never the ID), game and
    tiebreak index, stage, end method, LRAS initiator, each port's last stocks and percent, the winner."""
    events = slp_compare.read_events(slp)
    start = next((p for c, p in events if c == 0x36), None)
    end = next((p for c, p in reversed(events) if c == 0x39), None)
    last = {}
    for c, p in events:
        if c == 0x38 and p[6] == 0:  # (post-frame, the leader: an Ice Climber's partner aside)
            frame = struct.unpack('>i', p[1:5])[0]
            if p[5] not in last or frame >= last[p[5]][0]:
                last[p[5]] = (frame, p[0x21], struct.unpack('>f', p[0x16:0x1A])[0])
    out = {'game': None, 'tiebreak': None, 'match': None, 'stage': None, 'method': None, 'lras': None}
    if start is not None and len(start) >= GS_TIEBREAK + 4:
        out['match'] = hashlib.sha256(bytes(start[GS_MATCH_ID:GS_MATCH_ID + 51]).rstrip(b'\0')).hexdigest()[:12]
        out['game'] = struct.unpack('>I', start[GS_GAME:GS_GAME + 4])[0]
        out['tiebreak'] = struct.unpack('>I', start[GS_TIEBREAK:GS_TIEBREAK + 4])[0]
    if start is not None:
        out['stage'] = struct.unpack('>H', start[0x13:0x15])[0]
    if end is not None and len(end) >= 3:
        out['method'], out['lras'] = end[1], struct.unpack('>b', end[2:3])[0]
    stocks = [last.get(p, (0, 0, 0.0))[1] for p in (0, 1)]
    percent = [last.get(p, (0, 0, 0.0))[2] for p in (0, 1)]
    out['stocks'], out['percent'] = stocks, [round(x, 1) for x in percent]
    out['winner'] = winner_of(out['method'], stocks, percent) if out['method'] is not None else None
    return out


def pairs(run_dir):
    """[(the Wii's recording, Dolphin's)] in the order played (report.json's pairing, as the mirror made it)."""
    d = Path(run_dir)
    if (d / 'report.json').exists():
        res = json.loads((d / 'report.json').read_text()).get('results', [])
        return [(d / 'wii-replays' / r['wii'], d / 'dolphin-replays' / r['dolphin']) for r in res]
    return [(p, None) for p in sorted((d / 'wii-replays').glob('*.slp'))]


def wii_plays(d):
    """The Wii's log a play at a time (its start: WII_PLAY_LINES): its own verdict's frame or None, the reasons 1
    it was told (a count), the unhealthy intervals it logged [(frame, change, debt)] (a game's first ten)."""
    plays = []
    log = d / 'wii.log'
    for line in (log.read_text(errors='replace').splitlines() if log.exists() else ()):
        if any(s in line for s in WII_PLAY_LINES):
            plays.append({'verdict': None, 'reason_1': 0, 'debt': []})
        elif plays:
            m = WII_VERDICT_LINE.search(line) or WII_DEBT_LINE.search(line)
            if m and m.re is WII_VERDICT_LINE:
                plays[-1]['verdict'] = int(m.group(1))
            elif m:
                plays[-1]['debt'].append([int(x) for x in m.groups()])
            plays[-1]['reason_1'] += bool(WII_REASON_1.search(line))
    return plays


def dolphin_games(log):
    """A Slippi Dolphin's log a game at a time (from its match selections): its verdict's frame or None, its
    report of the game (frames, game, tiebreak, winner, stage, end method) or None."""
    games = []
    for line in (log.read_text(encoding='utf-8', errors='replace').splitlines() if log.exists() else ()):
        if 'Setting match selections' in line:
            games.append({'verdict': None, 'report': None})
        elif games:
            m = DOLPHIN_VERDICT_LINE.search(line)
            if m:
                games[-1]['verdict'] = int(m.group(1))
            m = DOLPHIN_REPORT_LINE.search(line)
            if m:
                games[-1]['report'] = [int(x) for x in m.groups()]
    return games


def quality(d, n):
    """Each of n games played: which side's Slippi rule ended it (the Wii by its log, a Slippi Dolphin by its:
    the PC player's, and with --baseline the one in the Wii's place), each verdict's frame, the reasons 1 the
    Wii was told, the Wii's debt as it logged it, each Dolphin's report, and the PC players' debt by the relay
    (match_quality.py: what the rule makes of the passes the relay saw; a check of the logged verdicts)."""
    import match_quality
    wii = wii_plays(d) if (d / 'wii.log').exists() else None
    pc, standin = dolphin_games(d / 'dolphin-online.log'), dolphin_games(d / 'opponent-online.log')
    relay = match_quality.score_run(d) or {}
    # (the relay leaves out games under 300 of its frames, about 420 of a report's: the rest are the games it
    # scored, in order, when as many; else its columns are left empty)
    long = [i for i in range(n) if i < len(pc) and pc[i]['report'] and pc[i]['report'][0] > 450]
    out = []
    for i in range(n):
        w = wii[i] if wii is not None and i < len(wii) else None
        p = pc[i] if i < len(pc) else {}
        s = standin[i] if i < len(standin) else {}
        by = [side for side, v in (('Wii', w and w['verdict']), ('PC', p.get('verdict')),
                                   ('stand-in', s.get('verdict'))) if v is not None]
        if w and w['reason_1'] and 'PC' not in by:  # (told, where Dolphin's log shows no verdict of this game)
            by.append('PC (reason 1 told)')
        row = {'ended_by': by, 'wii': w, 'pc': p or None, 'standin': s or None}
        for side in ('pc', 'opponent'):
            games = relay.get(side) or []
            if len(games) == len(long) and i in long:
                row[f'relay_{side}'] = {k: games[long.index(i)][k] for k in ('verdict_frame', 'max_debt', 'changes')}
        out.append(row)
    return out


def seat_delays(d):
    """Each seat's delay frames: a Slippi Dolphin's by the relay (its first pad datagram carries frames up to 1 +
    its delay: match_quality.infer_delay; a Wii's first carries frame 1 whatever its delay), the Wii's as it
    logged them a game. The rule discounts depth below 2: the two arms' seats must agree."""
    import match_quality
    relay = match_quality.score_run(d) or {}
    pc, opponent = relay.get('delays') or (None, None)
    if (d / 'wii.log').exists():
        return {'pc_by_the_relay': pc, 'wii_logged': sorted({g['delay'] for g in relay.get('wii_log') or []})}
    return {'pc_by_the_relay': pc, 'stand_in_by_the_relay': opponent}


def wire_reasons(d):
    """The ENet DISCONNECTs with data 1 (Slippi's reason: the quality rule ended the match) the relay passed,
    by direction (net_relay.py: A the PC player, B the Wii or the stand-in in its place), each once: one sent
    again until acked keeps its sequence number, even after the relay's next figures when both sides end at
    once (run 20261217-043650-L2: B->A seq 78 twice, the PC's own DISCONNECT crossing it). A later game's may
    have the same number (run 20261215-143307-L4: B->A seq 48 in two games, 20 lines apart): counted again, as
    a new connection's first DISCONNECT (data 0, the connections before the match's) comes between. None: a relay that does not say them (before net_relay.py logged ENet
    DISCONNECTs; every connection ends with one)."""
    log = d / 'relay.log'
    text = log.read_text(errors='replace') if log.exists() else ''
    if not RELAY_DISCONNECT_LINE.search(text):
        return None
    out, last = {'A->B': 0, 'B->A': 0}, {}
    for line in text.splitlines():
        m = RELAY_DISCONNECT_LINE.search(line)
        if not m:
            continue
        way, data, seq = m.groups()
        if data == '0':  # (a new connection: the next game's)
            last = {}
        if data == '1' and last.get(way) != seq:
            out[way] += 1
        last[way] = seq if data == '1' else None
    return out


def as_played(plan, ended):
    """The plan's games with the set, game and tiebreak they were played as: a game the rule ended (ended[i])
    ends its set (abnormal_completion), and the bots' next game begins a new set as its game 1. As planned when
    no game was ended."""
    out, set_no, wins = [], 0, None
    for i, p in enumerate(plan):
        if wins is None:
            set_no, index, tiebreak, wins = set_no + 1, 1, 0, {'W': 0, 'L': 0}
        out.append((*p[:4], set_no, index, tiebreak, *p[7:]))
        if i < len(ended) and ended[i]:
            wins = None
        elif CREDIT[p[3]] == 'T':
            tiebreak += 1
        else:
            wins[CREDIT[p[3]]] += 1
            index, tiebreak = index + 1, 0
            if wins[CREDIT[p[3]]] >= 2:
                wins = None
    return out


def set_over(plan, ended, set_no):
    """Whether set set_no (as played: as_played) was over by its last game played: a side's second win, or a
    game the quality rule ended."""
    games = [(p, i < len(ended) and ended[i]) for i, p in enumerate(plan[:len(ended)]) if p[4] == set_no]
    wins = [sum(CREDIT[p[3]] == c for p, _ in games) for c in 'WL']
    return bool(games) and (games[-1][1] or max(wins) >= 2)


def expected_statuses(games):
    """The statuses a seat sends for these games of a set, in order, its end a normal completion."""
    out = ['connecting']
    for index, tiebreak in games:
        if not tiebreak:
            out += [f'game_setup_{index}', f'game_start_{index}']
    return out + ['normal_completion']


def upload_match(path):
    """The match of an upload the fake kept (raw events: their sizes, then Game Start), as recording()'s."""
    raw = path.read_bytes()
    if len(raw) < 2 or raw[0] != 0x35:
        return None
    sizes = {raw[2 + 3 * k]: struct.unpack('>H', raw[3 + 3 * k:5 + 3 * k])[0] for k in range((raw[1] - 1) // 3)}
    at = 1 + raw[1]
    start = raw[at:at + 1 + sizes.get(0x36, 0)]
    if not start or start[0] != 0x36 or len(start) < GS_TIEBREAK + 4:
        return None
    return hashlib.sha256(bytes(start[GS_MATCH_ID:GS_MATCH_ID + 51]).rstrip(b'\0')).hexdigest()[:12]


def aligned(d, oracle, plan, played, problems, setup_quit=None):
    """The fake's sets in the plan's order, each the one whose match (a digest's head of its ID) the set's recordings
    name, so that a match dropped before its first game (its statuses connecting only: Slippi's codes report a
    set's end from GameSetup and the VS scene only) shifts nothing: run 20261215-194906-L2, whose first match the
    PC's bot left at once, and every later set was held to the one before it. (oracle with its sets so, the fake's
    numbers of the matches dropped so). A fake's report from before it named them: each set's match by its
    uploads (their Game Start), a set with none and no game a dropped one; with neither, by order. setup_quit: the
    plan's set whose first GameSetup the PC's kill ended (--ranked-pc-quits): no game, so no recording names it; the
    fake's next set with statuses past connecting is it."""
    sets = [dict(st) for st in (oracle or {}).get('sets', [])]
    for st in sets:
        if 'match' not in st:
            st['match'] = next((upload_match(f) for f in sorted((d / 'ranked-fake/uploads').glob(
                f'set{st["set"]}-P{WII + 1}-*.raw'))), None)
    if not sets or any(st['match'] is None and st['games'] for st in sets):
        return oracle, []
    want = {}
    for i, (wii, _) in enumerate(played):
        if i < len(plan) and wii.exists():
            want.setdefault(plan[i][4], recording(wii)['match'])
    by_match = {st['match']: st for st in sets}
    empty = {'set': None, 'games': [], 'statuses': {}, 'terminal': {}, 'urls': []}
    out = [by_match.get(want.get(n), empty) for n in range(1, max([p[4] for p in plan] or [0]) + 1)]
    dropped = []
    for st in sets:
        if any(st is o for o in out):
            continue
        if setup_quit == len(out) + 1 and not st['games'] and st['statuses'].get(str(WII), []) not in ([], ['connecting']):
            out.append(st)
            continue
        if not st['games'] and st['statuses'].get(str(WII), []) in ([], ['connecting']):
            dropped.append(st['set'])
        else:
            problems.append(f'the fake\'s set {st["set"]} is no recording\'s match')
    return dict(oracle, sets=out), dropped


def fake_no(oracle, set_no):
    """The fake's number of the plan's set (its uploads' files are named by it)."""
    sets = oracle.get('sets', [])
    return (sets[set_no - 1].get('set') or set_no) if set_no <= len(sets) else set_no


def score(run_dir):
    d = Path(run_dir)
    plan = [tuple(p) for p in json.loads((d / 'plan.json').read_text())]
    oracle_path = d / 'ranked-fake/oracle.json'
    oracle = json.loads(oracle_path.read_text()) if oracle_path.exists() else None
    games, problems, matches = [], [], {}
    played = pairs(d)
    # (--ranked-pc-quits: the plan up to the quit, its game too when in play: a game the PC's kill left without a pair
    # is not owed one)
    pq = pc_quit(d)
    quit_at = None if pq is None else pq['play'] if pq['when'] == 'play' and pq.get('killed') else -1
    if pq is not None and pq.get('killed'):
        cut = pq['play'] + (pq['when'] == 'play')
        plan = plan[:min(cut, max(len(played), pq['play']))]
    # (a game Slippi's quality rule ended is held to that end, not to its script; its set ends with it)
    rule = quality(d, len(played))
    ended = [bool(q['ended_by']) for q in rule]
    if quit_at is not None and 0 <= quit_at < len(ended):
        ended[quit_at] = True  # (the PC's kill ends it, and its set: held to no script)
    plan = as_played(plan, ended)
    fake = oracle  # (the fake's own numbering: the Wii's log counts sets the same way)
    oracle, dropped = aligned(d, oracle, plan, played, problems,
                              pq['set'] if pq and (pq['when'] == 'setup' or pq.get('leaver') == 'wii') and pq['game'] == 1
                              else None)
    fx = fault_effects(d, fake)
    if fx is not None:
        plan = judge_faults(fx, plan, played, oracle, problems)
    delays = seat_delays(d)
    # (each side's delay frames: the Wii's or the stand-in's, then the PC's; unknown counts as 0)
    seat_delay = (max(delays['wii_logged'] or [0]) if 'wii_logged' in delays else delays['stand_in_by_the_relay'],
                  delays['pc_by_the_relay'])
    for i, (wii, dol) in enumerate(played):
        if i >= len(plan):
            problems.append(f'game {i + 1}: a game past the plan')
            break
        _, _, _, outcome, set_no, index, tiebreak = plan[i][:7]
        label = f'set {set_no} game {index}' + (f' tiebreak {tiebreak}' if tiebreak else '')
        row = {'set': set_no, 'game': index, 'tiebreak': tiebreak, 'scripted': outcome,
               'ended_by_quality': rule[i]['ended_by']}
        rec = recording(wii) if wii.exists() else None
        if rec is None:
            problems.append(f'{label}: no recording of the Wii\'s')
            games.append(row)
            continue
        row.update(recorded_winner=rec['winner'], method=rec['method'], stage=rec['stage'], stocks=rec['stocks'],
                   percent=rec['percent'])
        if (rec['game'], rec['tiebreak']) != (index, tiebreak):
            problems.append(f'{label}: the recording says game {rec["game"]} tiebreak {rec["tiebreak"]}')
        ledge = outcome in LEDGE_GAMES
        want_method = METHOD_TIME if outcome == 'T' or ledge else METHOD_GAME
        by_stocks = -1 if ledge else SCRIPTED_WINNER[outcome]  # (a ledge game: idle, its stocks and percent equal)
        if not ended[i] and (rec['winner'] != by_stocks or rec['method'] != want_method):
            problems.append(f'{label}: scripted {outcome} (winner {by_stocks} by stocks and percent, method '
                            f'{want_method}), recorded winner {rec["winner"]} by method {rec["method"]}')
        if ledge and not ended[i]:
            row['ledge'] = judge_ledge(d, set_no, index, tiebreak, outcome, problems, label)
        matches.setdefault(set_no, set()).add(rec['match'])
        if i == quit_at:
            pass  # (the PC's recording ends at its kill: nothing of it to compare)
        elif dol is not None and dol.exists():
            other = recording(dol)
            row['pc_winner'] = other['winner']
            on = played_on(wii, dol, seat_delay) if ended[i] else None
            if on:
                seat = 'the Wii' if (d / 'wii.log').exists() else 'the stand-in'
                who = {'a': seat, 'b': 'the PC', 'ab': f'both, {seat}'}[on['side']]
                row['played_on'] = f"{who}, {on['frames']} frames" + ('' if on['rollback'] is not False else ', no rollback at it')
                if not slp_compare.finalized(dol if on['side'] == 'b' else wii):  # (its last frames never written)
                    row['played_on'] += ' or more (its recording never closed)'
                if on['rollback'] is False:
                    problems.append(f'{label}: {who} played on {on["frames"]} frames past the other side\'s disconnect, '
                                    'with no rollback at it (not Slippi\'s known case)')
            elif (other['winner'], other['method'], other['stage']) != (rec['winner'], rec['method'], rec['stage']):
                problems.append(f'{label}: Slippi Dolphin\'s recording ends otherwise (winner {other["winner"]}, '
                                f'method {other["method"]}, stage {other["stage"]})')
        if ended[i]:  # (what the Wii sent of it, beside Slippi Dolphin's own report in its log: quality())
            row['report'], row['upload'] = ended_report(oracle, set_no, index, tiebreak, d)
        else:
            row['report'], row['upload'] = judge_fake(oracle, set_no, index, tiebreak,
                                                      dict(rec, winner=SCRIPTED_WINNER[outcome]) if ledge else rec,
                                                      raw_of(wii), d, problems, label, fx)
        games.append(row)
    if len(played) < len(plan):
        problems.append(f'{len(played)} of the plan\'s {len(plan)} games played')
    for set_no, ids in matches.items():
        if len(ids) != 1:
            problems.append(f'set {set_no}: its games\' recordings name {len(ids)} matches')
    if len({next(iter(v)) for v in matches.values() if len(v) == 1}) != len([v for v in matches.values() if len(v) == 1]):
        problems.append('two sets\' recordings name the same match')
    quit_set = pq['set'] if pq else None
    statuses = judge_statuses(oracle, plan, len(played), problems, ended, rule, fx, skip=quit_set)
    quit = None if pq is None else judge_quit(d, oracle, plan, pq, problems)
    lost = set()  # (--ranked-wii-exits: the exit set's earlier replays not yet uploaded go with the Wii)
    if pq is not None and pq.get('leaver') == 'wii' and pq.get('killed'):
        lost = {(g, t) for g, t in quit['expected']['reports']}
        quit['uploads_lost'] = sorted(lost)
        exit_set = rf'set {pq["set"]} game (\d+)(?: tiebreak (\d+))?: no upload from the Wii'
        problems[:] = [p for p in problems if not ((m := re.fullmatch(exit_set, p))
                                                   and (int(m.group(1)), int(m.group(2) or 0)) in lost)]
    # (the reason on the wire: the Wii's verdicts each sent once, as reason 1, toward the PC; the PC Dolphin's
    # are counted beside them, its to send)
    wire = wire_reasons(d)
    wii_verdicts = sum(1 for q in rule if q['wii'] and q['wii']['verdict'] is not None)
    if (d / 'wii.log').exists() and wire is not None and wire['B->A'] != wii_verdicts:
        problems.append(f'the Wii judged {wii_verdicts} games, and sent reason 1 {wire["B->A"]} times by the relay')
    timing = upload_timing(d, fake)
    problems += [f'set {r["set"]} game {r["game"]}' + (f' tiebreak {r["tiebreak"]}' if r['tiebreak'] else '')
                 + ': its upload ended in play (uploads go between games only)' for r in timing['uploads'] if r['in_play']]
    if oracle is not None:
        # (a control arm uploads nothing by design: the fake's missing uploads of the Wii's seat are its expected
        # result, every other failure of the fake still counts)
        control = (d / 'ranked-no-capture.txt').exists()
        # (a set the quality rule cut short leaves the plan's last games to a set the run ends in: no terminal)
        last = plan[min(len(played), len(plan)) - 1][4] if played and plan else 0
        cut = any(ended) and not set_over(plan, ended, last)
        problems += [f'the fake: {f}' for f in oracle.get('failures', [])
                     if not (control and re.fullmatch(rf'set \d+: missing upload: P{WII + 1} game \d+( tiebreak \d+)?', f))
                     and not (cut and f.startswith(f'set {fake_no(oracle, last)}: missing terminal'))
                     # (an older fake's, of a match dropped before its first game: no terminal is owed)
                     and not any(f.startswith(f'set {n}: missing terminal') for n in dropped)
                     and not (lost and (m := re.fullmatch(rf'set {fake_no(oracle, pq["set"])}: missing upload: '
                                                          rf'P{WII + 1} game (\d+)(?: tiebreak (\d+))?', f))
                              and (int(m.group(1)), int(m.group(2) or 0)) in lost)
                     and not excused(fx, f)]
    # (the fake numbers its sets in the order they began: a set the Wii never reported shifts the rest,
    # and shows here as the next set's missing reports)
    result = {'sets': len({p[4] for p in plan[:len(played)]}), 'games': games, 'statuses': statuses,
              'quality': rule, 'quality_wire': wire, 'delays': delays, 'problems': problems,
              'upload_timing': timing, 'dropped_matches': dropped, 'pc_quit': quit,
              'faults': None if fx is None else {k: sorted(v) if isinstance(v, set) else v for k, v in fx.items()
                                                 if k not in ('statuses',)},
              'fake': 'none (PC against PC)' if oracle is None else 'the Wii\'s seat (P2)', 'dolphin_reports': UNVERIFIED,
              'user_agent': (oracle or {}).get('user_agent')}
    (d / 'ranked.json').write_text(json.dumps(result, indent=1) + '\n', encoding='utf-8')
    return result


def judge_ledge(d, set_no, index, tiebreak, outcome, problems, label):
    """A ledge game's reports in each Slippi Dolphin's log (the PC's; a --baseline run's stand-in too) against Slippi's
    rule: the winner (by port) and method 1. {log: [winner, method] or None}; the fake's report is judge_fake's."""
    want, out = SCRIPTED_WINNER[outcome], {}
    for who, name in (('the PC\'s Slippi Dolphin', 'dolphin-online.log'), ('the stand-in', 'opponent-online.log')):
        if not (d / name).exists():
            continue
        got = next((r[2:] for r in standin_set(d, set_no, name)['reports'] if tuple(r[:2]) == (index, tiebreak)), None)
        out[name] = got
        if got is None:
            problems.append(f'{label}: no report of it in {who}\'s log')
        elif got != [want, METHOD_TIME]:
            problems.append(f'{label}: {who} reported winner {got[0]} by method {got[1]}; Slippi\'s ledge grab rule '
                            f'({outcome}): winner {want} by method {METHOD_TIME}')
    return out


def played_on(a, b, delays=(0, 0)):
    """Of two recordings of a game the quality rule ended: whether one side played on past the other's end by
    the disconnect (its Game End method 7), more than the rollback limit past the other's last input: its end and
    its delay frames (`delays`, a's and b's), as its pads go that far ahead of its frames. A disconnect late in
    coming (sent again after a loss) leaves the side that plays on waiting at that limit, not past it: run
    20261215-184715-L2, set 3 game 2, the Wii 9 frames past the PC's end at 2 delay frames, the DISCONNECT lost
    once on the relay. Slippi's own when a rollback began at
    that end on the side that played on: StartEngineLoop.asm ends the game for a disconnect (FN_END_GAME), then
    the same frame's pending load restores the game's memory, while its "shown" flag (in the ODB, which loads
    keep) stops it from ending the game again, and the game runs to its timer: its last rollback is then at the
    other's end (rollback) (PC against PC: J1215-001, run
    20261215-112641, games 4 and 6). A recording Slippi Dolphin never closed (no Game End, length 0) ends a little
    past its own side's disconnect: when it ends first, both sides played on ('ab', the rollback not judged).
    {'side': 'a', 'b' or 'ab', 'frames': how far past, 'rollback': bool, or None for 'ab'}, or None."""
    order = []
    for slp in (a, b):
        events = slp_compare.read_events(slp)
        frames = [struct.unpack('>i', p[1:5])[0] for c, p in events if c == 0x3A]
        end = next((p for c, p in reversed(events) if c == 0x39), None)
        order.append((frames, end[1] if end is not None and len(end) > 1 else None))
    if not order[0][0] or not order[1][0]:
        return None
    lasts = [max(f) for f, _ in order]
    first = 0 if lasts[0] < lasts[1] else 1
    # (a recording never closed stops where its side played on past its own disconnect: both played on)
    cut = order[first][1] is None and not slp_compare.finalized((a, b)[first])
    reach = slp_compare.ROLLBACK_MAX_FRAMES + (delays[first] or 0)  # (how far past the other's end its inputs go)
    if lasts[1 - first] - lasts[first] <= reach or (order[first][1] != METHOD_LRAS and not cut):
        return None
    end, seq = lasts[first], order[1 - first][0]
    # (its last rollback is the one at the disconnect: none can follow it, no input coming any more. It may load a
    # frame past the other's end, up to that reach: run 20261215-211710-L2, set 2 game 1, the PC's end 1196, the Wii's
    # last rollback from 1200 to 1198 as the disconnect came, then 6419 frames on to a KO)
    back = [seq[k] for k in range(1, len(seq)) if seq[k] < seq[k - 1]]
    rollback = bool(back) and end - 2 * slp_compare.ROLLBACK_MAX_FRAMES <= back[-1] <= end + reach
    if cut:  # (where its disconnect was is not in the cut one: not judged)
        return {'side': 'ab', 'frames': lasts[1 - first] - end, 'rollback': None}
    return {'side': 'ab'[1 - first], 'frames': lasts[1 - first] - end, 'rollback': rollback}


def excused(fx, failure):
    """Whether one of the fake's failures is a fault's legitimate consequence (counted in fx['accepted'])."""
    if fx is None:
        return False
    r = re.fullmatch(r'set (\d+): missing report: P\d game (\d+)(?: tiebreak (\d+))?', failure)
    if r and ((int(r.group(1)), int(r.group(2)), int(r.group(3) or 0)) in fx['reports'] or denied_set(fx, int(r.group(1)))):
        return True  # (counted by judge_fake, the game's own line)
    m = re.fullmatch(r'set (\d+): missing (status: P\d sent no (\w+)|terminal: .*)', failure)
    if not m:
        return False
    if denied_set(fx, int(m.group(1))):
        fx['accepted'].append(f'the fake\'s "{failure}": not sent after the set\'s denial')
        return True
    gone = fx['statuses'].get(int(m.group(1)), set())
    if m.group(3) in gone or (m.group(3) is None and gone & {'normal_completion', 'abnormal_completion', 'abandoned'}):
        fx['accepted'].append(f'the fake\'s "{failure}": a status refused by a fault, not stored')
        return True
    return False


def ended_report(oracle, set_no, index, tiebreak, d):
    """What the fake took from the Wii of a game the quality rule ended, held to nothing: (report, upload). Slippi
    Dolphin reports such a game too (handleReportGame logs every report, end method 7 among them): the two are
    set side by side in the quality table."""
    if oracle is None:
        return 'no fake', 'no fake'
    sets = oracle.get('sets', [])
    g = next((g for g in (sets[set_no - 1]['games'] if set_no <= len(sets) else [])
              if (g['index'], g['tiebreak']) == (index, tiebreak) and WII in g['reported_by']), None)
    kept = d / 'ranked-fake/uploads' / f'set{fake_no(oracle, set_no)}-P{WII + 1}-g{index}-t{tiebreak}.raw'
    return (f'reported (winner {g["winner"]}, method {g["method"]})' if g else 'none',
            f'{kept.stat().st_size} bytes' if kept.exists() else 'none')


def judge_fake(oracle, set_no, index, tiebreak, rec, raw, d, problems, label, fx=None):
    """The Wii's report and upload of a game, as the fake took them: (report verdict, upload verdict). fx: a
    --ranked-fault run's (fault_effects), whose report refused or replay lost by a fault is counted."""
    if oracle is None:
        return 'no fake', 'no fake'
    sets = oracle.get('sets', [])
    key = (fake_no(oracle, set_no), index, tiebreak)
    g = next((g for g in (sets[set_no - 1]['games'] if set_no <= len(sets) else [])
              if (g['index'], g['tiebreak']) == (index, tiebreak)), None)
    if g is None or WII not in g['reported_by']:
        if fx is not None and (key in fx['reports'] or denied_set(fx, key[0])):
            fx['accepted'].append(f'{label}: its report refused by a fault, not stored (' + (
                'the set denied' if key not in fx['reports'] or denied_set(fx, key[0]) else
                f'given up after {GAME_ATTEMPTS} attempts') + ')')
            return 'refused by a fault', 'none (its report refused)'
        problems.append(f'{label}: no report from the Wii')
        return 'missing', 'missing'
    verdict = 'ok'
    wii_log = d / 'wii.log'
    left = wii_log.exists() and 'client: connected -> disconnected' in wii_log.read_text(errors='replace')
    if (g['winner'], g['method'], g['stage']) != (report_winner(rec, left), rec['method'], rec['stage']):
        verdict = 'differs'
        problems.append(f'{label}: the Wii reported winner {g["winner"]} by method {g["method"]} on stage {g["stage"]}; '
                        f'its recording: winner {rec["winner"]} by method {rec["method"]} on stage {rec["stage"]}')
    kept = d / 'ranked-fake/uploads' / f'set{fake_no(oracle, set_no)}-P{WII + 1}-g{index}-t{tiebreak}.raw'
    url = next((u for u in (sets[set_no - 1].get('urls', []) if set_no <= len(sets) else [])
                if (u['seat'], u['index'], u['tiebreak']) == (WII, index, tiebreak)), None)
    if (d / 'ranked-no-capture.txt').exists():	# (a control arm: run_sweep.py's RANKED_CAPTURE False)
        if kept.exists():
            problems.append(f'{label}: an upload from the Wii, its capture off')
        return verdict, ('none (discarded: the control)' if 'discard' in (d / 'ranked-no-capture.txt').read_text()
                         else 'none (capture off: the control)')
    if not kept.exists():
        if url and url['short']:  # (the short-TTL fixture's replay: lost to it, counted in upload_timing)
            return verdict, ('refused: its short-TTL URL had expired' if url['outcome'] == 'expired'
                             else 'not sent: its short-TTL URL' if url['outcome'] is None
                             else f'lost: its short-TTL URL ({url["outcome"]})')
        if fx is not None and (key in fx['uploads'] or denied_set(fx, key[0])):
            fx['accepted'].append(f'{label}: its replay not uploaded (a fault on its report or PUT)')
            return verdict, 'none (a fault)'
        problems.append(f'{label}: no upload from the Wii')
        return verdict, 'missing'
    up = kept.read_bytes()
    if raw is None:
        return verdict, f'{len(up)} bytes (no recording to compare)'
    if up == raw:
        return verdict, f'matches ({len(up)} bytes)'
    at = next((k for k, (a, b) in enumerate(zip(up, raw)) if a != b), min(len(up), len(raw)))
    problems.append(f'{label}: the upload\'s raw events differ from the recording at byte {at} ({len(up)} vs {len(raw)})')
    return verdict, f'differs at byte {at}'


def wii_timeline(d):
    """From the Wii's log: per (set, game, tiebreak) its report's time and its upload lines' (time, outcome
    word, result code); the plays' start times; the times log lines were dropped at; the plays as (start, its
    end or None: the kernel's game-end line, else its report's sent line); the search's waits for uploads, in ms.
    A play closes at its game's end, not its report's delivery: a report that fails or waits for its retries
    (runs 20261216-120011-L3, 20261216-120118-L2) leaves no play open behind it."""
    reports, uploads, starts, drops, set_no, plays, waits = {}, {}, [], [], 0, [], []
    log = d / 'wii.log'
    for line in (log.read_text(errors='replace').splitlines() if log.exists() else ()):
        if 'log lines dropped' in line:
            drops.append(None)  # (no time of its own: the next line's)
        m = LINE.match(line)
        if not m:
            continue
        t, text = float(m.group(1)), m.group(2)
        if drops and drops[-1] is None:
            drops[-1] = t
        if text.startswith('ranked: a set opens'):
            set_no += 1
        elif text.startswith('exi: this game rolls back from frame') or text.startswith('exi: this game waits for inputs'):
            starts.append(t)
            plays.append([t, None])
        elif GAME_END_LINE.search(text):
            if plays and plays[-1][1] is None:
                plays[-1][1] = t
        elif REPORT_LINE.search(text):
            r = REPORT_LINE.search(text)
            reports[(set_no, int(r.group(1)), int(r.group(2)))] = t
            if plays and plays[-1][1] is None:
                plays[-1][1] = t
        elif UPLOAD_LINE.search(text):
            u = UPLOAD_LINE.search(text)
            uploads.setdefault((set_no, int(u.group(1)), int(u.group(2))), []).append((t, u.group(3), int(u.group(4))))
        elif SEARCH_WAIT_LINE.search(text):
            waits.append(int(SEARCH_WAIT_LINE.search(text).group(1)))
    return reports, uploads, starts, drops, plays, waits


def upload_timing(d, oracle):
    """The Wii's uploads, each: when it ended against the plays (first gap: before the next play started after
    its report; later; unknown when the log dropped lines in between), whether it ended in play (between a play's
    start and its report: never allowed), what the fake made of it, its URL's age at the PUT's end. Counts over
    the run, and the search's waits for uploads."""
    ttl_path = d / 'ranked-url-ttl.json'
    fixture = json.loads(ttl_path.read_text()) if ttl_path.exists() else {}
    hypo = min([v['ttl_s'] for v in fixture.values()] or [HYPOTHETICAL_TTL_S])
    reports, uploads, starts, drops, plays, waits = wii_timeline(d)
    rows = []
    for n, st in enumerate((oracle or {}).get('sets', []), 1):
        for u in st.get('urls', []):
            if u['seat'] != WII:
                continue
            key = (n, u['index'], u['tiebreak'])
            lines = uploads.get(key, [])
            done = next((x for x in lines if x[1] == 'uploaded'), None)
            sent = reports.get(key)
            when = None
            if done and sent is not None:
                gap = [t for t in starts if sent < t < done[0]]
                when = ('unknown' if any(x is not None and sent <= x <= done[0] for x in drops)
                        else 'later' if gap else 'first gap')
            rows.append({'set': n, 'game': u['index'], 'tiebreak': u['tiebreak'], 'short_ttl': u['short'],
                         'ttl_s': u['ttl_s'], 'fake': u['outcome'], 'url_age_s': u['put_s'], 'ended': when,
                         'cuts': sum(1 for x in lines if x[1] == 'stopped for the next game'),
                         'in_play': bool(done) and any(a < done[0] and (b is None or done[0] < b) for a, b in plays)})
    stored = [r for r in rows if r['fake'] == 'stored']
    counts = {'urls': len(rows), 'stored': len(stored),
              'first_gap': sum(r['ended'] == 'first gap' for r in stored),
              'later': sum(r['ended'] == 'later' for r in stored),
              'unknown': sum(r['ended'] not in ('first gap', 'later') for r in stored),
              'refused_expired': sum(r['fake'] == 'expired' for r in rows),
              'short_ttl_not_sent': sum(r['short_ttl'] and r['fake'] is None for r in rows),
              'not_sent': sum(r['fake'] is None for r in rows),
              f'would_miss_at_{hypo}s': sum(r['url_age_s'] is not None and r['url_age_s'] > hypo for r in stored),
              'in_play': sum(r['in_play'] for r in rows)}
    return {'hypothetical_ttl_s': hypo, 'fixture': fixture, 'counts': counts, 'uploads': rows, 'search_waits_ms': waits}


def judge_statuses(oracle, plan, n_played, problems, ended=(), rule=(), fx=None, skip=None):
    """Each set's statuses from the Wii, against its games played (as_played): a set played whole ends in a
    normal completion; one the quality rule ended, in an abnormal completion after the games' statuses, with
    poor_performance before it when the Wii's own rule ended it (Slippi Dolphin's handleMatchQuality: once, and
    never by the side told reason 1)."""
    if oracle is None:
        return {}
    out, sets = {}, oracle.get('sets', [])
    by_set = {}
    for i, p in enumerate(plan[:n_played]):
        by_set.setdefault(p[4], []).append(i)
    for set_no, idx in by_set.items():
        if set_no == skip:  # (the PC's quit's set: judge_quit)
            continue
        games = [(plan[i][5], plan[i][6]) for i in idx]
        got = sets[set_no - 1]['statuses'].get(str(WII), []) if set_no <= len(sets) else []
        last = idx[-1]
        if last < len(ended) and ended[last]:
            own = bool((rule[last].get('wii') or {}).get('verdict') is not None)
            want = expected_statuses(games)[:-1] + ['poor_performance'] * own + ['abnormal_completion']
            whole = True
        else:
            if 'poor_performance' in got:
                problems.append(f'set {set_no}: the Wii sent poor_performance in a set its rule did not end')
            got = [s for s in got if s != 'poor_performance']
            whole = set_over(plan, list(ended) + [False] * (n_played - len(ended)), set_no)
            want = expected_statuses(games) if whole else expected_statuses(games)[:-1]
        gone = (fx or {}).get('statuses', {}).get(fake_no(oracle, set_no), set()) if fx else set()
        if denied_set(fx, fake_no(oracle, set_no)):  # (a denial: nothing of the set sent after it)
            gone = set(want)
        if gone & set(want) - set(got):  # (refused by a fault: not stored, never resent)
            fx['accepted'].append(f'set {set_no}: {", ".join(s for s in want if s in gone and s not in got)} refused by '
                                  'a fault, not stored')
            want = [s for s in want if s not in gone or s in got]
        out[str(set_no)] = got
        if got[:len(want)] != want or (whole and got != want):
            problems.append(f'set {set_no}: the Wii\'s statuses were {", ".join(got) or "none"}; expected {", ".join(want)}')
    return out


def quality_lines(rule, games, delays=None, wire=None):
    """The quality table: a line a game, its end by Slippi's rule (which side's, at what frame) and what led there:
    the Wii's logged unhealthy intervals (frame +change=debt), each Dolphin's verdict and report (frames, end
    method), and the PC players' debt by the relay (highest, and the frame the rule would have ended it)."""
    if not rule:
        return []
    def relay(r):
        return f"{r['max_debt']}" + (f" (30 at {r['verdict_frame']})" if r.get('verdict_frame') else '') if r else ''

    def dolphin(g):
        if not g:
            return ''
        rep = g['report']
        return (f"verdict {g['verdict']}" if g['verdict'] is not None else 'no verdict') + \
            (f"; report {rep[0]} frames, method {rep[5]}" if rep else '; no report')
    out = ['', f"Slippi's quality rule: {sum(1 for q in rule if q['ended_by'])} of {len(rule)} games ended by it; "
           f"{sum(1 for g in games if g.get('played_on'))} played on by one side past the other's disconnect (Slippi's "
           "own when a rollback began at it: score_ranked.played_on). "
           f"Delay frames: {delays}. Reason 1 on the wire, by the relay: {wire}. The Wii logs a game's first ten "
           "unhealthy intervals only (so_exi.c mq_note).", '',
           '| Set | Game | Tiebreak | Ended by | Wii: verdict, reasons 1 told, logged debt | PC Dolphin | Stand-in Dolphin | '
           'PC debt by the relay | Its opponent\'s by the relay |', '|---|---|---|---|---|---|---|---|---|']
    for q, g in zip(rule, games):
        w = q['wii']
        wii = ('' if w is None else (f"verdict {w['verdict']}" if w['verdict'] is not None else 'no verdict') +
               f", {w['reason_1']}; " + ' '.join(f'{f} +{c}={d}' for f, c, d in w['debt']))
        on = f"; played on: {g['played_on']}" if g.get('played_on') else ''
        out.append(f"| {g['set']} | {g['game']} | {g['tiebreak']} | {', '.join(q['ended_by']) or 'no'}{on} | {wii} | "
                   f"{dolphin(q['pc'])} | {dolphin(q['standin'])} | {relay(q.get('relay_pc'))} | "
                   f"{relay(q.get('relay_opponent'))} |")
    return out


def markdown(result):
    side = {WII: 'Wii', 1 - WII: 'PC', -1: 'tie', None: '?'}
    lines = ['## Ranked', '', f'{result["sets"]} sets, {len(result["games"])} games played; fake services: {result["fake"]}. '
             f'{result["dolphin_reports"]}.', '',
             '| Set | Game | Tiebreak | Scripted (Wii) | Recorded | Stage | PC recording | Wii report | Wii upload |',
             '|---|---|---|---|---|---|---|---|---|']
    for g in result['games']:
        lines.append(f'| {g["set"]} | {g["game"]} | {g["tiebreak"]} | {g["scripted"]} | '
                     f'{side.get(g.get("recorded_winner"), "?")} (method {g.get("method")}) | '
                     f'{STAGE_NAMES.get(g.get("stage"), g.get("stage"))} | {side.get(g.get("pc_winner"), "?")} | '
                     f'{g.get("report", "")} | {g.get("upload", "")} |')
    if result.get('dropped_matches'):
        lines += ['', f'Matches dropped before their first game (the fake\'s set{"s" * (len(result["dropped_matches"]) > 1)} '
                  f'{", ".join(map(str, result["dropped_matches"]))}): '
                  'connecting only, as Slippi Dolphin\'s; not a set of the plan.']
    fx = result.get('faults')
    if fx:
        kinds = ', '.join(f'{f["op"]}={f["kind"]}' + (f' (set {f["set"]})' if f.get('set') else '') for f in fx['injected'])
        lines += ['', f'Faults injected into the Wii\'s requests: {kinds or "none"}'
                  + (f'; a denial turned Ranked off after {fx["ended_early"]["games"]} games, the run ended there'
                     if fx['ended_early'] else '') + f'. Their consequences accepted ({len(fx["accepted"])}):']
        lines += [f'- {a}' for a in fx['accepted']]
    lines += quality_lines(result.get('quality') or [], result['games'], result.get('delays'), result.get('quality_wire'))
    t = result.get('upload_timing')
    if t and t['uploads']:
        c = t['counts']
        lines += ['', f'Uploads (the Wii\'s {c["urls"]} URLs): {c["stored"]} stored, {c["first_gap"]} in the gap after '
                  f'their game, {c["later"]} later, {c["unknown"]} unknown; {c["refused_expired"]} refused as expired, '
                  f'{c["not_sent"]} not sent ({c["short_ttl_not_sent"]} of them the short-TTL fixture\'s); '
                  f'{c[f"would_miss_at_{t["hypothetical_ttl_s"]}s"]} stored later than {t["hypothetical_ttl_s"]} s after '
                  f'their URL; {c["in_play"]} ended in play. The search waited for uploads: '
                  f'{", ".join(f"{w} ms" for w in t["search_waits_ms"]) or "never"}.', '',
                  '| Set | Game | Tiebreak | URL life | Fake | URL age at PUT end | Ended | Cuts | In play |',
                  '|---|---|---|---|---|---|---|---|---|']
        for r in t['uploads']:
            lines.append(f'| {r["set"]} | {r["game"]} | {r["tiebreak"]} | {r["ttl_s"]} s{" (short)" if r["short_ttl"] else ""} '
                         f'| {r["fake"] or "not sent"} | {r["url_age_s"] if r["url_age_s"] is not None else ""} | '
                         f'{r["ended"] or ""} | {r["cuts"]} | {"yes" if r["in_play"] else ""} |')
    pq = result.get('pc_quit')
    if pq and pq['quit'].get('leaver') == 'wii':
        q, o = pq['quit'], pq['opponent']
        lines += ['', f'The Wii player\'s exit: set {q["set"]} game {q["game"]}, {q["when"]} ('
                  + (f'{q["killed_s"]} s into the run' if q.get('killed') else 'never')
                  + (f'; back at the Homebrew Channel {q["back_s"]} s after it' if q.get('back_s') is not None else '')
                  + (f'; the stand-in closed in {q["closed_s"]} s' if q.get('closed_s') is not None else '')
                  + (f'; the PC Dolphin searched again {q["recovered_s"]} s later' if q.get('recovered') else '')
                  + '). The rest of the plan was not played. The leaving side sent '
                  f'{", ".join(pq["record"]["statuses"]) or "no status"}, games {[r[:2] for r in pq["record"]["reports"]]}'
                  f' (Slippi Dolphin: {", ".join(pq["expected"]["statuses"])}); the PC Dolphin '
                  f'{", ".join(o["record"]["statuses"]) or "no status"}, games {[r[:2] for r in o["record"]["reports"]]}'
                  + (f'. Replays lost with the exit: {pq["uploads_lost"]}' if pq.get('uploads_lost') else '') + '.']
    elif pq:
        q = pq['quit']
        lines += ['', f'The PC\'s quit: set {q["set"]} game {q["game"]}, {q["when"]} (killed '
                  + (f'{q["killed_s"]} s into the run' if q.get('killed') else 'never') + '; '
                  + (f'{q["remaining"]} searched again {q["recovered_s"]} s later' if q.get('recovered') else 'no search after')
                  + '). The rest of the plan was not played. Its set as sent: '
                  f'{", ".join(pq["record"]["statuses"]) or "no status"}; games reported (game, tiebreak, winner, method): '
                  f'{pq["record"]["reports"] or "none"}. Slippi\'s code: {", ".join(pq["expected"]["statuses"])}; games '
                  f'{pq["expected"]["reports"]}.']
    lines += ['', f'Ranked problems: {len(result["problems"])}'] + [f'- {p}' for p in result['problems']]
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    if len(sys.argv) not in (2, 4) or (len(sys.argv) == 4 and sys.argv[2] != '--against'):
        sys.exit(__doc__)
    r = score(sys.argv[1])
    if len(sys.argv) == 4:
        r['problems'] += [f'against the baseline: {p}' for p in against(r, score(sys.argv[3]))]
    print(markdown(r), end='')
    sys.exit(1 if r['problems'] else 0)

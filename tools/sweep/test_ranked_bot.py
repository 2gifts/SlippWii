"""Task 17's cases for tools/test_ranked.py --local-only (docs/RANKED_PLAN.md): the Ranked autoplay bot's
plan and its encoding (tools/sweep/build_autoplay.py), the harness's Ranked sets and its gate for the
kernel's Ranked settings (tools/sweep/run_sweep.py --ranked-local), and the scorer
(tools/sweep/score_ranked.py) on recordings made here, against the fake Slippi services' live record of a
seat that reports as the Wii is to: sets 2-0, 2-1 and one with a tie (its tiebreak), then the same with
an upload altered, a game scripted otherwise and a status missing, each of which must be called out.

What only the Wii can show (the bot through GameSetup's strikes and counterpicks, the kernel's reports)
is not here: tools/sweep/run_sweep.py --ranked-local runs it (docs/RANKED_PLAN.md, "Wii validation").
Everything binds to 127.0.0.1; nothing else is contacted.
"""
import json
import struct
import time
from pathlib import Path

import build_autoplay
import slp_compare
import slp_rollbacks
import ranked_fake as rf
import run_sweep
import score_ranked
import test_ranked_fake as trf

def recording(match, index, tiebreak, stage, method, stocks, percent, frames=40):
    """A recording's raw events as score_ranked reads them: Game Start (the set's match, game and tiebreak
    index, stage), post-frames for ports 1 and 2 ending at these stocks and percents, Game End."""
    sizes = {0x36: 0x2F8, 0x38: 0x34, 0x39: 6}
    raw = bytearray(b'\x35' + bytes((1 + 3 * len(sizes),)) + b''.join(bytes((c,)) + struct.pack('>H', n)
                                                                     for c, n in sizes.items()))

    def event(cmd, fields):
        body = bytearray(sizes[cmd])
        for off, data in fields:
            body[off - 1:off - 1 + len(data)] = data  # (spec offsets count the command byte)
        raw.extend(bytes((cmd,)) + body)

    event(0x36, [(0x13, struct.pack('>H', stage)), (score_ranked.GS_MATCH_ID, match.encode()),
                 (score_ranked.GS_GAME, struct.pack('>I', index)), (score_ranked.GS_TIEBREAK, struct.pack('>I', tiebreak))])
    for f in range(-123, -123 + frames):
        last = f == -123 + frames - 1
        for port in (0, 1):
            event(0x38, [(1, struct.pack('>i', f)), (5, bytes((port,))),
                         (0x16, struct.pack('>f', percent[port] if last else 0.0)),
                         (0x21, bytes((stocks[port] if last else 4,)))])
    event(0x39, [(1, bytes((method,))), (2, struct.pack('>b', -1))])
    return bytes(raw)


def ending(outcome):
    """(winner index, method, stocks, percent) of a game the Wii (port 2) wins, loses or ties; a ledge grab game (G, H,
    B) idle to the timer, its winner by Slippi's ledge grab rule (the reports'), its recording a tie."""
    return {'W': (1, 2, (0, 2), (40.0, 75.0)), 'L': (0, 2, (1, 0), (120.0, 10.0)),
            'T': (-1, 1, (4, 4), (0.0, 0.0)), 'G': (0, 1, (4, 4), (0.0, 0.0)), 'H': (1, 1, (4, 4), (0.0, 0.0)),
            'B': (-1, 1, (4, 4), (0.0, 0.0))}[outcome]


def play_run(tmp, plan, alter=None, skip_status=None, url_ttl=None, late=(), skip=(), dropped=False, faults=None,
             once=False, sets_played=None, ended_early=False, quit=None, quit_statuses=None):
    """A run folder as run_sweep.py --ranked-local leaves it: plan.json, report.json pairing, the Wii's
    and Dolphin's recordings, and the fake's record of the Wii's seat (P2) reporting each game and
    uploading its recording as the kernel is to. alter(set, index, tiebreak, raw) -> the raw uploaded.
    url_ttl: the fake's first_url_ttl (run_sweep.py --ranked-url-ttl); the games (set, index, tiebreak) in
    `late` uploaded 1.1 s after their report, those in `skip` not at all. dropped: a match first that ends at the
    CSS, its connecting all (run 20261215-194906-L2). faults: run_sweep.py --ranked-fault's {op: [kinds]}, for the
    Wii's User-Agent only (ranked-fault.json written); once: each game report one attempt, a Wii that gives up too
    soon or a denied one (else up to five, as Slippi Dolphin's and the Wii's); sets_played: only the first so many sets
    played; ended_early: run_sweep.py's record of the Wii turning Ranked off. quit: run_sweep.py's --ranked-pc-quits record; the Wii's seat then sends what
    Slippi's code does (or quit_statuses in the quit's set's place) and the run ends there."""
    run = Path(tmp)
    for d in ('wii-replays', 'dolphin-replays'):
        (run / d).mkdir(parents=True)
    script = rf.LiveScript((trf.P1, trf.P2))
    results, match0 = [], trf.MATCH
    if url_ttl:
        (run / 'ranked-url-ttl.json').write_text(json.dumps({str(k): {'ttl_s': int(str(v).split('@')[0]), 'hold_ms': 0}
                                                              for k, v in url_ttl.items()}))
    if faults:
        (run / 'ranked-fault.json').write_text(json.dumps(
            {'requested': faults, **({'ended_early': {'games': 0, 'line': run_sweep.RANKED_OFF}} if ended_early else {})}))
    with rf.RankedFake(script, run / 'ranked-fake', faults=faults, first_url_ttl=url_ttl,
                       fault_user_agent='SlippWii/' if faults else None) as fake:
        wii = trf.Client(fake, trf.P2)
        wii.profile()
        sets = sorted({p[4] for p in plan})[:sets_played]
        if dropped:
            trf.MATCH = 'mode.ranked-fake-1765500000000-dropped'
            wii.report_status('connecting')
        for s in sets:
            match = f'mode.ranked-fake-1765500000000-{s}'
            trf.MATCH = match  # (the client's status requests name the module's match)
            wii.report_status('connecting')
            for k, p in enumerate(plan):
                if p[4] != s:
                    continue
                _, _, icon, outcome, _, index, tiebreak = p[:7]
                if quit and k == quit['play'] and (quit['when'] == 'setup' or quit.get('leaver') == 'wii'):
                    if quit['when'] == 'play':  # (the Wii leaves in play: its statuses, never its report)
                        wii.report_status(f'game_setup_{index}')
                        wii.report_status(f'game_start_{index}')
                    break
                stage = run_sweep.STAGES[icon][1]
                winner, method, stocks, percent = ending(outcome)
                raw = recording(match, index, tiebreak, stage, method, stocks, percent)
                for d, name in (('wii-replays', f'wii-{k:02d}.slp'), ('dolphin-replays', f'dolphin-{k:02d}.slp')):
                    (run / d / name).write_bytes(rf.wrap_raw(raw))
                results.append({'wii': f'wii-{k:02d}.slp', 'dolphin': f'dolphin-{k:02d}.slp'})
                if tiebreak == 0:
                    for st in (f'game_setup_{index}', f'game_start_{index}'):
                        if st != skip_status:
                            wii.report_status(st)
                game = rf.Game(index, tiebreak, winner, method=method, stage=stage, raw=raw)
                up = alter(s, index, tiebreak, raw) if alter else raw
                if (s, index, tiebreak) in late or (s, index, tiebreak) in skip:
                    a = wii.graphql(rf.OP_GAME, {'report': trf.payload(trf.P2, game, matchId=match)},
                                    '/data/reportOnlineGame')
                    if (s, index, tiebreak) in late:
                        time.sleep(1.1)
                        wii.upload(a['uploadUrl'], up)
                elif once:  # (the Wii's: one attempt once its bytes went out, then one PUT for a success's URL)
                    try:
                        a = wii.graphql(rf.OP_GAME, {'report': trf.payload(trf.P2, game, matchId=match)},
                                        '/data/reportOnlineGame')
                        if a.get('success') and a.get('uploadUrl'):
                            wii.upload(a['uploadUrl'], up)
                    except trf.Failed:
                        pass
                else:
                    wii.report_game(trf.payload(trf.P2, game, matchId=match), up)
                if quit and k == quit['play']:
                    break
            if quit and s == quit['set']:
                if quit['when'] == 'setup':
                    wii.report_status(f'game_setup_{quit["game"]}')
                for st in quit_statuses or ['abnormal_completion']:
                    wii.report_status(st)
                break
            wii.report_status('normal_completion')
        fake.stop()
        fake.finish(seats=(1,))
    trf.MATCH = match0
    (run / 'plan.json').write_text(json.dumps(plan))
    if quit and quit.get('leaver') == 'wii':
        (run / 'ranked-wii-exit.json').write_text(json.dumps(dict(quit, killed=True, killed_s=60.0, recovered=True,
                                                                  recovered_s=20.0, remaining='the PC Dolphin',
                                                                  ended_early=True, back_s=9.0)))
        (run / 'wii.log').write_text(f'59.000 ranked: {quit["status"]} {quit["set"]}.0: sent (0, HTTP 200)\n'
                                     f'61.000 {score_ranked.EXIT_LINE}\n'
                                     '61.010 exi: Ranked: the kernel\'s exit in a live set: abandoned queued, the opponent '
                                     'disconnected\n61.300 ranked: abandoned 0.0: sent (0, HTTP 200)\n')
    elif quit:
        (run / 'ranked-pc-quit.json').write_text(json.dumps(dict(quit, killed=True, killed_s=60.0, recovered=True,
                                                                 recovered_s=30.0, remaining='the Wii', ended_early=True)))
    (run / 'report.json').write_text(json.dumps({'results': results}))
    return run


def run(tmp, check, refused):
    tmp = Path(tmp)
    print('Task 17: the Ranked bot, its harness and its scorer')

    # -- the bot's plan as the Wii's codes carry it
    check('strike and counterpick bytes: Battlefield 4 and 3, Pokemon Stadium no strike and 5',
          build_autoplay.ranked_stage_byte(31) == 0x34 and build_autoplay.ranked_stage_byte(3) == 0x5F)
    blob = bytearray(0x100)
    plan = {'mode': 'ranked', 'lras_s': 9, 'seed': 7, 'timer_s': 10,
            'rounds': [[3, 31, 'W'], [3, 32, 'T'], [3, 32, 'L'], [3, 8, 'W'], [3, 28, 'T']]}
    build_autoplay.fill(blob, 0, plan, 1, plan['lras_s'], plan['seed'])
    check('the Ranked plan: no LRAS, Online Play option 0, the explicit selector at 0xC8',
          blob[6] == 0 and blob[0xBF] == 0 and blob[0xC8] == 1 and blob[0xC9] == 0xFF)
    check('the outcomes: 2 bits a game, W 1, T 3, L 2', blob[0xCC] == (1 | 3 << 2 | 2 << 4 | 1 << 6) and blob[0xCD] == 3)
    direct = bytearray(0x100)
    build_autoplay.fill(direct, 0, {'rounds': [[3, 2]], 'lras_s': 9, 'seed': 7}, 1, 9, 7)
    check('a Direct plan leaves the Ranked selector 0 (mode 0 stays Direct)', direct[0xC8] == 0 and direct[6] == 9)
    autoplay_c = (Path(build_autoplay.__file__).parent / 'autoplay/autoplay.c').read_text()
    check('autoplay.c checks at build that the selector is at 0xC8 and the outcomes at 0xCC, as build_autoplay.py writes them',
          'bot_layout_check' in autoplay_c and '__builtin_offsetof(Bot, outcome) == 0xCC' in autoplay_c)

    # -- the sets
    for spec, want in (('2-0', [(1, 0, 'W'), (2, 0, 'W')]), ('1-2', [(1, 0, 'L'), (2, 0, 'W'), (3, 0, 'L')]),
                       ('tie', [(1, 0, 'T'), (1, 1, 'W'), (2, 0, 'W')])):
        check(f'--ranked-sets {spec}: its games and tiebreaks', run_sweep.ranked_games(spec) == want)
    check('--ranked-sets BHGW: B a tie (its tiebreak H), H the Wii\'s win, G its loss, 2-1',
          run_sweep.ranked_games('BHGW') == [(1, 0, 'B'), (1, 1, 'H'), (2, 0, 'G'), (3, 0, 'W')])
    blob = bytearray(0x100)
    build_autoplay.fill(blob, 0, {'mode': 'ranked', 'lras_s': 9, 'seed': 7,
                                  'rounds': [[3, 31, 'B'], [3, 31, 'H'], [3, 32, 'G'], [3, 8, 'W']]}, 1, 9, 7)
    check('the ledge games: tie outcomes (3), the ledge bits at 0xF0 (G 1 this bot\'s player, H 2 its opponent, B 3)',
          blob[0xCC] == (3 | 3 << 2 | 3 << 4 | 1 << 6) and blob[0xF0] == (3 | 2 << 2 | 1 << 4) and not any(blob[0xF1:0x100]))
    check('the PC\'s bot plays the mirror: G and H swapped, B kept',
          [run_sweep.RANKED_MIRROR[c] for c in 'GHB'] == ['H', 'G', 'B'] and '__builtin_offsetof(Bot, ledge) == 0xF0' in autoplay_c)
    check('both sides\' sticks stay still from 8 s left in a ledge game (Slippi Dolphin reads no controller in a '
          'rollback: a stand-in rolling back every frame lost the write, run 20261216-234114)',
          'return t <= 8;' in autoplay_c and 'f >= 60 && !calm)' in autoplay_c)
    # the plans as run_sweep.py writes them: the Wii's (the Wii's seat, also the --baseline stand-in's: port 2) and
    # the PC Dolphin's (port 1), each bot's ledge bits as autoplay.c ledge_over turns them into ports
    def written(blob, g, mine):
        who = blob[0xF0 + (g >> 2)] >> ((g & 3) * 2) & 3
        return {p for bit, p in ((1, mine), (2, 1 - mine)) if who & bit}
    saved_run, plans = run_sweep.run, tmp / 'ledge-plans'
    plans.mkdir(parents=True)
    try:
        run_sweep.run = lambda *a, **k: None  # (the plans only: no code built)
        run_sweep.autoplay_codes(plans, run_sweep.ranked_plan(['BHGW', 'BGHL']), type('A', (), dict(
            ranked_local=True, seed=1, timer_s=0, plain_bot=False, wii_port=2, menu_exit=None))())
    finally:
        run_sweep.run = saved_run
    blobs = {}
    for side in ('wii', 'dolphin'):
        spec = json.loads((plans / f'plan-{side}.json').read_text())
        blobs[side] = bytearray(0x100)
        build_autoplay.fill(blobs[side], 0, spec, 1, spec['lras_s'], spec['seed'])
    want = {'G': {1}, 'H': {0}, 'B': {0, 1}, 'W': set(), 'L': set()}
    letters = 'BHGWBGHL'
    check('the Wii\'s (and stand-in\'s, port 2) and the PC\'s (port 1) bots set the same player over the limit in '
          'each game: G the Wii\'s, H the PC\'s, B both',
          all(written(blobs['wii'], g, 1) == written(blobs['dolphin'], g, 0) == want[c] for g, c in enumerate(letters)))
    check('run_sweep.py\'s stand-in plays the Wii\'s plan', "'autoplay-wii.gecko.txt'" in
          (Path(run_sweep.__file__).read_text(encoding='utf-8').split('def run_baseline', 1)[1].split('standin =', 1)[1][:200]))
    for bad in ('WWW', 'W', 'TTTTTW', 'WXW', 'HHW', 'GGG', 'BBBBBW'):
        try:
            run_sweep.ranked_games(bad)
            check(f'--ranked-sets {bad} refused', False)
        except SystemExit:
            check(f'--ranked-sets {bad} refused', True)
    p = run_sweep.ranked_plan(['2-0', 'tie'])
    check('the plan: sets numbered, a tie\'s replay its tiebreak, a set\'s characters kept',
          [(x[4], x[5], x[6]) for x in p] == [(1, 1, 0), (1, 2, 0), (2, 1, 0), (2, 1, 1), (2, 2, 0)]
          and p[2][:2] == p[3][:2] == p[4][:2])
    check('a set\'s pace: SET, SET:instant, SET:dwell', run_sweep.ranked_set_spec('2-1:dwell') == ('WLW', True)
          and run_sweep.ranked_set_spec('WTW') == ('WTW', False) and run_sweep.ranked_set_spec('tie:instant') == ('TWW', False))
    check('a :dwell set\'s games: game 1 "first", a later game "later", a tiebreak and an instant set\'s ""',
          [x[7] for x in run_sweep.ranked_plan(['WLW:dwell', 'WTW', 'WTW:dwell'])]
          == ['first', 'later', 'later', '', '', '', 'first', 'later', ''])
    check('a :dwell set plays the same games as without', [x[:7] for x in run_sweep.ranked_plan(['WTLW:dwell'])]
          == [x[:7] for x in run_sweep.ranked_plan(['WTLW'])])
    for bad in ('WW:slow', 'WW:dwell:dwell'):
        try:
            run_sweep.ranked_plan([bad])
            check(f'--ranked-sets {bad} refused', False)
        except SystemExit:
            check(f'--ranked-sets {bad} refused', True)
    blob = bytearray(0x100)
    build_autoplay.fill(blob, 0, dict(plan, dwell=['first', 'later', '', 'later', 'first']), 1, 9, 7)
    check('the pace: 2 bits a game at 0xDC, first 2, later 1', blob[0xDC] == (2 | 1 << 2 | 0 << 4 | 1 << 6)
          and blob[0xDD] == 2 and not any(blob[0xDE:0xF0]))
    build_autoplay.fill(blob, 0, plan, 1, 9, 7)
    check('a plan without pace: every game at once', not any(blob[0xDC:0xEC]))
    check('autoplay.c checks the pace\'s offset (0xDC) at build', '__builtin_offsetof(Bot, dwell) == 0xDC' in autoplay_c)
    check('--ranked-url-ttl: SET=SECONDS[@HOLD_MS]', run_sweep.ranked_url_ttls(['2=120@2500', '1=600'])
          == {2: '120@2500', 1: '600@0'})
    for bad in ('0=120', '2=0', '2=120@3500', '2=12x', 'two=120', '2=604801'):
        try:
            run_sweep.ranked_url_ttls([bad])
            check(f'--ranked-url-ttl {bad} refused', False)
        except SystemExit:
            check(f'--ranked-url-ttl {bad} refused', True)

    # -- the gate for the kernel's Ranked settings
    import test_ranked
    good = test_ranked.GOOD + run_sweep.ranked_kernel_settings(test_ranked.PC, 8444)
    check('the Ranked settings run_sweep.py compiles in pass the gate', run_sweep.ranked_not_local(good) == [])
    refused('no API URL (the kernel would use Slippi\'s)', run_sweep.ranked_not_local(test_ranked.GOOD + f'test_api_addr={test_ranked.PC}\\n'
                                                                                         f'ranked_users_url=https://{rf.USERS_HOST}:8444/user\\n'),
            'ranked_api_url: none')
    refused('a later line pointing at Slippi\'s API', run_sweep.ranked_not_local(good + 'ranked_api_url=https://internal.slippi.gg/graphql\\n'),
            'ranked_api_url')
    refused('the services\' address not on this network', run_sweep.ranked_not_local(good + 'test_api_addr=8.8.8.8\\n'),
            'test_api_addr')
    refused('plain http', run_sweep.ranked_not_local(good + f'ranked_users_url=http://{rf.USERS_HOST}:8444/user\\n'),
            'ranked_users_url')

    # -- the scorer, against the fake's live record
    try:
        import cryptography  # noqa: F401
    except ImportError:
        check('the cryptography package is installed (pip install cryptography)', False)
        return
    sets = run_sweep.ranked_plan(['2-0', '2-1', 'tie'])
    r = score_ranked.score(play_run(tmp / 'good', sets))
    check('2-0, 2-1 and a tie: every game as scripted, reported and uploaded as recorded', r['problems'] == [])
    for p in r['problems']:
        print(f'       {p}')
    # -- the ledge grab limit (G, H, B): the reports' winner by the rule, the recordings ties, the PC Dolphin's reports
    ledge = run_sweep.ranked_plan(['BHGW', 'GHH'])
    d = play_run(tmp / 'ledge', ledge)
    r = score_ranked.score(d)
    for p in r['problems']:
        print(f'       {p}')
    check('BHGW and GHH: each ledge game timed out, a tie on stocks, the fake credited by the rule, the sets 2-1: no problem',
          r['problems'] == [] and len(r['games']) == 7)
    def pc_log(rows):
        lines = []
        for s, games in rows:
            lines += [f'Match ID: m{s}', f'Reporting match status update: m{s}, Status: connecting']
            lines += [f'Frames: 100, GameIdx: {i}, TiebreakIdx: {t}, WinnerIdx: {w}, StageId: 3, GameEndMethod: {m}'
                      for i, t, w, m in games]
        (d / 'dolphin-online.log').write_text('\n'.join(lines) + '\n')
    right = [(1, [(1, 0, -1, 1), (1, 1, 1, 1), (2, 0, 0, 1), (3, 0, 1, 2)]), (2, [(1, 0, 0, 1), (2, 0, 1, 1), (3, 0, 1, 1)])]
    pc_log(right)
    r = score_ranked.score(d)
    check('the PC Dolphin reporting each ledge game\'s winner by the rule, by the timer: no problem', r['problems'] == [])
    pc_log([(1, [(1, 0, -1, 1), (1, 1, -1, 1), (2, 0, 0, 1), (3, 0, 1, 2)]), right[1]])
    r = score_ranked.score(d)
    check('the PC Dolphin reporting H as a tie: flagged', any('reported winner -1' in p for p in r['problems']))

    # -- faults injected into the Wii's requests (run_sweep.py --ranked-fault), each held to what it causes
    def faulted(name, plan, faults, **kw):
        r = score_ranked.score(play_run(tmp / name, run_sweep.ranked_plan(plan), faults=faults, **kw))
        for p in r['problems']:
            print(f'       {p}')
        return r
    r = faulted('f-game-retry', ['2-0', '2-1'], {'game': ['ok', 'http500', 'errors_with_data', 'false']})
    check('--ranked-fault game=ok,http500,errors_with_data,false: game 2\'s report resent (queue.rs, the Wii\'s too), '
          'stored and uploaded on its fourth attempt, Ranked on: no problem',
          r['problems'] == [] and r['games'][1]['report'] == 'ok' and r['games'][1]['upload'] != 'none (a fault)'
          and len(r['games']) == 5)
    r = faulted('f-game-exhausted', ['2-0', '2-1'], {'game': ['ok'] + ['http500'] * 5})
    check('game 2\'s report failed five times: given up, its report and replay counted, the next set played: '
          'no problem', r['problems'] == [] and len(r['games']) == 5
          and r['games'][1]['report'] == 'refused by a fault' and len(r['faults']['accepted']) == 1)
    r = faulted('f-game-short', ['2-0'], {'game': ['ok', 'http500']}, once=True)
    check('a report given up after one failed attempt: flagged (the Wii tries five times)',
          any('no report' in p or 'missing report' in p for p in r['problems']))
    r = faulted('f-denied', ['2-0', '2-1'], {'game': ['ok', 'http403']}, once=True, sets_played=1, ended_early=True)
    check('--ranked-fault game=ok,http403: game 2\'s report denied, not resent, Ranked off, the run ended after set 1: '
          'no problem', r['problems'] == [] and len(r['games']) == 2 and r['games'][1]['report'] == 'refused by a fault')
    r = faulted('f-denied-on', ['2-0', '2-1'], {'status': ['ok', 'http401']}, once=True)
    check('a status denied, and a set played after it: flagged (a denial turns Ranked off until a restart)',
          any('Ranked searched again' in p for p in r['problems']))
    r = faulted('f-status', ['2-0'], {'status': ['ok', 'ok', 'http500']})
    check('--ranked-fault status=ok,ok,http500: game_start_1 refused and not stored, counted, no problem',
          r['problems'] == [] and r['statuses']['1'] == ['connecting', 'game_setup_1', 'game_setup_2', 'game_start_2',
                                                         'normal_completion'])
    r = faulted('f-terminal', ['2-0'], {'status': ['ok'] * 5 + ['errors']})
    check('the completion refused by a fault: its missing terminal counted, no problem', r['problems'] == [])
    r = faulted('f-put', ['2-0'], {'put': ['http500']})
    check('--ranked-fault put=http500: game 1\'s replay refused, counted, no problem',
          r['problems'] == [] and r['games'][0]['upload'] == 'none (a fault)')
    r = faulted('f-no-url', ['2-0'], {'game': ['no_url', 'slow:300'], 'status': ['chunked', 'fragmented']},
                once=True)
    check('no_url, a short slow answer, chunked: clean, game 1\'s replay not uploaded (no URL), no problem',
          r['problems'] == [] and r['games'][0]['upload'] == 'none (a fault)')
    r = faulted('f-unfired', ['2-0'], {'rank': ['errors']})
    check('a fault requested that never fired: flagged', any('never fired' in p for p in r['problems']))
    r = faulted('f-off', ['2-0', '2-1'], {'game': ['ok', 'http500'], 'status': ['ok', 'errors']}, sets_played=1,
                ended_early=True)
    check('Ranked turned off after a game report resent and a status dropped, no denial: flagged',
          any('no denial' in p for p in r['problems']))
    with rf.RankedFake(rf.LiveScript((trf.P1, trf.P2)), tmp / 'f-ua', faults={'status': ['http500']},
                       fault_user_agent='SlippWii/') as fake:
        pc, wii = trf.Client(fake, trf.P1, ua=trf.DOLPHIN_UA), trf.Client(fake, trf.P2)
        check('the faults are the Wii\'s only: Slippi Dolphin\'s status answered, then the Wii\'s refused',
              pc.report_status('connecting') and not wii.report_status('connecting')
              and fake.oracle.report()['faults_injected'] == [{'op': 'status', 'kind': 'http500', 'status': 'connecting',
                                                                'set': 1}])
    for bad in ('profiles=lost', 'game=slow:x', 'game=teapot', 'vote=ok'):
        try:
            run_sweep.ranked_faults([bad])
            check(f'--ranked-fault {bad} refused', False)
        except SystemExit:
            check(f'--ranked-fault {bad} refused', True)
    # -- the PC's quit (run_sweep.py --ranked-pc-quits): the plan up to it, its set held to Slippi's code
    sets2 = run_sweep.ranked_plan(['2-0', '2-1'])
    for spec, want in (('2.2:play', "['connecting', 'game_setup_1', 'game_start_1', 'game_setup_2', 'game_start_2', "
                                    "'abnormal_completion']"),
                       ('2.2:setup', None), ('1.1:setup', None), ('1.1:play', None)):
        q = run_sweep.ranked_pc_quit(spec, sets2)
        r = score_ranked.score(play_run(tmp / f'quit-{spec[:3]}-{q["when"]}', sets2, quit=q))
        for p in r['problems']:
            print(f'       {p}')
        check(f'--ranked-pc-quits {spec}: the plan up to the quit, its set as Slippi\'s code sends it: no problem',
              r['problems'] == [] and len(r['games']) == q['play'] + (q['when'] == 'play')
              and (want is None or str(r['pc_quit']['expected']['statuses']) == want))
    class Proc:
        killed = 0

        def kill(self):
            self.killed += 1
    q, proc, log, rem = dict(run_sweep.ranked_pc_quit('2.1:setup', sets2), delay_s=0), Proc(), tmp / 'pc.log', tmp / 'w.log'
    run_sweep.pc_quit_counts(q, log, rem, wii=True)
    log.write_text('I: Reporting match status update: m1, Status: game_setup_1\n')
    rem.write_text('wii | 1.0 ranked: admitted\nwii | 2.0 ranked: game_setup_1 1.0: sent (0, HTTP 200)\n')
    steps = [run_sweep.pc_quit_step(q, proc, time.time())]
    with open(log, 'a') as f:
        f.write('I: Reporting match status update: m2, Status: game_setup_1\n')
    steps.append(run_sweep.pc_quit_step(q, proc, time.time()))  # (the PC's second; the Wii's not yet)
    with open(rem, 'a') as f:
        f.write('wii | 9.0 ranked: admitted\nwii | 9.5 ranked: game_setup_1 1.0: sent (0, HTTP 200)\n')
    steps += [run_sweep.pc_quit_step(q, proc, time.time()) for _ in range(3)]
    with open(rem, 'a') as f:
        f.write('wii | 30.0 ranked: admitted\n')
    steps.append(run_sweep.pc_quit_step(q, proc, time.time()))
    check('the quit\'s steps: set 2\'s game_setup_1 on both sides, one kill, the run ends at the next search',
          steps == [False, False, False, False, False, True] and proc.killed == 1 and q['recovered_s'] is not None
          and q['late'] is False)
    q = run_sweep.ranked_pc_quit('1.2:setup', sets2)
    r = score_ranked.score(play_run(tmp / 'quit-normal', sets2, quit=q, quit_statuses=['normal_completion']))
    check('a quit in GameSetup answered with a normal completion: flagged',
          any('Slippi\'s code sends' in p for p in r['problems']))
    base = tmp / 'quit-baseline'
    base.mkdir()
    (base / 'opponent-online.log').write_text('\n'.join([
        'W[SLIPPI_ONLINE]: Match ID: m1', 'I: Reporting match status update: m1, Status: game_setup_1',
        'I: Reporting match status update: m1, Status: game_start_1',
        'E: Mode: 0 / 0, Frames: 900, GameIdx: 1, TiebreakIdx: 0, WinnerIdx: 1, StageId: 31, GameEndMethod: 2, LRASInitiator: -1',
        'I: Reporting match status update: m1, Status: game_setup_2', 'I: Reporting set completion: m1']) + '\n')
    got = score_ranked.standin_set(base, 1)
    check('a --baseline stand-in\'s set from its log: statuses, its completion, its reports',
          got == {'statuses': ['game_setup_1', 'game_start_1', 'game_setup_2', 'completion'], 'reports': [[1, 0, 1, 2]]})
    wii_r = {'pc_quit': {'quit': q, 'record': {'statuses': ['connecting', 'game_setup_1', 'game_start_1', 'game_setup_2',
                                                            'abnormal_completion'], 'reports': [[1, 0, 1, 2]]}}}
    base_r = {'pc_quit': {'quit': q, 'record': got}}
    check('--against: the Wii\'s quit set as Slippi Dolphin\'s in the same seat: no difference',
          score_ranked.against(wii_r, base_r) == [])
    wii_r['pc_quit']['record']['reports'] = []
    check('--against: a report the Wii left out: flagged', len(score_ranked.against(wii_r, base_r)) == 1)
    # (Slippi Dolphin 3.7.0 in the Wii's seat logged its set completion twice, 0.8 s apart: run 20261216-114404)
    with open(base / 'opponent-online.log', 'a') as f:
        f.write('I: Reporting set completion: m1\n')
    twice, probs = score_ranked.standin_set(base, 1), []
    score_ranked.judge_quit(base, None, sets2, dict(q, killed=True, recovered=True), probs)
    wii_r['pc_quit']['record']['reports'] = [[1, 0, 1, 2]]
    check('the stand-in\'s completion logged twice (the baseline\'s own record): no problem, and --against counts it once',
          twice['statuses'][-2:] == ['completion', 'completion'] and probs == []
          and score_ranked.against(wii_r, {'pc_quit': {'quit': q, 'record': twice}}) == [])
    # -- the Wii's player leaving mid-set (run_sweep.py --ranked-wii-exits): the leaving side held to Slippi Dolphin's
    # ~CEXISlippi (abandoned once, nothing after), the PC Dolphin that remains to its end against a PC that left
    def dolphin_log(plan, q, leaving=False):
        """A Slippi Dolphin's log of the sets up to the exit: the PC's (it remains: the game in play reported, its
        completion) or, leaving, the stand-in's (its statuses, then its ~CEXISlippi's line)."""
        out = []
        for s_no in range(1, q['set'] + 1):
            out.append(f'W[SLIPPI_ONLINE]: Match ID: m{s_no}')
            for k, p in enumerate(plan):
                if p[4] != s_no or (s_no == q['set'] and k > q['play']):
                    continue
                g = p[5]
                cut = s_no == q['set'] and k == q['play']
                for st in (f'game_setup_{g}', f'game_start_{g}')[:1 if cut and q['when'] == 'setup' else 2]:
                    out.append(f'I: Reporting match status update: m{s_no}, Status: {st}')
                if not (cut and (leaving or q['when'] == 'setup')):
                    out.append(f'E: Mode: 0 / 0, Frames: 900, GameIdx: {g}, TiebreakIdx: 0, WinnerIdx: 0, StageId: 31, '
                               f'GameEndMethod: {7 if cut else 2}, LRASInitiator: -1')
            out.append(f'E: Exit during in-progress ranked game: m{s_no}' if leaving and s_no == q['set']
                       else f'I: Reporting set completion: m{s_no}')
        return '\n'.join(out) + '\n'
    for spec in ('2.2:play', '2.1:setup', '1.2:setup', '1.1:play'):
        q = run_sweep.ranked_pc_quit(spec, sets2, 'wii')
        d = play_run(tmp / f'exit-{spec[:3]}-{q["when"]}', sets2, quit=q, quit_statuses=['abandoned'])
        (d / 'dolphin-online.log').write_text(dolphin_log(sets2, q))
        r = score_ranked.score(d)
        for p in r['problems']:
            print(f'       {p}')
        check(f'--ranked-wii-exits {spec}: abandoned once, nothing after, back in 9 s, the PC Dolphin\'s set as against a PC '
              'that left, a replay not yet uploaded lost with the exit: no problem', r['problems'] == []
              and r['pc_quit']['expected']['statuses'][-1] == 'abandoned')
    q = run_sweep.ranked_pc_quit('2.2:play', sets2, 'wii')
    for name, statuses, edit, key in (
            ('completion', ['abnormal_completion'], None, 'Slippi Dolphin sends'),
            ('report-after', ['abandoned'], lambda d: open(d / 'wii.log', 'a').write(
                '61.500 ranked: game report 1.0: sent (0, HTTP 200)\n'), 'after the exit request'),
            ('not-back', ['abandoned'], lambda d: (d / 'ranked-wii-exit.json').write_text(json.dumps(
                dict(json.loads((d / 'ranked-wii-exit.json').read_text()), back_s=None))), 'Homebrew Channel'),
            ('pc-normal', ['abandoned'], lambda d: (d / 'dolphin-online.log').write_text(
                dolphin_log(sets2, q).replace('GameEndMethod: 7', 'GameEndMethod: 2').rsplit('E: Mode', 1)[0]
                + 'I: Reporting set completion: m2\n'), 'the PC Dolphin')):
        d = play_run(tmp / f'exit-bad-{name}', sets2, quit=q, quit_statuses=statuses)
        (d / 'dolphin-online.log').write_text(dolphin_log(sets2, q))
        if edit:
            edit(d)
        refused(f'--ranked-wii-exits: {name}', score_ranked.score(d)['problems'], key)
    wii_r = score_ranked.score(tmp / 'exit-2.2-play')
    base = tmp / 'exit-baseline'
    base.mkdir()
    (base / 'opponent-online.log').write_text(dolphin_log(sets2, q, leaving=True))
    (base / 'dolphin-online.log').write_text(dolphin_log(sets2, q))
    probs = []
    base_r = {'pc_quit': score_ranked.judge_exit(base, None, sets2, dict(q, killed=True, recovered=True), probs)}
    check('a --baseline stand-in closed in play: abandoned once after its statuses, the PC Dolphin\'s set as against a '
          'PC that left: no problem, and --against finds the Wii\'s exit the same',
          probs == [] and base_r['pc_quit']['record']['statuses'][-1] == 'abandoned'
          and score_ranked.against(wii_r, base_r) == [])
    base_r['pc_quit']['opponent']['record']['reports'] = []
    check('--against: the PC Dolphin reported otherwise against the stand-in: flagged',
          len(score_ranked.against(wii_r, base_r)) == 1)
    try:
        run_sweep.ranked_pc_quit('1.3:play', sets2, 'wii')
        check('--ranked-wii-exits 1.3:play (no game 3 in a 2-0) refused', False)
    except SystemExit as e:
        check('--ranked-wii-exits 1.3:play (no game 3 in a 2-0) refused', '--ranked-wii-exits' in str(e))
    # (a match ended at the CSS before the first set, its connecting all: the sets after it held to their own
    # matches, not one off; then as a fake from before its report named matches: by their uploads)
    drop = play_run(tmp / 'dropped', sets, dropped=True)
    r = score_ranked.score(drop)
    check('a match dropped at the CSS first: no problem, the fake\'s set 1 named dropped, the rest as scripted',
          r['problems'] == [] and r['dropped_matches'] == [1] and 'Matches dropped before their first game (the fake\'s '
          'set 1)' in score_ranked.markdown(r))
    for p in r['problems']:
        print(f'       {p}')
    o = json.loads((drop / 'ranked-fake/oracle.json').read_text())
    for st in o['sets']:
        del st['match']
    (drop / 'ranked-fake/oracle.json').write_text(json.dumps(o))
    r = score_ranked.score(drop)
    check('the same from a fake\'s report without matches: by its uploads', r['problems'] == []
          and r['dropped_matches'] == [1])
    check('the scorer\'s rows: set, game and tiebreak of each game',
          [(g['set'], g['game'], g['tiebreak']) for g in r['games']] == [(x[4], x[5], x[6]) for x in sets]
          and all(g['upload'].startswith('matches') and g['report'] == 'ok' for g in r['games']))
    md = score_ranked.markdown(r)
    check('its section names no match, account or path', 'mode.ranked' not in md and 'local-test' not in md
          and str(tmp) not in md and 'unverified' in md)

    def flip(s, index, tiebreak, raw):
        return raw[:100] + bytes((raw[100] ^ 1,)) + raw[101:] if (s, index, tiebreak) == (3, 1, 1) else raw
    r = score_ranked.score(play_run(tmp / 'altered', sets, alter=flip))
    refused('an upload whose raw events differ from the recording', r['problems'], 'set 3 game 1 tiebreak 1: the upload')
    wrong = [x if (x[4], x[5]) != (2, 2) else x[:3] + ('W',) + x[4:] for x in sets]
    played = play_run(tmp / 'scripted', sets)
    (played / 'plan.json').write_text(json.dumps(wrong))
    refused('a game that ended otherwise than scripted', score_ranked.score(played)['problems'], 'set 2 game 2: scripted W')
    r = score_ranked.score(play_run(tmp / 'status', sets, skip_status='game_start_2'))
    refused('a set whose statuses miss one', r['problems'], 'statuses were')
    # a game the opponent left (its Dolphin gone mid-game, J1213-034 lane 3): the report's winner is -3, as
    # Slippi's code writes it on both sides; the recording's own end is an LRAS in the opponent's name
    left = {'method': score_ranked.METHOD_LRAS, 'lras': 1 - score_ranked.WII, 'winner': -1}
    check('a game the opponent left: reported -3 (Slippi\'s disconnect), not the recording\'s -1',
          score_ranked.report_winner(left, True) == -3 and score_ranked.report_winner(left, False) == -1
          and score_ranked.report_winner(dict(left, lras=score_ranked.WII), True) == -1
          and score_ranked.report_winner(dict(left, method=score_ranked.METHOD_GAME, winner=1), True) == 1)
    # the short-TTL fixture: set 2 game 1's URL lives 1 s; uploaded after it (refused 400), or not sent at all
    two = run_sweep.ranked_plan(['WLW:dwell', 'WTW'])
    ttl = play_run(tmp / 'ttl', two, url_ttl={2: 1}, late={(2, 1, 0)})
    r = score_ranked.score(ttl)
    t = r['upload_timing']
    check('a short-TTL URL used after its life: refused as expired, counted, not a problem',
          r['problems'] == [] and t['counts']['refused_expired'] == 1 and t['counts']['stored'] == len(two) - 1
          and t['hypothetical_ttl_s'] == 1 and next(g for g in r['games'] if (g['set'], g['game'], g['tiebreak'])
                                                    == (2, 1, 0))['upload'].startswith('refused'))
    for p_ in r['problems']:
        print(f'       {p_}')
    r = score_ranked.score(play_run(tmp / 'ttl-skip', two, url_ttl={2: 120}, skip={(2, 1, 0)}))
    check('a short-TTL URL a kernel never sent (it read the expiry): counted, not a problem',
          r['problems'] == [] and r['upload_timing']['counts']['short_ttl_not_sent'] == 1)
    r = score_ranked.score(play_run(tmp / 'no-ttl-skip', two, skip={(2, 1, 0)}))
    refused('an ordinary URL never sent', r['problems'], 'set 2 game 1: no upload')
    # when each upload ended, from the Wii's log: before the next play's start or after it; never in play
    lines = ['(3 log lines dropped)', '10.000 ranked: a set opens (port 2)',
             '11.000 exi: this game rolls back from frame 2 (test lag 0 frames, spikes 0 ms)',
             '60.000 ranked: game report 1.0: sent (0, HTTP 200)',
             "62.000 ranked: game 1.0's replay stopped for the next game, again later (-10): 9 bytes (0 sent)",
             '66.000 exi: this game rolls back from frame 3 (test lag 0 frames, spikes 0 ms)',
             '120.000 ranked: game report 2.0: sent (0, HTTP 200)',
             "121.000 ranked: game 2.0's replay uploaded (0): 9 bytes (9 sent), PUT 1 ms (0 KB/s; 0, HTTP 200)",
             "122.000 ranked: game 1.0's replay uploaded (0): 9 bytes (9 sent), PUT 1 ms (0 KB/s; 0, HTTP 200)",
             '125.000 exi: this game rolls back from frame 2 (test lag 0 frames, spikes 0 ms)',
             '180.000 ranked: game report 3.0: sent (0, HTTP 200)',
             "185.000 ranked: game 3.0's replay uploaded (0): 9 bytes (9 sent), PUT 1 ms (0 KB/s; 0, HTTP 200)",
             "190.000 ranked: the search waited 4210 ms for the last set's uploads (0 left)"]
    (ttl / 'wii.log').write_text('\n'.join(lines) + '\n')
    r = score_ranked.score(ttl)
    rows = {(u['set'], u['game']): u for u in r['upload_timing']['uploads']}
    check('set 1 from the Wii\'s log: game 1 later (1 cut), game 2 in its gap, game 3 after the set (its gap); '
          'none in play; the search\'s wait read',
          (rows[(1, 1)]['ended'], rows[(1, 1)]['cuts']) == ('later', 1) and rows[(1, 2)]['ended'] == 'first gap'
          and rows[(1, 3)]['ended'] == 'first gap' and r['upload_timing']['counts']['in_play'] == 0
          and r['upload_timing']['search_waits_ms'] == [4210] and r['problems'] == [])
    inplay = lines[:6] + ["70.000 ranked: game 1.0's replay uploaded (0): 9 bytes (9 sent), PUT 1 ms (0 KB/s; 0, HTTP 200)"] + lines[6:]
    inplay.remove(lines[8])
    (ttl / 'wii.log').write_text('\n'.join(inplay) + '\n')
    refused('an upload that ended in play', score_ranked.score(ttl)['problems'], 'set 1 game 1: its upload ended in play')
    # (game 2's report failed, its play ended at the kernel's game-end line: game 1's upload after it is not in play;
    # runs 20261216-120011-L3 and 20261216-120118-L2 counted every later upload in play)
    failed = [l for l in lines if "game 2.0's replay" not in l]
    k = failed.index('120.000 ranked: game report 2.0: sent (0, HTTP 200)')
    failed[k:k + 1] = ['119.500 exi: Ranked: game 2 (tiebreak 0), method 2: its report queued (0)',
                       '120.000 ranked: game report 2.0: failed (-2302, HTTP 500)']
    (ttl / 'wii.log').write_text('\n'.join(failed) + '\n')
    t = score_ranked.score(ttl)['upload_timing']
    rows = {(u['set'], u['game']): u for u in t['uploads']}
    check('a report that failed, then an upload after its game: not in play (the play closed at its game\'s end)',
          t['counts']['in_play'] == 0 and rows[(1, 1)]['ended'] == 'later'
          and not any('ended in play' in p for p in score_ranked.score(ttl)['problems']))
    lines.insert(6, '(2 log lines dropped)')
    (ttl / 'wii.log').write_text('\n'.join(lines) + '\n')
    rows = {(u['set'], u['game']): u for u in score_ranked.score(ttl)['upload_timing']['uploads']}
    check('lines dropped between a report and its upload: when it ended is unknown, not guessed',
          rows[(1, 2)]['ended'] == 'unknown' and rows[(1, 3)]['ended'] == 'first gap')
    md = score_ranked.markdown(score_ranked.score(ttl))
    check('the uploads\' table in the section, naming no URL or account', '| Set | Game | Tiebreak | URL life' in md
          and 'storage.slippwii' not in md and 'local-test' not in md)
    (played / 'wii-replays' / 'wii-03.slp').unlink()
    refused('a game with no recording', score_ranked.score(played)['problems'], 'no recording')

    # -- a recording never closed (its length 0), cut inside an event: Slippi Dolphin's of a game played on
    # past its disconnect (run 20261215-122402-L4, whose scoring stopped at it)
    raw = recording('m', 1, 0, 32, 7, (4, 4), (0.0, 0.0))
    cut = tmp / 'cut.slp'
    cut.write_bytes(rf.WRAP_HEAD + struct.pack('>I', 0) + raw[:-6 - 20])
    rec = score_ranked.recording(cut)
    check('a recording cut inside an event: read up to its last whole one, unclosed, no Game End',
          rec['method'] is None and rec['stage'] == 32 and not slp_compare.finalized(cut)
          and slp_rollbacks.rollbacks(cut)['frames'] == 0 and slp_compare.finalized(played / 'wii-replays' / 'wii-01.slp'))

    # -- a side's end past the other's, by the quality rule's disconnect: past the rollback limit from the other's
    # last input (its end and its delay frames) only is it played on (run 20261215-184715-L2, set 3 game 2: the
    # Wii 9 frames past the PC's end at the PC's 2 delay frames, waiting at the limit for a DISCONNECT sent again)
    def ended(last, method=7, back=None):
        sizes = {0x36: 0x2F8, 0x3A: 8, 0x39: 6}
        raw = bytearray(b'\x35' + bytes((1 + 3 * len(sizes),)) + b''.join(bytes((c,)) + struct.pack('>H', n)
                                                                         for c, n in sizes.items()))
        raw += b'\x36' + bytes(0x2F8)
        frames = list(range(-123, last + 1))
        if back:  # (a rollback: from frame back[0] to back[1], then on)
            k = frames.index(back[0]) + 1
            frames[k:k] = range(back[1], back[0] + 1)
        for f in frames:
            raw += b'\x3A' + struct.pack('>ii', f, f - 1)
        raw += b'\x39' + bytes((method,)) + bytes(5)
        path = tmp / f'ended-{last}-{method}-{back}.slp'
        path.write_bytes(rf.wrap_raw(bytes(raw)))
        return path
    pc, wii9, wii10 = ended(896), ended(905), ended(906)
    check('a Wii 9 frames past the PC\'s end at its 2 delay frames: not played on; without them, played on',
          score_ranked.played_on(wii9, pc, (1, 2)) is None
          and score_ranked.played_on(wii9, pc) == {'side': 'a', 'frames': 9, 'rollback': False})
    check('10 frames past it: played on, no rollback at it', score_ranked.played_on(wii10, pc, (1, 2))
          == {'side': 'a', 'frames': 10, 'rollback': False})
    # (Slippi's own play-on: the disconnect's frame loaded again, the game on to a KO; its last rollback past the PC's
    # end, within that reach: run 20261215-211710-L2, set 2 game 1, from 1200 to 1198 at the PC's end 1196)
    pc2 = ended(1196)
    on = score_ranked.played_on(ended(7615, 2, (1200, 1198)), pc2, (1, 2))
    check('a Wii\'s last rollback from 1200 to 1198 at the PC\'s end 1196, then 6419 frames on: Slippi\'s own',
          on == {'side': 'a', 'frames': 6419, 'rollback': True})
    check('the same rollback well before the end (from 1100 to 1098): no rollback at it', score_ranked.played_on(
          ended(7615, 2, (1100, 1098)), pc2, (1, 2))['rollback'] is False)

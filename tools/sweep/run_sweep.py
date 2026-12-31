"""Automated Wii-vs-Dolphin sweep: the Wii and a local copy of Slippi
Dolphin play each other by themselves (the autoplay), round after round,
across stages and characters; every game's two replays are compared and the
Wii's own log is kept. Everything stays on this PC and the LAN: the fake
matchmaking server, dummy accounts, no Slippi servers.

    python tools/sweep/run_sweep.py [--rounds N] [--lras-s S] [--wii-ip IP]
    (then open the Homebrew Channel on the Wii; the build is sent to it)

Steps: plan -> autoplay codes for both sides -> a TEST build of Nintendont
(compiled-in test settings and the autoplay; the repo's own files are put
back right after) -> fake server + Dolphin copy + Wii boot + replay mirror
-> waits for the rounds -> report in build/sweep/runs/<stamp>/report.md.

Unattended: the run stops early on a crash, panic or stall in the
Wii's log, and at the end the Wii goes back to the Homebrew Channel by itself
(test_control, tools/ppc/exit.s; a crash goes back on its own), ready
for the next run. With --rollback LAG the Wii rolls back, its opponent's
inputs shown LAG frames late (test_lag_frames); with --spike MS as well,
held back MS every 5 s, as in a lag spike (test_spike_ms).

With --ranked-local (tests only, everything local) the two bots play Ranked sets: the Wii's test
build shows Ranked and its bot (autoplay.c built with AP_RANKED) chooses it, the PC player is a Ranked
copy of Slippi Dolphin 3.7.0 (dolphin_copy.make ranked: its other names patched too), the fake
matchmaking server admits the two dummy accounts to Ranked, and the fake Slippi services
(ranked_fake.py, a live script) take the Wii's reports and uploads. --ranked-sets names the sets, from
the Wii's side (2-0, 2-1, 0-2, 1-2, tie, or the games as W, L and T); each bot strikes, bans and picks
with a player's buttons and plays each game to its scripted end. tools/sweep/score_ranked.py scores
them after (ranked.json, and a Ranked section in report.md). Slippi Dolphin's own reports cannot reach
the fake (its API names are patched to names that never resolve, and its client trusts only the real
roots): they are marked unverified. Ranked needs the check of the Wii's disc image, which the loader
runs at every online boot whose card has none cached (MD5 and SHA-1, a few minutes; disc-hash.txt: how
long the Wii was unheard after its build): the run's own boot passes it a test argument that runs it
unattended.

With --human a person plays the Wii, against the PC's bot: to feel a connection
(--net) rather than measure one. Enter the bot's code (PEER#002) in Direct on the
Wii, and pick a character. It runs until --rounds games are over or a file named
"stop" appears in the run's directory; D-pad presses are marked in the record.
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
NIN = ROOT / 'Nintendont'
OUT = ROOT / 'build/sweep'
TOOLS = Path(os.environ.get('SLIPPWII_TEST_TOOLS', ROOT.parent / 'slippi-3ds/native-3ds/build/slippi-tools'))
ISO = Path(os.environ.get('SLIPPWII_ISO', Path.home() / 'Downloads/SSB/SSBMv102.iso'))  # the NTSC 1.02 disc image
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / 'tools'))
import dolphin_copy  # noqa: E402
import capture_card  # noqa: E402
import decode_marker  # noqa: E402
import slippi_version  # noqa: E402
import unthrottle  # noqa: E402
import lane  # noqa: E402  (which Wii of a farm: its ports, its processes)

# CSS icon index -> name (Melee's CSS icon table, 0x803F0B24)
CHARS = {0: 'Dr. Mario', 1: 'Mario', 2: 'Luigi', 3: 'Bowser', 4: 'Peach', 5: 'Yoshi', 6: 'DK', 7: 'Falcon',
         8: 'Ganondorf', 9: 'Falco', 10: 'Fox', 11: 'Ness', 12: 'Ice Climbers', 13: 'Kirby', 14: 'Samus',
         15: 'Zelda', 16: 'Link', 17: 'Young Link', 18: 'Pichu', 19: 'Pikachu', 20: 'Jigglypuff', 21: 'Mewtwo',
         22: 'Game & Watch', 23: 'Marth', 24: 'Roy'}
# SSS icon index -> (name, stage id in replays)
STAGES = {24: ('Battlefield', 31), 25: ('Final Destination', 32), 26: ('Dreamland', 28),
          18: ('Pokemon Stadium', 3), 8: ('Fountain of Dreams', 2), 6: ("Yoshi's Story", 8),
          0x40 | 18: ('Pokemon Stadium (frozen)', 3)}  # (0x40: the bot presses Z on it first: Slippi's toggle)
# Characters with randomness or extra state first: they matter most.
ORDER = [12, 4, 22, 2, 14, 5, 19, 10, 9, 23, 15, 20, 7, 8, 0, 1, 6, 3, 16, 17, 11, 13, 18, 21, 24]
WII_CODE, DOLPHIN_CODE = 'WIIT#001', 'PEER#002'
TEST_DEFINES = ''  # lines before a test build's settings (two_wiis.py: the second Wii's account)
WII_PORT = 41234  # the Wii's session port in sweeps (local_port): where "SLPWII EXIT" goes
# --net: the PC player's Dolphin plays from PC_PORT, the stand-in Dolphin
# (--baseline) from STANDIN_PORT; the relay (net_relay.py) holds the address
# each one's opponent is given, and passes the packets on, late. The
# Dolphins then reach the fake matchmaking server at 127.0.0.1: it answers
# from where they play, and this PC's address there is the relay's.
PC_PORT, STANDIN_PORT = lane.PC_PORT, lane.STANDIN_PORT  # 51500, 51600 (lane.py: other lanes, other ports)
FAILURES = re.compile(r'CRASH:|PANIC|rb MISS|rb LOST|rb VERIFY|rb WALK [1-9]|PAD SENT AHEAD IS WRONG|PAD PLAYED IS NOT THE ONE SENT|PPC HUNG|GAME STUCK')  # (a desync is reported, the games go on)
STALL_S = 120  # no Wii log line for this long once its games started: stuck
STALL_FIRST_S = 300  # before them (matchmaking, a first boot)
# The Wii's matchmaking (Slippi's WebSocket service; 3.6.4's ENet one is retired): the test server's WebSocket
# port, TLS in front of it, two STUN servers, the certificate's name
WS_PORT, TLS_PORT, STUN_PORTS, NEXT_HOST = lane.WS_PORT, lane.TLS_PORT, (3478, 3479), 'matchmaking.slippwii.test'
MM_PORT, LOG_PORT = lane.MM_PORT, lane.LOG_PORT  # the matchmaking server's and the Wii's log's: 43113, 51450 on lane 1
# (SLIPPWII_LOBBY_MM: another build of it, e.g. one with the Ranked fixtures, without replacing the shared one)
LOBBY_MM = Path(os.environ.get('SLIPPWII_LOBBY_MM') or Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc/so_pc_lobby_mm.exe')
# --ranked-local's, unless SLIPPWII_LOBBY_MM names one: a build with the Ranked fixtures (--ranked-fixture) in a folder of
# its own, since the shared one may be older (a farm's lanes get no environment of a session's). Made by
# OUT="$TEMP/slippi_online_pc_ranked" sh Nintendont/kernel/slippi_online/tests/pc/build.sh
RANKED_LOBBY_MM = Path(os.environ.get('SLIPPWII_LOBBY_MM')
                       or Path(os.environ.get('TEMP', '/tmp')) / 'slippi_online_pc_ranked/so_pc_lobby_mm.exe')
GAME_EVENTS = re.compile(r'rolls back|waits for inputs|game over')  # a game started or ended
MENU_EXIT = re.compile(r"exit: the menu's (Exit|Update) asked")  # --menu-exit: the bot said yes to Exit, or chose Update
IDLE_MARGIN_S = 120  # past a game's length (--lras-s) with no game starting or ending: stuck in the menus


def pc_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(('192.0.2.1', 9))
        return s.getsockname()[0]
    finally:
        s.close()


# --ranked-local (tests only). A set from the Wii's side: W it wins a game (its opponent loses its stocks),
# L it loses one, T a tie (the timer ends a game nobody was KO'd in; the same game is played again, one
# stock, as its tiebreak). Slippi's sets are best of three (slippi-ssbm-asm Online Scene main.asm).
RANKED_SETS = {'2-0': 'WW', '2-1': 'WLW', '0-2': 'LL', '1-2': 'LWL', 'tie': 'TWW'}
# The stages the bots aim at, as Melee's ids: game 1's from the five struck (each bot strikes the others),
# a later game's from the six to ban and pick (the loser picks it, unless banned or Dave's rule takes it)
RANKED_STRIKE_AIMS = (31, 32, 28, 2, 8)
RANKED_PICK_AIMS = (3, 28, 2, 8, 32, 31)
STAGE_ICON = {sid: icon for icon, (_, sid) in STAGES.items() if not icon & 0x40}  # stage id -> its SSS icon (STAGES' key)
# The fake Slippi services' port, one a farm lane (as JOB I's)
RANKED_PORT = lane.port(8444)
# --ranked-local: the Wii's replays captured and uploaded, 'on' (the release's behaviour). Another value only
# on a farm job's control arm (a commit of its own), the scorer told to expect no upload
# (RUN/ranked-no-capture.txt): 'off', the kernel told test_ranked_no_capture=1 (nothing compressed, no
# upload); 'discard', test_ranked_discard=1 (every replay compressed and checked in play as on, then
# dropped: the encoder's cost without the pool's or the uploads').
RANKED_CAPTURE = 'on'
# --ranked-local: the longest wait, after the last game, for the Wii's last set to close (each game's
# upload made or given up: the kernel's "ranked: the set is over"). J1213-032 ended its runs 5 s after
# the last game and lost set 3's uploads to the exit (about 22 s of them).
RANKED_CLOSE_WAIT_S = 180
# The Wii's refusal of a Ranked search once a report or status of the boot could not be delivered (so_ranked_job.c
# so_rkj_admit; set_error logs it as a REPORT line)
RANKED_OFF = 'Ranked is off until SlippWii restarts'
DENIED_LINE = re.compile(r'ranked: (?:game report|\S+) \d+\.\d+: denied \(')  # (so_ranked_job.c: a 401 or 403, Ranked off)
# --ranked-pc-quits: the PC's Slippi Dolphin killed this long after both sides' logs show the game's start (play) or
# its GameSetup's status (setup: Setup minor_load sends it at the scene's load, before the strikes and picks). Play's
# is 8 s, not 20: a scripted game's start to its report is 19 to 29 s (run 20261216-110627-L4; its shortest, 855
# frames), so 20 s lands after some games' end; 8 s is past the 77 frozen frames and the countdown. The
# remaining side then has this long to be searching Ranked again (the Wii's admission waits up to 90 s for the last
# set's uploads: so_ranked_job.c UPLOAD_WAIT_MS)
PC_QUIT_DELAY_S = {'play': 8.0, 'setup': 1.0}
PC_QUIT_RECOVER_S = 180
# A tie's game runs Ranked's whole 8 minutes: both bots idle, 4 stocks and 0% each. (Shortening it with the
# autoplay's --timer-s write desynced the set PC against PC, 2026-12-13: a memory write from the pad hook lands
# on another frame on each side under rollback, so one side ended on time at frame 793 and the other saw a
# desync at frame 812. A tie's length is only Wii time; a desync spoils the set.)
RANKED_TIE_S = 480
# A game's letter in --ranked-sets, the Wii's side: W, L, T, and three tie games (idle to the timer) with someone
# over Ranked's ledge grab limit at the end (build_autoplay.py, autoplay.c ledge_over: the count set, not earned):
# G the Wii over it (the Wii loses), H the PC over it (the Wii wins), B both (stocks and percent decide: equal, a
# tie). What each counts as in the set (SinglesDetermineWinner, docs/RANKED_PLAN.md "Scoring"), and the PC's letter.
RANKED_CREDIT = {'W': 'W', 'L': 'L', 'T': 'T', 'G': 'L', 'H': 'W', 'B': 'T'}
RANKED_MIRROR = {'W': 'L', 'L': 'W', 'T': 'T', 'G': 'H', 'H': 'G', 'B': 'B'}


def ranked_set_spec(spec):
    """A --ranked-sets item's games (RANKED_SETS' name or W/L/T letters) and whether its GameSetup is taken
    as a player takes it: SET, SET:instant (each step at once, the bots' default) or SET:dwell (a player's pause
    before each of a bot's steps: autoplay.c dwell_polls)."""
    games, _, pace = spec.partition(':')
    if pace not in ('', 'instant', 'dwell'):
        sys.exit(f'--ranked-sets {spec}: a set\'s GameSetup is :instant or :dwell')
    return RANKED_SETS.get(games, games), pace == 'dwell'


def ranked_games(spec):
    """[(game index, tiebreak, Wii outcome)] of a set (RANKED_SETS' name or W/L/T letters, with its pace:
    ranked_set_spec), or exits saying why it is not a best-of-three Slippi plays to its end."""
    games, wins, index, tiebreak = [], {'W': 0, 'L': 0}, 1, 0
    letters = ranked_set_spec(spec)[0]
    for n, c in enumerate(letters):
        if c not in RANKED_CREDIT or max(wins.values()) >= 2:
            sys.exit(f'--ranked-sets {spec}: W, L, T, G, H and B only, ending when a side has won two games')
        games.append((index, tiebreak, c))
        if RANKED_CREDIT[c] == 'T':
            tiebreak += 1
            if tiebreak >= 5:  # (GameSetup.c minor_think ends a set at its fifth tiebreak)
                sys.exit(f'--ranked-sets {spec}: Slippi ends a set after 4 tiebreaks of one game')
        else:
            wins[RANKED_CREDIT[c]] += 1
            index, tiebreak = index + 1, 0
    if max(wins.values()) < 2:
        sys.exit(f'--ranked-sets {spec}: a set ends when a side has won two games')
    return games


def ranked_plan(sets, shift=12, stage_shift=0):
    """The games of the sets, in order: (Wii icon, Dolphin icon, SSS icon of the stage aimed at, the Wii's
    outcome, set, game index, tiebreak, GameSetup's pace). A set keeps game 1's characters (the bots keep
    them). The pace (build_autoplay.py DWELLS): '' at once; in a :dwell set 'first' for game 1's strikes,
    'later' for a later game's steps, '' for a tiebreak's (its GameSetup has no strikes or picks to make)."""
    plan = []
    chars = make_plan(len(sets), shift)
    for k, spec in enumerate(sets):
        dwell = ranked_set_spec(spec)[1]
        for index, tiebreak, outcome in ranked_games(spec):
            aims = RANKED_STRIKE_AIMS if index == 1 else RANKED_PICK_AIMS
            stage = aims[(k + index + stage_shift) % len(aims)]
            pace = '' if not dwell or tiebreak else 'first' if index == 1 else 'later'
            plan.append((chars[k][0], chars[k][1], STAGE_ICON[stage], outcome, k + 1, index, tiebreak, pace))
    return plan


def make_plan(rounds, shift=12):
    """Every character on both sides, every legal stage: round i has the Wii
    on ORDER[i], Dolphin on ORDER[i + 12], stage i % 6."""
    stages = list(STAGES)
    plan = []
    for i in range(rounds):
        plan.append((ORDER[i % len(ORDER)], ORDER[(i + shift + i // len(ORDER)) % len(ORDER)], stages[i % len(stages)]))
    return plan


def run(*cmd, **kw):
    if lane.FARM and os.name == 'nt':  # (a build must not take the CPU from another lane's game; its children inherit it)
        kw.setdefault('creationflags', subprocess.BELOW_NORMAL_PRIORITY_CLASS)
    res = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if res.returncode:
        sys.exit(f'{cmd[0]} failed:\n{res.stdout[-2000:]}{res.stderr[-2000:]}')
    return res.stdout


def autoplay_codes(run_dir, plan, args):
    """Both sides' autoplay codes (the Wii's as a C2 code and as Dolphin's
    text, which the --baseline stand-in plays)."""
    # (--menu-latency: the Wii's bot stays on the main menu, pressing the d-pad: autoplay.c's seed 0xEC)
    # (--menu-exit: it goes to the Online Play menu's Exit and says yes: seed 0xEB; or to its Update: 0xEA)
    menu_seed = {'exit': 0xEB, 'update': 0xEA}.get(args.menu_exit)
    if args.ranked_local:
        # the Ranked bot (AP_RANKED); both sides the same games, outcomes mirrored. The Wii's built for size:
        # it then fits beside the player's engine (the boot codes' region: tools/build_online_boot.py)
        swap = RANKED_MIRROR
        for side, col in (('wii', 0), ('dolphin', 1)):
            spec = {'mode': 'ranked', 'lras_s': 0, 'play_s': args.ranked_play_s, 'seed': args.seed * 2 + 1 + col, 'timer_s': args.timer_s,
                    'person': 0 if args.plain_bot else 1,
                    'rounds': [[r[col], STAGES[r[2]][1], r[3] if side == 'wii' else swap[r[3]]] for r in plan],
                    'dwell': [r[7] if len(r) > 7 else '' for r in plan],
                    'stage_dpad': args.stage_dpad and side == 'wii'}
            (run_dir / f'plan-{side}.json').write_text(json.dumps(spec))
            run(sys.executable, HERE / 'build_autoplay.py', '--plan', run_dir / f'plan-{side}.json',
                '--out', run_dir / f'autoplay-{side}', '--port', (args.wii_port - 1) if side == 'wii' else 0,
                *(['--small'] if side == 'wii' else []))
        return
    # A bot's seed is one byte, and autoplay.c keeps 0xEA to 0xEE for its menu tests: seeds 116 to 118
    # would give one bot a menu test instead of games (seed 118 waited 45 minutes on the menus, b137).
    if not 0 <= args.seed <= 125 or {args.seed * 2 + 1, args.seed * 2 + 2} & set(range(0xEA, 0xEF)):
        sys.exit(f'--seed {args.seed}: use 0 to 125, but not 116, 117 or 118 (their bot seeds are the menu tests)')
    for side, col, seed in (('wii', 0, 0xEC if args.menu_latency else menu_seed or args.seed * 2 + 1),
                            ('dolphin', 1, args.seed * 2 + 2)):
        # (--wii-quits-first: the Wii's bot quits 3 s sooner, so it loses each game and picks the next stage)
        lras = max(1, args.lras_s - 3) if args.wii_quits_first and side == 'wii' and args.lras_s else args.lras_s
        spec = {'rounds': [[r[col], r[2]] for r in plan], 'lras_s': lras, 'seed': seed,
                'timer_s': args.timer_s, 'timer_rounds': args.timer_rounds, 'idle_rounds': args.idle_rounds,
                'over_limit': (args.over_limit_p1, args.over_limit_p2),
                'no_text_fix_rounds': args.no_text_fix_rounds, 'person': 0 if args.plain_bot else 1, 'grabby': 1 if args.grabby else 0,
                'shieldy': 1 if args.shieldy else 0,
                'hands_off': 1 if args.hands_off and side == 'wii' else 0,
                'clock': 1 if args.clock_presses and side == 'wii' else 0,
                'hand': 1 if args.hand else 0, 'hand_polls': args.hand_polls,
                'stage_dpad': args.stage_dpad and side == 'wii'}
        (run_dir / f'plan-{side}.json').write_text(json.dumps(spec))
        run(sys.executable, HERE / 'build_autoplay.py', '--plan', run_dir / f'plan-{side}.json',
            '--out', run_dir / f'autoplay-{side}', '--port', (args.wii_port - 1) if side == 'wii' else 0,
            # (with the latency probe the Wii's codes are full: its bot built for size)
            *(['--small'] if side == 'wii' and args.latency else []))


def put_back(path, data):
    """A file of the repo's as it was before a test build. On Windows a file just written can be held
    for a moment by whatever reads it (a scanner, another shell's git): one write refused here ended a
    run and left the boot codes a test's for the rest of its batch (2026-11-14)."""
    for _ in range(40):
        try:
            path.write_bytes(data)
            return
        except PermissionError:
            time.sleep(0.25)
    path.write_bytes(data)


def build(run_dir, plan, args, ip):
    """Autoplay codes for both sides, then the Wii's test build."""
    autoplay_codes(run_dir, plan, args)
    inc = NIN / 'kernel/slippi_online/so_test_config.inc'
    boot = NIN / 'kernel/gecko/g_online_boot.bin'
    boot_extra = NIN / 'kernel/gecko/g_online_extra.bin'
    dol = NIN / 'loader/loader.dol'
    original_inc, original_boot, original_extra = inc.read_bytes(), boot.read_bytes(), boot_extra.read_bytes()
    update_inc = NIN / 'loader/source/update_test.inc'
    original_update_inc = update_inc.read_bytes()
    if args.update_first:
        # (the loader's updater takes a key made for this run, and with it the test's launch argument: update.c)
        import sign_update
        key = run_dir / 'update-test-key.pem'
        sign_update.new_key(key)
        update_inc.write_text('/* TEST BUILD (tools/sweep/run_sweep.py --update-first) */\n#define UPD_TEST_KEY '
                              + ', '.join(f'0x{b:02X}' for b in sign_update.public_point(key)) + '\n', newline='\n')
    original_dol = dol.read_bytes() if dol.exists() else None
    settings = (f'selftest_code={DOLPHIN_CODE}\\n'
                f'log_host={ip}:{LOG_PORT}\\nstatus_beacon=1\\ntest_control=1\\nlocal_port={WII_PORT}\\n')
    if args.rollback is not None:
        # (rollback itself is the kernel's default since 1.4.0: a run has it as a player does)
        settings += f'test_lag_frames={args.rollback}\\ntest_spike_ms={args.spike}\\n'
    else:
        settings += 'rollback=0\\n'  # (and no engine in the codes, below: the game waits for inputs)
    if args.net:
        settings += f'lan_ip={lane.LOOPBACK}\\n'  # the address its opponent is given: the relay's
    if args.next:
        # The Wii speaks what comes after Slippi 3.6.4: that version's number (the kernel's netplay and
        # EXI layouts follow it), its codeset and files from their own folder of the card
        # (tools/sweep/push_next_files.py put them there), the engine built for its offsets.
        # (a checkout switched to that version, tools/slippi_version.py: the number is the build's own)
        settings += (('' if slippi_version.next_release() else 'app_version=3.7.0\\n')
                     + 'test_files_root=/slippwii-next/slippwii\\n')
    # The Wii queues as Slippi Dolphin does after 3.6.4: a WebSocket over TLS, at a name whose
    # certificate hangs under a root made for this run (tls_front.py), after asking two STUN servers
    # where its socket is seen from: all on this PC.
    import tls_front
    point = tls_front.make_chain(run_dir / 'tls', NEXT_HOST, args.next_chain)
    settings += (f'mm_url=wss://{NEXT_HOST}:{TLS_PORT}/v1/queue\\ntest_mm_addr={ip}\\ntest_tls_root={point}\\n'
                 f'stun_hosts={ip}:{STUN_PORTS[0]},{ip}:{STUN_PORTS[1]}\\n')
    for kv in args.kernel:
        # the kernel reads decimal only, and keeps its default for anything else
        if not re.fullmatch(r'\w+=(-?\d+|[\d.:]+|[^\d].*)', kv):
            sys.exit(f'--kernel {kv}: write numbers in decimal')
    settings += ''.join(f'{kv}\\n' for kv in args.kernel)
    if args.ranked_local:
        settings += ranked_kernel_settings(ip)
        if RANKED_CAPTURE == 'off':
            settings += 'test_ranked_no_capture=1\\n'
            (run_dir / 'ranked-no-capture.txt').write_text('the control: no replay captured or uploaded\n')
        elif RANKED_CAPTURE == 'discard':
            settings += 'test_ranked_discard=1\\n'
            (run_dir / 'ranked-no-capture.txt').write_text('the discard arm: every replay compressed, none kept or '
                                                            'uploaded\n')
        elif RANKED_CAPTURE != 'on':
            sys.exit(f'RANKED_CAPTURE {RANKED_CAPTURE!r}: on, off or discard')
        problems = ranked_not_local(settings)
        if problems:
            sys.exit('--ranked-local: refusing, not local only: ' + '; '.join(problems))
        (run_dir / 'ranked-settings.txt').write_text(settings, encoding='utf-8')  # (the gate's again at launch)
    try:
        inc.write_text(f'/* TEST BUILD (tools/sweep/run_sweep.py) */\n{TEST_DEFINES}"{settings}"\n')
        run(sys.executable, ROOT / 'tools/build_online_boot.py',
            # (the deep check's build has neither the probe nor the stall profiler: its engine is the player's, and full)
            *(['--rollback-trace'] if args.trace else ['--latency'] if args.latency
              else [] if args.verify_deep or args.walk or args.hwtest or args.no_profiler else ['--stall']),
            '--test-exit', *([] if args.human else ['--autoplay', run_dir / 'autoplay-wii.c2.bin']),
            *(['--next'] if args.next else []),
            *(['--no-delay-buttons'] if args.no_delay_buttons else []),
            # (the probe, the autoplay and the player's engine fit beside each other without the ping display)
            *(['--no-ping-display', '--no-text-args'] if args.latency and not args.human else []),
            # (a person's game with the probe keeps the delay buttons and the text fix, and drops only the ping display)
            *(['--no-ping-display'] if args.latency and args.human else []),
            # (nor does the bot's verify build fit with it, since the engine's direct_track)
            *(['--no-ping-display'] if (args.verify or args.verify_all) and not args.latency and not args.human else []),
            # (nor the bot's build with the engine a player has: without the delay buttons, so not built for size)
            *(['--no-ping-display'] if args.no_delay_buttons and not (args.verify or args.verify_all or args.latency or args.human) else []),
            # (the bot, the delay buttons and the text fix go in the codeset since 2026-11-23: the bot's build
            # has the player's engine, not one built for size)
            # (the engine is in every build since 1.4.0: a run without --rollback is the one that leaves it out)
            *([] if args.rollback is not None else ['--no-rollback']),
            *(['--rollback-verify'] if args.verify or args.verify_all else []),
            *(['--rollback-verify-all'] if args.verify_all else []),
            *(['--rollback-verify-deep', '--no-ping-display', '--no-text-args'] if args.verify_deep else []),
            *(['--rollback-hwtest', '--no-ping-display', '--no-text-args'] if args.hwtest else []),
            # (with the probe: the walk that fits beside it, memory pieces only, a crash report its word)
            *(['--rollback-walk', '--no-ping-display', '--no-text-args'] if args.walk else []),
            *args.boot_arg)
        print('building the Wii test build (a minute or two)...')
        run('sh', ROOT / 'tools/build.sh', cwd=ROOT)
        shutil.copy(NIN / 'loader/loader.dol', run_dir / 'loader-sweep.dol')
    finally:
        put_back(inc, original_inc)
        put_back(boot, original_boot)
        put_back(boot_extra, original_extra)
        put_back(update_inc, original_update_inc)
        if original_dol is not None:
            put_back(dol, original_dol)  # the normal build stays the default one
    print(f'test build: {run_dir / "loader-sweep.dol"} (repo files restored)')


# The kernel's defaults for where it sends (so_config.h, a build for Slippi 3.7.0), and how long a value
# each of those settings may be (its SoConfig's field less one): a longer one is turned down.
KERNEL_SENDS_TO = {'mm_url': 'wss://matchmaking.slippi.gg/v1/queue',
                   'stun_hosts': 'stun.l.google.com:19302,stun1.l.google.com:19302,stun.cloudflare.com:3478,'
                                 'global.stun.twilio.com:3478', 'test_mm_addr': None, 'test_tls_root': None, 'log_host': None}
KERNEL_LONGEST = {'mm_url': 95, 'stun_hosts': 111}


def kernel_ipv4(text):
    """The kernel's so_parse_ipv4: four decimal parts of up to 3 digits, each at most 255; None otherwise."""
    parts = text.split('.')
    if len(parts) != 4 or not all(re.fullmatch(r'[0-9]{1,3}', p) and int(p) <= 255 for p in parts):
        return None
    return '.'.join(str(int(p)) for p in parts)


def kernel_endpoint(text):
    """so_parse_endpoint: 'a.b.c.d:port' -> the address, or None."""
    addr, _, port = text.partition(':')
    return kernel_ipv4(addr) if re.fullmatch(r'[0-9]+', port) and 1 <= int(port) <= 65535 else None


def not_local(settings):
    """What in a test build's compiled-in settings (as build() writes them, '\\n'-separated) would send
    beyond the test network: [] when matchmaking, STUN and the log all go to loopback or private
    addresses written as such (no name looked up), a secure service has the test's own root, and the
    log comes to this PC. Read as the kernel reads config.ini (so_config.c): from its defaults, later
    lines winning, a value it turns down leaving the one before. The same rule as the kernel's
    so_config_not_local, which judges the settings a Wii ends up with, the card's included; this one
    judges a build before it is made. Names settings, never their values. For local Ranked tests
    (tools/test_ranked.py); ordinary runs are not held to it."""
    import dolphin_copy
    eff, problems = dict(KERNEL_SENDS_TO), []
    for line in settings.split('\\n'):
        if len(line) > 255:
            problems.append('a line longer than the kernel reads (it would be cut)')
            continue
        if '\\' in line or '"' in line:
            # (build() puts the settings in a C string: an escape there, \012 or \x0a, is a line
            # the kernel reads and this does not)
            problems.append('a backslash or quote in a line (a C escape: another line for the kernel)')
            continue
        if not line or line[0] in '#;' or '=' not in line:
            continue
        key, value = (part.strip(' \t\r') for part in line.split('=', 1))
        if key == 'mm_host':
            # (3.6.4's ENet service, retired: Slippi's host still means Slippi's service, any other none)
            eff['mm_url'] = KERNEL_SENDS_TO['mm_url'] if 'slippi.gg' in value.lower() else ''
        elif key in KERNEL_LONGEST:
            if len(value) <= KERNEL_LONGEST[key]:
                eff[key] = value
        elif key == 'test_mm_addr' and kernel_ipv4(value):
            eff[key] = kernel_ipv4(value)
        elif key == 'test_tls_root':
            eff[key] = value if re.fullmatch(r'[0-9a-fA-F]{130}', value) else None  # (a bad one unsets it)
        elif key == 'log_host' and (kernel_endpoint(value) or kernel_ipv4(value)):
            eff[key] = kernel_endpoint(value) or kernel_ipv4(value)
    local = dolphin_copy.local_ipv4
    if not eff['mm_url']:
        problems.append("mm_url: no matchmaking service (an mm_host line, 3.6.4's retired service, empties it)")
    elif 'slippi.gg' in eff['mm_url'].lower():
        problems.append("mm_url: Slippi's matchmaking")
    else:
        m = re.fullmatch(r'(wss?)://([^/:]+)(:[0-9]{1,5})?(/.*)?', eff['mm_url'])
        if not m or '@' in m.group(2):
            problems.append('mm_url: not a plain ws:// or wss:// address')
        if not (eff['test_mm_addr'] and local(eff['test_mm_addr'])):
            problems.append('test_mm_addr: no address on this network for the service (its name would be looked up)')
        if m and m.group(1) == 'wss' and not eff['test_tls_root']:
            problems.append("test_tls_root: none, so the service's certificate is checked against the real roots")
    stun = eff['stun_hosts']
    if stun and not all(kernel_endpoint(e) and local(kernel_endpoint(e)) for e in stun.split(',')):
        problems.append('stun_hosts: not all addresses on this network')
    if not (eff['log_host'] and local(eff['log_host'])):
        problems.append("log_host: not this network's (the Wii's log would go elsewhere, or to the card's address)")
    return problems


# The Wii kernel's settings for the fake Slippi services: the address of their .test names (never looked
# up), the GraphQL API's and the users profile's URLs. Task 16 wires the kernel to read them: these are
# the names it is to read (or change them here, the one place), and the kernel's so_config_not_local is
# to judge them as ranked_not_local does.
RANKED_KERNEL_KEYS = ('test_api_addr', 'ranked_api_url', 'ranked_users_url')


def ranked_kernel_settings(ip, port=None):
    import ranked_fake
    port = port or RANKED_PORT
    return (f'test_api_addr={ip}\\nranked_api_url=https://{ranked_fake.API_HOST}:{port}/graphql\\n'
            f'ranked_users_url=https://{ranked_fake.USERS_HOST}:{port}/user\\n')


def ranked_not_local(settings):
    """not_local, and the Ranked services' settings (RANKED_KERNEL_KEYS) as they end up (later lines winning):
    both URLs https to a .test name or an address on this network, with test_api_addr on it. Names
    settings, never their values."""
    import ranked_fake
    eff = {}
    for line in settings.split('\\n'):
        key, _, value = line.partition('=')
        if key.strip() in RANKED_KERNEL_KEYS:
            eff[key.strip()] = value.strip(' \t\r')
    problems = not_local(settings)
    addr = kernel_ipv4(eff.get('test_api_addr', ''))
    if not (addr and dolphin_copy.local_ipv4(addr)):
        problems.append('test_api_addr: no address on this network for the services (their names would be looked up)')
    for key in RANKED_KERNEL_KEYS[1:]:
        if key not in eff:
            problems.append(f'{key}: none (the kernel would use Slippi\'s)')
        else:
            problems += [f'{key}: {p}' for p in ranked_fake.url_not_local(eff[key], addr)]
    return problems


def ranked_fixtures(*users):
    """The fake matchmaking server's --ranked-fixture options for these accounts (dicts with uid, playKey and
    connectCode: dummy ones; the server refuses any other)."""
    return [a for u in users for a in ('--ranked-fixture', f"{u['uid']},{u['playKey']},{u['connectCode']}")]


def ranked_url_ttls(items):
    """--ranked-url-ttl's SET=SECONDS[@HOLD_MS] items: {set number: 'SECONDS@HOLD_MS'} (ranked_fake.py
    parse_first_url_ttl's), or exits."""
    import ranked_fake
    out = {}
    for item in items:
        m = re.fullmatch(r'([1-9][0-9]*)=([0-9]{1,6})(?:@([0-9]{1,4}))?', item)
        try:
            if not m:
                raise ValueError
            out[int(m.group(1))] = f'{int(m.group(2))}@{int(m.group(3) or 0)}'
            ranked_fake.parse_first_url_ttl(out)
        except ValueError:
            sys.exit(f'--ranked-url-ttl {item}: SET=SECONDS[@HOLD_MS], a set from 1, 1 to 604800 seconds, '
                     'a hold of at most 3000 ms')
    return out


def ranked_faults(items):
    """--ranked-fault's OP=KIND items: {op: [kinds in order]}, or exits."""
    import ranked_fake
    out = {}
    for item in items:
        op, _, kind = item.partition('=')
        if op not in ranked_fake.FAULT_OPS or not ranked_fake.fault_kind_ok(kind):
            sys.exit(f'--ranked-fault {item}: OP=KIND, OP one of profile, status, game, rank, put; KIND one of '
                     f'{", ".join(ranked_fake.FAULT_KINDS)} or slow:MS (at most 60000)')
        out.setdefault(op, []).append(kind)
    return out


def ranked_pc_quit(spec, plan, leaver='pc'):
    """--ranked-pc-quits (leaver 'pc') or --ranked-wii-exits (leaver 'wii') SET.GAME:WHEN against the plan: the
    quit's record (ranked-pc-quit.json's or ranked-wii-exit.json's start), or exits. The trigger is in the PC
    Dolphin's own log, the same in a Wii run and its --baseline: the nth line of its status report for game GAME
    (game_start_G for play, game_setup_G for setup), n counting the sets with a game G."""
    m = re.fullmatch(r'([1-9]\d*)\.([1-9])\:(play|setup)(?:@([1-9]\d{0,2}))?', spec or '')
    k = next((i for i, p in enumerate(plan) if m and (p[4], p[5], p[6]) == (int(m.group(1)), int(m.group(2)), 0)), None)
    if k is None:
        sys.exit(f'{QUIT_FLAG[leaver]} {spec}: SET.GAME:WHEN[@S], WHEN play or setup, a game (not a tiebreak) --ranked-sets '
                 'plays; @S (play only) seconds into play instead of 8 (a tie lasts 8 minutes: a late quit, the '
                 'services\' connection gone idle)')
    s, g, when = int(m.group(1)), int(m.group(2)), m.group(3)
    if m.group(4) and when != 'play':
        sys.exit(f'{QUIT_FLAG[leaver]} {spec}: @S with play only')
    status = f'game_{"start" if when == "play" else "setup"}_{g}'
    return {'set': s, 'game': g, 'when': when, 'play': k, 'status': status, 'leaver': leaver,
            'nth': sum(1 for p in plan[:k + 1] if (p[5], p[6]) == (g, 0)), 'delay_s': float(m.group(4)) if m.group(4) else PC_QUIT_DELAY_S[when]}


QUIT_FLAG = {'pc': '--ranked-pc-quits', 'wii': '--ranked-wii-exits'}
QUIT_FILE = {'pc': 'ranked-pc-quit.json', 'wii': 'ranked-wii-exit.json'}
STANDIN_CLOSE_S = 30  # (the stand-in's graceful close: its ~CEXISlippi's abandoned is synchronous, 5 s at most)


class WiiExit:
    """--ranked-wii-exits on the Wii: its player leaving, as a reset or a Home exit does: the test exit request
    (SLPWII EXIT), the kernel's active exit (so_client_stop: abandoned once, the peer disconnected) back to the
    Homebrew Channel."""

    def __init__(self, wii_ip):
        self.wii_ip = wii_ip

    def kill(self):
        send_exit(self.wii_ip)


class StandinClose:
    """--ranked-wii-exits on a --baseline run: the stand-in (Slippi Dolphin in the Wii's seat) closed as a player
    closes it (WM_CLOSE to its window: CFrame::OnClose stops the emulation, ConfirmStop off), so its ~CEXISlippi runs
    and reports abandoned (Ishiiruka 3.7.0 EXI_DeviceSlippi.cpp: while the matchmaking result is a mode.ranked match).
    Killed only if it is still running STANDIN_CLOSE_S later (`forced`)."""

    def __init__(self, proc):
        self.proc, self.closed_s, self.forced = proc, None, False

    def kill(self):
        import ctypes
        from ctypes import wintypes
        user32, found = ctypes.windll.user32, []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(hwnd, _):
            pid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == self.proc.pid and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
            return True
        user32.EnumWindows(each, 0)
        for hwnd in found:
            user32.PostMessageW(hwnd, 0x0010, 0, 0)  # (WM_CLOSE)
        t0 = time.time()
        try:
            self.proc.wait(STANDIN_CLOSE_S)
            self.closed_s = round(time.time() - t0, 1)
        except subprocess.TimeoutExpired:
            self.forced = True
            self.proc.kill()


class LogCount:
    """A count of a pattern's matches in a growing log, read from where it was last read (a long run's logs are
    megabytes: --ranked-pc-quits polls every half second)."""

    def __init__(self, path, pattern, wii=False):
        self.path, self.re, self.wii, self.pos, self.rest, self.n = Path(path), re.compile(pattern), wii, 0, '', 0

    def __call__(self):
        if self.path.exists():
            with open(self.path, 'rb') as f:
                f.seek(self.pos)
                data = f.read()
            self.pos += len(data)
            lines = (self.rest + data.decode('utf-8', errors='replace')).split('\n')
            self.rest = lines.pop()
            self.n += sum(1 for l in lines if self.re.search(l[6:] if self.wii and l.startswith('wii | ') else l)
                          and (l.startswith('wii | ') or not self.wii))
        return self.n


def pc_quit_counts(q, pc_log, remaining_log, wii):
    """--ranked-pc-quits' log counters: the PC Dolphin's status for the game, its report of the game and its start
    (to tell a kill that came too late), the remaining side's own status (the Wii's line once sent; the stand-in's
    log) and its searches (the Wii's admission; the stand-in's matchmaking)."""
    g = q['game']
    q['_count'] = {
        'pc': LogCount(pc_log, rf'Status: {q["status"]}\b'),
        'pc_start': LogCount(pc_log, rf'Status: game_start_{g}\b'),
        'pc_report': LogCount(pc_log, rf'GameIdx: {g}, TiebreakIdx: 0,'),
        'remaining': LogCount(remaining_log, rf'ranked: {q["status"]} \d+\.\d+: ' if wii else rf'Status: {q["status"]}\b',
                              wii),
        'searches': LogCount(remaining_log, 'ranked: admitted' if wii else 'Starting matchmaking', wii)}
    if q.get('leaver') == 'wii':  # (the PC Dolphin remains: its own next search ends the run)
        q['_count']['searches'] = LogCount(pc_log, 'Starting matchmaking')
    return q


def pc_quit_step(q, pc, started):
    """One step of --ranked-pc-quits (q from pc_quit_counts): the trigger (the game's status in the PC Dolphin's log
    and the remaining side's own, so both arms quit at the same point of the game), then the kill (TerminateProcess:
    no clean disconnect, as a pulled cable or a crash), then the remaining side's next search. q is updated; True once
    the run is to end (searching again, or given up after PC_QUIT_RECOVER_S)."""
    now, c = time.time(), q['_count']
    if q.get('killed_s') is None:
        if q.get('trigger_s') is None:
            if c['pc']() >= q['nth'] and c['remaining']() >= q['nth']:
                q['trigger_s'] = round(now - started, 1)
                q['searches_before'] = c['searches']()
        elif now - started - q['trigger_s'] >= q['delay_s']:
            # (a kill past the point asked: the game already over in play, already started in setup)
            q['late'] = (c['pc_report']() if q['when'] == 'play' else c['pc_start']()) >= q['nth']
            q['exit_at'] = now
            pc.kill()
            q['killed_s'] = round(now - started, 1)
            if isinstance(pc, StandinClose):
                q['closed_s'], q['forced'] = pc.closed_s, pc.forced
            who = {'pc': "the PC's Slippi Dolphin killed", 'wii': 'the Wii player leaves'}[q.get('leaver', 'pc')]
            print(f'{time.strftime("%H:%M:%S")} ranked: {who} ({q["when"]}, set {q["set"]} game '
                  f'{q["game"]}{"; LATE: past the point asked" if q["late"] else ""})', flush=True)
        return False
    if c['searches']() > q['searches_before']:
        q['recovered_s'] = round(now - started - q['killed_s'], 1)
        print(f'{time.strftime("%H:%M:%S")} ranked: the remaining side searches again, {q["recovered_s"]} s after the '
              'quit: the run ends here (the rest of the plan is not played)', flush=True)
        return True
    return now - started - q['killed_s'] > PC_QUIT_RECOVER_S


def pc_quit_nap(q, pc, started, seconds):
    """The loop's sleep, with the quit's step every half second until its kill (the rest of the loop at its pace)."""
    end = time.time() + seconds
    while q and q.get('killed_s') is None and time.time() < end:
        pc_quit_step(q, pc, started)
        time.sleep(0.5)
    time.sleep(max(0.0, end - time.time()))


def pc_quit_record(run_dir, q, remaining):
    """--ranked-pc-quits' or --ranked-wii-exits' record (RUN/ranked-pc-quit.json or ranked-wii-exit.json, for the
    scorer), and the run's failure if the quit never came or the remaining side did not search again in
    PC_QUIT_RECOVER_S."""
    if not q:
        return None
    leaver = q.get('leaver', 'pc')
    if leaver == 'wii':
        remaining = 'the PC Dolphin'
    q = dict({k: v for k, v in q.items() if not k.startswith('_')}, remaining=remaining, killed=q.get('killed_s') is not None, recovered=q.get('recovered_s') is not None,
             ended_early=True)
    (run_dir / QUIT_FILE[leaver]).write_text(json.dumps(q) + '\n')
    if not q['killed']:
        return f'{QUIT_FLAG[leaver]}: the PC Dolphin\'s {q["status"]} (number {q["nth"]}) never came: no quit'
    if not q['recovered']:
        return f'{QUIT_FLAG[leaver]}: {remaining} did not search Ranked again in {PC_QUIT_RECOVER_S} s after the quit'
    return None


def ranked_services(run_dir, ip, seats, url_ttls=None, faults=None, refuse_chacha=False):
    """The fake Slippi services for the run (in this process; ended with it): a live script for these two
    seats (dicts as user.json has them, in port order), under the run's test root (tls_front's), their
    uploads kept in RUN/ranked-fake/uploads for the scorer. url_ttls: {set: seconds} for each such set's first
    game's upload URL (--ranked-url-ttl), written to RUN/ranked-url-ttl.json for the scorer. faults: {op: [kinds]}
    (--ranked-fault) for the Wii's requests only (its User-Agent), written to RUN/ranked-fault.json.
    refuse_chacha: --ranked-refuse-chacha (the storage name without ChaCha20-Poly1305: the PUT's fallback)."""
    import ranked_fake
    script = ranked_fake.LiveScript(tuple(ranked_fake.Seat(u['uid'], u['playKey'], u.get('displayName', 'Dummy'),
                                                            u['connectCode']) for u in seats))
    if url_ttls:
        (run_dir / 'ranked-url-ttl.json').write_text(json.dumps(
            {str(k): {'ttl_s': int(v.split('@')[0]), 'hold_ms': int(v.split('@')[1])} for k, v in url_ttls.items()}) + '\n')
    if faults:
        (run_dir / 'ranked-fault.json').write_text(json.dumps({'requested': faults}) + '\n')
    fake = ranked_fake.RankedFake(script, run_dir / 'ranked-fake', faults=faults, address=ip, port=RANKED_PORT, bind=ip,
                                  root_folder=run_dir / 'tls', tls_dir=run_dir / 'ranked-fake/tls',
                                  first_url_ttl=url_ttls, fault_user_agent='SlippWii/' if faults else None,
                                  refuse_chacha=refuse_chacha)
    fake.start()
    problems = fake.not_local()
    if problems:
        fake.stop()
        sys.exit('--ranked-local: refusing, the fake services are not local only: ' + '; '.join(problems))
    return fake


def ranked_preflight(run_dir, dolphins, env, fake=None, wii=True):
    """tools/test_ranked.py's gate, whole, before anything starts: the Wii's compiled-in settings (the
    Ranked services' included; wii False: no Wii, the PC-PC baseline), the Dolphin copies, their
    environment, the fake's destinations. Exits, saying what, unless all is local."""
    import test_ranked
    if wii:
        settings = (run_dir / 'ranked-settings.txt').read_text(encoding='utf-8')
        problems = test_ranked.preflight(settings, dolphins, env, fake)
        problems += [f'Wii: {p}' for p in ranked_not_local(settings) if p not in not_local(settings)]
    else:
        problems = [p for p in test_ranked.preflight('', dolphins, env, fake) if not p.startswith('Wii: ')]
    if problems:
        if fake:
            fake.stop()
        sys.exit('--ranked-local: refusing to launch, not local only: ' + '; '.join(problems))


def newest_wii_log(since):
    """The Wii's log of the listener started for this run: the newest build/online-selftest/YYYYmmdd-HHMMSS/wii.log
    written since `since`, or None. (Not a '2026*' glob: from 1 January every run would have had no Wii log. The
    folder's other names, pc-..., drift-..., opp-..., are other tools'.)"""
    logs = [p for p in (ROOT / 'build/online-selftest').glob('[0-9]*/wii.log')
            if re.fullmatch(r'\d{8}-\d{6}', p.parent.name)]
    logs = [p for p in logs if p.stat().st_mtime >= since]
    return max(logs, key=lambda p: p.stat().st_mtime) if logs else None


def send_exit(wii_ip):
    """Asks the Wii to go back to the Homebrew Channel (test_control)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for _ in range(3):
        s.sendto(b'SLPWII EXIT', (wii_ip, WII_PORT))
        time.sleep(0.2)
    s.close()


def wait_hbc(wii_ip, timeout_s=120):
    """Seconds until the Homebrew Channel answers (its wiiload port), or None."""
    start = time.time()
    while time.time() - start < timeout_s:
        try:
            with socket.create_connection((wii_ip, 4299), timeout=2):
                return round(time.time() - start)
        except OSError:
            time.sleep(2)
    return None


def wii_lines(run_dir):
    """The Wii's log lines so far (the watcher's output)."""
    path = run_dir / 'watch.log'
    if not path.exists():
        return []
    return [l[6:] for l in path.read_text(encoding='utf-8', errors='replace').splitlines() if l.startswith('wii | ')]


def loader_cfg(run_dir, replays=False, codes=0, screen=0, diag_log=False, force_480p=False, usb=False, cheats=False):
    """The Wii's loader settings for a run (a NIN_CFG, CommonConfig.h): Slippi Replays on (it saves each game
    on the other drive), SlippWii's switches (bits 16-19: Slippi Dolphin's optional codes; 20: the log on the
    SD card) and the Screen setting (1 default, 2 16:9 to 73:60, 3 widescreen)."""
    import wii_boot
    cfg = bytearray(wii_boot.BASE_CFG.read_bytes())
    flags = (int.from_bytes(cfg[8:12], 'big') | (1 << 14 if replays else 0) | (codes & 0xF) << 16 | (1 << 20 if diag_log else 0)
             | (1 << 21 if codes & 16 else 0)  # (16: No Music, the bit after the log's)
             | (1 << 22 if codes & 32 else 0)  # (32: Quick Chat off)
             | (1 << 23 if codes & 64 else 0)  # (64: Quick Chat in Direct only)
             | (1 << 24 if codes & 128 else 0)  # (128: Team Indicators, Slippi's "Show Friendly Player Indicators")
             # Force Progressive (and Force Widescreen with it, as the player's settings were whose 480p games
             # ran at half speed, 2026-11-11): the kernel then patches Melee's video modes to 480p whatever
             # cable is in. Over composite there is no picture to capture; the logs have the timing.
             | (0x30 if force_480p else 0)
             | (1 if cheats else 0))  # (Nintendont's Cheats: the kernel looks for a .gct as it patches the game)
    cfg[8:12] = flags.to_bytes(4, 'big')
    if usb:
        cfg[284:288] = (1).to_bytes(4, 'big')  # UseUSB: the game from the USB drive (the same path)
    if screen:
        cfg[288 + 6 * 4:288 + 7 * 4] = screen.to_bytes(4, 'big')  # MeleeCodeOptions[MELEE_CODES_SCREEN_OPTION_ID]
    path = run_dir / 'nincfg-run.bin'
    path.write_bytes(cfg)
    return path


def start(name, cmd, run_dir, **kw):
    log = open(run_dir / f'{name}.log', 'w', encoding='utf-8')
    return subprocess.Popen([str(c) for c in cmd], stdout=log, stderr=subprocess.STDOUT, **kw), log


def processes(name):
    """[(pid, executable path, command line)] for processes with this image name."""
    ps = (f"Get-CimInstance Win32_Process -Filter \"name='{name}'\" | "
          "Select-Object ProcessId,ExecutablePath,CommandLine | ConvertTo-Json -Compress")
    out = subprocess.run(['powershell', '-NoProfile', '-Command', ps], capture_output=True, text=True).stdout.strip()
    if not out:
        return []
    items = json.loads(out)
    items = items if isinstance(items, list) else [items]
    return [(i['ProcessId'], i.get('ExecutablePath') or '', i.get('CommandLine') or '') for i in items]


LOCK = OUT / 'sweep.lock'


def other_sweeps():
    """[(pid, command line)] of other run_sweep.py processes on this PC (not this one or its launcher)."""
    mine = {os.getpid(), os.getppid()}
    return [(pid, cmd) for pid, _, cmd in processes('python.exe') if ('run_sweep.py' in cmd or 'lobby.py' in cmd) and pid not in mine
            and (not lane.FARM or lane.mine(cmd))]  # (on a farm, the other lanes' runs are theirs)


def take_lock():
    """One sweep at a time. Two share the Wii, the build's swapped files and each other's helpers: a run
    that ends (or gives up on a silent log) sends the Wii its exit and kills every run's listener and
    relay. A batch stopped by its shell alone leaves its run_sweep.py alive to do that to the next one:
    2026-11-10, three runs each ended the next one's game 2 minutes in, and it read as a frozen console."""
    others = other_sweeps()
    if others:
        sys.exit('another sweep is running (' + ', '.join(f'process {pid}' for pid, _ in others)
                 + '): let it end, or stop it with python tools/sweep/stop.py')
    LOCK.parent.mkdir(parents=True, exist_ok=True)
    LOCK.write_text(f'{os.getpid()} {time.strftime("%Y-%m-%d %H:%M:%S")}')


def kill_leftovers():
    """The sweep's own processes only (never the player's Slippi Dolphin). On a farm's lane, this lane's only: the
    helpers from this checkout, and the matchmaking servers on its ports (lane.py)."""
    for exe in ('slippi_fake_mm.exe', 'so_pc_fake_mm.exe', 'so_pc_lobby_mm.exe'):
        if not lane.FARM:
            subprocess.run(['taskkill', '/F', '/IM', exe], capture_output=True)
            continue
        for pid, _, cmd in processes(exe):
            if lane.mine_by_port(cmd):
                subprocess.run(['taskkill', '/F', '/PID', str(pid)], capture_output=True)
    for pid, path, _ in processes('Slippi Dolphin.exe'):
        if str(OUT).lower() in path.lower():
            subprocess.run(['taskkill', '/F', '/PID', str(pid)], capture_output=True)
    # the log listener, the replay mirror and the relay, from an earlier run
    for pid, _, cmd in processes('python.exe'):
        if (lane.FARM and not lane.mine(cmd)) or (lane.SHARED_STUN and 'stun_fake.py' in cmd):
            continue
        if 'wii_mirror.py' in cmd or 'net_relay.py' in cmd or 'lobby_relay.py' in cmd or 'udp_front.py' in cmd or \
                'tls_front.py' in cmd or 'stun_fake.py' in cmd or ('online_selftest.py' in cmd and ' watch' in cmd):
            subprocess.run(['taskkill', '/F', '/PID', str(pid)], capture_output=True)


# character ID in replays (external) -> the CSS icon whose name CHARS has
EXTERNAL_TO_ICON = {22: 0, 8: 1, 7: 2, 5: 3, 12: 4, 17: 5, 1: 6, 0: 7, 25: 8, 20: 9, 2: 10, 11: 11, 14: 12, 4: 13,
                    16: 14, 18: 15, 19: 15, 6: 16, 21: 17, 24: 18, 13: 19, 15: 20, 10: 21, 3: 22, 9: 23, 23: 24}


def actual(slp):
    """(Wii character, Dolphin character, stage) a replay shows; the Wii is
    port 2 (Dolphin hosts on the fake server). Empty strings if unreadable."""
    try:
        import slp_compare
        start, _ = slp_compare.index(slp)
        names = []
        for port in (1, 0):
            ext = start[0x65 + 0x24 * port]
            name = CHARS.get(EXTERNAL_TO_ICON.get(ext, -1), f'#{ext}')
            names.append('Sheik' if ext == 19 else name)
        stage_id = slp_compare.field(start, 0x13, 2, '>H')
        stage = next((n for n, sid in STAGES.values() if sid == stage_id), f'stage {stage_id}')
        return names[0], names[1], stage
    except Exception:
        return '', '', ''


def dolphin_felt(run_dir):
    """What Dolphin's player felt of the Wii, from Slippi's online log
    (dolphin_copy.py turns it on): its halts at the rollback limit, before the
    Wii's first input (the Wii still loading) and in play, and its time sync's
    halts and speed changes. Against another PC on a LAN, all of them are 0."""
    path = run_dir / 'dolphin-online.log'
    if not path.exists():
        return 'Dolphin\'s log: none'
    text = path.read_text(encoding='utf-8', errors='replace')
    limit = [int(l) for l in re.findall(r'Halting for one frame due to rollback limit \(frame: -?\d+ \| latest: (-?\d+)',
                                         text)]
    start = sum(1 for l in limit if l <= 0)
    sync = [(int(f), int(n)) for f, n in re.findall(r'Halting on frame (\d+) due to time sync\. Offset: -?\d+ us\. '
                                                    r'Frames: (\d+)', text)]
    speeds = [float(s) for s in re.findall(r'New speed: ([\d.]+)%', text)]
    return (f'Dolphin halted {len(limit)} frames at the rollback limit: {start} before the Wii\'s first input '
            f'(the Wii loading), {len(limit) - start} in play. Its time sync halted '
            f'{sum(n for f, n in sync if f <= 120)} frames at the games\' starts and {sum(n for f, n in sync if f > 120)} '
            f'in play' + (f'; its speed {min(speeds):.2f}-{max(speeds):.2f}%' if speeds else '') + '.')


def net_args(net):
    """--net DELAY[,JITTER[,LOSS[,SKEW]]] -> net_relay.py's options"""
    parts = (net.split(',') + ['0', '0', '0'])[:4]
    return ['--delay', parts[0], '--jitter', parts[1], '--loss', parts[2]] + (['--skew', parts[3]] if float(parts[3]) else [])


def start_relay(run_dir, a_adv, a_real, b_adv, b_real, net):
    relay = start('relay', [sys.executable, '-u', HERE / 'net_relay.py', a_adv, a_real, b_adv, b_real,
                            *net_args(net), '--trace', run_dir / 'relay-frames.txt',
                            '--passes', run_dir / 'relay-passes.txt'], run_dir)
    time.sleep(0.5)
    unthrottle.unthrottle(relay[0].pid)  # its delays are timed: it must not wait for the CPU
    return relay


def rollbacks_felt(run_dir):
    """The rollbacks the PC player saw (its own replays), and its opponent;
    with --net, how much later the opponent's input for each frame left than
    the PC player's (net_relay.py's 10 s lines, weighted by their frames)."""
    import slp_rollbacks
    out = []
    relay = run_dir / 'relay.log'
    if relay.exists():
        lines = re.findall(r"B's inputs later than A's: median (-?[\d.]+) ms, 10% (-?[\d.]+), 90% (-?[\d.]+) \((\d+)",
                           relay.read_text(encoding='utf-8', errors='replace'))
        n = sum(int(f) for *_, f in lines)
        if n:
            avg = [sum(float(v[k]) * int(v[3]) for v in lines) / n for k in range(3)]
            out.append(f"Its opponent's input for each frame left later than the PC player's by {avg[0]:.1f} ms "
                       f'(the middle of each 10 s; 10% of frames under {avg[1]:.1f}, 90% under {avg[2]:.1f}; '
                       f'{n} frames).')
    for who, folder in (('The PC player', 'dolphin-replays'), ('Its opponent', 'wii-replays')):
        paths = sorted((run_dir / folder).glob('*.slp'))
        if paths:
            out.append(f"{who}'s rollbacks: " + slp_rollbacks.describe(slp_rollbacks.total(paths)) + '.')
    return out


def game_seconds(args):
    """About how long a game takes: --lras-s, or a Ranked game's (its set-up, a bot losing four stocks; a tie's
    the whole timer)."""
    if args.ranked_local:
        ties = any(RANKED_CREDIT[c] == 'T' or c in 'GH' for s in args.ranked_sets.split(',')
                   for c in ranked_set_spec(s)[0] if c in RANKED_CREDIT)
        return RANKED_TIE_S + 60 if ties and not args.timer_s else 240 + args.ranked_play_s
    return args.lras_s


def run_baseline(args, plan, run_dir, ip):
    """--baseline: the same games and the same connection with a second Slippi
    Dolphin in the Wii's place, playing the Wii's autoplay: what the PC player
    feels against a PC, the reference a Wii run with the same --net is
    measured against. The stand-in's replays go where the Wii's would."""
    autoplay_codes(run_dir, plan, args)
    kill_leftovers()
    pc = dolphin_copy.make('dolphin-sweep', DOLPHIN_CODE, WII_CODE, run_dir / 'autoplay-dolphin.gecko.txt',
                           '127.0.0.1', lan_ip=ip, port=PC_PORT, next_version=args.next, delay=args.pc_delay,
                           ranked=args.ranked_local)
    standin = dolphin_copy.make('dolphin-sweep-b', WII_CODE, DOLPHIN_CODE, run_dir / 'autoplay-wii.gecko.txt',
                                '127.0.0.1', lan_ip=lane.LOOPBACK, port=STANDIN_PORT, next_version=args.next,
                                delay=args.standin_delay, ranked=args.ranked_local)
    env, fixtures = {}, []
    if args.ranked_local:
        # (Ranked, PC against PC: the two copies' dummy accounts admitted; neither can reach a report service)
        env = {'env': dolphin_copy.next_env(f'ws://127.0.0.1:{WS_PORT}/v1/queue')}
        ranked_preflight(run_dir, [pc, standin], env['env'], wii=False)
        fixtures = ranked_fixtures(*(json.loads((d / 'User/Slippi/user.json').read_text(encoding='utf-8'))
                                     for d in (pc, standin)))
    if args.next:
        # Slippi's development Dolphin on both sides: they queue over the WebSocket service (no TLS:
        # SLIPPI_MM_URL takes ws://) after asking this PC's STUN stand-ins.
        procs = [start('fake_mm', [LOBBY_MM, MM_PORT, '--ws-port', WS_PORT, '--order', f'{DOLPHIN_CODE},{WII_CODE}',
                                   '--external-ip', '10.0.0.1', *fixtures], run_dir)]
        if not lane.SHARED_STUN:
            procs.append(start('stun', [sys.executable, '-u', HERE / 'stun_fake.py', *dolphin_copy.NEXT_STUN_PORTS], run_dir))
        env = {'env': dolphin_copy.next_env(f'ws://127.0.0.1:{WS_PORT}/v1/queue')}
    else:
        procs = [start('fake_mm', [TOOLS / 'slippi_fake_mm.exe', '--port', MM_PORT, '--external-ip', '10.0.0.1'], run_dir)]
    procs.append(start_relay(run_dir, f'{ip}:{PC_PORT}', f'127.0.0.1:{PC_PORT}', f'{lane.LOOPBACK}:{STANDIN_PORT}',
                             f'{ip}:{STANDIN_PORT}', args.net))
    if args.pc_quit and args.pc_quit['leaver'] == 'wii':  # (closed as a player closes it: no dialog in the way)
        dolphin_copy.set_ini(standin / 'User/Config/Dolphin.ini', 'Interface', {'ConfirmStop': 'False'})
    for name, d in (('dolphin', pc), ('standin', standin)):
        procs.append(start(name, [d / 'Slippi Dolphin.exe', '-e', ISO], run_dir, **env))
        time.sleep(3)  # the PC player's Dolphin first: it hosts, as against the Wii
        unthrottle.unthrottle(procs[-1][0].pid)
    cpu = unthrottle.CpuLoad()
    print(f'baseline {run_dir.name}: {len(plan)} rounds, Slippi Dolphin against Slippi Dolphin, net {args.net}')
    started, failure, done = time.time(), None, 0
    quit, pc_proc = args.pc_quit, procs[-2][0]  # (the PC player's Dolphin, started first)
    if quit and quit['leaver'] == 'wii':
        pc_proc = StandinClose(procs[-1][0])  # (the stand-in leaves)
    if quit:
        pc_quit_counts(quit, pc / 'User/Logs/dolphin.log', standin / 'User/Logs/dolphin.log', wii=False)
    try:
        while True:
            if quit and pc_quit_step(quit, pc_proc, started):
                break
            games = sorted((pc / 'replays').rglob('*.slp'), key=lambda f: f.stat().st_mtime)
            if len(games) != done:
                done = len(games)
                print(f'{time.strftime("%H:%M:%S")} {done}/{len(plan)} games', flush=True)
            if done >= len(plan) and time.time() - games[-1].stat().st_mtime > 15:
                break
            if time.time() - started > min(args.timeout_min * 60, (len(plan) + 1) * (game_seconds(args) + IDLE_MARGIN_S)):
                failure = 'timed out (stuck in the menus?)'
                break
            pc_quit_nap(quit, pc_proc, started, 10)
            cpu.sample()
    except KeyboardInterrupt:
        failure = 'stopped'
    finally:
        for p, log in procs:
            if p.stdin is not None:  # (the capture: ended with 'q' so its file is whole)
                capture_card.stop(p)
            if p.poll() is None:
                p.terminate()
            log.close()
        kill_leftovers()
    failure = pc_quit_record(run_dir, quit, 'the stand-in') or failure
    for d, name in ((pc, 'dolphin-online.log'), (standin, 'opponent-online.log')):
        if (d / 'User/Logs/dolphin.log').exists():
            shutil.copy(d / 'User/Logs/dolphin.log', run_dir / name)
    pairs = []
    for d, folder, prefix in ((pc, 'dolphin-replays', ''), (standin, 'wii-replays', 'wii-')):
        (run_dir / folder).mkdir(exist_ok=True)
        files = sorted((d / 'replays').rglob('*.slp'), key=lambda f: f.stat().st_mtime)
        for f in files:
            shutil.copy(f, run_dir / folder / (prefix + f.name))
        pairs.append([prefix + f.name for f in files])
    # paired in order, as the mirror pairs the Wii's games with Dolphin's
    (run_dir / 'mirror.log').write_text(''.join(f"mirror: {b} vs Dolphin's {a}:\n" for a, b in zip(*pairs)),
                                        encoding='utf-8')
    if failure:
        print(f'FAILED: {failure}')
        (run_dir / 'failure.txt').write_text(failure + '\n', encoding='utf-8')
    report(run_dir, plan, 0)
    with open(run_dir / 'report.md', 'a', encoding='utf-8') as out:
        out.write("\n## Baseline\n\nThe Wii's column is a second Slippi Dolphin playing the Wii's part, through "
                  f"the same relay (net {args.net}). The PC's CPU during the run: {cpu.summary()}.\n")
    if args.ranked_local:
        failure = ranked_report(run_dir) or failure
    sys.exit(1 if failure else 0)


def ranked_report(run_dir):
    """tools/sweep/score_ranked.py on the run: ranked.json, a Ranked section in report.md; a failure's
    words when a set did not go as scripted."""
    import score_ranked
    result = score_ranked.score(run_dir)
    with open(run_dir / 'report.md', 'a', encoding='utf-8') as out:
        out.write('\n' + score_ranked.markdown(result))
    print(score_ranked.markdown(result))
    if not result['problems']:
        return None
    failure = f'Ranked: {len(result["problems"])} problems ({result["problems"][0]})'
    if not (run_dir / 'failure.txt').exists():  # (an earlier failure stays the run's word; the farm reads it)
        (run_dir / 'failure.txt').write_text(failure + '\n', encoding='utf-8')
    return failure


def report(run_dir, plan, started):
    """Pairs each game's comparison (mirror log) with the plan and the Wii's
    per-game stats (its log), and writes report.md + report.json."""
    mirror = (run_dir / 'mirror.log').read_text(encoding='utf-8', errors='replace') if (run_dir / 'mirror.log').exists() else ''
    results = []
    for block in mirror.split('mirror: ')[1:]:
        m = re.match(r'(wii-\S+\.slp) vs Dolphin\'s (\S+):', block)
        if not m:
            continue
        # compared again now, with the current comparer, from the saved pair
        pair = [run_dir / 'wii-replays' / m.group(1), run_dir / 'dolphin-replays' / m.group(2)]
        if all(p.exists() for p in pair):
            block = subprocess.run([sys.executable, ROOT / 'tools/slp_compare.py', *pair, '--context', '2'],
                                   capture_output=True, text=True).stdout
        verdict = 'MATCH' if 'MATCH:' in block else 'DESYNC' if 'DESYNC' in block else 'unknown'
        first = re.search(r'first differ at frame (-?\d+)', block)
        results.append({'wii': m.group(1), 'dolphin': m.group(2), 'verdict': verdict,
                        'frame': int(first.group(1)) if first else None,
                        'scratch': len(re.findall(r'scratch values differ|soft difference:', block)),
                        'detail': [l.strip(' |') for l in block.splitlines()[1:] if 'frame ' in l][:8]})
    wii_log = ''
    log = newest_wii_log(started) if started else None
    if log:
        shutil.copy(log, run_dir / 'wii.log')
    if (run_dir / 'wii.log').exists():
        wii_log = (run_dir / 'wii.log').read_text(encoding='utf-8', errors='replace')
    games = re.findall(r'game over: (\d+) frames in (\d+) ms.*?waited (\d+) frames.*?ping (\d+) us', wii_log)
    # game-loop stalls in a game, by length; 6+ retraces overflow Melee's 5-poll
    # pad queue (inputs dropped: the desync risk); shorter ones are mostly the
    # Wii waiting for Dolphin's input (lockstep)
    lengths = [int(n) for n in re.findall(r'STALL vi \d+ logic (?:[2-9]\d{2,}|\d{4,}): ended after (\d+)', wii_log)]
    stalls = f'{sum(n >= 6 for n in lengths)} long (6+ frames), {sum(n < 6 for n in lengths)} short'
    lines = [f'# Sweep {run_dir.name}', '',
             f'{len(results)} games compared: {sum(r["verdict"] == "MATCH" for r in results)} match, '
             f'{sum(r["verdict"] == "DESYNC" for r in results)} desync. Wii game-loop stalls in games: {stalls}.', '',
             'The PC player: ' + dolphin_felt(run_dir), '', *rollbacks_felt(run_dir), '',
             '| # | Wii | Dolphin | Stage | Result | Wii frames | waited | ping |', '|---|---|---|---|---|---|---|---|']
    for i, r in enumerate(results):
        p = plan[i % len(plan)]
        g = games[i] if i < len(games) else ('', '', '', '')
        res = r['verdict'] + (f' at frame {r["frame"]}' if r['frame'] is not None else '')
        if r.get('scratch'):
            res += f' ({r["scratch"]} scratch)'
        wii, dol, stage = actual(run_dir / 'wii-replays' / r['wii'])
        planned = (CHARS[p[0]], CHARS[p[1]], STAGES[p[2]][0])
        cells = [a if a == b or not a else f'{a} (plan: {b})' for a, b in zip((wii, dol, stage), planned)]
        lines.append(f'| {i + 1} | {cells[0]} | {cells[1]} | {cells[2]} | {res} | {g[0]} | {g[2]} | '
                     f'{int(g[3]) / 1000 if g[3] else ""} ms |')
    for i, r in enumerate(results):
        if r['verdict'] == 'DESYNC':
            lines += ['', f'## Game {i + 1}: {r["wii"]} vs {r["dolphin"]}'] + [f'- {d}' for d in r['detail']]
    (run_dir / 'report.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    (run_dir / 'report.json').write_text(json.dumps({'plan': plan, 'results': results, 'games': games,
                                                     'stalls': stalls}, indent=1))
    print('\n'.join(lines))


def parser():
    """The options (lobby.py builds the Wii's test build with them too)."""
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--rounds', type=int, default=25)
    ap.add_argument('--seed', type=int, default=0, help='random inputs: another seed, other games')
    ap.add_argument('--shift', type=int, default=12, help='Dolphin plays ORDER[i + shift]: other matchups')
    ap.add_argument('--repeat-round', type=int, default=0, metavar='N',
                    help="every round is the plan's round N (1 on): its characters and stage, as a set between two "
                         'players is (the engine goes by the last game against the same opponent)')
    ap.add_argument('--lras-s', type=int, default=40, help='seconds of play before each game is quit (0: never)')
    ap.add_argument('--wii-quits-first', action='store_true',
                    help="the Wii's bot quits each game 3 s before the PC's: it loses, and picks the next game's stage")
    ap.add_argument('--timer-s', type=int, default=0, help='games reach the timer in this many seconds')
    ap.add_argument('--timer-rounds', type=int, default=0, help='bit mask: the rounds --timer-s is for (1: the first)')
    ap.add_argument('--idle-rounds', type=int, default=0, help='bit mask: rounds with no inputs (nobody is KO\'d)')
    ap.add_argument('--over-limit-p1', type=int, default=0, help='bit mask: rounds where port 1 exceeds the ledge grab limit')
    ap.add_argument('--over-limit-p2', type=int, default=0, help='bit mask: the same for port 2')
    ap.add_argument('--no-text-fix-rounds', type=int, default=0, help='bit mask: rounds without tools/text_args/ (a console crashes)')
    ap.add_argument('--replays', action='store_true', help='the Wii saves its replays too, on the drive the game is not on')
    ap.add_argument('--codes', type=lambda v: int(v, 0), default=0, metavar='BITS',
                    help="the loader's switches for Slippi Dolphin's optional codes: 1 flash red on a failed L-cancel, "
                         "2 no screen shake, 4 center the 2P HUD, 8 freeze Final Destination's background (15: all); 16 No Music; "
                         "32 Quick Chat off; 64 Quick Chat in Direct only; 128 Team Indicators")
    ap.add_argument('--screen', type=int, default=0, choices=[0, 1, 2, 3],
                    help="the loader's Screen setting: 1 default, 2 16:9 to 73:60, 3 widescreen (0: as the base settings)")
    ap.add_argument('--no-profiler', action='store_true', help="no stall profiler (tools/ppc/stall.s) in the test build: its report every 300 refreshes, and the reports a rollback sets off, delay the game's next frame (2026-11-20: a third of the slow frames came right after one)")
    ap.add_argument('--usb', action='store_true', help="the game from the USB drive (the SD card's game path)")
    ap.add_argument('--cheats', action='store_true', help="Nintendont's Cheats switch on (the kernel looks for a .gct)")
    ap.add_argument('--diag-log', action='store_true',
                    help="the loader's Diagnostic Log switch: the kernel's log goes to the SD card (/slippwii/logs/)")
    ap.add_argument('--wii-ip', default=os.environ.get('SLIPPWII_WII_IP'),
                    required=not os.environ.get('SLIPPWII_WII_IP'),
                    help="the Wii's address (default: $SLIPPWII_WII_IP)")
    ap.add_argument('--timeout-min', type=int, default=120)
    ap.add_argument('--skip-build', help='reuse this run directory\'s build')
    ap.add_argument('--no-boot', action='store_true', help='the Wii already runs this build: do not send it')
    ap.add_argument('--build-to', help='only build, into this directory (for --skip-build later)')
    ap.add_argument('--report-only', help='write this run directory\'s report again (current comparer)')
    ap.add_argument('--force-480p', action='store_true',
                    help="the loader's Force Progressive and Force Widescreen: Melee in 480p, as on a component cable "
                         "(no picture over composite: the Wii's log is the result)")
    ap.add_argument('--update-first', action='store_true',
                    help='the loader runs "Check for Updates" by itself before it starts Melee (a server here says '
                         'there is none): do the games still play, their kernel on the network the loader used?')
    ap.add_argument('--rollback', type=int, metavar='LAG',
                    help='roll back (tools/rollback), the opponent shown LAG frames late (0-6)')
    ap.add_argument('--spike', type=int, default=0, metavar='MS',
                    help='with --rollback: every 5 s, the opponent held back MS (a lag spike: the Wii '
                         'waits at the rollback limit, then rolls back the most it can)')
    ap.add_argument('--net', metavar='DELAY[,JITTER[,LOSS[,SKEW]]]',
                    help='play through net_relay.py: a one-way delay and jitter (ms) and loss (percent), both '
                         'ways, as on an internet connection; SKEW ms more on the way to the PC only')
    ap.add_argument('--stage', type=int, choices=list(STAGES), help='every round on this stage (its icon, as in STAGES)')
    ap.add_argument('--human', action='store_true', help='a person plays the Wii, against the bot (see above)')
    ap.add_argument('--latency', action='store_true',
                    help="the input latency probe (tools/latency_probe) in place of the stall profiler: it follows a "
                         "person's presses (--human) or the bot's; tools/latency/analyze.py reads its LAT lines")
    ap.add_argument('--menu-latency', type=int, default=0, metavar='SECONDS',
                    help='with --latency: no games; the bot presses the d-pad on the main menu for this long '
                         "(offline timing: with --kernel test_lag_reduction=1, Melee's own)")
    ap.add_argument('--wii-port', type=int, default=1, choices=[1, 2, 3, 4],
                    help="the controller port the Wii's bot plays from (the game tells the kernel which with "
                         'each frame, from the version after 3.6.4 on)')
    ap.add_argument('--menu-exit', nargs='?', const='exit', choices=['exit', 'update'],
                    help="the Wii's bot goes to the Online Play menu's Exit and says yes (or, 'update', picks its "
                         "Update, which a start with --kernel test_latest_keep=1 shows after a run with "
                         "--mm-turns-away): the Wii must be back at the Homebrew Channel by itself (with "
                         "--capture, a recording of the menu and its box)")
    ap.add_argument('--release-engine', action='store_true',
                    help="with --human: the player's engine (-O2, no record), as in the beta, not the traced one")
    ap.add_argument('--no-delay-buttons', action='store_true', help='no delay buttons on the CSS (blind.py)')
    ap.add_argument('--stage-dpad', action='store_true',
                    help="the Wii's bot presses the d-pad once on each stage screen: up, then down, in turn (tools/stage_delay/)")
    ap.add_argument('--grabby', action='store_true', help='both bots grab: go to the opponent, grab, pummel, throw, mash out')
    ap.add_argument('--shieldy', action='store_true',
                    help="one bot shields and smash-DIs in its shield's hitlag, the other jabs it; they swap each game")
    ap.add_argument('--hands-off', action='store_true',
                    help="in a game the Wii's own controller plays, not the bot, which still plays the menus and quits "
                         "the game: for the test controller (tools/latency/tadpole) and the pad record "
                         "(--kernel test_pad_record=1, tools/sweep/pad_record.py)")
    ap.add_argument('--clock-presses', action='store_true',
                    help="with --latency: the Wii's bot presses d-pad left on the time base, as a person does, each press "
                         "carrying its age and number for the probe (autoplay.c clock_press); in a game its other inputs "
                         "are the sticks' alone. Measures presses a stall delays or loses (tools/latency/analyze.py)")
    ap.add_argument('--hand', action='store_true',
                    help='both bots play their plan as a hand on a controller: each input begins at a moment of its own, not at '
                         "the game's read (autoplay.c hand_pad), and the Wii's input suggestions see it as they would the "
                         "controller's (--kernel test_hand=1, set by this). Not with --latency (no room in the codes)")
    ap.add_argument('--hand-polls', type=int, default=2, help="--hand: how often a refresh the Wii's controller is asked")
    ap.add_argument('--plain-bot', action='store_true', help="the bot's stick is still: about a third of a person's input changes")
    ap.add_argument('--capture', action='store_true', help='record the video output of the Wii (decode_marker.py reads it)')
    ap.add_argument('--capture-card', default='auto', choices=['auto', *capture_card.CARDS],
                    help='with --capture: the card (capture_card.py); auto takes the one plugged in')
    ap.add_argument('--no-mirror', action='store_true',
                    help="timing runs: no replay stream from the Wii, so no replays compared (what a player's Wii does)")
    ap.add_argument('--kernel', action='append', default=[], metavar='KEY=VALUE',
                    help="a line for the Wii's config.ini (test builds; repeatable)")
    ap.add_argument('--boot-arg', action='append', default=[], metavar='OPTION',
                    help='one more option for tools/build_online_boot.py (repeatable; write --boot-arg=--no-xfb-wait)')
    ap.add_argument('--mm-turns-away', metavar='VERSION',
                    help="the matchmaking server turns versions under this one away and names it, as Slippi's does "
                         "(so_pc_lobby_mm.exe's --latest): no game is played, the Wii must lock its online "
                         'modes; then --kernel test_latest_keep=1 for the start after')
    ap.add_argument('--mm-arg', action='append', default=[], metavar='OPTION',
                    help='an option for the fake matchmaking server (so_pc_lobby_mm.exe, from tests/pc/build.sh)')
    ap.add_argument('--standin-delay', type=int, default=2,
                    help="with --baseline: the online delay frames of the Dolphin playing the Wii's part (1 to compare "
                         'with a Wii at --kernel delay=1)')
    ap.add_argument('--pc-delay', type=int, default=2,
                    help="the PC player's online delay frames (a bot such as Phillip plays at 15)")
    ap.add_argument('--next', action='store_true',
                    help="the PC player is Slippi Dolphin 3.7.0 (build/next/dolphin-3.7.0: what came after "
                         '3.6.4), queueing over the WebSocket service; the Wii needs a build that speaks that version')
    ap.add_argument('--next-chain', default='rsa', choices=['rsa', 'ec'], help="the Wii's matchmaking: the test certificates' kind")
    ap.add_argument('--next-ciphers', help="the Wii's matchmaking: the one cipher suite the test server offers (OpenSSL name)")
    ap.add_argument('--baseline', action='store_true',
                    help="with --net: a second Slippi Dolphin plays the Wii's part (what the PC player feels "
                         'against a PC, to measure a Wii run with the same --net against)')
    ap.add_argument('--trace', action='store_true',
                    help='record what the player sees and hears, in place of the stall profiler (tools/rollback/trace_view.py)')
    ap.add_argument('--verify', action='store_true',
                    help='with --rollback: the engine checks its captures and loads, sampled (slower)')
    ap.add_argument('--verify-all', action='store_true',
                    help='with --rollback: every load, all pages (a slow game, for hunting a bad restore)')
    ap.add_argument('--hwtest', action='store_true',
                    help="with --rollback and --no-delay-buttons: at each game's start the engine tests whether memory gives "
                         "a read what was written just before it ('rb HW' in the Wii's log; rollback.c, RB_HWTEST)")
    ap.add_argument('--walk', action='store_true',
                    help="with --rollback: the engine walks the game's allocators' free lists after each load, before "
                         "each capture and at each frame's end ('rb WALK' in the Wii's log when one is first wrong)")
    ap.add_argument('--ranked-local', action='store_true',
                    help="tests only: the bots play Ranked sets (--ranked-sets) through the local fake matchmaking "
                         "server and fake Slippi services, dummy accounts only (see above); never with v1.8.4's build")
    ap.add_argument('--ranked-play-s', type=int, default=0, metavar='S',
                    help='with --ranked-local: both bots play S seconds (to 255) before the one that loses goes off the stage')
    ap.add_argument('--ranked-stage-shift', type=int, default=0, metavar='N',
                    help='with --ranked-local: the bots aim at the stage N further on in each list (4: the first '
                         "set's second game on Pokemon Stadium)")
    ap.add_argument('--ranked-sets', default='2-0,2-1,tie', metavar='SET,...',
                    help="with --ranked-local: the sets, from the Wii's side: 2-0, 2-1, 0-2, 1-2, tie (a tie in game 1, "
                         'then 2-0), or the games as W, L and T (e.g. WTLW), and G, H and B: a game idle to its timer '
                         '(8 minutes; a tiebreak\'s 3) with the Wii (G: the Wii loses), the PC (H: the Wii wins) or both '
                         '(B: a tie, as T) over Ranked\'s ledge grab limit at its end, the count set by both bots in its '
                         'last 4 s, not earned (autoplay.c ledge_over); --rounds is not used. A set may end in '
                         ':dwell: both bots pause before each of their GameSetup steps as a player does (game 1\'s '
                         'strikes 3, 4 and 2 s; a later game\'s steps 3, 4, 3 and 3 s; none in a tiebreak), or '
                         ':instant (each step at once: the default). E.g. WLW:dwell,WTW')
    ap.add_argument('--ranked-refuse-chacha', action='store_true',
                    help='with --ranked-local: the fake\'s storage name refuses ChaCha20-Poly1305 (a handshake failure, '
                         'as a server without it). The Wii\'s replay PUT offers only ChaCha first (so_http.c) and opens '
                         'again once with every suite: its log says "ChaCha20 refused", each upload line its suite '
                         '(c02c/c030: AES-256-GCM), the fake counts "put over <cipher>"')
    ap.add_argument('--ranked-url-ttl', action='append', default=[], metavar='SET=SECONDS',
                    help="with --ranked-local: the fake services sign the upload URL of set SET's first game (1 on, in "
                         'the order --ranked-sets plays them) for SECONDS (its X-Goog-Expires) instead of 600, and refuse '
                         'a PUT to it after that as Google Cloud Storage does (HTTP 400, ExpiredToken). Its replay lost '
                         'that way (refused, or not sent by a kernel that read the expiry) is counted by the scorer, not '
                         'a failure. @HOLD_MS: that game\'s report is answered HOLD_MS late (at most 3000: the Wii gives a '
                         'report attempt 5 s), so its URL comes late in the gap before game 2. Repeatable. E.g. 2=120@2500')
    ap.add_argument('--ranked-fault', action='append', default=[], metavar='OP=KIND',
                    help="with --ranked-local: the fake services answer the Wii's next OP request (profile, status, game, "
                         "rank or put) with KIND (ranked_fake.py's faults: slow:MS, lost, http500, "
                         'http401, http403, malformed, errors, errors_with_data, empty_errors, false, no_url, expired, '
                         'redirect, null_change, missing_field, fragmented, chunked; ok for none). Repeatable, each OP\'s '
                         "list taken in order, a retried game report taking the next; Slippi Dolphin's requests never take "
                         'one. Written to RUN/ranked-fault.json; score_ranked.py holds each to what it legitimately causes '
                         '(FAULT_RULES): a status one attempt, a game report up to five. Only a denial (http401, http403) '
                         'turns Ranked off until the Wii restarts: the run then ends at its next search. E.g. game=ok '
                         '--ranked-fault game=http500 (game 2\'s first attempt; its second stored)')
    ap.add_argument('--ranked-pc-quits', metavar='SET.GAME:WHEN',
                    help="with --ranked-local (and with --baseline, for Slippi Dolphin's own answer): the PC's Slippi "
                         'Dolphin is killed (no clean disconnect) in game GAME of set SET: WHEN play, 8 s into its play (a '
                         'scripted game can end 19 s after its start); setup, in its GameSetup (1 s after its game_setup '
                         'status, before the strikes and picks are done: a :dwell set leaves the most room), each counted '
                         'from both the PC Dolphin\'s status and the remaining side\'s own. The run then waits for the '
                         'Wii (the stand-in with --baseline) to search Ranked again, and ends: the rest of the plan is not played (a fresh '
                         "Dolphin's bot would start its script over). Written to RUN/ranked-pc-quit.json; score_ranked.py "
                         "holds the set's statuses and reports to Slippi's (and to a --baseline run's with --against). "
                         'E.g. 1.2:setup')
    ap.add_argument('--ranked-wii-exits', metavar='SET.GAME:WHEN',
                    help="with --ranked-local (and with --baseline, for Slippi Dolphin's own answer): the mirror of "
                         "--ranked-pc-quits, the Wii's player leaving mid-set at the same points (WHEN play, 8 s into "
                         "game GAME's play; setup, 1 s after both sides' game_setup status). The Wii gets the test exit "
                         'request (SLPWII EXIT): the kernel\'s active exit, abandoned once, back to the Homebrew Channel; '
                         'with --baseline the stand-in is closed by its window (WM_CLOSE, not a kill), so Slippi '
                         "Dolphin's ~CEXISlippi reports abandoned. The run ends at the PC Dolphin's next search. Written "
                         "to RUN/ranked-wii-exit.json (the Wii's return to the Homebrew Channel in it); score_ranked.py "
                         "holds the leaving side to Slippi Dolphin's abandonment and the PC Dolphin's set to a --baseline "
                         "run's with --against. E.g. 1.2:play")
    ap.add_argument('--verify-deep', action='store_true',
                    help="with --rollback and --no-delay-buttons: a player's engine that keeps a sum of each page it saves "
                         "and checks what each deep load puts back ('rb VD' lines in the Wii's log)")
    return ap


def main():
    args = parser().parse_args()
    # (a checkout switched to the Slippi after 3.6.4 speaks nothing else: tools/slippi_version.py)
    args.next = args.next or slippi_version.next_release()
    if lane.LANE != 1:
        # Another lane's Dolphin copy has no firewall rule: it plays through the relay, on this PC only (--net). Slippi
        # 3.6.4's Dolphin queues on a port it can't be told (43113, lane 1's). The capture card and the test controller
        # (tools/latency/tadpole, --human) are on lane 1's Wii; the latency probe with the bot's presses is software,
        # in the build, and runs on any (its readings across the four Wiis: the farm's PS calibration, 2026-12-09).
        if not args.net or not args.next or args.capture or (args.latency and args.human):
            sys.exit(f'lane {lane.LANE}: runs with --net, on a Slippi 3.7.0 checkout, without --capture or the test controller '
                     '(those are lane 1\'s)')
    if (args.verify_deep or args.walk) and (not args.no_delay_buttons or (args.latency and not args.walk) or args.trace
                                            or args.human or args.verify or args.verify_all or (args.verify_deep and args.walk)):
        sys.exit('--verify-deep, --walk: with --no-delay-buttons, and not with --trace, --human or another check '
                 '(--walk alone with --latency)')
    if args.ranked_local:
        bad = [o for o, on in (('--human', args.human), ('--menu-exit', args.menu_exit), ('--menu-latency', args.menu_latency),
                               ('--grabby', args.grabby), ('--repeat-round', args.repeat_round), ('--stage', args.stage is not None),
                               ('--wii-quits-first', args.wii_quits_first), ('--mm-turns-away', args.mm_turns_away)) if on]
        if bad or not args.next:
            sys.exit('--ranked-local: ' + (f'not with {", ".join(bad)}' if bad else 'Slippi 3.7.0 only (--next)'))
        if args.no_delay_buttons and not (args.no_profiler or '--small-engine' in args.boot_arg):
            sys.exit('--ranked-local with --no-delay-buttons: the stall profiler, the bot and the player\'s engine do not '
                     'fit in the boot codes together: add --no-profiler (stutter is measured without it anyway) or '
                     '--boot-arg=--small-engine')
        args.lras_s = 0  # (Ranked has no pause: every game ends as the plan scripts it)
        ranked_plan(args.ranked_sets.split(','))  # (each set and its pace checked before anything is built)
        if args.ranked_pc_quits:
            ranked_pc_quit(args.ranked_pc_quits, ranked_plan(args.ranked_sets.split(',')))
        if args.ranked_wii_exits:
            ranked_pc_quit(args.ranked_wii_exits, ranked_plan(args.ranked_sets.split(',')), 'wii')
        if max(ranked_url_ttls(args.ranked_url_ttl), default=0) > len(args.ranked_sets.split(',')):
            sys.exit('--ranked-url-ttl: a set --ranked-sets does not play')
        global LOBBY_MM
        LOBBY_MM = RANKED_LOBBY_MM
        if not LOBBY_MM.is_file() or b'--ranked-fixture' not in LOBBY_MM.read_bytes():
            sys.exit(f'--ranked-local: {LOBBY_MM} is no fake matchmaking server with the Ranked fixtures: build one there '
                     '(tests/pc/build.sh with OUT set to its folder) or name one in SLIPPWII_LOBBY_MM')
    elif args.ranked_url_ttl or args.ranked_fault or args.ranked_refuse_chacha:
        sys.exit('--ranked-url-ttl, --ranked-fault, --ranked-refuse-chacha: with --ranked-local only')
    if args.ranked_pc_quits and (not args.ranked_local or args.ranked_fault):
        sys.exit('--ranked-pc-quits: with --ranked-local, and not with --ranked-fault')
    if args.ranked_wii_exits and (not args.ranked_local or args.ranked_fault or args.ranked_pc_quits):
        sys.exit('--ranked-wii-exits: with --ranked-local, and not with --ranked-fault or --ranked-pc-quits')
    if args.ranked_fault:
        ranked_faults(args.ranked_fault)  # (checked before anything is built)
        if args.baseline:  # (Slippi Dolphin's API names are patched: its requests never reach the fake)
            sys.exit('--ranked-fault: not with --baseline (no request of a Slippi Dolphin reaches the fake services)')
    if args.hand:
        if args.latency or args.hands_off or args.grabby or args.shieldy:
            sys.exit('--hand: not with --latency, --hands-off, --grabby or --shieldy')
        args.kernel.append('test_hand=1')
    if args.clock_presses and (not args.latency or args.hands_off or args.grabby or args.shieldy):
        sys.exit('--clock-presses: with --latency (the probe reads its presses), not with --hands-off, --grabby or --shieldy')
    if args.human:  # games last as long as the person takes, the record on; no mirror, as on a player's Wii
        args.lras_s, args.no_mirror = 0, True
        args.trace = not (args.release_engine or args.latency)  # (the record's engine is -Os and traced: slower than a player's)
    if args.report_only:
        run_dir = Path(args.report_only)
        report(run_dir, [tuple(p) for p in json.loads((run_dir / 'plan.json').read_text())], 0)
        if (run_dir / 'plan-wii.json').exists() and json.loads((run_dir / 'plan-wii.json').read_text()).get('mode') == 'ranked':
            ranked_report(run_dir)
        return
    take_lock()
    ip = pc_ip()
    plan = (ranked_plan(args.ranked_sets.split(','), args.shift, args.ranked_stage_shift) if args.ranked_local
            else make_plan(max(args.rounds, args.repeat_round), args.shift))
    if args.repeat_round:
        plan = [plan[args.repeat_round - 1]] * args.rounds
    if args.stage is not None:
        plan = [(w, d, args.stage) for w, d, _ in plan]
    run_dir = Path(args.skip_build or args.build_to or lane.RUNS / lane.run_name())
    run_dir.mkdir(parents=True, exist_ok=True)
    (run_dir / 'plan.json').write_text(json.dumps(plan))
    args.pc_quit = (ranked_pc_quit(args.ranked_pc_quits, plan) if args.ranked_pc_quits else
                    ranked_pc_quit(args.ranked_wii_exits, plan, 'wii') if args.ranked_wii_exits else None)
    if args.baseline:
        if not args.net:
            sys.exit('--baseline needs --net')
        return run_baseline(args, plan, run_dir, ip)
    if not args.skip_build:
        build(run_dir, plan, args, ip)
    if args.build_to:
        return
    kill_leftovers()
    idle = unthrottle.CpuLoad()
    time.sleep(1)
    idle.sample()
    if idle.samples[0] > 80:
        print(f'warning: the PC is at {idle.samples[0]:.0f}% CPU before the run starts: '
              'Dolphin may not keep 60 frames a second')
    dolphin = dolphin_copy.make('dolphin-sweep', DOLPHIN_CODE, WII_CODE, run_dir / 'autoplay-dolphin.gecko.txt',
                                '127.0.0.1' if args.net else ip,
                                lan_ip=ip if args.net else None, port=PC_PORT if args.net else None,
                                next_version=args.next, delay=args.pc_delay, ranked=args.ranked_local)
    # (Slippi's development Dolphin queues over the WebSocket service, without TLS, where the old one's
    # matchmaking name was patched)
    dolphin_env = {'env': dolphin_copy.next_env(f"ws://{'127.0.0.1' if args.net else ip}:{WS_PORT}/v1/queue")} if args.next else {}
    replays = dolphin / 'replays'
    # --net: one external address for both, so each is given the other's LAN
    # address, which the relay holds (the Wii's is 127.0.0.2 on lane 1: lan_ip in build)
    # The Wii queues over the WebSocket service (through tls_front.py); the Dolphin too with --next, else
    # Slippi Dolphin 3.6.4 the old way (ENet), and so_pc_lobby_mm.exe pairs the two; Dolphin is port 1 and
    # the host. --mm-turns-away: the server turns the Wii's version away instead (no game).
    fixtures, services = [], None
    if args.ranked_local:
        # Ranked admits the two dummy accounts (the Wii's, on its card for test builds; the copy's); the fake
        # Slippi services take the Wii's reports (Dolphin's names are patched: its reports go nowhere)
        import test_ranked_mm
        peer = json.loads((dolphin / 'User/Slippi/user.json').read_text(encoding='utf-8'))
        fixtures = ranked_fixtures(peer, test_ranked_mm.WII)
        services = ranked_services(run_dir, ip, (peer, test_ranked_mm.WII),  # (port order: Dolphin hosts, port 1)
                                   ranked_url_ttls(args.ranked_url_ttl), ranked_faults(args.ranked_fault),
                                   args.ranked_refuse_chacha)
        ranked_preflight(run_dir, [dolphin], dolphin_env.get('env', {}), services)
    procs = [start('fake_mm', [LOBBY_MM, MM_PORT, '--ws-port', WS_PORT, '--order', f'{DOLPHIN_CODE},{WII_CODE}',
                               *(['--external-ip', '10.0.0.1'] if args.net else []),
                               *(['--latest', args.mm_turns_away] if args.mm_turns_away else []), *fixtures,
                               *args.mm_arg], run_dir),
             start('tls_front', [sys.executable, '-u', HERE / 'tls_front.py', '--dir', run_dir, '--listen', TLS_PORT,
                                 '--backend', f'127.0.0.1:{WS_PORT}', '--host', NEXT_HOST, '--chain', args.next_chain,
                                 *(['--ciphers', args.next_ciphers] if args.next_ciphers else [])], run_dir)]
    if not lane.SHARED_STUN:
        procs.append(start('stun', [sys.executable, '-u', HERE / 'stun_fake.py', *STUN_PORTS,
                                    *(dolphin_copy.NEXT_STUN_PORTS[:1] if args.next else [])], run_dir))
    if args.net:
        procs.append(start_relay(run_dir, f'{ip}:{PC_PORT}', f'127.0.0.1:{PC_PORT}', f'{lane.LOOPBACK}:{WII_PORT}',
                                 f'{args.wii_ip}:{WII_PORT}', args.net))
    if not args.no_mirror:
        procs.append(start('mirror', [sys.executable, '-u', ROOT / 'tools/wii_mirror.py', '--wii-ip', args.wii_ip,
                                      '--out', run_dir / 'wii-replays', '--dolphin', replays], run_dir))
    boot = [] if args.no_boot else ['--boot', '--dol', run_dir / 'loader-sweep.dol']
    if args.ranked_local and not args.no_boot:
        # Ranked refuses a disc image whose check was skipped (prerequisite 3): the loader's check, which every
        # online boot runs when the card has none cached, runs unattended (main.c, tests only; first among the
        # launch arguments, as main.c reads them)
        import wii_boot
        boot += ['--first-arg', wii_boot.HASH_DISC_ARG]
    update_server = None
    if args.update_first and not args.no_boot:
        # "Check for Updates" by itself before the games: a server here says the installed version is the
        # latest, the loader asks it over the network and goes on to start Melee, whose kernel then uses
        # the network the loader used. The Wii's report of the check comes back to the server.
        import sign_update
        import update_wii_test
        update_server = update_wii_test.Server(ip)
        update_server.files['uptodate.txt'] = sign_update.manifest(
            run_dir / 'update-test-key.pem', '0.0.1', b'no zip: nothing is downloaded',
            url='https://github.com/2gifts/SlippWii/releases/download/v0.0.1/none.zip')
        boot += ['--first-arg', f'slippwii-update-then-boot={update_server.url}/plain/uptodate.txt;{update_wii_test.FOLDER}']
    elif args.next and not args.no_boot:
        # the loader makes the next version's menu files from the disc in their own folder of the card, as a
        # release's does in /slippwii (tools/sweep/push_next_files.py put the release's files there)
        boot += ['--first-arg', 'slippwii-files-root=/slippwii-next']
    if (args.replays or args.codes or args.screen or args.diag_log or args.force_480p or args.usb or args.cheats) and not args.no_boot:
        boot += ['--cfg', loader_cfg(run_dir, args.replays, args.codes, args.screen, args.diag_log, args.force_480p,
                                     args.usb, args.cheats)]
    procs.append(start('watch', [sys.executable, '-u', ROOT / 'tools/online_selftest.py', 'watch', *boot,
                                 '--wii-ip', args.wii_ip, '--timeout', args.timeout_min * 60], run_dir))
    if args.capture:
        card_name, card = capture_card.pick(args.capture_card)
        capture_card.write_info(card_name, card, run_dir / 'capture.mkv')
        procs.append(start('capture', capture_card.record_cmd(card_name, card, run_dir / 'capture.mkv'), run_dir,
                           stdin=subprocess.PIPE))
    procs.append(start('dolphin', [dolphin / 'Slippi Dolphin.exe', '-e', ISO], run_dir, **dolphin_env))
    quit, pc_proc = args.pc_quit, procs[-1][0]
    if quit and quit['leaver'] == 'wii':
        pc_proc = WiiExit(args.wii_ip)  # (the Wii's player leaves)
    if quit:
        pc_quit_counts(quit, dolphin / 'User/Logs/dolphin.log', run_dir / 'watch.log', wii=True)
    # Windows 11 throttles a covered window's timer: Dolphin then runs at 47.5
    # frames a second and the Wii waits for it (lockstep). A busy PC starves it
    # the same way, so it also runs at high priority, and the PC's load goes in
    # the report: a Dolphin under 60 frames a second makes the Wii wait at the
    # rollback limit, which looks like a slow Wii.
    time.sleep(3)
    unthrottle.unthrottle(procs[-1][0].pid)
    cpu = unthrottle.CpuLoad()
    started = time.time()
    print(f'sweep {run_dir.name}: {len(plan)} rounds. Open the Homebrew Channel on the Wii '
          f'({args.wii_ip}); the test build is sent to it.')
    failure = None
    menu_left = False
    try:
        done, seen, last_line_at = 0, 0, time.time()
        events, last_event_at = 0, time.time()
        booted, booted_at = False, 0
        while time.time() - started < args.timeout_min * 60:
            if args.no_mirror:
                n = sum('game over:' in line for line in wii_lines(run_dir))
            else:
                text = (run_dir / 'mirror.log').read_text(encoding='utf-8', errors='replace')
                n = len(re.findall(r'^mirror: wii-\S+ vs Dolphin', text, re.M))
            if n != done:
                done = n
                print(f'{time.strftime("%H:%M:%S")} {done}/{len(plan)} games compared', flush=True)
            if done >= len(plan) or (run_dir / 'stop').exists():
                time.sleep(5)
                if args.ranked_local and not (run_dir / 'stop').exists():
                    # the last set's uploads before the exit (which would call them off)
                    sets, waited_from = len({p[4] for p in plan}), time.time()
                    while (time.time() - waited_from < RANKED_CLOSE_WAIT_S and
                           sum('ranked: the set is over' in l for l in wii_lines(run_dir)) < sets):
                        time.sleep(2)
                    closed = sum('ranked: the set is over' in l for l in wii_lines(run_dir))
                    line = (f'ranked: {closed} of {sets} sets closed on the Wii, waited '
                            f'{time.time() - waited_from:.0f} s after the last game (at most {RANKED_CLOSE_WAIT_S})')
                    print(line, flush=True)
                    (run_dir / 'ranked-close.txt').write_text(line + '\n', encoding='utf-8')
                # A trace build sends the last game's record after it, at about 12 ms a line: going
                # back to the Homebrew Channel before it's all here loses that game's end (seen: a
                # hand test's last 1100 frames, with a player's mark in them)
                quiet_from, n_lines, give_up = time.time(), len(wii_lines(run_dir)), time.time() + 90
                while args.trace and time.time() < give_up and time.time() - quiet_from < 5:
                    time.sleep(1)
                    n = len(wii_lines(run_dir))
                    if n != n_lines:
                        n_lines, quiet_from = n, time.time()
                break
            lines = wii_lines(run_dir)
            if len(lines) != seen:
                if not seen and booted:
                    line = (f'disc hash: the Wii first heard {time.time() - booted_at:.0f} s after its build was sent '
                            f'(the loader checks the disc first when its card has no check cached; a boot with one: '
                            f'13-23 s)')
                    print(line, flush=True)
                    (run_dir / 'disc-hash.txt').write_text(line + '\n', encoding='utf-8')
                seen, last_line_at = len(lines), time.time()
            if quit and pc_quit_step(quit, pc_proc, started):
                break  # (the Wii searches Ranked again after the PC's quit, or never did: the record says which)
            off = args.ranked_fault and next((l for l in lines if RANKED_OFF in l), None)
            if args.ranked_fault and not off and any(DENIED_LINE.search(l) for l in lines):
                # (the refusal's own text is logged only with the Diagnostic Log's file up: so_logfile_event)
                off = next((l for l in lines if 'client: searching -> error' in l), None)
            if off:  # (a denial: so_rkj_admit refuses Ranked until a restart; the scorer judges why)
                fault = json.loads((run_dir / 'ranked-fault.json').read_text())
                fault['ended_early'] = {'games': done, 'line': off.strip()}
                (run_dir / 'ranked-fault.json').write_text(json.dumps(fault) + '\n')
                print(f'ranked: the Wii turned Ranked off after {done} games ({off.strip()}): the run ends here', flush=True)
                time.sleep(5)
                break
            bad = next((l for l in lines if FAILURES.search(l)), None)
            if bad:
                failure = f'the Wii reported: {bad}'
                time.sleep(5)  # the rest of its report
                break
            n = sum(1 for l in lines if GAME_EVENTS.search(l))
            if n != events:
                events, last_event_at = n, time.time()
            limit = STALL_S if events else STALL_FIRST_S
            if not seen and not args.no_boot:
                import wii_boot
                limit += wii_boot.DISC_HASH_S  # (the loader may check the disc before Melee, unheard: any online boot)
            if not booted and 'sent the build' in (run_dir / 'watch.log').read_text(errors='replace'):
                booted, last_line_at = True, time.time()  # the silence counts from the boot
                booted_at = time.time()
            if args.menu_latency and booted and time.time() - booted_at > args.menu_latency + 30:
                break  # (30 s: Melee's start-up, to its main menu)
            if args.menu_exit:
                if any(MENU_EXIT.search(l) for l in lines):
                    menu_left = True
                    time.sleep(4)  # (the rest of the exit, for the log: the kernel's steps)
                    break
                if booted and time.time() - booted_at > 240:
                    failure = f"the Wii's bot did not leave by the Online Play menu's {args.menu_exit.capitalize()} in 4 minutes"
                    break
                time.sleep(2)
                continue
            if args.human:  # quiet in the menus is no sign of trouble: a person is choosing
                time.sleep(10)
                cpu.sample()
                continue
            if (seen or booted) and time.time() - last_line_at > limit:
                failure = f'the Wii\'s log stopped for {limit} s (stuck?)'
                break
            idle = game_seconds(args) + IDLE_MARGIN_S
            if events and time.time() - last_event_at > idle:
                failure = f'no game started or ended for {idle} s (stuck in the menus?)'
                break
            pc_quit_nap(quit, pc_proc, started, 10)  # (the quit's moment, to the half second)
            cpu.sample()
    except KeyboardInterrupt:
        failure = 'stopped'
    finally:
        if not menu_left:  # (--menu-exit: the Wii has to come back by its own menu)
            send_exit(args.wii_ip)  # back to the Homebrew Channel for the next run
        for p, log in procs:
            if p.stdin is not None:  # (the capture: ended with 'q' so its file is whole)
                capture_card.stop(p)
            if p.poll() is None:
                p.terminate()
            log.close()
        kill_leftovers()
        if (dolphin / 'User/Logs/dolphin.log').exists():
            shutil.copy(dolphin / 'User/Logs/dolphin.log', run_dir / 'dolphin-online.log')
        if args.no_mirror:  # (the mirror keeps them otherwise) the PC player's rollbacks come from them
            (run_dir / 'dolphin-replays').mkdir(exist_ok=True)
            for f in replays.rglob('*.slp'):
                shutil.copy(f, run_dir / 'dolphin-replays' / f.name)
        else:  # (the PC's of a game the Wii never finished: no pair came for it, and the folder is the next run's)
            for f in replays.rglob('*.slp'):
                if f.stat().st_mtime >= started and not (run_dir / 'dolphin-replays' / f.name).exists():
                    (run_dir / 'dolphin-replays-unpaired').mkdir(exist_ok=True)
                    shutil.copy(f, run_dir / 'dolphin-replays-unpaired' / f.name)
    failure = pc_quit_record(run_dir, quit, 'the Wii') or failure
    if update_server is not None:
        told = update_server.reports[-1] if update_server.reports else None
        line = ('the update check before the games: ' + (', '.join(f'{k} {v}' for k, v in told.items()) if told
                else 'NO REPORT from the Wii') + f'; the server saw {len(update_server.seen)} requests')
        print(line)
        (run_dir / 'update-first.txt').write_text(line + '\n' + '\n'.join(update_server.seen) + '\n', encoding='utf-8')
        if not told or told.get('result') != '1':
            failure = failure or 'the update check before the games did not end as "up to date"'
    if failure:
        print(f'FAILED: {failure}')
        (run_dir / 'failure.txt').write_text(failure + '\n', encoding='utf-8')
    waited_from = time.time()
    back = wait_hbc(args.wii_ip)
    returned = (f'the Wii was back at the Homebrew Channel {back} s after the exit request' if back is not None
                else 'the Wii did NOT come back to the Homebrew Channel (2 minutes)')
    print(returned)
    if quit and quit['leaver'] == 'wii' and quit.get('exit_at'):  # (from the player's exit, the run's end between)
        rec = json.loads((run_dir / QUIT_FILE['wii']).read_text())
        rec['back_s'] = None if back is None else round(waited_from - quit['exit_at'] + back, 1)
        (run_dir / QUIT_FILE['wii']).write_text(json.dumps(rec) + '\n')
    report(run_dir, plan, started)
    if services is not None:
        services.stop()
        services.finish(seats=(1,))  # (the Wii's seat: P2. Dolphin's reports cannot reach the fake: unverified)
        failure = ranked_report(run_dir) or failure
    # the Wii's own account: failures, each game's netcode and checksums, the rollback engine's numbers
    keep = re.compile(r'CRASH|PANIC|DESYNC|rb (MISS|VERIFY)|game (over|checksums|rollback)|PERF rb|rolls back|waits for inputs|exit:')
    with open(run_dir / 'report.md', 'a', encoding='utf-8') as out:
        out.write('\n## The Wii\n\n' + (f'**FAILED: {failure}**\n\n' if failure else '') + returned + '\n\n'
                  f'The PC\'s CPU during the run: {cpu.summary()}.\n\n```\n')
        out.writelines(line + '\n' for line in wii_lines(run_dir) if keep.search(line))
        out.write('```\n')
    sys.exit(1 if failure else 0)


if __name__ == '__main__':
    main()

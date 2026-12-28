"""The lane a harness run is on, when several Wiis run tests at once (a Wii farm).

A lane is one Wii with its own checkout of this repository, its own Dolphin copy and its own block of
this PC's ports, so that runs on different Wiis share nothing. Whatever starts a run on a lane sets
SLIPPWII_LANE; without it the run is lane 1, and every port, address and path is the one the harness has
always used: a test build is the same, byte for byte.

    SLIPPWII_LANE          1 to 4 (unset: 1, and the harness behaves as it always did)
    SLIPPWII_RUNS          where run folders go (unset: this checkout's build/sweep/runs); a farm points every
                           lane at one place
    SLIPPWII_RUN_NAME      the run folder's name (unset: the time, then -L2 to -L4 on those lanes)
    SLIPPWII_SHARED_STUN   1: a STUN responder that outlives the runs answers on 3478, 3479 and 19302 (it keeps no
                           state, so one serves every lane); a run then starts none and stops none

With SLIPPWII_LANE set, a run stops only its own helpers (by its checkout's path, or by its lane's ports for
programs that live elsewhere), and looks only for runs in its own checkout: the other lanes' runs go on.
Only the Wii's log listener filters by sender: each lane's Wii logs to its own port.
"""
import os
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FARM = bool(os.environ.get('SLIPPWII_LANE'))  # started on a lane: other lanes' runs share this PC
LANE = int(os.environ.get('SLIPPWII_LANE') or 1)
if not 1 <= LANE <= 4:
    sys.exit(f'SLIPPWII_LANE={LANE}: lanes are 1 to 4 (their port blocks meet at 5)')
SHARED_STUN = os.environ.get('SLIPPWII_SHARED_STUN') == '1'
RUNS = Path(os.environ.get('SLIPPWII_RUNS') or ROOT / 'build/sweep/runs')


def port(base, lane=None):
    """base's port on a lane: 10 apart from lane to lane, and 1000 apart for the matchmaking servers' 43113 and 43114
    (a PC test's server uses 43213). Lane 1 keeps base itself."""
    lane = LANE if lane is None else lane
    return base + (1000 if 43000 <= base < 44000 else 10) * (lane - 1)


def loopback(lane=None):
    """The loopback address the relay holds for the Wii: what its opponent is given (lan_ip)."""
    lane = LANE if lane is None else lane
    return '127.0.0.2' if lane == 1 else f'127.1.{lane}.2'


LOOPBACK = loopback()
# The ports a run uses on this PC (the PC's matchmaking server, the Wii's log, the PC player's Dolphin and the
# --baseline stand-in, the WebSocket matchmaking and TLS in front of it). STUN's are shared (above).
MM_PORT, LOG_PORT, PC_PORT, STANDIN_PORT, WS_PORT, TLS_PORT = (port(p) for p in (43113, 51450, 51500, 51600, 8080, 8443))


def run_name():
    """The new run folder's name."""
    return os.environ.get('SLIPPWII_RUN_NAME') or time.strftime('%Y%m%d-%H%M%S') + ('' if LANE == 1 else f'-L{LANE}')


def _norm(text):
    return text.replace('/', '\\').lower()


def mine(cmdline):
    """Whether a process's command line runs a program from this checkout's tools/ (the harness starts each helper by
    its full path; start run_sweep.py so too). Not this checkout's path anywhere in it: SLIPPWII_RUNS puts every
    lane's run folders under one checkout's build/, so the other lanes' helpers name it in their arguments."""
    return _norm(str(ROOT)).rstrip('\\') + '\\tools\\' in _norm(cmdline)


def mine_by_port(cmdline):
    """Whether a program from outside this checkout (the matchmaking servers, built elsewhere) was started on this
    lane's ports: its command line names one of them."""
    words = set(cmdline.replace('"', ' ').split())
    return bool(words & {str(MM_PORT), str(MM_PORT + 1), str(WS_PORT)})

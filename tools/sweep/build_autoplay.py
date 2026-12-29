"""Builds the sweep's autoplay Gecko code (tools/sweep/autoplay/): one C2
code at HSD_PadRenewRawStatus that plays a controller port through Slippi
Online's menus and games, following a plan of rounds.

    python tools/sweep/build_autoplay.py --plan plan.json --port 0 --out build/sweep/autoplay

plan.json: {"rounds": [[css_icon, sss_icon], ...], "lras_s": 90, "seed": 1}
(css_icon: index in Melee's CSS icon table; sss_icon: the hovered-stage
index on the stage select screen, or 255 for whatever is under the cursor).
For games that reach the timer: "timer_s" seconds in the rounds of the bit mask
"timer_rounds" (bit 0: the first round), no inputs in those of "idle_rounds", over the
ledge grab limit in those of "over_limit" (one mask per port), and without
tools/text_args/ in those of "no_text_fix_rounds". "mode": the Online Play option the
bot chooses (3 Teams, 4 Party; Direct without it). "team": in Teams, how often the bot presses
Slippi's team button (0 stays red, 1 blue, 2 green). "hands_off": in a game the controller in the port
plays, not the bot, which still plays the menus and quits the game.
Both sides need the same values, or they drift apart.

"mode": "ranked" (test builds only): the Ranked bot (autoplay.c built with AP_RANKED). It chooses
Ranked, plays the set's GameSetup scene and each game to the end the plan names. Its rounds are the
games in the order they are played, tiebreaks included: [css_icon, stage_id, outcome], stage_id the
stage it strikes and picks toward (Melee's id, as in replays: 2 Fountain, 3 Stadium, 8 Yoshi's,
28 Dream Land, 31 Battlefield, 32 Final Destination), outcome "W" (it wins: its opponent loses its
stocks), "L" (it loses its stocks), "T" (nobody is KO'd and the timer ends it: a tie; run_sweep.py leaves Ranked's 8 minutes, since
"timer_s" desynced a set under rollback), "G", "H" or "B" (a tie's game, played out to the timer, with this bot's
player ("G"), its opponent ("H") or both ("B") over Ranked's ledge grab limit at its end: the count set, not earned,
autoplay.c ledge_over; Slippi's rule then gives the game to the player not over it, or to stocks and percent when
both are, a tie here) or
"" (the random bot). Only the first game's character is chosen (on the CSS): the set keeps it.
"play_s" (Ranked only, optional): seconds both bots play before the one that loses goes off the stage.
"dwell" (Ranked only, optional): per game, how the bot takes its GameSetup steps: "" at once, "first" or
"later" after a player's pause before each step (autoplay.c dwell_polls; a tiebreak's are "").

Writes OUT.gecko.txt (Dolphin GameSettings lines) and OUT.c2.bin (the code,
for the Wii's boot codes). The code must be position independent (tools/pic_code.py).
"""
import argparse
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pic_code  # noqa: E402

HERE = Path(__file__).resolve().parent / 'autoplay'
HOOK = 0x803769FC  # HSD_PadRenewRawStatus entry (mflr r0)
# Ranked's GameSetup selectors, in their order (slippi-ssbm-c a8623c8 GameSetup.c InitAllSelectorJobjs):
# the five to strike from in game 1, the six to ban and pick from after; Melee's stage ids
RANKED_STRIKE = (2, 28, 8, 32, 31)
RANKED_COUNTERPICK = (2, 28, 8, 31, 32, 3)
OUTCOMES = {'': 0, 'W': 1, 'L': 2, 'T': 3, 'G': 3, 'H': 3, 'B': 3}
# Bot.ledge: who is over the ledge grab limit at a game's end, bit 0 the bot's player, bit 1 its opponent
LEDGE = {'G': 1, 'H': 2, 'B': 3}
# A game's GameSetup taken at once (''), or each of the bot's steps after a player's pause (autoplay.c dwell_polls):
# 'later' a later game's (3, 4, 3, 3 s), 'first' the first game's strikes (3, 4, 2 s)
DWELLS = {'': 0, 'later': 1, 'first': 2}


def build_blob(small=False, ranked=False, stage_dpad=False):
    """`small`: built for size, 320 bytes less (it then runs a few instructions longer in each PADRead).
    `ranked`: the Ranked bot (AP_RANKED: what only Direct, Teams and the test modes use is left out)."""
    return pic_code.build(HERE / 'glue.s', [HERE / 'autoplay.c'], start='.ap_start', tail='.ap_tail', size=small,
                          defines=(['AP_RANKED'] if ranked else []) + (['AP_SMALL'] if small else []) +
                          (['AP_STAGE_DPAD'] if stage_dpad else []))


def ranked_stage_byte(stage_id):
    """The Ranked bot's stage byte (autoplay.c game_setup): the strike selector to keep, low 4 bits, and
    the counterpick selector to choose, high 4; 15: not there."""
    strike = RANKED_STRIKE.index(stage_id) if stage_id in RANKED_STRIKE else 15
    pick = RANKED_COUNTERPICK.index(stage_id) if stage_id in RANKED_COUNTERPICK else 15
    return strike | pick << 4


def fill(blob, offset, plan, port, lras_s, seed):
    ranked = plan.get('mode') == 'ranked'
    rounds = plan['rounds'][:64]
    if ranked and len(plan['rounds']) > 64:
        raise SystemExit('a Ranked plan has at most 64 games')
    data = struct.pack('>IBBBBff', 0x4155544F, port, len(rounds), plan.get('play_s', 0) if ranked else lras_s, seed, 1.0, 0.5)
    data += b''.join(struct.pack('>BB', r[0], ranked_stage_byte(r[1]) if ranked else r[1])
                     for r in rounds).ljust(128, b'\0')
    blob[offset:offset + len(data)] = data
    over = plan.get('over_limit', (0, 0))
    blob[offset + 0xB8:offset + 0xC0] = bytes((plan.get('timer_s', 0), plan.get('timer_rounds', 0),
                                               plan.get('idle_rounds', 0), over[0], over[1],
                                               plan.get('no_text_fix_rounds', 0), plan.get('person', 0),
                                               0 if ranked else plan.get('mode', 0)))
    blob[offset + 0xC6] = plan.get('team', 0)
    blob[offset + 0xC7] = plan.get('grabby', 0)
    if ranked:
        blob[offset + 0xC8] = 1 if ranked else 0  # (Ranked's explicit selector: mode 0 is Direct)
        blob[offset + 0xC9] = 0xFF
        outcome = bytearray(16)
        for i, r in enumerate(rounds if ranked else ()):
            outcome[i >> 2] |= OUTCOMES[r[2] if len(r) > 2 else ''] << (i & 3) * 2
        blob[offset + 0xCC:offset + 0xDC] = outcome
        ledge = bytearray(16)
        for i, r in enumerate(rounds if ranked else ()):
            ledge[i >> 2] |= LEDGE.get(r[2] if len(r) > 2 else '', 0) << (i & 3) * 2
        blob[offset + 0xF0:offset + 0x100] = ledge
        dwell = bytearray(16)
        for i, d in enumerate(plan.get('dwell', [])[:64] if ranked else ()):
            dwell[i >> 2] |= DWELLS[d] << (i & 3) * 2
        blob[offset + 0xDC:offset + 0xEC] = dwell
    else:
        blob[offset + 0xC8] = plan.get('shieldy', 0)
        blob[offset + 0xC9] = plan.get('hands_off', 0)
        blob[offset + 0xCA] = plan.get('clock', 0)
        blob[offset + 0xD8] = plan.get('hand', 0)
        blob[offset + 0xD9] = plan.get('hand_polls', 0)


def c2(code):
    if len(code) % 4:
        raise SystemExit('code is not whole instructions')
    body = bytes(code) + (b'\0' * 4 if (len(code) // 4) % 2 else bytes.fromhex('6000000000000000'))
    return struct.pack('>II', 0xC2000000 | (HOOK & 0x01FFFFFF), len(body) // 8) + body


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--plan', required=True)
    ap.add_argument('--port', type=int, default=0)
    ap.add_argument('--out', required=True)
    ap.add_argument('--small', action='store_true',
                    help="built for size: the Wii's bot beside the latency probe and the player's engine, which "
                         "the codes' region no longer held by 156 bytes (2026-11-17)")
    args = ap.parse_args()
    plan = json.loads(Path(args.plan).read_text())
    ranked = plan.get('mode') == 'ranked'
    if ranked and plan.get('lras_s'):
        sys.exit('a Ranked plan quits no game with L+R+A+Start (Ranked has no pause): lras_s 0')
    blob, syms = build_blob(args.small, ranked, plan.get('stage_dpad'))
    fill(blob, syms['bot_data'], plan, args.port, plan.get('lras_s', 90), plan.get('seed', 1))
    if blob[-4:] != bytes.fromhex('7C0802A6'):
        sys.exit('the code does not end with the replaced instruction (mflr r0)')
    code = c2(blob)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    Path(str(out) + '.c2.bin').write_bytes(code)
    lines = ['$Sweep Autoplay' + (' Ranked' if ranked else '') + ' [slippi-wii]'] + [f'{code[i:i + 4].hex().upper()} {code[i + 4:i + 8].hex().upper()}'
                                             for i in range(0, len(code), 8)]
    Path(str(out) + '.gecko.txt').write_text('\n'.join(lines) + '\n')
    print(f'autoplay{" (Ranked)" if ranked else ""}: {len(code)} bytes, bot data at +{syms["bot_data"]:#x}, '
          f'{len(plan["rounds"])} rounds, port {args.port}')


if __name__ == '__main__':
    main()

"""Independent oracle for so_report.c (docs/RANKED_PLAN.md, task 09).

Writes tests/report_vectors.h: 0xBD fixtures with the fields a separate
decoder (Python's struct, from the packed ReportGameQuery layout) reads from
them, the request bodies Python's json module builds for them (sorted keys,
compact, as Slippi Dolphin's serde_json writes them), and f32 damage values
with the text serde_json gives their f64 widening (Python's repr digits, the
shortest round trip, laid out in ryu's notation).

    python tests/report_oracle.py                 # rewrite report_vectors.h
    python tests/report_oracle.py --check-rust DIR  # also compare the query
        texts with slippi-rust-extensions 934f373's sources, fetched to DIR as
        game-reporter_src_queue.rs and user_src_rank_fetcher_network.rs

Only dummy identities: no real UID, play key or match ID is used.
"""
import json
import os
import random
import re
import struct
import sys
from decimal import Decimal

HERE = os.path.dirname(os.path.abspath(__file__))

GAME_QUERY = """
        mutation ($report: OnlineGameReportInput!) {
            reportOnlineGame (report: $report) {
                success
                uploadUrl
            }
        }
    """
STATUS_QUERY = """
        mutation ($report: OnlineMatchStatusReportInput!) {
            reportOnlineMatchStatus (report: $report)
        }
    """
RANK_QUERY = """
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
    """

# ReportGameQuery, #pragma pack(1), big-endian (SlippiExiTypes.h)
HEADER = struct.Struct(">BBIIIbBbI")	# 21 bytes
PLAYER = struct.Struct(">BBIBH")	# 9 bytes
BLOCK_LEN = 312
BD_LEN = HEADER.size + 4 * PLAYER.size + BLOCK_LEN
assert (HEADER.size, PLAYER.size, BD_LEN) == (21, 9, 369)


def ryu_text(bits):
    """serde_json's text for the f32 `bits` widened to f64."""
    if (bits >> 23) & 0xFF == 0xFF:
        return "null"
    neg = "-" if bits >> 31 else ""
    if bits & 0x7FFFFFFF == 0:
        return neg + "0.0"
    x = abs(struct.unpack(">f", struct.pack(">I", bits))[0])
    t = Decimal(repr(x)).as_tuple()
    d, k = "".join(map(str, t.digits)), t.exponent
    d = d.lstrip("0")
    while len(d) > 1 and d.endswith("0"):
        d, k = d[:-1], k + 1
    n = len(d)
    kk = n + k
    if 0 <= k and kk <= 16:
        s = d + "0" * (kk - n) + ".0"
    elif 0 < kk <= 16:
        s = d[:kk] + "." + d[kk:]
    elif -5 < kk <= 0:
        s = "0." + "0" * -kk + d
    elif n == 1:
        s = d + "e" + str(kk - 1)
    else:
        s = d[0] + "." + d[1:] + "e" + str(kk - 1)
    return neg + s


def decode(bd):
    assert len(bd) == BD_LEN and bd[0] == 0xBD
    h = HEADER.unpack_from(bd, 0)
    block = bd[57:57 + BLOCK_LEN]
    g = dict(mode=h[1], duration=h[2], game=h[3], tiebreak=h[4], winner=h[5],
             method=h[6], lras=h[7], synced_seconds=h[8],
             stage=struct.unpack_from(">H", block, 0x0E)[0], players=[])
    for i in range(4):
        p = PLAYER.unpack_from(bd, 21 + 9 * i)
        b = 0x60 + 0x24 * i
        g["players"].append(dict(slot=p[0], stocks=p[1], damage=p[2], synced_stocks=p[3],
                                 synced_percent=p[4], char=block[b], start_stocks=block[b + 2],
                                 color=block[b + 3],
                                 start_percent=struct.unpack_from(">H", block, b + 0x10)[0]))
    return g


def body(query, var, fields):
    """serde_json's compact text: the variables' keys sorted."""
    return json.dumps({"query": query, "variables": {var: fields}}, sort_keys=False,
                      separators=(",", ":"), ensure_ascii=False)


def sorted_obj(d):
    return {k: d[k] for k in sorted(d)}


def game_body(g, ident):
    marks = {}
    players = []
    for i, p in enumerate(g["players"]):
        mark = "@@DMG%d@@" % i
        marks['"%s"' % mark] = ryu_text(p["damage"])
        players.append(sorted_obj({
            "fbUid": ident["uids"][i], "slotType": p["slot"], "damageDone": mark,
            "stocksRemaining": p["stocks"], "characterId": p["char"], "colorId": p["color"],
            "startingStocks": p["start_stocks"], "startingPercent": p["start_percent"]}))
    report = sorted_obj({
        "fbUid": ident["uid"], "mode": g["mode"], "players": players,
        "isoHash": ident["iso"].hex(), "matchId": ident["match"], "playKey": ident["key"],
        "gameDurationFrames": g["duration"], "gameIndex": g["game"],
        "tiebreakIndex": g["tiebreak"], "winnerIdx": g["winner"],
        "gameEndMethod": g["method"], "lrasInitiator": g["lras"], "stageId": g["stage"]})
    text = body(GAME_QUERY, "report", report)
    for k, v in marks.items():
        text = text.replace(k, v)
    return text


def f32(x):
    return struct.unpack(">I", struct.pack(">f", x))[0]


def make_bd(r, mode, game, tiebreak, winner, method, lras, damages, starts=None,
            duration=None, stage=None):
    bd = bytearray(BD_LEN)
    HEADER.pack_into(bd, 0, 0xBD, mode, duration if duration is not None else r.randrange(1, 28800),
                     game, tiebreak, winner, method, lras, r.randrange(0, 481))
    block = bytearray(r.getrandbits(8) for _ in range(BLOCK_LEN))	# noise around the fields
    struct.pack_into(">H", block, 0x0E, stage if stage is not None else r.choice([2, 3, 8, 28, 31, 32]))
    for i in range(4):
        PLAYER.pack_into(bd, 21 + 9 * i, r.randrange(0, 4), r.randrange(0, 5), damages[i],
                         r.randrange(0, 5), r.randrange(0, 1000))
        b = 0x60 + 0x24 * i
        st = starts[i] if starts else (4, 0)
        block[b] = r.randrange(0, 26)
        block[b + 2] = st[0]
        block[b + 3] = r.randrange(0, 6)
        struct.pack_into(">H", block, b + 0x10, st[1])
    bd[57:] = block
    return bytes(bd)


def c_bytes(b):
    return ",".join("0x%02x" % x for x in b)


def c_str(s):
    out = []
    for ch in s:
        o = ord(ch)
        if ch in '"\\':
            out.append("\\" + ch)
        elif ch == "\n":
            out.append("\\n")
        elif o < 0x20 or o > 0x7E:
            out.append("\\%03o" % o)
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def check_rust(src):
    def raw(path, name):
        text = open(path, encoding="utf-8", newline="").read()
        m = re.search(r"let %s = r#\"(.*?)\"#;" % name, text, re.S)
        return m.group(1)
    q = os.path.join(src, "game-reporter_src_queue.rs")
    n = os.path.join(src, "user_src_rank_fetcher_network.rs")
    text = open(q, encoding="utf-8", newline="").read()
    muts = re.findall(r"let mutation = r#\"(.*?)\"#;", text, re.S)
    assert muts == [STATUS_QUERY, GAME_QUERY], "queue.rs mutations differ"
    assert raw(n, "query") == RANK_QUERY, "network.rs query differs"
    print("query texts match the Rust sources")


def main():
    if "--check-rust" in sys.argv:
        check_rust(sys.argv[sys.argv.index("--check-rust") + 1])
    r = random.Random(20261212)
    ident = dict(uid="dummyUidLocalPlayer0001", key="0123456789abcdef-dummy-key",
                 match="mode.ranked-2026-12-12T00:00:00.00000000000-dummy",
                 iso=bytes(range(0xA0, 0xB0)),
                 uids=["dummyUidLocalPlayer0001", "dummyUidOpponent00002", "", ""])
    nan, inf = 0x7FC00000, 0x7F800000
    cases = [
        # name, mode, game, tiebreak, winner, method, lras, damages, starts, duration
        ("win_by_stocks", 0, 1, 0, 0, 2, -1, [f32(141.5), f32(287.25), 0, 0], None, None),
        ("noninteger_damage", 0, 2, 0, 1, 2, -1, [f32(0.1), f32(123.456), f32(1e-7), f32(999.9)], None, None),
        ("tie", 0, 2, 1, -1, 1, -1, [f32(64.0), f32(64.0), 0, 0], None, None),
        ("desync", 0, 3, 0, -2, 7, -1, [f32(33.3), f32(12.0), 0, 0], None, None),
        ("disconnect_lras", 0, 3, 2, -3, 7, 1, [f32(5.5), f32(77.75), 0, 0], None, None),
        ("unknown_method", 0, 1, 4, -7, 0xFE, -128, [0x80000000, f32(-2.5), 1, 0x7F7FFFFF], None, None),
        ("recovered_starts", 0, 2, 3, 1, 2, -1, [f32(1024.0009765625), f32(17.0)],
         [(2, 0x1234), (1, 0xFFFF), (4, 0), (0, 1)], None),
        ("nan_inf_damage", 0, 1, 0, 0, 2, -1, [nan, inf, inf | 0x80000000, 0x7F800001], None, None),
        ("u32_extremes", 3, 0xFFFFFFFF, 0x80000000, 127, 255, 127, [f32(3.0e38), f32(1e16), f32(1e-5), f32(1e-4)], None, 0xFFFFFFFF),
    ]
    out = ["/* Generated by tests/report_oracle.py; do not edit. */",
           "#define RV_UID %s" % c_str(ident["uid"]),
           "#define RV_KEY %s" % c_str(ident["key"]),
           "#define RV_MATCH %s" % c_str(ident["match"]),
           "#define RV_UID1 %s" % c_str(ident["uids"][1]),
           "static const u8 rv_iso[16] = {%s};" % c_bytes(ident["iso"]),
           "typedef struct { const char *name; u8 bd[%d]; long long f[9]; long long p[4][9]; const char *json; } RvGame;" % BD_LEN,
           "static const RvGame rv_games[] = {"]
    for name, mode, game, tb, w, m, l, dmg, starts, dur in cases:
        dmg = (dmg + [0, 0, 0, 0])[:4]
        bd = make_bd(r, mode, game, tb, w, m, l, dmg, starts, dur)
        g = decode(bd)
        f = [g["mode"], g["duration"], g["game"], g["tiebreak"], g["winner"], g["method"],
             g["lras"], g["synced_seconds"], g["stage"]]
        ps = ["{%s}" % ",".join("%dLL" % v for v in
              (p["slot"], p["stocks"], p["damage"], p["synced_stocks"], p["synced_percent"],
               p["char"], p["start_stocks"], p["color"], p["start_percent"])) for p in g["players"]]
        out.append("\t{%s, {%s},\n\t {%s},\n\t {%s},\n\t %s}," % (
            c_str(name), c_bytes(bd), ",".join("%dLL" % v for v in f),
            ",".join(ps), c_str(game_body(g, ident))))
    out.append("};")
    out.append("static const char rv_status_json[] = %s;" % c_str(body(STATUS_QUERY, "report", sorted_obj(
        {"matchId": ident["match"], "fbUid": ident["uid"], "playKey": ident["key"], "status": "game_start_2"}))))
    out.append("static const char rv_rank_json[] = %s;" % c_str(body(RANK_QUERY, "request", sorted_obj(
        {"matchId": ident["match"], "fbUid": ident["uid"], "playKey": ident["key"]}))))

    # damage texts: notation edges, powers of two, subnormals, exact ties, random
    bits = {0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x00800000, 0x7F7FFFFF, 0xFF7FFFFF,
            nan, inf, 0xFF800000, 0x7F800001, 0xFFC00001}
    for x in (0.1, 0.2, 0.3, 1.0, 1.5, 12.0, 100.0, 123.456, 999.9, 1e-5, 1e-4, 9.999e-5,
              1e15, 1e16, 1e17, 9.999999e15, 1.2e16, 3.4e38, 1e-45, 2.5e-7, 33.3, 77.77):
        bits.add(f32(x))
        bits.add(f32(-x))
    for e in range(1, 255, 3):
        bits.add(e << 23)
    for e in range(0, 23):
        bits.add(1 << e)
    ties = 0
    while ties < 40:	# values whose exact expansion is the shortest text plus a final 5
        b = (r.randrange(100, 170) << 23) | (r.getrandbits(23) | 1)
        x = struct.unpack(">f", struct.pack(">I", b))[0]
        ex = Decimal(x).normalize().as_tuple().digits
        sh = Decimal(repr(x)).normalize().as_tuple().digits
        if len(ex) == len(sh) + 1 and ex[-1] == 5:
            bits.add(b)
            ties += 1
    while len(bits) < 600:
        bits.add(r.getrandbits(32))
    out.append("typedef struct { u32 bits; const char *text; } RvFloat;")
    out.append("static const RvFloat rv_floats[] = {")
    for b in sorted(bits):
        out.append("\t{0x%08xu, %s}," % (b, c_str(ryu_text(b))))
    out.append("};")
    with open(os.path.join(HERE, "report_vectors.h"), "w", newline="\n") as fh:
        fh.write("\n".join(out) + "\n")
    print("wrote report_vectors.h: %d games, %d floats (%d exact ties)" % (len(cases), len(bits), ties))


if __name__ == "__main__":
    main()

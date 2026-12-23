"""Builds the offline timing tests' codes for Dolphin (README.md): build/offline_timing/codes.json,
each code as hex. run.py calls it; it runs with devkitPPC on the path, in Docker by default:

    docker run --rm -v "$PWD":/slippwii -w /slippwii devkitpro/devkitppc:20251117 \
        python3 tools/offline_timing/build.py

The latency probe is tools/latency_probe as it is. The codes under test aren't built here: they're
the bytes SlippWii ships (run.py, `variants`).
"""
import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'tools'))
import pic_code  # noqa: E402

BIN = Path(os.environ.get('DEVKITPPC', '/opt/devkitpro/devkitPPC')) / 'bin'
PROBE = ROOT / 'tools/latency_probe'
pic_code.tool = lambda name: str(BIN / f'powerpc-eabi-{name}')
_run = pic_code.run


def run(*cmd):  # (the bot's glue includes the probe's find_probe.inc)
    if str(cmd[0]).endswith('-as'):
        cmd = (cmd[0], '-I', PROBE, '-I', HERE, *cmd[1:])
    return _run(*cmd)


pic_code.run = run


def assemble(source, **symbols):
    with tempfile.TemporaryDirectory() as tmp:
        obj, raw = Path(tmp) / 'o', Path(tmp) / 'b'
        run(BIN / 'powerpc-eabi-as', '-mregnames', '-mgekko', '--fatal-warnings', '-I', source.parent,
            *(f'--defsym={k}={v}' for k, v in symbols.items()), '-o', obj, source)
        run(BIN / 'powerpc-eabi-objcopy', '-O', 'binary', '-j', '.text', obj, raw)
        return raw.read_bytes()


def c2(address, code):
    """A Gecko C2 (insert ASM) code, as tools/build_online_boot.py makes them."""
    words = len(code) // 4
    body = bytes(code) + (b'\0' * 4 if words % 2 else bytes.fromhex('6000000000000000'))
    return struct.pack('>II', 0xC2000000 | address & 0x01FFFFFF, len(body) // 8) + body


def write(address, data):
    """A Gecko 06 (string write) code."""
    return struct.pack('>II', 0x06000000 | address & 0x01FFFFFF, len(data)) + data + b'\0' * (-len(data) % 8)


def main():
    probe, _ = pic_code.build(PROBE / 'glue.s', [PROBE / 'latency_probe.c'], size=True, defines=[
        # (Slippi's online game data, which an offline game never reads)
        'OFST_R13_ODB_ADDR=0', 'ODB_LOCAL_PLAYER_INDEX=0', 'ODB_DELAY_FRAMES=0'])
    bot, _ = pic_code.build(HERE / 'bot_glue.s', [HERE / 'bot.c'], size=True)
    codes = {
        'probe': c2(0x803762A8, probe) + c2(0x803759E4, assemble(PROBE / 'retrace_hook.s')),
        'exi_stub': write(0x800055F0, assemble(HERE / 'exi_stub.s')),
        'bot': (c2(0x8034DD94, bot) + c2(0x8037E214, assemble(HERE / 'loop_hook.s'))
                + c2(0x801A583C, assemble(HERE / 'match_hook.s', TRAINING=0, VS_DATA=0x590))
                + c2(0x801B1F70, assemble(HERE / 'match_hook.s', TRAINING=1, VS_DATA=0x590))),
    }
    out = ROOT / 'build/offline_timing/codes.json'
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps({k: v.hex() for k, v in codes.items()}, indent=1))
    print({k: len(v) for k, v in codes.items()})


if __name__ == '__main__':
    main()

"""Builds and runs the rollback engine's PC test (rb_test.c) with Zig's C
compiler (pip install ziglang).

    python tools/rollback/test/run.py [frames] [seed]

Its parts run at once, each its own process. RB_PART=NAME (PARTS): that one alone; RB_PART=all: one
after another in one process, on one engine.
"""
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from rollback import slippi_offsets  # noqa: E402  (Slippi's offsets, as the boot codes' build gives them)
import slippi_version  # noqa: E402

PARTS = ('frames', 'pool', 'heap', 'bench0', 'bench1', 'bench2', 'bench3', 'bench4')


def data_list():
    """glue.s's region and exclude list (`data:`)"""
    text = (HERE.parent / 'glue.s').read_text()
    body = text[text.index('\ndata:'):text.index('# end of the list')]
    words = [int(w, 16) for line in body.splitlines() if line.strip().startswith('.long')
             for w in re.findall(r'0x[0-9A-Fa-f]+|\b0\b', line.split('#')[0])]
    return words + [0, 0]  # the terminator


def main():
    words = data_list()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'data.inc').write_text('static const u32 DATA_LIST[] = {' + ', '.join(f'0x{w:08X}u' for w in words) + '};\n')
        exe = tmp / 'rb_test.exe'
        cc = [sys.executable, '-m', 'ziglang', 'cc', '-std=gnu99', '-O2', '-g', '-Wall', '-Werror',
              '-Wno-int-to-pointer-cast', '-Wno-pointer-to-int-cast', '-Wno-unused-function',
              '-fno-strict-aliasing', '-DRB_VERIFY', '-I', str(tmp), '-o', str(exe), str(HERE / 'rb_test.c')] + \
            ['-D' + d for d in slippi_offsets.defines(slippi_version.next_release())] + \
            [f'-D{n}={slippi_offsets.constants(slippi_version.next_release())[n]}' for n in ('ODB_SIZE', 'RXB_SIZE')]
        r = subprocess.run(cc, capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stdout + r.stderr)
        if os.environ.get('RB_PART'):
            sys.exit(subprocess.run([str(exe), *sys.argv[1:]]).returncode)
        began, failed, runs = time.time(), [], {}
        for part in PARTS:
            out = open(tmp / part, 'w+')
            runs[part] = out, subprocess.Popen([str(exe), *sys.argv[1:]], env={**os.environ, 'RB_PART': part}, stdout=out,
                                               stderr=subprocess.STDOUT)
        while runs:
            for part in [p for p in runs if runs[p][1].poll() is not None]:
                out, process = runs.pop(part)
                out.seek(0)
                print(f'== {part}, {time.time() - began:.0f} s\n{out.read()}', end='', flush=True)
                out.close()
                if process.returncode:
                    failed.append(part)
            time.sleep(0.2)
        sys.exit(f"FAILED: {', '.join(failed)}" if failed else 0)


if __name__ == '__main__':
    main()

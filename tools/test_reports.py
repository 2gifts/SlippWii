"""Tests the loader's problem reports on this PC (Nintendont/loader/source/reports/rep_core.c).

    python tools/test_reports.py [--cc gcc] [--live] [-v]

The C the Wii runs is built as a PC program (Nintendont/loader/tests/reports/) with BearSSL
(tools/build_bearssl.py --host builds it if it is not there), and what it makes is read by the inbox's own
code (tools/report_inbox/functions/api/report.js; needs node). --live sends one report, marked TEST2, to the
real inbox, once with this PC's clock and once with one six years off: delete them with
tools/report_inbox/inbox.py.
"""
import argparse
import email.utils
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'Nintendont/loader/source'
BEAR = ROOT / 'build/bearssl/host/libbearssl.a'
INBOX = ROOT / 'tools/report_inbox/functions/api/report.js'
failures = checks = 0
verbose = False


def check(name, ok, detail=''):
    global failures, checks
    checks += 1
    failures += not ok
    if verbose or not ok:
        print(f'{"ok  " if ok else "FAIL"} {name}{"" if ok else ": " + str(detail)[:1500]}')


def build(cc, d):
    if not BEAR.exists():
        subprocess.run([sys.executable, str(ROOT / 'tools/build_bearssl.py'), '--host', '--cc', cc], check=True)
    exe = d / ('rep_test.exe' if os.name == 'nt' else 'rep_test')
    cmd = [*cc.split(), '-std=gnu99', '-O1', '-g', '-Wall', '-Wextra', '-Wno-deprecated-declarations', '-fsanitize=undefined',
           '-I', str(SRC / 'reports'), '-I', str(SRC / 'luckystats'), '-I', str(SRC / 'update'),
           '-I', str(ROOT / 'build/bearssl-src/bearssl-0.6/inc'), str(SRC / 'reports/rep_core.c'), str(SRC / 'luckystats/ls_http.c'),
           str(ROOT / 'Nintendont/loader/tests/reports/rep_test.c'), str(BEAR), '-o', str(exe)]
    if os.name == 'nt':
        cmd.append('-lws2_32')
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'the test program did not build:\n{r.stdout}{r.stderr}')
    return exe


def parsed(path):
    """The body as the inbox reads it: {code, version, how, files: [{name, text}], verdict}, or None."""
    js = (f"import {{ readFileSync }} from 'fs'; import {{ parse, MAX_BODY }} from {json.dumps(INBOX.as_uri())};"
          f"const b = readFileSync({json.dumps(str(path))}); console.log(JSON.stringify(b.length > MAX_BODY ? null : parse(b)));")
    r = subprocess.run(['node', '--no-warnings', '--input-type=module', '-e', js], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr)
    return json.loads(r.stdout)


def main():
    global verbose
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--cc', default=os.environ.get('CC', 'gcc'))
    ap.add_argument('--live', action='store_true')
    ap.add_argument('-v', action='store_true')
    args = ap.parse_args()
    verbose = args.v
    d = Path(tempfile.mkdtemp(prefix='reports-'))
    try:
        exe = build(args.cc, d)
        tests(exe, d, args.live)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print(f'{checks} checks, {failures} failures')
    sys.exit(failures > 0)


def tests(exe, d, live):
    def run(*a):
        r = subprocess.run([str(exe), *(str(x).replace('\\', '/') for x in a)], capture_output=True, text=True)
        assert r.returncode == 0, (a, r.returncode, r.stderr)
        return r.stdout.splitlines()

    def file(name, data):
        p = d / name
        p.write_bytes(data if isinstance(data, bytes) else data.encode('latin-1'))
        return p

    # ---- which reports ----
    index = file('index', 'cut short: crash: x\n3 crash-3.txt crash: old\n4 lost-4.txt lost: peer\n5 desync-5.txt desync: frame 9\n'
                 '5 desync-5.txt lost: after it\n6 log-6.txt connect: failed\n7 ../../x-1.txt crash: no\n7 crash-9.txt crash: no\n'
                 '8 hang-8.txt hang: 5 s\n11 crash-3.txt crash: the name again\n12 freeze-4.txt freeze: x\n13 crash-5.txt crash: cut')
    check('problems, newest first', run('list', index, 0, 1, 9) == ['12 freeze-4.txt', '11 crash-3.txt', '8 hang-8.txt', '5 desync-5.txt'],
          run('list', index, 0, 1, 9))
    check('at most so many', run('list', index, 0, 1, 2) == ['12 freeze-4.txt', '11 crash-3.txt'], run('list', index, 0, 1, 2))
    check('only the new ones', run('list', index, 11, 1, 9) == ['12 freeze-4.txt'])
    check('none is new', run('list', index, 12, 1, 9) == [])
    check('all kinds', run('list', index, 0, 0, 9) == ['12 freeze-4.txt', '11 crash-3.txt', '8 hang-8.txt', '6 log-6.txt', '5 desync-5.txt',
                                                      '4 lost-4.txt'], run('list', index, 0, 0, 9))
    index = file('lost', "1 lost-1.txt lost: the opponent left in the middle of the game, frame 900\n"
                 "2 lost-2.txt lost: the connection ended after 7012 ms without an opponent's input, frame 900\n"
                 '3 dropped-3.txt dropped: x\n4 never-started-4.txt never-started: x\n5 connect-5.txt connect: x\n6 disc-6.txt disc: x\n')
    check('lost connections, not an opponent who quit', run('list', index, 0, 1, 9) ==
          ['4 never-started-4.txt', '3 dropped-3.txt', '2 lost-2.txt'], run('list', index, 0, 1, 9))
    check('an empty index', run('list', file('e', ''), 0, 1, 9) == [])
    check('newest.txt', run('newest', file('n', 'The newest file in this folder is log-7.txt (number 15).\r\nTo report\r\n')) == ['15 log-7.txt'])
    check('newest.txt, not one', run('newest', file('n', 'The newest file in this folder is a.txt (number 15).')) == ['none'])

    # ---- the state ----
    check('the state', run('state', file('s', 'code=K7Q4M\nseen=12\n')) == ['code=K7Q4M', 'seen=12'])
    check('a computer saved it', run('state', file('s', 'code=K7Q4M\r\nseen=12\r\n')) == ['code=K7Q4M', 'seen=12'])
    for bad in ('', 'code=K7Q', 'code=K7Q4O\nseen=1\n', 'code=K7Q4M\n', 'x'):
        check(f'no state {bad!r}', run('state', file('s', bad)) == ['none'])
    codes = [run('code', random.Random(i).randbytes(32).hex())[0] for i in range(60)]
    check('codes are the inbox\'s', all(re.fullmatch('[2-9A-HJKMNP-TV-Z]{5}', c) for c in codes) and len(set(codes)) == 60, codes)

    # ---- the time ----
    rnd = random.Random(4)
    for t in (1798520400, 1835481599, 1835481600, 1835567999, 1893456000, 1967241599, *(rnd.randrange(1767225600, 4070908799) for _ in range(20))):
        head = f'HTTP/1.1 301 Moved\r\nX: a\r\ndate: {email.utils.formatdate(t, usegmt=True)}\r\nServer: x\r\n\r\n'
        check(f'the date {t}', run('date', file('h', head)) == [str(t)], run('date', file('h', head)))
    for head in ('', 'HTTP/1.1 200 OK\r\n\r\n', 'Date: soon\r\n', 'Date: Tue, 29 Foo 2026 05:00:00 GMT\r\n', 'Date: Tue, 29 Dec 1999 05:00:00 GMT\r\n'):
        check(f'no date {head!r}', run('date', file('h', head)) == ['0'])

    # ---- the body, as the inbox reads it ----
    def report(kind, n, size, extra=b''):
        head = f'SlippWii {kind} report, number {n} on this card\nVERDICT {kind}: something\n'.encode()
        rest = b''.join(b'%6d.000 a line of the log %s\n' % (i, extra) for i in range(size // 20 + 2))
        return file(f'{kind}-{(n - 1) % 8 + 1}.txt', (head + rest)[:size])
    out = d / 'body'
    small, big = report('crash', 11, 3000, b'\xff\x80\x00\x1b'), report('desync', 5, 900000)
    log = file('log-7.txt', b'SlippWii diagnostic log, number 15 on this card\nhello\n')
    idx = file('reports.txt', '11 crash-3.txt crash: x\n' * 900)
    said = run('body', out, 'K7Q4M', '1.10.0-beta.3', 0, 60000, f'11:{small}', f'5:{big}', f'15:{log}', f'0:{idx}')
    r = parsed(out)
    check('the inbox takes it', said == ['added 4'] and r and [f['name'] for f in r['files']] ==
          ['crash-3.txt', 'desync-5.txt', 'log-7.txt', 'reports.txt'], (said, r and [f['name'] for f in r['files']]))
    check('its first line', r and (r['code'], r['version'], r['how'], r['verdict']) == ('K7Q4M', '1.10.0-beta.3', 'auto', 'crash: something'), r)
    if r:
        texts = [f['text'].encode() for f in r['files']]
        clean = bytes(b if b in (9, 10, 13) or 32 <= b <= 126 else 63 for b in small.read_bytes())
        check('a small file is whole, in plain ASCII', texts[0] == clean)
        whole = big.read_bytes()
        m = re.fullmatch(rb'(.*)\n\(\.\.\. (\d+) bytes left out \.\.\.\)\n(.*)', texts[1], re.S)
        check('a big one: its start and its end', m and whole.startswith(m[1]) and whole.endswith(m[3]) and
              len(m[1]) + len(m[3]) + int(m[2]) == len(whole) and 55000 < len(texts[1]) <= 60000, len(texts[1]))
        check('the index: its end', idx.read_bytes().endswith(texts[3]) or len(texts[3]) == len(idx.read_bytes()))
    said = run('body', out, 'K7Q4M', '1.10.0', 1, 240 * 1024, *[f'5:{big}'] * 3, f'11:{small}')
    r = parsed(out)
    check('full: never over the limit', out.stat().st_size <= 240 * 1024 and r and r['how'] == 'asked' and len(r['files']) == int(said[0][6:]), said)
    for name, arg in (('another report by now', f'3:{small}'), ('not a report', f'0:{file("crash-1.txt", "hello" * 500)}'),
                      ('empty', f'0:{file("crash-2.txt", "")}')):
        check(f'left out: {name}', run('body', out, 'K7Q4M', '1.10.0', 0, 60000, arg) == ['added 0'])
    check('nothing in it is not a report', parsed(out) is None)

    if live:
        run('body', out, 'TEST2', '1.10.0-beta.3', 1, 60000, f'11:{small}', f'5:{big}')
        check('live', run('send', out, int(time.time())) == ['0 200'], run('send', out, int(time.time())))
        for t in (int(time.time()) + 6 * 31536000, 946684800):
            got = run('send', out, t)
            check(f'live, the clock at {time.gmtime(t)[0]}', got == ['0 200'], got)


if __name__ == '__main__':
    main()

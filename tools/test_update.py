"""Tests the updater's core on this PC (Nintendont/loader/source/update/: the manifest and its signature,
the HTTPS client, the zip, the files' way onto the card).

    python tools/test_update.py [--cc "python -m ziglang cc"] [--live] [-v]

The same C the Wii runs is built as a PC program (Nintendont/loader/tests/update/) with BearSSL
(tools/build_bearssl.py --host builds it if it is not there). A web server on this PC plays GitHub:
redirects, chunked answers, broken downloads. A folder plays the SD card, with writes and renames
made to fail on demand. The signing key is made for the run and thrown away.

--live also downloads SlippWii 1.4.0's zip from GitHub over TLS and checks its SHA-256, and reads
GitHub's list of releases (needs the internet).
"""
import argparse
import hashlib
import http.server
import io
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import sign_update  # noqa: E402

SRC = ROOT / 'Nintendont/loader/source/update'
TESTS = ROOT / 'Nintendont/loader/tests/update'
BEAR = ROOT / 'build/bearssl'
OUT = ROOT / 'build/update-test'
LIVE_ZIP = 'https://github.com/2gifts/SlippWii/releases/download/v1.4.0/SlippWii-v1.4.0.zip'
LIVE_LIST = 'https://api.github.com/repos/2gifts/SlippWii/releases?per_page=30'
LIVE_SHA = '0a1df02af94873a6fb36eaf2702e646fb8640e13e14c7cc3fe0d45aa4f0ec7c8'

failures = 0
verbose = False


def check(name, ok, detail=''):
    global failures
    if not ok:
        failures += 1
    if verbose or not ok:
        print(f'{"ok  " if ok else "FAIL"} {name}{"" if ok else ": " + str(detail)[:300]}')


def build(cc):
    lib = BEAR / 'host/libbearssl.a'
    if not lib.exists():
        subprocess.run([sys.executable, str(ROOT / 'tools/build_bearssl.py'), '--host', '--cc', cc], check=True)
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / ('upd_test.exe' if os.name == 'nt' else 'upd_test')
    cmd = [*cc.split(), '-O1', '-Wall', '-I', str(SRC), '-I', str(TESTS), '-I', str(ROOT / 'build/bearssl-src/bearssl-0.6/inc'),
           *(str(SRC / f) for f in ('upd_core.c', 'upd_http.c', 'upd_streams.c', 'puff.c')), str(TESTS / 'upd_host.c'), str(TESTS / 'upd_test.c'),
           str(lib), *(['-lws2_32'] if os.name == 'nt' else []), '-o', str(exe)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'the test program did not build:\n{r.stdout}{r.stderr}')
    return exe


def run(exe, *args, env=None):
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, env={**os.environ, **(env or {})}, timeout=120)
    return r.stdout.strip()


def release_zip(seed, extra=()):
    """A zip laid out as a release's (tools/make_release.py), its files' contents by `seed`."""
    rnd = random.Random(seed)
    files = {
        'apps/SlippWii/boot.dol': rnd.randbytes(300_000) + bytes(100_000) + b'boot' * 20_000,
        'apps/SlippWii/meta.xml': f'<app><version>{seed}</version></app>'.encode(),
        'apps/SlippWii/icon.png': rnd.randbytes(4000),
        'slippwii/netplay.gct': rnd.randbytes(57_000),
        'slippwii/files/MxDb.dat': rnd.randbytes(20_000) + bytes(30_000),
        'slippwii/patches/MnMaAll.usd.diff': rnd.randbytes(9000),
        'slippwii/patches/manifest.txt': f'# SlippWii {seed}\ncopy netplay.gct 57000 00000000\n'.encode(),
        'slippwii/copy-account.ps1': b'Write-Host "account"\r\n' * 40,
        'slippwii/PUT user.json HERE.txt': b'put it here\r\n',
        'slippwii/NOTICE.txt': b'notice\r\n',
        'slippwii/LICENSE.txt': b'GPL\r\n' * 3000,
        'Copy my Slippi account to SD.bat': b'@echo off\r\n',
        'SlippWii README.txt': f'SlippWii {seed}\r\n'.encode(),
        'slippwii/files/empty.dat': b'',
        **dict(extra),
    }
    packed = io.BytesIO()
    with zipfile.ZipFile(packed, 'w', zipfile.ZIP_DEFLATED) as z:
        for i, (name, data) in enumerate(files.items()):
            z.writestr(zipfile.ZipInfo(name), data, zipfile.ZIP_STORED if i == 2 else zipfile.ZIP_DEFLATED)
    return packed.getvalue(), files


def tree(root):
    return {str(p.relative_to(root)).replace('\\', '/'): p.read_bytes() for p in sorted(Path(root).rglob('*')) if p.is_file()}


class Server:
    """GitHub's part: files by path, with the ways an answer can come."""

    def __init__(self):
        self.files = {}
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def log_message(self, *a):
                pass

            def do_GET(self):
                outer.seen.append((self.path, self.headers.get('User-Agent', ''), self.headers.get('Host', '')))
                kind, _, rest = self.path.lstrip('/').partition('/')
                body = outer.files.get(rest)
                if kind == 'to' and rest:  # a redirect, relative
                    return self.answer(302, b'', {'Location': '/' + rest})
                if kind == 'abs' and rest:  # a redirect, absolute, with headers to fill a head
                    return self.answer(301, b'moved', {'Location': f'{outer.url}/{rest}', 'X-Long': 'x' * 6000})
                if kind == 'loop':
                    return self.answer(302, b'', {'Location': self.path})
                if body is None:
                    return self.answer(404, b'Not Found')
                if kind == 'plain':
                    return self.answer(200, body)
                if kind == 'chunked':
                    self.send_response(200)
                    self.send_header('Transfer-Encoding', 'chunked')
                    self.send_header('Connection', 'close')
                    self.end_headers()
                    rnd, at = random.Random(len(body)), 0
                    while at < len(body):
                        n = rnd.choice((1, 7, 300, 4096, 70_000))
                        piece = body[at:at + n]
                        ext = b';name=value' if rnd.random() < 0.3 else b''
                        self.wfile.write(f'{len(piece):X}'.encode() + ext + b'\r\n' + piece + b'\r\n')
                        at += n
                    self.wfile.write(b'0\r\n\r\n')
                    return
                if kind == 'nolength':
                    self.send_response(200)
                    self.send_header('Connection', 'close')
                    self.end_headers()
                    self.wfile.write(body)
                    self.close_connection = True
                    return
                if kind in ('flaky', 'noranges', 'dead', 'busy'):
                    # flaky: the first answer breaks off half way, the next ones take a Range; noranges: the
                    # same, but the whole file each time; dead: every answer breaks off; busy: 503 twice
                    n = outer.count[self.path] = outer.count.get(self.path, 0) + 1
                    rng = self.headers.get('Range', '')
                    outer.ranges.append(rng)
                    if kind == 'busy' and n <= 2:
                        return self.answer(503, b'Service Unavailable')
                    if kind == 'dead' or (kind in ('flaky', 'noranges') and n == 1):
                        self.send_response(200)
                        self.send_header('Content-Length', str(len(body)))
                        self.send_header('Connection', 'close')
                        self.end_headers()
                        self.wfile.write(body[:len(body) // 2 + n * 1000])
                        self.close_connection = True
                        return
                    if kind == 'flaky' and rng.startswith('bytes=') and rng.endswith('-'):
                        start = int(rng[6:-1])
                        return self.answer(206, body[start:], {'Content-Range': f'bytes {start}-{len(body) - 1}/{len(body)}'})
                    return self.answer(200, body)
                if kind == 'cut':  # says the whole length, sends half
                    self.send_response(200)
                    self.send_header('Content-Length', str(len(body)))
                    self.send_header('Connection', 'close')
                    self.end_headers()
                    self.wfile.write(body[:len(body) // 2])
                    self.close_connection = True
                    return
                return self.answer(404, b'Not Found')

            def answer(self, status, body, headers=None):
                self.send_response(status)
                for k, v in (headers or {}).items():
                    self.send_header(k, v)
                self.send_header('Content-Length', str(len(body)))
                self.send_header('Connection', 'close')
                self.end_headers()
                self.wfile.write(body)
                self.close_connection = True

        self.seen = []
        self.count, self.ranges = {}, []
        self.httpd = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.httpd.handle_error = lambda *a: None  # (a client that hangs up early is part of the tests)
        self.url = f'http://127.0.0.1:{self.httpd.server_address[1]}'
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()


def main():
    global verbose
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--cc', default=os.environ.get('CC', 'gcc'))
    ap.add_argument('--live', action='store_true', help="also download 1.4.0's zip from GitHub")
    ap.add_argument('-v', action='store_true')
    args = ap.parse_args()
    verbose = args.v
    exe = build(args.cc)
    work = Path(tempfile.mkdtemp(prefix='slippwii-update-test-'))
    try:
        tests(exe, work, args)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print(f'RESULT: {"all passed" if not failures else f"{failures} FAILED"}')
    sys.exit(1 if failures else 0)


def releases_json(*releases):
    """GitHub's list, as api.github.com has it: (tag, has update.txt[, pre-release[, notes]]) each."""
    out = []
    for tag, manifest, *more in releases:
        names = [f'SlippWii-{tag}.zip'] + (['update.txt'] if manifest else [])
        out.append({
            'url': 'https://api.github.com/x', 'author': {'login': '2gifts', 'name': 'update.txt', 'tag_name': 'v8.8.8'},
            'tag_name': tag, 'name': f'SlippWii {tag}', 'draft': False, 'prerelease': more[0] if more else '-' in tag,
            'assets': [{'id': 1, 'name': n, 'label': None, 'uploader': {'login': 'x', 'name': 'update.txt'}, 'size': 2.5e6} for n in names],
            'body': more[1] if len(more) > 1 else 'notes'})
    return json.dumps(out, indent=2).encode()


def streams(exe, work, srv, key, pub, zip1):
    """The update streams (upd_streams.c)."""
    for version, want in (('1.10.0', 'stable'), ('1.10.0-beta.4', 'beta'), ('2.0.0-rewrite.12', 'rewrite'), ('2.0.0-rc2.1', 'rc2'),
                          ('1.10', 'none'), ('1.10.0-beta', 'none'), ('1.10.0-beta.', 'none'), ('1.10.0-beta.4x', 'none'),
                          ('1.10.0-Beta.4', 'none'), ('1.10.0-4.1', 'none'), ('1.10.0-stable.1', 'none'), ('1.10.0-.1', 'none'),
                          ('1.10.0-abcdefghijkl.1', 'abcdefghijkl'), ('1.10.0-abcdefghijklm.1', 'none'), ('', 'none'),
                          ('1.10.0-../x.1', 'none'), ('1.10.0.1', 'none'), ('v1.10.0', 'none')):
        got = run(exe, 'stream', version)
        check(f'the stream of {version!r}', got == want, got)

    # ---- the settings on the card ----
    def settings(text, installed='1.9.0', nexts=0):
        path = work / 'streams.txt'
        path.unlink(missing_ok=True)
        if text is not None:
            path.write_bytes(text)
        return run(exe, 'streams', path, installed, nexts)

    fresh = '[selected=stable stream=stable stream=beta ]'
    three = b'selected=rewrite\nstream=stable\nstream=beta\nstream=rewrite\n'
    for name, got, want in (
            ('no file: stable and beta, on stable', settings(None), f'0 {fresh}'),
            ('no file, a beta installed: on beta', settings(None, '1.10.0-beta.5'), '0 [selected=beta stream=stable stream=beta ]'),
            ('no file, another stream installed: on it', settings(None, '2.0.0-rewrite.1'),
             '0 [selected=rewrite stream=stable stream=beta stream=rewrite ]'),
            ('no file, an odd version: on stable', settings(None, 'test'), f'0 {fresh}'),
            ('a file is kept as it is', settings(three), '1 [selected=rewrite stream=stable stream=beta stream=rewrite ]'),
            ('... whatever is installed', settings(b'selected=stable\nstream=stable\nstream=beta\n', '1.10.0-beta.5'), f'1 {fresh}'),
            ('... with a PC editor\'s line ends', settings(three.replace(b'\n', b'\r\n')),
             '1 [selected=rewrite stream=stable stream=beta stream=rewrite ]'),
            ('stable is always there', settings(b'selected=beta\nstream=beta\n'), '1 [selected=beta stream=stable stream=beta ]'),
            ('a selection that is not in the list: as with no file', settings(b'selected=gone\nstream=stable\n'), f'0 {fresh}'),
            ('damaged: as with no file', settings(bytes(range(1, 256))), f'0 {fresh}'),
            ('cut off: as with no file', settings(three[:12]), f'0 {fresh}'),
            ('names that are none are left out', settings(b'selected=beta\nstream=beta\nstream=../x\nstream=\nfoo\nstream=' + b'a' * 99),
             '1 [selected=beta stream=stable stream=beta ]'),
            ('the next stream', settings(three, nexts=1), '1 [selected=stable stream=stable stream=beta stream=rewrite ]'),
            ('... and round', settings(three, nexts=3), '1 [selected=rewrite stream=stable stream=beta stream=rewrite ]'),
            ('more streams than fit', settings(b'selected=beta\nstream=beta\n' + b''.join(b'stream=abcdefghijk%c\n' % (97 + i) for i in range(9))),
             '1 [selected=beta stream=stable stream=beta ' + ''.join(f'stream=abcdefghijk{chr(97 + i)} ' for i in range(6)) + ']')):
        check(f'streams: {name}', got == want, got)

    # ---- GitHub's list ----
    def releases(data, selected='beta'):
        (work / 'list.json').write_bytes(data)
        return run(exe, 'releases', work / 'list.json', selected)

    both = '[selected=beta stream=stable stream=beta ]'
    trap = 'quoted: "tag_name": "v9.9.9", \\ "assets": [{"name": "update.txt"}] }]'
    for name, got, want in (
            ('a beta over an older stable', releases(releases_json(('v1.10.0-beta.4', 1), ('v1.9.1', 1))),
             f'1.10.0-beta.4/beta/1 1.9.1/stable/1 best=1.10.0-beta.4 missed= fresh= {both}'),
            ('a stable over its own betas', releases(releases_json(('v1.10.0', 1), ('v1.10.0-beta.4', 1))),
             f'1.10.0/stable/1 1.10.0-beta.4/beta/1 best=1.10.0 missed= fresh= {both}'),
            ('by number, not by place', releases(releases_json(('v1.9.2', 1), ('v1.10.0-beta.9', 1), ('v1.10.0-beta.10', 1))),
             f'1.9.2/stable/1 1.10.0-beta.9/beta/1 1.10.0-beta.10/beta/1 best=1.10.0-beta.10 missed= fresh= {both}'),
            ('a beta with no update.txt', releases(releases_json(('v1.10.0-beta.5', 0), ('v1.10.0-beta.4', 1), ('v1.9.1', 1))),
             f'1.10.0-beta.5/beta/0 1.10.0-beta.4/beta/1 1.9.1/stable/1 best=1.10.0-beta.4 missed=1.10.0-beta.5 fresh= {both}'),
            ('... an old one is not missed', releases(releases_json(('v1.10.0', 1), ('v1.10.0-beta.5', 0))),
             f'1.10.0/stable/1 1.10.0-beta.5/beta/0 best=1.10.0 missed= fresh= {both}'),
            ('a new stream: in the settings, not offered on beta', releases(releases_json(('v2.0.0-rewrite.1', 1), ('v1.10.0-beta.5', 1))),
             '2.0.0-rewrite.1/rewrite/1 1.10.0-beta.5/beta/1 best=1.10.0-beta.5 missed= fresh=rewrite '
             '[selected=beta stream=stable stream=beta stream=rewrite ]'),
            ('the selected stream stays with no release', releases(releases_json(('v1.10.0', 1)), 'rewrite'),
             '1.10.0/stable/1 best=1.10.0 missed= fresh=rewrite [selected=rewrite stream=stable stream=beta stream=rewrite ]'),
            ('tags that are no version, and a plain pre-release', releases(releases_json(
                ('nightly', 1), ('v0.1.0', 1, True), ('v3.0.0-Odd.1', 1), ('v1.9.1', 1), ('v' + '1' * 60, 1), ('v1.0.0-b\u00e9.1', 1))),
             f'1.9.1/stable/1 best=1.9.1 missed= fresh= {both}'),
            ('notes that look like the list', releases(releases_json(('v1.9.1', 0, False, trap), ('v1.9.0', 1, False, trap))),
             f'1.9.1/stable/0 1.9.0/stable/1 best=1.9.0 missed=1.9.1 fresh= {both}'),
            ('no releases', releases(b'[]'), f'best= missed= fresh= {both}'),
            ('an error in its place', releases(b'{"message": "Not Found"}'), 'error -1'),
            ('nothing', releases(b''), 'error -1'),
            ('nested without end', releases(b'[{"a":' + b'[' * 100_000), 'error -1')):
        check(f'releases: {name}', got == want, got)
    whole = releases_json(('v1.10.0-beta.4', 1), ('v1.9.1', 1, False, trap))
    cut = [n for n in range(0, len(whole), 7) if releases(whole[:n]) != 'error -1']
    check('releases: cut off anywhere, an error', not cut, cut)

    # ---- what is offered ----
    for installed, version, selected, by_hand, want in (
            ('1.9.1', '1.10.0-beta.4', 'beta', 1, 'newer'), ('1.9.1', '1.10.0-beta.4', 'beta', 0, 'newer'),
            ('1.10.0-beta.4', '1.10.0', 'beta', 0, 'newer'), ('1.10.0-beta.4', '1.10.0-beta.4', 'beta', 1, 'none'),
            ('1.10.0-beta.5', '1.10.0-beta.4', 'beta', 1, 'none'),  # its own stream: never back
            ('1.10.0-beta.4', '1.9.1', 'stable', 1, 'older'), ('1.10.0-beta.4', '1.9.1', 'stable', 0, 'none'),
            ('2.0.0-rewrite.1', '1.11.0-beta.2', 'beta', 1, 'older'), ('2.0.0-rewrite.1', '1.11.0-beta.2', 'beta', 0, 'none'),
            # the same X.Y.Z on two streams: the chosen one's, whatever the two N are
            ('2.0.0-rewrite.3', '2.0.0-beta.3', 'beta', 1, 'newer'), ('2.0.0-rewrite.3', '2.0.0-beta.3', 'beta', 0, 'newer'),
            ('2.0.0-rewrite.5', '2.0.0-beta.2', 'beta', 0, 'newer'), ('2.0.0-beta.2', '2.0.0-rewrite.5', 'rewrite', 0, 'newer'),
            ('2.0.0-beta.5', '2.0.0-rewrite.2', 'rewrite', 0, 'newer'), ('2.0.0', '2.0.0-rewrite.2', 'rewrite', 1, 'none'),
            ('2.0.1-beta.1', '2.0.0-rewrite.2', 'rewrite', 0, 'none'), ('2.0.1-beta.1', '2.0.0-rewrite.2', 'rewrite', 1, 'older'),
            ('1.11.0', '1.10.0', 'stable', 1, 'none'), ('1.11.0', '1.10.0', 'beta', 1, 'none'), ('test', '1.0.0', 'stable', 0, 'newer')):
        got = run(exe, 'offer', installed, version, selected, by_hand)
        check(f'offer: {installed} on {selected}, {version}, by hand {by_hand}', got == want, got)

    # ---- the whole look, from a server ----
    def put(version, says=None):
        srv.files[f'dl/v{version}/update.txt'] = sign_update.manifest(key, says or version, zip1)

    put('1.10.0-beta.4')
    put('1.10.0-beta.3', says='1.10.0-beta.9')
    srv.files['latest.txt'] = sign_update.manifest(key, '1.9.1', zip1)
    srv.files['list'] = releases_json(('v2.0.0-rewrite.1', 0), ('v1.10.0-beta.5', 0), ('v1.10.0-beta.4', 1), ('v1.9.1', 1))
    srv.files['wrong'] = releases_json(('v1.10.0-beta.3', 1))
    srv.files['bad'] = b'<html>'
    srv.files['latest-beta.txt'] = sign_update.manifest(key, '1.10.0-beta.4', zip1)
    # (the last stable release is further back than the list goes)
    srv.files['betas'] = releases_json(('v1.10.0-beta.5', 0), ('v1.10.0-beta.4', 1))
    srv.files['rewrites'] = releases_json(*((f'v2.0.0-rewrite.{n}', 1) for n in range(30, 0, -1)))
    srv.files['old'] = releases_json(('v1.9.0-beta.2', 0), ('v1.9.0-beta.1', 1))
    put('1.9.1')

    def look(selected, installed, by_hand=1, listed='plain/list', latest='to/plain/latest.txt'):
        srv.seen.clear()
        srv.count.clear()
        got = run(exe, 'look', listed if listed == '-' else f'{srv.url}/{listed}', f'{srv.url}/{latest}', f'{srv.url}/plain/dl/', pub,
                  selected, installed, by_hand)
        return got.splitlines()[-1], [p for p, *_ in srv.seen]

    for name, got, want, asked in (
            ('stable, by hand: from the latest release, and the new stream found', look('stable', '1.9.0'),
             'offer=1 version=1.9.1 zip=1 missed= fresh=rewrite changed=1', ['/plain/list', '/to/plain/latest.txt', '/plain/latest.txt']),
            ('stable, at a start: the list is not asked for', look('stable', '1.9.0', 0),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', ['/to/plain/latest.txt', '/plain/latest.txt']),
            ('stable, no list to be had: the update all the same', look('stable', '1.9.0', listed='plain/none'),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', None),
            ('stable, a server too busy for the list: asked once', look('stable', '1.9.0', listed='busy/list'),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', ['/busy/list', '/to/plain/latest.txt', '/plain/latest.txt']),
            ('stable, the list is a web page: the update all the same', look('stable', '1.9.0', listed='plain/bad'),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', None),
            ('stable, a signed beta in place of the latest: refused', look('stable', '1.9.1', 0, latest='plain/latest-beta.txt'),
             'error -1 [the latest release, 1.10.0-beta.4, is not a stable version] missed= fresh= changed=0', None),
            ('stable, by hand, the same: refused, and the new stream is still named', look('stable', '1.9.1', latest='plain/latest-beta.txt'),
             'error -1 [the latest release, 1.10.0-beta.4, is not a stable version] missed= fresh=rewrite changed=1', None),
            ('beta, no stable in the list, a beta in place of the latest: refused',
             look('beta', '1.9.1', 0, listed='plain/rewrites', latest='plain/latest-beta.txt'),
             'error -1 [the latest release, 1.10.0-beta.4, is not a stable version] missed= fresh= changed=0', None),
            ('beta: the beta, and the one it can\'t install', look('beta', '1.9.1', listed='chunked/list'),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh=rewrite changed=1',
             ['/chunked/list', '/plain/dl/v1.10.0-beta.4/update.txt']),
            ('beta, at a start: the same, the streams left as they are', look('beta', '1.9.1', 0),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh= changed=0', None),
            ('beta, up to date: no more is asked', look('beta', '1.10.0-beta.4', 0),
             'offer=0 version=1.10.0-beta.4 zip=0 missed=1.10.0-beta.5 fresh= changed=0', ['/plain/list']),
            ('beta, a server busy twice: tried again', look('beta', '1.9.1', 0, listed='busy/list'),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh= changed=0', None),
            ('beta, no list to be had: an error', look('beta', '1.9.1', listed='plain/none'),
             f'error 404 [127.0.0.1 answered 404] missed= fresh= changed=0', ['/plain/none']),
            ('beta, the list is a web page: an error', look('beta', '1.9.1', listed='plain/bad'),
             "error -1 [GitHub's list of releases cannot be read] missed= fresh= changed=0", None),
            ('beta, update information for another version: refused', look('beta', '1.9.1', 0, listed='plain/wrong'),
             "error -1 [1.10.0-beta.3's update information is for 1.10.0-beta.9] missed= fresh= changed=0", None),
            ('beta, only another stream in the list: the latest stable release', look('beta', '1.9.0', 0, listed='plain/rewrites'),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', ['/plain/rewrites', '/to/plain/latest.txt', '/plain/latest.txt']),
            ('... and up to date with it', look('beta', '1.9.1', 0, listed='plain/rewrites'),
             'offer=0 version=1.9.1 zip=1 missed= fresh= changed=0', None),
            ('... and from a newer beta, not an older version', look('beta', '1.10.0-beta.4', listed='plain/rewrites'),
             'offer=0 version=1.9.1 zip=1 missed= fresh=rewrite changed=1', None),
            ('beta, no stable in the list, the beta is newer: the beta', look('beta', '1.9.1', 0, listed='plain/betas'),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh= changed=0', None),
            ('beta, no stable in the list, stable is newer: stable', look('beta', '1.9.0-beta.1', 0, listed='plain/old'),
             'offer=1 version=1.9.1 zip=1 missed= fresh= changed=0', None),
            ('beta, no stable release anywhere: the beta', look('beta', '1.9.1', 0, listed='plain/betas', latest='plain/none'),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh= changed=0', None),
            ('beta, nothing anywhere: an error', look('beta', '1.9.1', 0, listed='plain/rewrites', latest='plain/none'),
             'error -1 [no recent release can be installed from here] missed= fresh= changed=0', None),
            ('from rewrite to beta, by hand: the older version', look('beta', '2.0.0-rewrite.1'),
             'offer=2 version=1.10.0-beta.4 zip=1 missed= fresh= changed=1', None),
            ('from rewrite to beta, at a start: nothing', look('beta', '2.0.0-rewrite.1', 0),
             'offer=0 version=1.10.0-beta.4 zip=0 missed= fresh= changed=0', None),
            ('from rewrite to a beta of the same X.Y.Z and a lower N, at a start: the beta', look('beta', '1.10.0-rewrite.9', 0),
             'offer=1 version=1.10.0-beta.4 zip=1 missed=1.10.0-beta.5 fresh= changed=0', None),
            ('from beta to stable, by hand: the older version', look('stable', '1.10.0-beta.4'),
             'offer=2 version=1.9.1 zip=1 missed= fresh=rewrite changed=1', None),
            ('from beta to stable, at a start: nothing', look('stable', '1.10.0-beta.4', 0),
             'offer=0 version=1.9.1 zip=1 missed= fresh= changed=0', None)):
        check(f'look: {name}', got[0] == want and (asked is None or got[1] == asked), got)
    got = look('beta', '1.9.1', 0, listed='plain/betas', latest='plain/bad')
    check('look: beta, no stable in the list, bad information for the latest: an error', got[0].startswith('error '), got)


def tests(exe, work, args):
    # ---- versions ----
    for a, b, want in (('1.4.0', '1.5.0', -1), ('1.5.0', '1.4.0', 1), ('1.5.0', '1.5.0', 0), ('1.10.0', '1.9.9', 1),
                       ('1.5.0-beta.2', '1.5.0', -1), ('1.5.0-beta.2', '1.5.0-beta.10', -1), ('1.5.0', '1.5.0-beta.3', 1),
                       ('2.0.0', '1.99.99', 1), ('2.0.0-rc2.1', '2.0.0-rc2.3', -1), ('2.0.0-beta.3', '2.0.0-rewrite.3', 0), ('1.4.0', '1.4.1', -1), ('1.5.0-beta.1', '1.4.0', 1)):
        check(f'version {a} against {b}', run(exe, 'version', a, b) == str(want))

    # ---- Auto Update: when a start looks (upd_check_due) ----
    day, noon = 86400, 9000 * 86400 + 12 * 3600
    for every, now, last, want in ((0, noon, 0, 0), (5, noon, 0, 0), (1, noon, noon, 1), (2, noon, 0, 1), (3, noon, 0, 1),
                                   (2, noon + 3600, noon, 0), (2, noon + 12 * 3600, noon, 1), (2, noon + 11 * 3600, noon, 0),
                                   (2, noon - 3600, noon, 1), (3, noon + 6 * day, noon, 0), (3, noon + 7 * day, noon, 1),
                                   (4, noon + 29 * day, noon, 0), (4, noon + 30 * day, noon, 1), (4, noon - day, noon, 1)):
        check(f'due: every {every}, now {now}, last {last}', run(exe, 'due', every, now, last) == str(want))

    # ---- what a release may put on the card ----
    _, layout = release_zip(1)
    for name in layout:
        check(f'allowed: {name}', run(exe, 'allowed', name) == '1')
    for name in ('slippwii/user.json', 'slippwii/config.ini', 'slippwii/logs/crash-1.txt', 'slippwii/ready.txt',
                 'slippwii/rumble.txt', 'slippwii_nincfg.bin', 'apps/SlippWii/../x', '../x.txt', '/x.txt', 'apps/Other/boot.dol',
                 'apps/SlippWii/sub/boot.dol', 'boot.elf', 'games/x.iso', 'slippwii/files/a/b', 'sd:/x.txt', 'a\\b.txt',
                 'saves/x.raw', 'slippwii/', 'apps/SlippWii-Rollback/boot.dol'):
        check(f'refused: {name}', run(exe, 'allowed', name) == '0')
    if (ROOT / 'tools/make_release.py').exists():
        import make_release
        if hasattr(make_release, 'update_allows'):
            names = list(layout) + ['slippwii/user.json', 'x/y.txt', 'boot.elf', 'slippwii/files/a/b', 'apps/SlippWii/boot.dol']
            check("make_release.py's rule is the loader's", all((run(exe, 'allowed', n) == '1') == make_release.update_allows(n) for n in names))

    # ---- the manifest ----
    key = sign_update.new_key(work / 'key.pem')
    other = sign_update.new_key(work / 'other.pem')
    pub, other_pub = sign_update.public_point(key).hex(), sign_update.public_point(other).hex()
    zip1, files1 = release_zip(1)
    good = sign_update.manifest(key, '1.5.0', zip1, ['Line one', 'Line two'])
    sha = hashlib.sha256(zip1).hexdigest()

    def manifest(text, k=pub, flags=0):
        (work / 'm.txt').write_bytes(text)
        return run(exe, 'manifest', work / 'm.txt', k, flags)

    got = manifest(good)
    check('a signed manifest is read', got == f'version=1.5.0 zip={sign_update.ZIP_URL.format(version="1.5.0")} size={len(zip1)} '
          f'sha256={sha} note=[Line one] note=[Line two]', got)
    check('signed by another key: refused', manifest(good, other_pub) == 'error -2')
    check('a changed version: refused', manifest(good.replace(b'version=1.5.0', b'version=1.5.1')) == 'error -2')
    check('a changed checksum: refused', manifest(good.replace(sha.encode(), ('0' * 64).encode())) == 'error -2')
    check('no signature: refused', manifest(good[:good.rfind(b'sig=')]) == 'error -1')
    check('a cut signature: refused', manifest(good[:-20] + b'\n') in ('error -1', 'error -2'))
    check('not a manifest: refused', manifest(b'<html>Not Found</html>\n') == 'error -1')
    check('empty: refused', manifest(b'') == 'error -1')
    elsewhere = sign_update.manifest(key, '1.5.0', zip1, url='https://example.com/SlippWii.zip')
    check('a signed manifest whose zip is elsewhere: refused', manifest(elsewhere) == 'error -3')
    check('... but read by a test build', manifest(elsewhere, flags=1).startswith('version=1.5.0 zip=https://example.com/'))
    body = good[:good.rfind(b'sig=')] + b'later=a key of a later version\n'
    later = body + b'sig=' + sign_update.sign(key, body).hex().encode() + b'\n'
    check('a key this version does not know is skipped', manifest(later).startswith('version=1.5.0 '), manifest(later))
    body = good[:good.rfind(b'sig=')].replace(b'\n', b'\r\n')
    check('CRLF line ends: refused', manifest(body + b'sig=' + sign_update.sign(key, body).hex().encode() + b'\r\n').startswith('error'))
    body = good[:good.rfind(b'sig=')].replace(f'size={len(zip1)}'.encode(), b'size=99999999')
    check('a zip of 99 MB: refused', manifest(body + b'sig=' + sign_update.sign(key, body).hex().encode() + b'\n') == 'error -1')

    # ---- downloads ----
    srv = Server()
    blob = random.Random(7).randbytes(400_000)
    srv.files.update({'blob': blob, 'small': b'hello', 'empty': b''})

    def get(path, max_size=1 << 20, flags=1):
        out = work / 'got.bin'
        if out.exists():
            out.unlink()
        line = run(exe, 'get', srv.url + path if path.startswith('/') else path, out, max_size, flags)
        return line, out.read_bytes() if out.exists() else b''

    for kind in ('plain', 'chunked', 'nolength'):
        line, data = get(f'/{kind}/blob')
        check(f'download, {kind}', line.startswith('status 200 bytes 400000') and data == blob, line)
    line, data = get('/to/abs/to/plain/blob')
    check('three redirects (relative, absolute with 6 KB of headers, relative)', line.startswith('status 200') and data == blob, line)
    line, data = get('/plain/empty')
    check('an empty file', line.startswith('status 200 bytes 0'), line)
    line, _ = get('/plain/nothing-here')
    check('404 is told as 404', line.startswith('status 404'), line)
    line, _ = get('/loop/x')
    check('a redirect loop ends', line.startswith('status -12'), line)
    line, _ = get('/plain/blob', max_size=1000)
    check('a file larger than the room: refused', line.startswith('status -13'), line)
    line, _ = get('/chunked/blob', max_size=1000)
    check('... in chunks too', line.startswith('status -13'), line)
    line, _ = get('/cut/blob')
    check('a download that breaks off', line.startswith('status -10'), line)
    line, _ = get('/plain/small', flags=0)
    check('plain http is refused outside tests', line.startswith('status -12'), line)
    line, _ = get('http://127.0.0.1:9/x')
    check('nobody answers', line.startswith('status -10'), line)
    check('the request names the client and the host', srv.seen[0][1] == 'SlippWii-test' and srv.seen[0][2] == srv.url[7:], srv.seen[0])

    # ---- onto the card ----
    def install(zip_bytes, root, env=None):
        (work / 'in.zip').write_bytes(zip_bytes)
        return run(exe, 'install', work / 'in.zip', root, env=env)

    card = work / 'card'
    card.mkdir()
    mine = {'slippwii/user.json': b'{"playKey": "not a real one"}', 'slippwii/config.ini': b'rollback=1\n',
            'slippwii/files/MnMaAll.usd': b'made on the Wii', 'slippwii_nincfg.bin': b'settings', 'games/melee.iso': b'disc'}
    for name, data in mine.items():
        (card / name).parent.mkdir(parents=True, exist_ok=True)
        (card / name).write_bytes(data)
    line = install(zip1, card)
    check('a first install', line == f'result 0 files {len(files1)} []' and tree(card) == {**mine, **files1}, line)
    zip2, files2 = release_zip(2)
    line = install(zip2, card)
    check("an update: the release's files replaced, the player's left alone, no temporary file left",
          line == f'result 0 files {len(files2)} []' and tree(card) == {**mine, **files2}, line)

    def verify(zip_bytes, root, command='verify'):
        (work / 'in.zip').write_bytes(zip_bytes)
        return run(exe, command, work / 'in.zip', root)

    check('read back after the install: every file', verify(zip2, card) == f'verified {len(files2)}', verify(zip2, card))
    # (releases 1 and 2 share the files whose contents do not go by the version: those still read right)
    same = sum(1 for n in files1 if files1[n] == files2[n])
    check('read back against another release: only the files they share', verify(zip1, card) == f'verified {same}', verify(zip1, card))
    (card / 'slippwii/netplay.gct').write_bytes(files2['slippwii/netplay.gct'][:-1] + b'\x00')
    check('one file changed on the card: seen', verify(zip2, card) == f'verified {len(files2) - 1}')
    (card / 'slippwii/netplay.gct').write_bytes(files2['slippwii/netplay.gct'])

    before = tree(card)
    zip3, files3 = release_zip(3)
    line = install(zip3, card, env={'UPD_FAIL_WRITE': '5'})
    check('the card refuses the fifth file: nothing changed', line.startswith('result -22') and tree(card) == before, line)
    line = install(zip3, card, env={'UPD_FAIL_RENAME': '4'})
    after = tree(card)
    check('the card fails while files are replaced: said so, and the app is still the old one',
          line.startswith('result -23') and after['apps/SlippWii/boot.dol'] == files2['apps/SlippWii/boot.dol'], line)
    line = install(zip3, card)
    check('... and the update run again completes', line == f'result 0 files {len(files3)} []' and tree(card) == {**mine, **files3}, line)

    before = tree(card)
    bad, _ = release_zip(4, extra={'slippwii/user.json': b'{}'})
    check('a zip with the account in it: refused whole', install(bad, card).startswith('result -21') and tree(card) == before)
    bad, _ = release_zip(4, extra={'apps/Other/boot.dol': b'x'})
    check('a zip with another app in it: refused whole', install(bad, card).startswith('result -21') and tree(card) == before)
    zip4, _ = release_zip(4)
    damaged = bytearray(zip4)
    damaged[5000] ^= 0x40
    check('a damaged zip: refused whole', install(bytes(damaged), card).startswith('result -20') and tree(card) == before)
    check('half a zip: refused whole', install(zip4[:len(zip4) // 2], card).startswith('result -20') and tree(card) == before)
    check('not a zip: refused whole', install(b'<html>' * 100, card).startswith('result -20') and tree(card) == before)

    scratch = work / 'scratch'
    scratch.mkdir()
    (scratch / 'slippwii').mkdir()
    (scratch / 'slippwii/user.json').write_bytes(b'kept')
    install(zip1, scratch)
    check("a test's files taken off again: none left, and nothing else gone",
          verify(zip1, scratch, 'remove') == 'verified 0' and tree(scratch) == {'slippwii/user.json': b'kept'})

    newest = sorted((ROOT / 'dist').glob('SlippWii-v*.zip'), key=lambda p: p.stat().st_mtime)
    if newest:
        real = work / 'real'
        real.mkdir()
        with zipfile.ZipFile(newest[-1]) as z:
            want = {n: z.read(n) for n in z.namelist()}
        line = install(newest[-1].read_bytes(), real)
        check(f'{newest[-1].name} itself installs, every byte as Python unpacks it',
              line == f'result 0 files {len(want)} []' and tree(real) == want, line)

    # ---- the whole of it ----
    card2 = work / 'card2'
    card2.mkdir()
    srv.files['release.zip'] = zip1
    srv.files['update.txt'] = sign_update.manifest(key, '1.5.0', zip1, ['A note'], url=f'{srv.url}/to/chunked/release.zip')

    def update(have, k=pub, name='update.txt'):
        return run(exe, 'update', f'{srv.url}/to/plain/{name}', k, card2, have, 1)

    line = update('1.5.0')
    check('the same version: up to date, nothing downloaded', line.endswith('up to date (1.5.0, the latest is 1.5.0)') and not tree(card2), line)
    check('a newer one installed: up to date', update('1.6.0-beta.1').endswith('up to date (1.6.0-beta.1, the latest is 1.5.0)'))
    line = update('1.4.0', other_pub)
    check('a manifest by another key: refused, nothing installed', 'check -2' in line and not tree(card2), line)
    srv.files['update-wrong.txt'] = sign_update.manifest(key, '1.5.0', zip2, url=f'{srv.url}/plain/release.zip')
    line = update('1.4.0', name='update-wrong.txt')
    # (since 1.8.0's resumed downloads, a size the manifest doesn't say is found by the SHA-256 check: -20)
    check('a zip of another size than the manifest says: refused, nothing installed', 'download -20' in line and not tree(card2), line)
    changed = bytearray(zip1)
    changed[len(changed) // 3] ^= 1
    srv.files['changed.zip'] = bytes(changed)
    srv.files['update-changed.txt'] = sign_update.manifest(key, '1.5.0', zip1, url=f'{srv.url}/plain/changed.zip')
    line = update('1.4.0', name='update-changed.txt')
    check('a zip with one bit changed on the way: refused, nothing installed', 'download -20' in line and not tree(card2), line)
    line = update('1.4.0', name='no-such.txt')
    check('no manifest on the server: said so', line.startswith('check 404'), line)
    line = update('1.4.0')
    check('an older version: the update is installed', line.endswith(f'installed 0 files {len(files1)} []') and tree(card2) == files1, line)

    # ---- a connection that breaks: tried again, going on where it broke off ----
    def update_from(kind, have='1.4.0'):
        for f in card2.iterdir():
            shutil.rmtree(f) if f.is_dir() else f.unlink()
        name = f'update-{kind}.txt'
        srv.files[name] = sign_update.manifest(key, '1.5.0', zip1, url=f'{srv.url}/to/{kind}/release.zip')
        srv.ranges.clear()
        return run(exe, 'update', f'{srv.url}/to/plain/{name}', pub, card2, have, 1)

    line = update_from('flaky')
    half = len(zip1) // 2 + 1000
    check('a download that breaks off once: tried again from where it broke off, installed',
          line.splitlines()[-1].endswith(f'installed 0 files {len(files1)} []') and 'retry 2 of 5' in line and
          srv.ranges == ['', f'bytes={half}-'] and tree(card2) == files1, (line, srv.ranges))
    line = update_from('noranges')
    check('... from a server that takes no ranges: the whole file again, installed',
          line.splitlines()[-1].endswith(f'installed 0 files {len(files1)} []') and tree(card2) == files1, line)
    line = update_from('busy')
    check('a server busy twice (503): tried again, installed',
          line.splitlines()[-1].endswith(f'installed 0 files {len(files1)} []') and line.count('retry') == 2, line)
    line = update_from('dead')
    check('a download that breaks off every time: 5 tries, then the error, nothing installed',
          line.splitlines()[-1].startswith('download -10') and 'retry 5 of 5' in line and 'retry 6' not in line and
          not tree(card2), line)
    srv.files['update-busy-check.txt'] = srv.files['update.txt']
    srv.count.clear()
    line = run(exe, 'update', f'{srv.url}/busy/update-busy-check.txt', pub, card2, '1.5.0', 1)
    check('the update information from a server busy twice: tried again', line.splitlines()[-1].endswith('up to date (1.5.0, the latest is 1.5.0)')
          and line.count('retry') == 2, line)

    streams(exe, work, srv, key, pub, zip1)

    # ---- the release key, and a release made with it ----
    import re
    point = bytes(int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})', (SRC / 'upd_key.h').read_text()))
    check('upd_key.h holds a public key', len(point) == 65 and point[0] == 4)
    real = sign_update.default_key()
    if real.exists():
        check("the release key on this PC is the one whose public half is in upd_key.h", sign_update.public_point(real) == point)
    for released in sorted((ROOT / 'dist').glob('update-v*.txt')):
        version = released.stem[len('update-v'):]
        got = manifest(released.read_bytes(), point.hex())
        zip_path = ROOT / f'dist/SlippWii-v{version}.zip'
        right = got.startswith(f'version={version} zip={sign_update.ZIP_URL.format(version=version)} ')
        if zip_path.exists():
            right = right and f'size={zip_path.stat().st_size} sha256={hashlib.sha256(zip_path.read_bytes()).hexdigest()}' in got
        check(f'dist/{released.name}: signed with the release key, for that version and its zip', right, got)

    if args.live:
        line, data = get(LIVE_ZIP, max_size=4 << 20, flags=0)
        check("GitHub, over TLS 1.2: 1.4.0's zip, as published", line.startswith('status 200') and hashlib.sha256(data).hexdigest() == LIVE_SHA, line)
        line, data = get(LIVE_LIST, max_size=1 << 20, flags=0)
        (work / 'list.json').write_bytes(data)
        got = run(exe, 'releases', work / 'list.json', 'beta')
        check("GitHub's list of releases, over TLS 1.2, read", line.startswith('status 200') and '/stable/1 ' in got and
              'stream=stable stream=beta' in got, (line, got))
        print(f'GitHub now: {len(data)} bytes, {got}')
    srv.httpd.shutdown()


if __name__ == '__main__':
    main()

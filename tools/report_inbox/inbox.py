"""The maintainer's side of the problem reports' inbox (docs/REPORTS.md): read them, delete them, switch it off.

    python tools/report_inbox/inbox.py list                    # newest last: id, bytes, version, how, verdict
    python tools/report_inbox/inbox.py get [CODE or ID ...]     # save them, a folder a report (no name: all not saved yet)
    python tools/report_inbox/inbox.py delete CODE or ID ...
    python tools/report_inbox/inbox.py off | on                 # take no more reports / take them again

Through Cloudflare's own tool (npx wrangler, signed in as the account that has the inbox). --dir, or
$SLIPPWII_INBOX: the folder, outside the repository, with the inbox's wrangler.toml. Reports are saved in
its "reports" folder. They are strangers' text: read them, run nothing in them.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path


def wrangler(d, *args):
    cmd = ['npx', '--yes', 'wrangler@4', 'kv', 'key', *args, '--binding', 'REPORTS', '--remote']
    env = dict(os.environ, WRANGLER_SEND_METRICS='false', WRANGLER_HIDE_BANNER='true', CI='1')
    for last in (0, 0, 0, 1):
        r = subprocess.run(cmd, cwd=d, env=env, capture_output=True, shell=os.name == 'nt')
        if r.returncode == 0:
            return r.stdout
        if last:
            sys.exit(r.stderr.decode('utf-8', 'replace')[-800:] or r.stdout.decode('utf-8', 'replace')[-800:])
        time.sleep(3)


def reports(d):
    out = wrangler(d, 'list', '--prefix', 'r/')
    return sorted(json.loads(out[out.index(b'['):]), key=lambda k: k['name'])


def named(keys, words):
    found = [k for k in keys if any(w == k['name'][2:] or w.upper() == k['name'].split('-')[1] for w in words)]
    if not found:
        sys.exit('no such report')
    return found


def save(d, key):
    name = key['name'][2:]
    if not re.fullmatch(r'[0-9TA-Z]+-[0-9A-Z]{5}-[0-9a-f]{6}', name):
        sys.exit(f'an odd name: {name!r}')
    to = d / 'reports' / name
    body = wrangler(d, 'get', key['name'])
    start = body.index(b'SLIPPWII-REPORT ')
    at = body.index(b'\n', start) + 1
    to.mkdir(parents=True, exist_ok=True)
    while at < len(body):
        end = body.index(b'\n', at)
        m = re.fullmatch(rb'=== ([a-z-]+(?:-[1-8])?\.txt) (\d+)', body[at:end])
        if not m:
            break
        (to / m[1].decode()).write_bytes(body[end + 1:end + 1 + int(m[2])])
        at = end + 1 + int(m[2])
    print(to)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dir', default=os.environ.get('SLIPPWII_INBOX'))
    ap.add_argument('do', choices=('list', 'get', 'delete', 'off', 'on'))
    ap.add_argument('which', nargs='*')
    args = ap.parse_args()
    if not args.dir or not (Path(args.dir) / 'wrangler.toml').exists():
        sys.exit("--dir (or $SLIPPWII_INBOX): the folder with the inbox's wrangler.toml")
    d = Path(args.dir)
    if args.do == 'off':
        wrangler(d, 'put', 'off', '1')
        print('off: within a minute or so it takes no reports')
        return
    if args.do == 'on':
        wrangler(d, 'delete', 'off')
        print('on')
        return
    keys = reports(d)
    if args.do == 'list':
        for k in keys:
            m = k.get('metadata') or {}
            print(k['name'][2:], m.get('bytes'), m.get('version'), m.get('how'), m.get('verdict'))
        print(f'{len(keys)} reports')
    elif args.do == 'get':
        for k in named(keys, args.which) if args.which else [k for k in keys if not (d / 'reports' / k['name'][2:]).exists()]:
            save(d, k)
    else:
        if not args.which:
            sys.exit('which?')
        for k in named(keys, args.which):
            wrangler(d, 'delete', k['name'])
            print('deleted', k['name'][2:])


if __name__ == '__main__':
    main()

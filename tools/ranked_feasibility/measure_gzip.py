"""FEASIBILITY ONLY (docs/RANKED_FEASIBILITY.md): rf_gzip against zlib on real replays.

    python tools/ranked_feasibility/measure_gzip.py --exe host_gz.exe [--exe ...] REPLAY.slp ...

For each replay: the raw event stream (what Slippi's reporter uploads, inside its UBJSON wrapper),
compressed by each PC build of rf_gzip.c given, checked by decompressing with Python's zlib, beside
zlib's own sizes. Prints one line a replay and the totals. Reads the replays only.
"""
import argparse, gzip, os, struct, subprocess, sys, tempfile, zlib

def raw_of(path):
    d = open(path, 'rb').read()
    i = d.find(b'raw[$U#l')
    n = struct.unpack('>I', d[i + 8:i + 12])[0]
    return d[i + 12:i + 12 + n]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', action='append', default=[])
    ap.add_argument('replays', nargs='+')
    a = ap.parse_args()
    tot = {}
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = os.path.join(tmp, 'raw'), os.path.join(tmp, 'out.gz')
        for r in a.replays:
            raw = raw_of(r)
            open(src, 'wb').write(raw)
            row = {'raw': len(raw)}
            for lvl, wb in ((6, 15), (6, 12), (1, 12)):
                co = zlib.compressobj(lvl, zlib.DEFLATED, 16 + wb)
                row[f'zlib{lvl}w{wb}'] = len(co.compress(raw) + co.flush())
            for exe in a.exe:
                p = subprocess.run([exe, src, dst], capture_output=True, text=True)
                if p.returncode:
                    sys.exit(f'{exe} failed on {r}')
                isize, outn, secs, state = p.stderr.split()
                back = gzip.decompress(open(dst, 'rb').read())
                if back != raw:
                    sys.exit(f'{exe}: output does not decompress to the input ({r})')
                name = os.path.basename(exe)
                row[name] = int(outn)
                row[name + '_s'] = float(secs)
                row[name + '_state'] = int(state)
            for k, v in row.items():
                tot[k] = tot.get(k, 0) + v
            print(os.path.basename(r), row, flush=True)
    print('TOTAL', tot)
    for k, v in tot.items():
        if k != 'raw' and not k.endswith('_s') and not k.endswith('_state'):
            print(f'{k}: ratio {tot["raw"] / v:.2f}')
        if k.endswith('_s'):
            print(f'{k}: {tot["raw"] / v / 1e6:.1f} MB/s on this PC')

if __name__ == '__main__':
    main()

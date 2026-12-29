"""Times button presses in Melee's offline modes in Dolphin, with SlippWii's codes and with Slippi
Nintendont's (README.md).

    python3 tools/offline_timing/run.py --iso MELEE.iso --dolphin /Applications/Dolphin.app
"""
import argparse
import json
import os
import shutil
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/offline_timing'
GECKO = ROOT / 'Nintendont/kernel/gecko'
IMAGE = 'devkitpro/devkitppc:20251117'
CODE, BOT, RING = 0x801910E0, 0x80199000, 0x80199200  # (Patch.c, CODELIST_TOURNAMENT_BASE)
TB_MHZ, RETRACE_MS = 40.5, 1001 / 60
MODES = {'menu': 1, 'vs': 2, 'training': 0x1C, 'online-css': 8}  # (8: a debug mode's, in plain Melee)
WORDS = (1, 2, 3, 4, 5, 6, 8, 9, 12, 13, 18, 19, 20, 21, 22)  # of a report (latency_probe.c, report)


# Slippi's "Polling Drift Fix + VB" [tauKhan], as its online codeset has it: what a SlippWii boot
# runs in every mode. The same lines in Slippi 3.6.4 and 3.7.0 (tools/slippi_files.py pins both).
PD_VB = bytes.fromhex(
    '041A4C24C0429A7C' '0401985C3C60804C' '0401986091231F5C'
    'C2376200000000032C1DFFFF418200084800000893A2C1506000000000000000'
    'C21A5018000000053B5A00018002C1502C00FFFF380000009002C1503D80801A618C50787D8903A64D82042000000000'
    '04218D68C8228000')


def shipped(boot, address):
    """The C2 code at `address` in the committed boot codes, or nothing."""
    at = boot.find(struct.pack('>I', 0xC2000000 | address & 0x01FFFFFF))
    return boot[at:at + 8 + 8 * struct.unpack('>I', boot[at + 4:at + 8])[0]] if at >= 0 else b''


def variants():
    boot = (GECKO / 'g_online_boot.bin').read_bytes()
    extra = GECKO / 'g_online_extra.bin'
    if extra.exists():
        boot += extra.read_bytes()
    xfb_wait = shipped(boot, 0x803761F8)      # tools/ppc/xfb_wait.s
    offline_poll = shipped(boot, 0x801A4DA0)  # tools/ppc/offline_poll.s
    if not xfb_wait:
        sys.exit('g_online_boot.bin has no xfb_wait code')
    found = {
        'stock': b'',                                            # Melee's own, as on a GameCube
        'nintendont-pdf': (GECKO / 'g_lag_pd.bin').read_bytes(),  # Slippi Nintendont's Lag Reduction: PDF
        'slippwii': xfb_wait + offline_poll + PD_VB,             # SlippWii offline, as committed
        'slippwii-1.3.1': PD_VB,                                 # up to 1.3.1
    }
    if offline_poll:
        found['slippwii-1.8.4'] = xfb_wait + PD_VB               # 1.4.0 to 1.8.4
    return found


def patched(iso, codes, dest):
    """A copy of the disc image with the codes in Melee's program: what the code handler makes of them
    at the game's start (Patch.c), done once and for all. The C2 codes' instructions go to the unused
    tournament mode code, as Nintendont's do. (Dolphin's own list has room for 3 KB: too little.)"""
    if sys.platform == 'darwin':  # (a clone: no time, no room)
        subprocess.run(['cp', '-c', iso, dest], check=True)
    else:
        shutil.copyfile(iso, dest)
    with open(dest, 'r+b') as f:
        head = f.read(0x440)
        if head[:6] != b'GALE01' or head[7] != 2:
            sys.exit(f'{iso}: not an .iso of Melee NTSC 1.02')
        dol = struct.unpack('>I', head[0x420:0x424])[0]
        f.seek(dol)
        words = struct.unpack('>64I', f.read(256))

        def put(address, data):
            for i in range(18):
                start, size = words[18 + i], words[36 + i]
                if start <= address and address + len(data) <= start + size:
                    f.seek(dol + words[i] + address - start)
                    f.write(data)
                    return
            sys.exit(f'{address:08X}: not in the program')

        def branch(at, to):
            return struct.pack('>I', 0x48000000 | to - at & 0x03FFFFFC)

        put(BOT, bytes(0x200 + 8 * 0x80))
        at, cursor = 0, CODE
        while at < len(codes):
            kind, address = codes[at] & 0xFE, 0x80000000 | struct.unpack('>I', codes[at:at + 4])[0] & 0x01FFFFFF
            value = struct.unpack('>I', codes[at + 4:at + 8])[0]
            at += 8
            if kind == 0x04:
                put(address, struct.pack('>I', value))
            elif kind == 0x06:
                put(address, codes[at:at + value])
                at += (value + 7) // 8 * 8
            elif kind == 0xC2:
                body = codes[at:at + value * 8 - 4]  # (its last word is where the branch back goes)
                put(cursor, body + branch(cursor + len(body), address + 4))
                put(address, branch(address, cursor))
                at += value * 8
                cursor += value * 8
            else:
                sys.exit(f'a code of kind {kind:02X}')
        if cursor > BOT:
            sys.exit('too much code')


def poke(address, value):
    return struct.pack('>II', 0x04000000 | address & 0x01FFFFFF, value)


def one(job):
    """One Dolphin: its reports, as a list of dicts."""
    args, name, code, mode, first = job
    # (a socket's path has room for about 100 characters)
    user = Path(tempfile.mkdtemp(prefix='ot-', dir='/tmp'))
    log = OUT / 'runs' / args.label / f'{name}_{mode}_{first}'
    log.parent.mkdir(parents=True, exist_ok=True)
    built = {k: bytes.fromhex(v) for k, v in json.loads((OUT / 'codes.json').read_text()).items()}
    knobs = b''.join(poke(BOT + i * 4, v) for i, v in enumerate(
        (MODES[mode], args.match_frames, first, args.stall_every, args.stall_us, args.busy_us)))
    codes = code + built['exi_stub'] + built['probe'] + built['bot'] + knobs
    patched(args.iso, codes, user / 'melee.iso')
    (user / 'MemoryWatcher').mkdir()
    names = {f'{RING + r * 0x80 + w * 4:08X}': (r, w) for r in range(8) for w in WORDS}
    names['80479D30'] = ('scene', 0)
    names[f'{BOT + 0x34:08X}'], names[f'{BOT + 0x38:08X}'] = ('at', 'pc'), ('at', 'lr')
    names['804C1F5C'] = ('at', 'callback')  # HSD's post-retrace callback
    (user / 'MemoryWatcher/Locations.txt').write_text('\n'.join(names) + '\n')
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
    sock.bind(str(user / 'MemoryWatcher/MemoryWatcher'))
    sock.settimeout(0.5)
    config = {
        'Core.EnableCheats': False, 'Core.CPUThread': False, 'Core.EmulationSpeed': 0, 'Core.SlotA': 255,
        'Core.SlotB': 255, 'Core.SIDevice0': 6, 'Core.FastDiscSpeed': args.fast_disc, 'DSP.Backend': 'No Audio Output',
        'Core.OverclockEnable': args.clock != 1, 'Core.Overclock': args.clock,
        'Interface.UsePanicHandlers': False, 'Interface.ConfirmStop': False, 'Analytics.PermissionAsked': True,
        'Analytics.Enabled': False, 'AutoUpdate.UpdateTrack': '', 'Input.BackgroundInput': True,
        'Movie.DumpFrames': args.pictures, 'Movie.DumpFramesSilent': True}
    cmd = [args.dolphin_bin, '-u', user, '-b', '-v', args.video, '-e', user / 'melee.iso']
    for key, value in config.items():
        cmd += ['-C', f'Dolphin.{key}={value}']
    if args.pictures:
        cmd += ['-C', 'GFX.Settings.DumpFramesAsImages=True']
    presses, ring, scenes, got, at = [], [dict() for _ in range(8)], [], 0, {}
    with open(log.with_name(log.name + '.dolphin.txt'), 'w') as err:
        proc = subprocess.Popen([str(c) for c in cmd], stdout=err, stderr=err)
        end = time.monotonic() + args.seconds
        try:
            while time.monotonic() < end and proc.poll() is None and len(presses) < args.presses:
                try:
                    parts = sock.recv(65536).rstrip(b'\0').decode().replace(',', '').split('\n')  # (it writes 1,234)
                except socket.timeout:
                    continue
                got += 1
                fresh = set()
                for key, value in zip(parts[::2], parts[1::2]):
                    r, w = names.get(key, (None, None))
                    if r == 'at':
                        at[w] = value
                    elif r == 'scene':
                        scenes.append(value)
                    elif r is not None:
                        ring[r][w] = int(value, 16)
                        if w == 1:
                            fresh.add(r)
                for r in sorted(fresh, key=lambda k: ring[k][1]):
                    v = ring[r].get
                    if v(1) <= (presses[-1]['n'] if presses else 0):
                        continue  # (Dolphin read zeros, in an exception, and then the same again)
                    presses.append({
                        'n': v(1), 'mode': v(3, 0) >> 24, 'state': v(3, 0) & 0xFF, 'match': v(21, 0), 'match_frame': v(22, 0),
                        'show_ms': v(6, 0) / TB_MHZ / 1000, 'copy_ms': v(5, 0) / TB_MHZ / 1000,
                        'refreshes': v(9, 0) & 0xFF, 'frame': v(12, 0),
                        'shown_twice': v(19, 0), 'jumps': v(20, 0), 'retraces': v(18, 0)})
        finally:
            proc.terminate()
            try:
                proc.wait(10)
            except subprocess.TimeoutExpired:
                proc.kill()
            sock.close()
    if args.pictures:
        shots = log.with_name(log.name + '.pictures')
        shutil.rmtree(shots, ignore_errors=True)
        if (user / 'Dump/Frames').exists():
            shutil.move(user / 'Dump/Frames', shots)
    shutil.rmtree(user, ignore_errors=True)
    log.with_name(log.name + '.json').write_text(json.dumps(
        {'variant': name, 'mode': mode, 'first': first, 'clock': args.clock, 'messages': got,
         'scenes': scenes[:200], 'last_at': at, 'presses': presses}))
    return name, mode, first, presses, scenes


def in_test(p, mode):
    return p['mode'] == MODES[mode] and (mode in ('menu', 'online-css') or p['state'] == 2)


def table(results, order, modes):
    print(f'{"":16}{"":10}{"presses":>8}{"matches":>9}{"median":>9}{"mean":>8}   refreshes from reading to picture')
    for mode in modes:
        for name in order:
            ps = [(f, p) for n, m, f, all_p, _ in results if (n, m) == (name, mode) for p in all_p if in_test(p, mode)]
            if not ps:
                print(f'{name:16}{mode:10}{0:8}')
                continue
            ms = [p['show_ms'] for _, p in ps]
            count = Counter(p['refreshes'] for _, p in ps)
            print(f'{name:16}{mode:10}{len(ps):8}{len({(f, p["match"]) for f, p in ps}):9}'
                  f'{statistics.median(ms):9.1f}{statistics.mean(ms):8.1f}   '
                  + '  '.join(f'{k}: {100 * v / len(ps):.0f}%' for k, v in sorted(count.items())))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--iso', required=True, help='Melee NTSC 1.02 (only read)')
    ap.add_argument('--dolphin', required=True, help='Dolphin.app, or its program')
    ap.add_argument('--variants', nargs='*', help='default: all')
    ap.add_argument('--modes', nargs='*', default=['menu', 'vs', 'training'], choices=list(MODES))
    ap.add_argument('--repeat', type=int, default=1, help='runs of each, from other places in the rotation')
    ap.add_argument('--presses', type=int, default=120, help='a run ends after this many')
    ap.add_argument('--seconds', type=float, default=55, help='or after this long')
    ap.add_argument('--match-frames', type=int, default=1200)
    ap.add_argument('--clock', type=float, default=1.5, help="the CPU's speed: 1.5 a Wii's, 1 a GameCube's")
    ap.add_argument('--stall-every', type=int, default=0, help='match frames between stalls')
    ap.add_argument('--stall-us', type=int, default=0)
    ap.add_argument('--busy-us', type=int, default=0, help='extra work in every frame')
    ap.add_argument('--fast-disc', action='store_true')
    ap.add_argument('--jobs', type=int, default=4, help='Dolphins at once')
    ap.add_argument('--video', default='Null')
    ap.add_argument('--pictures', action='store_true', help='keep the frames as pictures (with --video Metal)')
    ap.add_argument('--label', default='run')
    ap.add_argument('--no-build', action='store_true')
    args = ap.parse_args()
    app = Path(args.dolphin)
    args.dolphin_bin = app / 'Contents/MacOS/Dolphin' if app.suffix == '.app' else app
    if not args.no_build:
        subprocess.run(['docker', 'run', '--rm', '-v', f'{ROOT}:/slippwii', '-w', '/slippwii', IMAGE,
                        'python3', 'tools/offline_timing/build.py'], check=True)
    codes = variants()
    order = args.variants or list(codes)
    jobs = [(args, n, codes[n], m, r * 3) for r in range(args.repeat) for m in args.modes for n in order]
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(one, jobs))
    table(results, order, args.modes)


if __name__ == '__main__':
    main()

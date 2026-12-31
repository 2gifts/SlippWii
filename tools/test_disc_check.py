"""Runs the disc check on a PC: the loader's digests of the disc image (Nintendont/loader/source/disc_check.c,
and its part of slippwii.c), their cache, the Slippi Launcher's verdict and the block it leaves the kernel
(common/include/DiscHandoff.h; the kernel's side is tests/test_disc.c in the kernel's unit tests).

  - the MD5 and SHA-1 of a file's bytes, read in pieces of every size, against Python's hashlib, past 512 MiB (where
    MD5's bit count passes 32 bits) and, with --iso, of a real image;
  - read errors, files shorter or longer than they were, a read that claims too much: never a digest;
  - Slippi's list of images known to desync, as slippi-rust-extensions has it, and the Launcher's table of images by
    SHA-1, as its verify_iso.ts has it;
  - the boot's check: read once at the first online boot with a file (B skips it), the Launcher's verdict said once,
    an image it refuses said at every boot with the choice to start offline, a file cached not read again;
  - the cache: kept by the boot's check and Game Info's "Verify MD5", believed at a boot only for the same file,
    unchanged, on the same volume, and never for a damaged record;
  - the block at a boot: every format, as Slippi Dolphin treats each (slippi-rust-extensions 934f373,
    game-reporter/src/iso_md5_hasher.rs: the MD5 of the file it boots, its bytes as stored, whatever the format):
    a 1:1, trimmed, CISO or multi-game file has a digest once Game Info has computed it; an extracted game or the
    drive has no file to hash and gets no digest, treated as Dolphin's failed check (result 3, an empty isoHash); another
    game, no online play, Slippi's files ready or not;
  - the files Ranked's prerequisites ask for, against the pinned files of tools/slippi_files.py.

No Wii, no network. The loader's libogc/FatFS/screen calls are stand-ins (Nintendont/loader/tests/host/).

    python tools/test_disc_check.py [--cc "python -m ziglang cc"] [--iso Melee.iso] [--quick] [-v]
"""
import argparse
import hashlib
import os
import re
import shlex
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOADER = ROOT / 'Nintendont/loader'
sys.path.insert(0, str(ROOT / 'tools'))
import slippi_files  # noqa: E402

FULL = 1459978240
ACCOUNT = b'{"uid":"dummy-uid","playKey":"dummy-key","connectCode":"TEST#001","displayName":"Test Wii"}'

# slippi-rust-extensions 934f373, game-reporter/src/iso_md5_hasher.rs, KNOWN_DESYNC_ISOS (copied from that file)
KNOWN_DESYNC = [
    '23d6baef06bd65989585096915da20f2',
    '27a5668769a54cd3515af47b8d9982f3',
    '5805fa9f1407aedc8804d0472346fc5f',
    '9bb3e275e77bb1a160276f2330f93931',
    '8f4d23152be3138b40e7e75a8423da23',
    '80d765b45265c2d09b3b6dc211eb3364',
    'da02952aeb9c3b62c4375a3578b7ff61',
    '2bf0de184f82313c5e8bb2681a17600a',
    '1f01ed5d8dda6e3eb0402fc6e8f8f36a',
    'd19d367683fd9f94453bf4e588d26d7d',
]

# Slippi Launcher 850475332d8b0c740e850bf414b132168137e9d5, src/main/verify_iso.ts, isoHashes (copied from that file)
LAUNCHER = {
    'd4e70c064cc714ba8400a849cf299dbd1aa326fc': ('valid', 'NTSC-U 1.02'),
    '6e83240872d47cd080a28dea7b8907140c44bef5': ('valid', 'NTSC-U 1.02 NKIT'),
    '3bf23f7c87caadfc983954eb8c6cf2823fa8713b': ('valid', 'NTSC-U 1.02 GCZ'),
    '2a2a5d42b0d4f8773e313c29ab0df095392f20d4': ('valid', 'NTSC-U 1.02 CISO'),
    'e63d50e63a0cdd357f867342d542e7cec0c3a7c7': ('valid', 'NTSC-U 1.02 Scrubbed #1'),
    '55109bc139b947c8b96b5fc913fbd91245104db8': ('valid', 'NTSC-U 1.02 Scrubbed #2'),
    '2ce0ccfc8c31eafe2ff354fe03ac2dd94c20b937': ('valid', 'NTSC-U 1.02 Scrubbed #3'),
    '49a04772e0a5d1974a4b1c8a7c0d1d71184f3978': ('valid', 'NTSC-U 1.02 Scrubbed #4'),
    '71255a30a47b4c6aabb90308d7a514d09d93a7b5': ('valid', 'NTSC-J 1.02'),
    'e9ab27b4f8fdfb72adae214f834e201d14944f50': ('valid', 'NTSC-J 1.02 GCZ'),
    '2f0bed5e1d92ebb187840c6e1a2f368ce35f6816': ('invalid', '20XX 3.02'),
    '7f6926f2f35940f5f697eb449c9f3fbd3639dd45': ('invalid', '20XX 4.07++'),
    '49fd53b0a5eb0da9215846cd653ccc4c3548ec69': ('invalid', '20XX 4.07++ UCF'),
    '4521c1753b0c9d5c747264fce63e84b832bd80a1': ('invalid', 'Training Mode v1.1'),
    'c89cb9b694f0f26ee07a6ee0a3633ba579e5fa12': ('invalid', 'NTSC-U 1.00 Scrubbed # 1'),
    '5ab1553a941307bb949020fd582b68aabebecb30': ('invalid', 'NTSC-U 1.00'),
    '5ecab83cd72c0ff515d750280f92713f19fa46f1': ('invalid', 'NTSC-U 1.01'),
    'd0a925866379c546ceb739eeb780d011383cb07c': ('invalid', 'PAL'),
    'fe23c91b63b0731ef727c13253b6a8c6757432ac': ('invalid', 'NTSC-J 1.00'),
    'f7ff7664b231042f2c0802041736fb9396a94b83': ('invalid', 'NTSC-J 1.01'),
    'c7c0866fbe6d7ebf3b9c4236f4f32f4c8f65b578': ('invalid', 'Taikenban (demo)'),
}

# DiscHandoff.h
NONE, NOT_COMPUTED, OK, KNOWN, NO_FILE, WRONG_GAME, UNREADABLE = range(7)
F_UNKNOWN, F_FILE, F_SHRUNKEN, F_CISO, F_FST, F_DRIVE, F_MULTI = range(7)
FILES_READY = 1


class Fail(Exception):
    pass


def header(game=b'GALE01', disc=0, rev=2, magic=0xC2339F3D):
    h = bytearray(0x440)
    h[0:6] = game
    h[6] = disc
    h[7] = rev
    h[0x1C:0x20] = struct.pack('>I', magic)
    h[0x20:0x40] = b'Super Smash Bros Melee'.ljust(0x20, b'\0')
    return bytes(h)


def image(path, size=FULL, head=None, at=0):
    """A disc image of `size` bytes: the header, then zeros (not written: the file system fills them)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, 'wb') as f:
        f.truncate(size)
        f.seek(at)
        f.write(head if head is not None else header())
        f.seek(0x300000)
        f.write(os.urandom(4096))   # (so two images differ)
    return path


def ciso(path, head=None, blocks=(1, 0, 1), block_size=0x200000):
    """A CISO (Nintendont's and Dolphin's format): 'CISO', the block size, the map of blocks present, the blocks."""
    path.parent.mkdir(parents=True, exist_ok=True)
    m = bytearray(0x8000)
    m[0:4] = b'CISO'
    m[4:8] = struct.pack('<I', block_size)
    for i, present in enumerate(blocks):
        m[8 + i] = present
    with open(path, 'wb') as f:
        f.write(m)
        for i, present in enumerate(b for b in blocks if b):
            data = bytearray(os.urandom(block_size))
            if i == 0:
                h = head if head is not None else header()
                data[:len(h)] = h
            f.write(data)
    return path


def multi_header(game_id=b'COBRAM'):
    h = bytearray(0x40)
    h[0:6] = game_id
    return bytes(h)


def digests_of(path):
    """The MD5 and SHA-1 of a file."""
    m, s = hashlib.md5(), hashlib.sha1()
    with open(path, 'rb') as f:
        while chunk := f.read(8 << 20):
            m.update(chunk)
            s.update(chunk)
    return m.hexdigest(), s.hexdigest()


def md5_of(path):
    return digests_of(path)[0]


def decode_handoff(hexstr):
    b = bytes.fromhex(hexstr)
    if len(b) != 64:
        raise Fail(f'a block of {len(b)} bytes')
    if not any(b):
        return None
    if b[:4] != b'SWDH' or b[4] != 3:
        raise Fail(f'not a block: {hexstr}')
    if struct.unpack('>I', b[60:64])[0] != zlib.crc32(b[:60]):
        raise Fail('its CRC is wrong')
    if any(b[41:60]):
        raise Fail('reserved bytes not zero')
    size, cluster, path_crc, usb = struct.unpack('>IIII', b[8:24])
    return dict(status=b[5], format=b[6], flags=b[7], size=size, cluster=cluster, path_crc=path_crc, usb=usb,
                digest=b[24:40].hex(), verdict=b[40])


def fat_time(path):
    t = time.gmtime(os.stat(path).st_mtime)
    return ((t.tm_year - 1980) << 9) | (t.tm_mon << 5) | t.tm_mday, (t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec // 2)


def record(dev, path, size, cluster, fdate, ftime, vol, csize, digest, sha1='0' * 40):
    """The cache record, written here from disc_check.c's description, not from its code."""
    verdict, name = LAUNCHER.get(sha1, ('unknown', ''))
    body = (f'slippwii disc check 2\ndev={dev}\npath={path}\nsize={size}\ncluster={cluster}\n'
            f'time={fdate:04x} {ftime:04x}\nvolume={vol} {csize}\nmd5={digest}\nsha1={sha1}\n'
            f'verdict={verdict}{" " + name if name else ""}\n')
    return (body + f'check={zlib.crc32(body.encode()):08x}\n').encode()


def record_v1(dev, path, size, cluster, fdate, ftime, vol, csize, digest):
    """A record of the MD5 alone (disc-check.txt, test builds of 12-12 to 12-14)."""
    body = (f'slippwii disc md5 1\ndev={dev}\npath={path}\nsize={size}\ncluster={cluster}\ntime={fdate:04x} {ftime:04x}\n'
            f'volume={vol} {csize}\nmd5={digest}\n')
    return (body + f'check={zlib.crc32(body.encode()):08x}\n').encode()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--cc', default='gcc')
    ap.add_argument('--iso', help='a real disc image: its digest against hashlib, and the time it takes on this PC')
    ap.add_argument('--quick', action='store_true', help='no 600 MiB file and no full-size image hashed')
    ap.add_argument('-v', action='store_true')
    args = ap.parse_args()
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        exe = tmp / 'disc_check_host.exe'
        host = LOADER / 'tests/host'
        src = LOADER / 'source'
        subprocess.run([*shlex.split(args.cc), '-Wall', '-Werror', '-O2', '-std=gnu89', '-DSW_NO_MAIN',
                        '-I', str(host / 'include'), '-I', str(host), '-I', str(LOADER / 'include'), '-I', str(src),
                        str(host / 'loader_stubs.c'), str(host / 'disc_check_main.c'), str(src / 'disc_check.c'),
                        str(src / 'md5.c'), str(src / 'sha1.c'), str(src / 'slippwii.c'), str(src / 'accounts.c'), str(src / 'storage.c'),
                        str(src / 'vcdiff.c'), str(src / 'hsd_links.c'), '-o', str(exe)], check=True)

        def run(*argv, env=None):
            try:
                res = subprocess.run([str(exe), *map(str, argv)], env=dict(os.environ, **(env or {})),
                                     capture_output=True, text=True, timeout=300)
            except subprocess.TimeoutExpired as e:
                raise Fail(f'{argv[0]} did not end: {(e.stdout or b"")[-2000:]!r}')
            if args.v:
                print(res.stdout, res.stderr)
            return res.returncode, res.stdout

        def case(title, fn):
            nonlocal failures
            try:
                fn()
                print(f'ok   {title}')
            except Fail as e:
                print(f'FAIL {title}: {e}')
                failures += 1

        def expect(cond, text, out=''):
            if not cond:
                raise Fail(text + ('\n' + out if out else ''))

        # ---- the pure parts -----------------------------------------------------------------

        def selftest():
            code, out = run('selftest')
            expect(code == 0 and ', 0 failed' in out, 'the C checks failed', out)

        def desync_list():
            text = (src / 'disc_check.c').read_text()
            listed = re.findall(r'"([0-9a-f]{32})"', text)
            expect(sorted(listed) == sorted(KNOWN_DESYNC), f'disc_check.c lists {listed}')
            for h in KNOWN_DESYNC:
                expect(run('desync', h)[1].strip() == '1', f'{h} not known')
            for h in ('c7fec7c870295610fe47c1b2818f010f', '00000000000000000000000000000000', KNOWN_DESYNC[0][:-1] + '0'):
                expect(run('desync', h)[1].strip() == '0', f'{h} taken for a desync image')
            expect(run('desync', KNOWN_DESYNC[0].upper())[1].strip() == '-1', 'uppercase taken')

        def launcher_table():
            text = (src / 'disc_check.c').read_text()
            listed = re.findall(r'\{ "([0-9a-f]{40})", "([^"]+)", DC_ISO_(VALID|INVALID) \}', text)
            expect({h: (v.lower(), n) for h, n, v in listed} == LAUNCHER and len(listed) == len(LAUNCHER),
                   f'disc_check.c lists {listed}')
            for h, (verdict, name) in LAUNCHER.items():
                out = run('verdict', h)[1].strip()
                expect(out == f'{verdict} {name}', f'{h}: {out}')
            for h in ('0' * 40, 'd4e70c064cc714ba8400a849cf299dbd1aa326fd'):
                expect(run('verdict', h)[1].strip() == 'unknown -', f'{h} known')

        def digests():
            files = tmp / 'digests'
            files.mkdir()
            for n in (0, 1, 55, 56, 63, 64, 65, 127, 128, 4097, 3 << 20):
                f = files / f'f{n}'
                f.write_bytes(os.urandom(n))
                want, want_sha1 = hashlib.md5(f.read_bytes()).hexdigest(), hashlib.sha1(f.read_bytes()).hexdigest()
                for room in (1, 7, 64, 4096, 1 << 20):
                    if n > 100000 and room < 4096:
                        continue
                    out = run('md5', f, n, room)[1]
                    expect(out.split()[:4] == ['MD5', 'done', want, want_sha1], f'{n} bytes, read {room} at a time', out)

        def faults():
            f = tmp / 'faults.bin'
            f.write_bytes(os.urandom(5000))
            for size, room, fail_at, liar, want in (
                    (5001, 1000, None, 0, 'short'), (9999, 4096, None, 0, 'short'), (4999, 1000, None, 0, 'long'),
                    (0, 1000, None, 0, 'long'), (5000, 1000, 0, 0, 'read-error'), (5000, 1000, 2500, 0, 'read-error'),
                    (5000, 1000, 5000, 0, 'read-error'), (5000, 1000, None, 1, 'read-error')):
                argv = ['md5', f, size, room] + ([fail_at if fail_at is not None else 0xFFFFFFFF, liar])
                out = run(*argv)[1]
                expect(out.strip() == f'MD5 {want}', f'size {size}, fail at {fail_at}, liar {liar}: {out.strip()}')

        def big():
            f = tmp / 'big.bin'
            block = os.urandom(1 << 20)
            with open(f, 'wb') as out:
                for i in range(600):
                    out.write(block[i:] + block[:i])
            want = digests_of(f)
            out = run('md5', f, 600 << 20)[1]
            f.unlink()
            expect(out.split()[:4] == ['MD5', 'done', *want], '600 MiB', out)

        def real_iso():
            iso = Path(args.iso)
            t = time.perf_counter()
            want = digests_of(iso)
            t_py = time.perf_counter() - t
            t = time.perf_counter()
            out = run('md5', iso, iso.stat().st_size)[1]
            t_c = time.perf_counter() - t
            expect(out.split()[:4] == ['MD5', 'done', *want], 'the real image', out)
            verdict = ' '.join(LAUNCHER.get(want[1], ('unknown',)))
            print(f'     {iso.stat().st_size} bytes: disc_check.c {t_c:.1f} s, hashlib {t_py:.1f} s on this PC'
                  f' ({"" if want[0] not in KNOWN_DESYNC else "on the desync list, "}the Launcher: {verdict})')

        case('the C checks (header, hex, pieces, faults, cache records, the block)', selftest)
        case("Slippi's list of images known to desync", desync_list)
        case("the Slippi Launcher's table of images", launcher_table)
        case('digests against hashlib, every piece size', digests)
        case('read errors, short and long files, a read claiming too much: no digest', faults)
        if not args.quick:
            case('600 MiB against hashlib (the bit count past 32 bits)', big)
        if args.iso:
            case('a real image against hashlib', real_iso)

        # ---- the files Ranked needs ---------------------------------------------------------

        def ranked_files():
            text = (ROOT / 'Nintendont/kernel/slippi_online/so_disc.c').read_text()
            m = re.search(r'#if SO_SLIPPI_NEXT\s*\nconst char \*const so_ranked_files\[\] = \{([^}]*)\};\s*\n#else\s*\n'
                          r'const char \*const so_ranked_files\[\] = \{([^}]*)\};', text)
            expect(m, 'so_ranked_files not found in so_disc.c')
            for names, pinned, version in ((m.group(1), slippi_files.NEXT_GAME_FILES, 'next'),
                                           (m.group(2), slippi_files.GAME_FILES, '3.6.4')):
                names = re.findall(r'"([^"]+)"', names)
                for n in names:
                    expect(n in pinned, f'{n} is not one of the pinned files ({version})')
                for needed in ('GameSetup.dat', 'GameSetup_gui.dat', 'SlippiCSS.dat'):
                    expect(needed in names, f'{needed} missing from the list ({version})')
            expect('SlippiCSS_gui.dat' in m.group(1) and 'slpCSS.dat' in m.group(2), 'the CSS files of each version')

        case("Ranked's files are Slippi's pinned files", ranked_files)

        # ---- the boot and Game Info, on fake cards --------------------------------------------

        cards = 0

        def card(account=True, ready_files=False):
            nonlocal cards
            cards += 1
            sd = tmp / f'card{cards}'
            (sd / 'slippwii').mkdir(parents=True)
            if account:
                (sd / 'slippwii/user.json').write_bytes(ACCOUNT)
            if ready_files:
                # A release's layout, already made: a manifest, its files at their sizes, ready.txt with its stamp.
                (sd / 'slippwii/patches').mkdir()
                (sd / 'slippwii/files').mkdir()
                data = b'slippi file'
                manifest = f'copy files/GameSetup.dat {len(data)} {zlib.crc32(data):08x}\n'.encode()
                (sd / 'slippwii/patches/manifest.txt').write_bytes(manifest)
                (sd / 'slippwii/files/GameSetup.dat').write_bytes(data)
                (sd / 'slippwii/ready.txt').write_text(f'{zlib.crc32(manifest):08x}\n')
            return sd

        def boot(sd, game_path, usb=None, game_dev='sd', cmd=0, shift=0, answers='B', env=None, drive=None):
            # (answers: B skips the check's reading when there is one, as a player may)
            e = dict(SW_SD=str(sd), SW_GAME_DEV=game_dev, SW_ANSWERS=answers, **(env or {}))
            if usb:
                e['SW_USB'] = str(usb)
            if drive:
                e['SW_DRIVE'] = str(drive)
            code, out = run('boot', game_path, cmd, shift, env=e)
            blocks = re.findall(r'^HANDOFF ([0-9a-f]+)$', out, re.M)
            expect(code == 0 and blocks and not any(bytes.fromhex(blocks[0])), 'the boot did not clear the block first',
                   out)
            return decode_handoff(blocks[-1]) if len(blocks) > 1 else None, out

        def remember(sd, full_path, game_dev='sd', env=None, move_to=None):
            e = dict(SW_SD=str(sd), SW_GAME_DEV=game_dev, **(env or {}))
            argv = ['remember', full_path] + ([move_to] if move_to else [])
            return run(*argv, env=e)[1]

        if args.quick:
            print('     (--quick: no full-size image)')
            return finish(failures)

        sd = card()
        iso = image(sd / 'games/melee.iso')
        digest, sha1 = digests_of(iso)
        cache = sd / 'slippwii/disc-check.txt'
        path_crc = zlib.crc32(b'/games/melee.iso')

        def not_computed():
            b, out = boot(sd, '/games/melee.iso')
            expect('B: skip (Ranked needs this check)' in out and 'PRESS B' in out, 'the check was not skippable', out)
            expect(b and b['status'] == NOT_COMPUTED and b['format'] == F_FILE, f'{b}', out)
            expect(b['size'] == FULL and b['cluster'] == 7 and b['path_crc'] == path_crc and b['usb'] == 0, f'{b}')
            expect(b['digest'] == '0' * 32 and b['flags'] == 0, f'{b}')
            expect(not cache.exists(), 'a boot wrote a cache')

        def game_info():
            out = remember(sd, 'sd:/games/melee.iso')
            expect('REMEMBER done identity=1' in out, 'Game Info did not finish', out)
            expect(cache.exists(), 'no cache kept')
            fdate, ftime = fat_time(iso)
            expect(cache.read_bytes() == record('sd', '/games/melee.iso', FULL, 7, fdate, ftime, 1000000, 64, digest, sha1),
                   'the record is not as described')
            b, out = boot(sd, '/games/melee.iso')
            expect(b and b['status'] == OK and b['digest'] == digest, f'{b}', out)

        def stale(title, **kw):
            def t():
                b, out = boot(sd, kw.get('path', '/games/melee.iso'), env=kw.get('env'))
                expect(b and b['status'] == NOT_COMPUTED and b['digest'] == '0' * 32, f'{b}', out)
            case(title, t)

        case('the check skipped (B): "not computed", the file bound, nothing kept', not_computed)
        case("Game Info's Verify MD5 keeps it; the next boot hands it over", game_info)
        stale('the file moved on the card (another first cluster): not believed', env=dict(SW_SCLUST='8'))
        stale('another card or a reformat (another volume): not believed', env=dict(SW_VOL_CLUSTERS='999999'))

        def touched():
            st = iso.stat()
            os.utime(iso, (st.st_atime, st.st_mtime + 10))
            try:
                b, out = boot(sd, '/games/melee.iso')
                expect(b and b['status'] == NOT_COMPUTED, f'{b}', out)
            finally:
                os.utime(iso, (st.st_atime, st.st_mtime))
            b, out = boot(sd, '/games/melee.iso')
            expect(b and b['status'] == OK, 'back as it was: believed again', out)

        case('the file changed (another time): not believed', touched)

        def other_path():
            os.link(iso, sd / 'games/melee2.iso')
            b, out = boot(sd, '/games/melee2.iso')
            expect(b and b['status'] == NOT_COMPUTED and b['path_crc'] == zlib.crc32(b'/games/melee2.iso'), f'{b}', out)

        case('another file (another path): not believed', other_path)

        def damaged():
            good = cache.read_bytes()
            try:
                for i in (0, 25, len(good) // 2, len(good) - 3):
                    bad = bytearray(good)
                    bad[i] ^= 1
                    cache.write_bytes(bytes(bad))
                    b, out = boot(sd, '/games/melee.iso')
                    expect(b and b['status'] == NOT_COMPUTED, f'byte {i}: {b}', out)
                cache.write_bytes(good[:-1])
                b, _ = boot(sd, '/games/melee.iso')
                expect(b['status'] == NOT_COMPUTED, 'cut short')
                cache.write_bytes(b'')
                b, _ = boot(sd, '/games/melee.iso')
                expect(b['status'] == NOT_COMPUTED, 'empty')
            finally:
                cache.write_bytes(good)

        case('a damaged cache: not believed', damaged)

        def known_desync():
            good = cache.read_bytes()
            fdate, ftime = fat_time(iso)
            try:
                # A record written by hand, sound in every way: believed (anyone can write one; it is a file on the
                # card, as Slippi Dolphin's cache is). Here it says "a desync image", which the kernel refuses.
                cache.write_bytes(record('sd', '/games/melee.iso', FULL, 7, fdate, ftime, 1000000, 64, KNOWN_DESYNC[4]))
                b, out = boot(sd, '/games/melee.iso')
                expect(b and b['status'] == KNOWN and b['digest'] == KNOWN_DESYNC[4], f'{b}', out)
            finally:
                cache.write_bytes(good)

        case('a digest on the desync list: handed over as such', known_desync)

        def moved_while_hashed():
            sd2 = card()
            image(sd2 / 'games/melee.iso')
            out = remember(sd2, 'sd:/games/melee.iso', move_to='9')
            expect('REMEMBER done identity=1' in out and not (sd2 / 'slippwii/disc-check.txt').exists(),
                   'a file that changed while it was read was kept', out)

        case('Game Info: a file that changed while hashed is not kept', moved_while_hashed)

        def not_melee_kept():
            sd2 = card()
            image(sd2 / 'games/other.iso', head=header(game=b'GALJ01'))
            ciso(sd2 / 'games/other.ciso', head=header(game=b'GALE01', rev=1))
            ciso(sd2 / 'games/hole.ciso', blocks=(0, 1))   # (no first block: no header to read)
            for p in ('sd:/games/other.iso', 'sd:/games/other.ciso', 'sd:/games/hole.ciso'):
                out = remember(sd2, p)
                expect('REMEMBER done' in out and not (sd2 / 'slippwii/disc-check.txt').exists(), f'{p} kept', out)

        case("Game Info: no digest kept for another game, plain or CISO (the cache holds Melee's)", not_melee_kept)

        def usb():
            sd2 = card()
            usb_root = tmp / f'usb{cards}'
            (usb_root / 'games').mkdir(parents=True)
            os.link(iso, usb_root / 'games/melee.iso')
            b, out = boot(sd2, '/games/melee.iso', usb=usb_root, game_dev='usb')
            expect(b and b['status'] == NOT_COMPUTED and b['usb'] == 1, f'{b}', out)
            out = remember(sd2, 'usb:/games/melee.iso', game_dev='usb', env=dict(SW_USB=str(usb_root)))
            expect((usb_root / 'slippwii/disc-check.txt').exists(), 'no cache on the USB drive', out)
            b, out = boot(sd2, '/games/melee.iso', usb=usb_root, game_dev='usb')
            expect(b and b['status'] == OK and b['digest'] == digest, f'{b}', out)

        case('a game on USB: its own cache, and the block says USB', usb)

        def file_formats():
            # Slippi Dolphin hashes the file it boots, as stored (iso_md5_hasher.rs, gen_chksum): a trimmed file, a
            # CISO and (the Wii's own case) a multi-game file each have the digest of their own bytes.
            sd2 = card()
            image(sd2 / 'games/trim.iso', size=FULL - (64 << 20))
            ciso(sd2 / 'games/melee.ciso')
            multi = sd2 / 'games/multi.iso'
            image(multi, size=FULL + 0x100000, head=header(), at=0x100000)
            with open(multi, 'r+b') as f:
                f.write(multi_header())
            for title, path, kw, fmt in (
                    ('trimmed', '/games/trim.iso', {}, F_SHRUNKEN),
                    ('CISO', '/games/melee.ciso', {}, F_CISO),
                    ('multi-game', '/games/multi.iso', dict(shift=0x100000 >> 2), F_MULTI)):
                f = sd2 / path.lstrip('/')
                size = f.stat().st_size
                b, out = boot(sd2, path, answers='', env=dict(SW_TEST='1'), **kw)   # (the boot's check, read whole)
                expect(b and b['status'] == OK and b['format'] == fmt and b['size'] == size and b['cluster'] == 7 and
                       b['digest'] == md5_of(f), f'{title}: not the MD5 of the file as stored: {b}', out)
                (sd2 / 'slippwii/disc-check.txt').unlink()
                out = remember(sd2, 'sd:' + path)
                expect('REMEMBER done identity=1' in out and (sd2 / 'slippwii/disc-check.txt').exists(),
                       f'{title}: Game Info kept nothing', out)
                b, out = boot(sd2, path, answers='', **kw)
                expect(b and b['status'] == OK and b['format'] == fmt and b['digest'] == md5_of(f) and
                       'Checking' not in out, f'{title}: Game Info\'s record not used: {b}', out)
            # A CISO whose bytes are on Slippi's list: handed over as such
            f = sd2 / 'games/melee.ciso'
            fdate, ftime = fat_time(f)
            (sd2 / 'slippwii/disc-check.txt').write_bytes(
                record('sd', '/games/melee.ciso', f.stat().st_size, 7, fdate, ftime, 1000000, 64, KNOWN_DESYNC[0]))
            b, out = boot(sd2, '/games/melee.ciso')
            expect(b and b['status'] == KNOWN and b['digest'] == KNOWN_DESYNC[0], f'a CISO on the list: {b}', out)

        case('a trimmed, CISO or multi-game file: the MD5 of its bytes as stored, as Slippi Dolphin hashes', file_formats)

        def no_file():
            # No file to hash (no Dolphin equivalent online): treated as Slippi Dolphin's failed check (result 3),
            # where matchmaking searches anyway and the reports carry an empty isoHash. No digest; the kernel allows
            # it (tests/test_disc.c).
            sd2 = card()
            (sd2 / 'games/GALE01/sys').mkdir(parents=True)
            (sd2 / 'games/GALE01/sys/boot.bin').write_bytes(header())
            image(sd2 / 'games/badmagic.iso', head=header(magic=0))
            for title, path, kw, status, fmt in (
                    ('extracted', '/games/GALE01/', {}, NO_FILE, F_FST),
                    ('the drive', 'di', dict(cmd=1, drive=iso), NO_FILE, F_DRIVE),
                    ('not a GameCube disc', '/games/badmagic.iso', {}, WRONG_GAME, F_FILE)):
                b, out = boot(sd2, path, **kw)
                expect(b and b['status'] == status and b['format'] == fmt and b['digest'] == '0' * 32 and
                       b['size'] == 0 and b['cluster'] == 0, f'{title}: {b}', out)

        case('an extracted game or the drive: no file to hash, no digest (treated as Dolphin\'s failed check)', no_file)

        def files_ready():
            sd2 = card(ready_files=True)
            os.link(iso, sd2 / 'melee.iso')
            b, out = boot(sd2, '/melee.iso')
            expect(b and b['flags'] == FILES_READY, f'{b}', out)
            (sd2 / 'slippwii/ready.txt').write_text('0\n')   # (an older release's files)
            (sd2 / 'slippwii/files/GameSetup.dat').write_bytes(b'damaged')
            b, out = boot(sd2, '/melee.iso', answers='BA')   # can't be made: "start Melee without online play"
            expect(b is None and 'RESULT network=0' in out, f'files that could not be made: {b}', out)

        case("Slippi's files ready for this release: said so; not ready: not", files_ready)

        def offline():
            sd2 = card(account=False)
            os.link(iso, sd2 / 'melee.iso')
            b, out = boot(sd2, '/melee.iso', answers='A')   # no account: "start Melee without online play"
            expect(b is None and 'RESULT network=0' in out, f'an offline boot got a block: {b}', out)

        case('an offline start: the block cleared, nothing else', offline)

        # ---- the boot's check: read once, the Launcher's verdict ------------------------------

        def screen(out):
            return [l[8:] for l in out.splitlines() if l.startswith('SCREEN')]

        def fits(out):
            long = [l for l in screen(out) if len(l) > 60]
            expect(not long, f'lines wider than the screen: {long}')

        def scan_unattended():
            # The test argument (the farm's Wiis): read whole with nobody pressing anything, then Melee
            sd2 = card()
            f = image(sd2 / 'games/melee.iso')
            want = digests_of(f)
            fdate, ftime = fat_time(f)
            b, out = boot(sd2, '/games/melee.iso', answers='', env=dict(SW_TEST='1'))
            lines = screen(out)
            expect('Checking your Melee disc image (one time only)' in lines and 'PRESS' not in out and
                   not any('B: skip' in l for l in lines), 'not read unattended', out)
            expect('Unknown ISO: your ISO is unsupported. Using it may cause' in lines and
                   'issues and no support will be given.' in lines, 'no notice for an unknown image', out)
            expect(any(re.fullmatch(r'\[[#.]{30}\]  \d+ of 1392 MiB', l) for l in lines) and
                   any(re.fullmatch(r'About \d+:\d\d left', l) for l in lines), 'no progress or time left', out)
            fits(out)
            expect((sd2 / 'slippwii/disc-check.txt').read_bytes() ==
                   record('sd', '/games/melee.iso', FULL, 7, fdate, ftime, 1000000, 64, *want), 'the record')
            expect(b and b['status'] == OK and b['digest'] == want[0], f'{b}', out)
            b, out = boot(sd2, '/games/melee.iso', answers='')
            expect('Checking' not in out and 'Unknown ISO' not in out and b['status'] == OK,
                   'a cached file was read again, or its notice said again', out)

        case('the check, unattended (the test argument): read once, kept, the block has the digest', scan_unattended)

        def scan_attended():
            sd2 = card()
            image(sd2 / 'games/melee.iso')
            b, out = boot(sd2, '/games/melee.iso', answers='A')
            lines = screen(out)
            expect('B: skip (Ranked needs this check)' in lines and 'A: continue' in lines and 'PRESS A' in out and
                   'BUTTONS A=- B=Skip' in out and 'BUTTONS A=Continue B=-' in out, 'not as a player sees it', out)
            fits(out)
            expect(b and b['status'] == OK and 'RESULT network=1' in out, f'{b}', out)
            b, out = boot(sd2, '/games/melee.iso', answers='')
            expect('Checking' not in out and 'Unknown ISO' not in out and b['status'] == OK, 'said twice', out)

        case('the check: B to skip offered; an unknown image said once (A: continue), then remembered', scan_attended)

        def skipped_twice():
            sd2 = card()
            image(sd2 / 'games/melee.iso')
            for _ in range(2):
                b, out = boot(sd2, '/games/melee.iso')
                expect('Checking your' in out and 'PRESS B' in out and b['status'] == NOT_COMPUTED and
                       not (sd2 / 'slippwii/disc-check.txt').exists(), 'a skipped check was kept', out)

        case('a skipped check runs again at the next boot', skipped_twice)

        def refused():
            # The Launcher's "will not work" (a 20XX image: a rev-2 header), from the cache, at every boot
            sd2 = card()
            f = image(sd2 / 'games/melee.iso')
            fdate, ftime = fat_time(f)
            bad = '7f6926f2f35940f5f697eb449c9f3fbd3639dd45'
            (sd2 / 'slippwii/disc-check.txt').write_bytes(
                record('sd', '/games/melee.iso', FULL, 7, fdate, ftime, 1000000, 64, md5_of(f), bad))
            for _ in range(2):
                b, out = boot(sd2, '/games/melee.iso', answers='A')
                expect('This image (20XX 4.07++) will not work' in screen(out) and
                       'with Slippi Online. Please provide an NTSC 1.02 ISO.' in screen(out) and
                       'Checking' not in out and b is None and 'RESULT network=0' in out, 'not refused', out)
                fits(out)
            code, out = run('boot', '/games/melee.iso', env=dict(SW_SD=str(sd2), SW_GAME_DEV='sd', SW_ANSWERS='B'))
            expect('EXIT 0' in out, 'B: not back to the Homebrew Channel', out)

        case('an image the Launcher refuses: said at every boot, A offline, B back', refused)

        def old_record():
            # disc-md5.txt (the MD5 alone, 12-12 to 12-14 test builds): read once more for the SHA-1, the old file left
            sd2 = card()
            f = image(sd2 / 'games/melee.iso')
            fdate, ftime = fat_time(f)
            old = record_v1('sd', '/games/melee.iso', FULL, 7, fdate, ftime, 1000000, 64, md5_of(f))
            (sd2 / 'slippwii/disc-md5.txt').write_bytes(old)
            b, out = boot(sd2, '/games/melee.iso', answers='', env=dict(SW_TEST='1'))
            expect('Checking your' in out and (sd2 / 'slippwii/disc-check.txt').exists() and
                   (sd2 / 'slippwii/disc-md5.txt').read_bytes() == old and b['status'] == OK, 'not read again', out)

        case('an MD5-only record of the earlier test builds: one reading more, for the SHA-1', old_record)

        def real_iso_boot():
            sd2 = card()
            (sd2 / 'games').mkdir()
            try:
                os.link(args.iso, sd2 / 'games/melee.iso')
            except OSError as e:
                raise Fail(f'could not link the image into the card ({e}): put --iso on the temp folder\'s drive')
            want = digests_of(sd2 / 'games/melee.iso')
            b, out = boot(sd2, '/games/melee.iso', answers='', env=dict(SW_TEST='1'))
            verdict, name = LAUNCHER.get(want[1], ('unknown', ''))
            if verdict == 'valid':
                expect(f'Slippi recognizes this image: {name}' in screen(out), 'no VALID line', out)
            print(f'     the real image: the Launcher says {verdict} {name}')
            fits(out)
            expect(b and b['status'] == (KNOWN if want[0] in KNOWN_DESYNC else OK) and b['digest'] == want[0], f'{b}')

        if args.iso:
            case('a real image booted: its verdict said once', real_iso_boot)

    return finish(failures)


def finish(failures):
    print('all passed' if not failures else f'{failures} failed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

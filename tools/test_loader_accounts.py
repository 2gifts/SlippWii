"""Runs the loader's Slippi accounts (Nintendont/loader/source/accounts.c) on a PC, against fake SD
and USB folders with scripted buttons: the header line, signing in, out and forgetting, the code
histories that go with each account, damaged and duplicate files, a drive that can't be written, a
power cut half way through a sign-in, the copy script's old backups, the question at Melee's start,
and which Lucky Stats key sends whose games (the real luckystats.c, its uploads faked:
tests/host/luckystats_main.c). The loader's libogc/FatFS/screen calls are stand-ins (Nintendont/loader/tests/host/); the
screen is printed. No disc image is needed.

    python tools/test_loader_accounts.py [--cc gcc] [-v]
"""
import argparse
import json
import os
import shlex
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOADER = ROOT / 'Nintendont/loader'


class Fail(Exception):
    pass


def account(name, code, uid=None):
    return json.dumps({'uid': uid or f'uid-{code}', 'playKey': f'secret-key-{code}', 'connectCode': code,
                       'displayName': name}).encode()


def history(*codes):
    """A direct-codes.bin as the kernel writes it (so_exi.c): "SLDC", a count, then per code its
    length in bytes and 16 bytes of Shift-JIS."""
    out = bytearray(b'SLDC' + bytes([len(codes)]))
    for c in codes:
        sj = c.translate({ord('#'): '＃'} | {i: i + 0xFEE0 for i in range(0x21, 0x7F) if i != ord('#')}).encode('shift_jis')
        out += bytes([len(sj)]) + sj.ljust(16, b'\0')
    return bytes(out)


ALICE = account('Alice', 'ALIC#123')
BOB = account('Bob', 'BOBB#456')
SAM = account('Sam', 'SAMM#789')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--cc', default='gcc')
    ap.add_argument('-v', action='store_true', help='print every screen')
    args = ap.parse_args()
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        exe = tmp / 'accounts_host.exe'
        host = LOADER / 'tests/host'
        subprocess.run([*shlex.split(args.cc), '-Wall', '-Werror', '-O1', '-std=gnu89', '-DSW_NO_MAIN',
                        '-I', str(host / 'include'), '-I', str(host), '-I', str(LOADER / 'include'),
                        str(host / 'loader_stubs.c'), str(host / 'accounts_main.c'),
                        str(LOADER / 'source/accounts.c'), str(LOADER / 'source/storage.c'), '-o', str(exe)], check=True)
        ls_exe = tmp / 'luckystats_host.exe'   # (the same with the real luckystats.c: its engine faked)
        subprocess.run([*shlex.split(args.cc), '-Wall', '-Werror', '-Wno-format-truncation', '-O1', '-std=gnu89', '-DSW_NO_MAIN',
                        '-DSW_REAL_LUCKYSTATS', '-I', str(host / 'include'), '-I', str(host), '-I', str(LOADER / 'include'),
                        str(host / 'loader_stubs.c'), str(host / 'luckystats_main.c'), str(LOADER / 'source/accounts.c'),
                        str(LOADER / 'source/storage.c'), str(LOADER / 'source/luckystats.c'), '-o', str(ls_exe)], check=True)
        cards = 0

        def card(user=None, saved=(), usb=False, files=None):
            """A fake SD card (and USB drive): user.json, accounts/ (name -> bytes), any other files."""
            nonlocal cards
            cards += 1
            sd = tmp / f'sd{cards}'
            (sd / 'slippwii').mkdir(parents=True)
            if user is not None:
                (sd / 'slippwii/user.json').write_bytes(user)
            if saved:
                (sd / 'slippwii/accounts').mkdir()
                for name, data in saved:
                    (sd / 'slippwii/accounts' / name).write_bytes(data)
            for rel, data in (files or {}).items():
                (sd / rel).parent.mkdir(parents=True, exist_ok=True)
                (sd / rel).write_bytes(data)
            u = None
            if usb:
                u = tmp / f'usb{cards}'
                (u / 'slippwii').mkdir(parents=True)
            return sd, u

        def run(what, sd, usb=None, answers='', game_dev='sd', **space):
            env = dict(os.environ, SW_SD=str(sd), SW_GAME_DEV=game_dev, SW_ANSWERS=answers,
                       **{k: str(v) for k, v in space.items()})
            if usb:
                env['SW_USB'] = str(usb)
            res = subprocess.run([str(exe), what], env=env, capture_output=True, text=True)
            if args.v:
                print(res.stdout)
            out = res.stdout
            if res.returncode != 0:
                raise Fail(f'exit {res.returncode}\n{out}{res.stderr}')
            if 'secret-key' in out:
                raise Fail('a play key was shown on the screen\n' + out)
            return out

        def header(out):
            return [line for line in out.splitlines() if line.startswith('HEADER')][-1]

        def case(title, fn):
            nonlocal failures
            try:
                fn()
                print(f'ok   {title}')
            except (Fail, OSError) as e:  # (a file expected and not there: a failure, not the end of the run)
                print(f'FAIL {title}: {e}')
                failures += 1

        def expect(cond, text, out=''):
            if not cond:
                raise Fail(text + ('\n' + out if out else ''))

        # ---- the header ----

        def storage(out):
            return [line for line in out.splitlines() if line.startswith('STORAGE')][-1]

        def storage_shown():
            sd, _ = card(user=ALICE)
            line = storage(run('header', sd, SW_SD_KB=2048 * 1024, SW_SD_FREE_KB=995 * 1024))
            expect(line == 'STORAGE SD card: 995 MB free | -', line)
            line = storage(run('header', sd, SW_SD_KB=32 * 1024 * 1024, SW_SD_FREE_KB=12 * 1024 * 1024))
            expect(line == 'STORAGE SD card: 12 GB free | -', line)
            line = storage(run('header', sd, SW_SD_KB=2048 * 1024, SW_SD_FREE_KB=23 * 1024))
            expect(line == 'STORAGE SD card: 23 MB free | orange SD card: 23 MB left (about 7 games)', line)
            line = storage(run('header', sd, SW_SD_KB=2048 * 1024, SW_SD_FREE_KB=2 * 1024))
            expect(line == "STORAGE SD card: 2 MB free | red SD card full: replays won't save", line)
        case("the space free; a warning only under 100 MB, red when a replay won't fit", storage_shown)

        def storage_fuller_drive():
            sd, usb = card(user=ALICE, usb=True)
            line = storage(run('header', sd, usb=usb, game_dev='usb', SW_SD_FREE_KB=900 * 1024,
                               SW_USB_KB=64 * 1024 * 1024, SW_USB_FREE_KB=40 * 1024))
            expect(line == 'STORAGE USB drive: 40 MB free | orange USB drive: 40 MB left (about 13 games)',
                   'the games are on USB, nearly full: ' + line)
            line = storage(run('header', sd, usb=usb, game_dev='usb', SW_SD_FREE_KB=3 * 1024,
                               SW_USB_KB=64 * 1024 * 1024, SW_USB_FREE_KB=40 * 1024 * 1024))
            expect(line.startswith('STORAGE SD card') and '| red' in line, 'the accounts\' SD card full: ' + line)
        case('the space: the fuller of the games\' drive and the accounts\' one', storage_fuller_drive)

        def sign_in_card_full():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB)])
            acc = sd / 'slippwii/accounts'
            acc.chmod(stat.S_IRUSR | stat.S_IXUSR)  # (as a full card: nothing can be written)
            try:
                out = run('menu', sd, answers='DAB', SW_SD_FREE_KB=200)
            finally:
                acc.chmod(stat.S_IRWXU)
            expect('The SD card is full: nothing changed. Make room.' in out, 'not told the card is full', out)
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'switched', out)
        case('switching on a full card: told the card is full, still signed in as before', sign_in_card_full)

        def header_signed_in():
            sd, _ = card(user=ALICE)
            out = run('header', sd)
            expect(header(out) == 'HEADER+ Account : Alice (ALIC#123)', 'header', out)
        case('header: who is signed in, in green', header_signed_in)

        def header_none():
            sd, _ = card()
            expect(header(run('header', sd)) == 'HEADER! Account : none (online off)', 'nothing on the card')
            sd, _ = card(saved=[('BOBB-456.json', BOB), ('SAMM-789.json', SAM)])
            expect(header(run('header', sd)) == 'HEADER! Account : none (2 saved)', 'saved, nobody signed in')
        case('header: nobody signed in, in red (and how many are saved)', header_none)

        def header_damaged():
            sd, _ = card(user=b'{"connectCode":"X#1"}')
            expect(header(run('header', sd)) == 'HEADER! Account : user.json damaged', 'damaged')
        case('header: a damaged user.json', header_damaged)

        def header_long_name():
            sd, _ = card(user=account('A very long display name', 'LONG#999'))
            line = header(run('header', sd))
            expect(line == 'HEADER+ Account : LONG#999', line)
        case('header: a name too long for its place shows the connect code only', header_long_name)

        # ---- signing in ----

        def switch_saves_first():
            sd, _ = card(user=ALICE, saved=[('BOBB-456.json', BOB), ('BOBB-456.direct.bin', history('SAMM#789'))],
                         files={'slippwii/direct-codes.bin': history('ZZZZ#001', 'YYYY#002'),
                                'slippwii/teams-codes.bin': history('TEAM#001')})
            out = run('menu', sd, answers='DAB')
            expect('Signed in as Bob (BOBB#456).' in out, 'no message', out)
            expect(header(out) == 'HEADER+ Account : Bob (BOBB#456)', 'header after', out)
            expect((sd / 'slippwii/user.json').read_bytes() == BOB, 'user.json is not Bob')
            expect((sd / 'slippwii/accounts/ALIC-123.json').read_bytes() == ALICE, 'Alice was not saved first')
            expect((sd / 'slippwii/accounts/ALIC-123.direct.bin').read_bytes() == history('ZZZZ#001', 'YYYY#002'),
                   "Alice's Direct codes were not kept")
            expect((sd / 'slippwii/accounts/ALIC-123.teams.bin').read_bytes() == history('TEAM#001'),
                   "Alice's Teams codes were not kept")
            expect((sd / 'slippwii/direct-codes.bin').read_bytes() == history('SAMM#789'), "Bob's Direct codes not in place")
            expect('LUCKYSTATS change from ALIC-123.json' in out, "Lucky Stats not told before the switch, with Alice's file", out)
            expect(out.index('LUCKYSTATS') < out.index('Signed in as Bob'), 'Lucky Stats told after the switch', out)
            expect(not (sd / 'slippwii/teams-codes.bin').exists(), "Alice's Teams codes left for Bob")
        case("switching: the account signed in is saved first, with its codes; the new one's codes take their place",
             switch_saves_first)

        def sign_in_already():
            sd, _ = card(user=ALICE)
            out = run('menu', sd, answers='AB')
            expect('Alice (ALIC#123) is signed in.' in out, 'no message', out)
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'changed')
            expect('LUCKYSTATS' not in out, 'Lucky Stats told of a change that was none', out)
        case('A on the account signed in: nothing changes', sign_in_already)

        def damaged_not_signed_in():
            sd, _ = card(saved=[('broken.json', b'{"uid":"x"}'), ('BOBB-456.json', BOB)])
            out = run('menu', sd, answers='DAB')  # (by name: Bob, then broken.json)
            expect('broken.json' in out and 'damaged' in out, 'not shown as damaged', out)
            expect('broken.json is not a Slippi account.' in out, 'no message', out)
            expect(not (sd / 'slippwii/user.json').exists(), 'signed in with a damaged file')
        case('a damaged file in accounts/: shown as damaged, and not signed in with', damaged_not_signed_in)

        def duplicates_once():
            sd, _ = card(user=BOB, saved=[('BOBB-456.json', BOB), ('bob-copy.json', BOB)])
            out = run('menu', sd, answers='B')
            rows = [line for line in out.splitlines() if 'BOBB#456' in line and line.startswith('SCREEN')]
            expect(len(rows) == 1, 'the same account listed twice', out)
        case('the same account saved twice: listed once', duplicates_once)

        def empty_help():
            sd, _ = card()
            out = run('menu', sd, answers='B')
            expect('No accounts saved on this card yet.' in out and 'slippwii/accounts/ on the SD card.' in out,
                   'no help', out)
        case('nothing saved: the screen says how to add an account', empty_help)

        def scrolling():
            saved = [(f'P{i:03d}-000.json', account(f'Player {i:02d}', f'P{i:03d}#000')) for i in range(14)]
            sd, _ = card(saved=saved)
            out = run('menu', sd, answers='D' * 13 + 'AB')
            expect('(more below)' in out and '(more above)' in out, 'no scrolling markers', out)
            expect(header(out) == 'HEADER+ Account : P013#000', 'the last one was not signed in', out)
        case('more accounts than fit: the list scrolls', scrolling)

        def write_fails():
            sd, _ = card(user=ALICE, saved=[('BOBB-456.json', BOB)])
            acc = sd / 'slippwii/accounts'
            acc.chmod(stat.S_IRUSR | stat.S_IXUSR)
            try:
                out = run('menu', sd, answers='DAB')
            finally:
                acc.chmod(stat.S_IRWXU)
            expect('Could not write to the SD card: nothing changed.' in out, 'no message', out)
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'switched without saving Alice')
            expect(header(out) == 'HEADER+ Account : Alice (ALIC#123)', 'header', out)
        case("a drive that can't be written: still signed in as before, and told", write_fails)

        def codes_write_fails():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB)],
                         files={'slippwii/direct-codes.bin': history('ALIV#001'),
                                'slippwii/accounts/BOBB-456.direct.bin': history('BOBS#999')})
            (sd / 'slippwii/accounts/ALIC-123.direct.bin.new').mkdir()  # (Alice's codes can't be written)
            out = run('menu', sd, answers='DAB')
            expect('Could not write to the SD card: nothing changed.' in out, 'no message', out)
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'switched without saving Alice', out)
            expect((sd / 'slippwii/direct-codes.bin').read_bytes() == history('ALIV#001'), "Alice's codes lost", out)
        case("Alice's codes can't be saved: not switched, her codes where they were", codes_write_fails)

        def stray_usb_account():
            sd, usb = card(user=ALICE, saved=[('ALIC-123.json', ALICE)], usb=True)
            (usb / 'slippwii/user.json').write_bytes(SAM)
            out = run('menu', sd, usb=usb, game_dev='usb', answers='XB')
            expect(not (usb / 'slippwii/user.json').exists(), 'user.json left on the USB drive', out)
            expect((sd / 'slippwii/accounts/SAMM-789.json').read_bytes() == SAM, "Sam's login (only on USB) lost", out)
        case("sign out with another account's user.json on the USB drive: that one saved first", stray_usb_account)

        def saved_copy_refreshed():
            old = account('Old Alice', 'ALIC#123')
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', old)])
            out = run('menu', sd, answers='XB')
            expect((sd / 'slippwii/accounts/ALIC-123.json').read_bytes() == ALICE,
                   "accounts/ kept the older copy, not user.json as it was", out)
        case('signing out: the saved copy is user.json as it was, not an older one', saved_copy_refreshed)

        def power_cut_accounts():
            acc = 'slippwii/accounts/'
            sd, _ = card(saved=[('ALIC-123.json', ALICE)],
                         files={acc + 'BOBB-456.json.new': BOB, acc + 'BOBB-456.direct.bin.new': history('BOBS#999'),
                                acc + 'ALIC-123.json.new': b'{"uid":"half wri',
                                acc + 'SAMM-789.json.new': b'{"uid":"half wri'})
            out = run('header', sd)
            a = sd / acc
            expect((a / 'BOBB-456.json').read_bytes() == BOB, 'Bob not put back', out)
            expect((a / 'BOBB-456.direct.bin').read_bytes() == history('BOBS#999'), "Bob's codes not put back", out)
            expect((a / 'ALIC-123.json').read_bytes() == ALICE and not (a / 'ALIC-123.json.new').exists(),
                   'a half-written copy beside a whole file: not removed, or used', out)
            expect(not (a / 'SAMM-789.json').exists(), 'a half-written file put in place', out)
            expect(header(out) == 'HEADER! Account : none (2 saved)', 'header', out)
        case('a power cut while saving in accounts/: whole files put back, half-written ones not', power_cut_accounts)

        def power_cut():
            sd, _ = card(saved=[('BOBB-456.json', BOB)], files={'slippwii/user.json.new': BOB})
            out = run('header', sd)
            expect(header(out) == 'HEADER+ Account : Bob (BOBB#456)', 'not recovered', out)
            expect((sd / 'slippwii/user.json').read_bytes() == BOB and not (sd / 'slippwii/user.json.new').exists(),
                   'user.json.new not put in place')
        case('a power cut between writing and placing user.json: finished at the next start', power_cut)

        def others_new_files():
            sd, _ = card(user=ALICE, files={'slippwii/netplay.gct': b'old', 'slippwii/netplay.gct.new': b'new',
                                            'slippwii/NOTICE.txt.new': b'only'})
            run('header', sd)
            expect((sd / 'slippwii/netplay.gct.new').read_bytes() == b'new', "the updater's netplay.gct.new removed")
            expect((sd / 'slippwii/NOTICE.txt.new').read_bytes() == b'only', "the updater's NOTICE.txt.new touched")
            expect((sd / 'slippwii/netplay.gct').read_bytes() == b'old', 'netplay.gct replaced')
        case("the start's repair leaves other files' NAME.new alone (the updater's)", others_new_files)

        # ---- signing out ----

        def sign_out_both_drives():
            sd, usb = card(user=ALICE, saved=[('ALIC-123.json', ALICE)], usb=True,
                           files={'slippwii/direct-codes.bin': history('ZZZZ#001')})
            (usb / 'slippwii/user.json').write_bytes(ALICE)
            (usb / 'slippwii/direct-codes.bin').write_bytes(history('XXXX#003'))
            out = run('menu', sd, usb=usb, game_dev='usb', answers='XB')
            expect('Signed out. Alice is still saved here.' in out, 'no message', out)
            expect('LUCKYSTATS change from ALIC-123.json' in out, 'Lucky Stats not told of the sign-out', out)
            expect(header(out) == 'HEADER! Account : none (1 saved)', 'header', out)
            for d in (sd, usb):
                expect(not (d / 'slippwii/user.json').exists(), f'user.json left on {d.name}')
                expect(not (d / 'slippwii/direct-codes.bin').exists(), f'the codes left on {d.name}')
            expect((sd / 'slippwii/accounts/ALIC-123.direct.bin').read_bytes() == history('XXXX#003', 'ZZZZ#001'),
                   "not both drives' codes kept (the game drive's, the USB drive's, first)")
        case("sign out: user.json and the codes off both drives; the account and both drives' codes kept",
             sign_out_both_drives)

        def sign_out_unsaved():
            sd, _ = card(user=ALICE)
            out = run('menu', sd, answers='XB')
            expect((sd / 'slippwii/accounts/ALIC-123.json').read_bytes() == ALICE, 'Alice lost by signing out', out)
        case('sign out of an account only in user.json: it is saved first', sign_out_unsaved)

        def sign_out_and_back():
            sd, _ = card(user=ALICE, files={'slippwii/direct-codes.bin': history('ZZZZ#001')})
            run('menu', sd, answers='XB')
            out = run('menu', sd, answers='AB')
            expect(header(out) == 'HEADER+ Account : Alice (ALIC#123)', 'not signed in again', out)
            expect((sd / 'slippwii/direct-codes.bin').read_bytes() == history('ZZZZ#001'), 'her codes did not come back')
        case('sign out, then in again: the same account, with its codes', sign_out_and_back)

        def sign_out_nobody():
            sd, _ = card(saved=[('BOBB-456.json', BOB)])
            out = run('menu', sd, answers='XB')
            expect('Nobody is signed in.' in out, 'no message', out)
            expect('LUCKYSTATS' not in out, 'Lucky Stats told of a change that was none', out)
        case('sign out with nobody signed in: told so', sign_out_nobody)

        # ---- forgetting ----

        def forget_confirmed():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB),
                                            ('BOBB-456.direct.bin', history('SAMM#789'))])
            out = run('menu', sd, answers='DYAB')
            expect('Forget Bob (BOBB#456)?' in out and 'Bob was removed from this Wii.' in out, 'no question', out)
            expect(not (sd / 'slippwii/accounts/BOBB-456.json').exists(), 'Bob still saved')
            expect(not (sd / 'slippwii/accounts/BOBB-456.direct.bin').exists(), "Bob's codes still there")
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'Alice signed out')
            expect('LUCKYSTATS' not in out, 'Lucky Stats told of a change: Alice is still signed in', out)
        case('forget, A: the account and its codes are deleted', forget_confirmed)

        def forget_everything_of_it():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB),
                                            ('BOBB-456.luckystats.txt', b'key=l7u_' + b'0' * 64),
                                            ('BOBB-456-2.json', SAM)])
            out = run('menu', sd, answers='DYAB')
            expect('Forget Bob (BOBB#456)?' in out, 'not Bob', out)
            left = sorted(p.name for p in (sd / 'slippwii/accounts').iterdir())
            expect(left == ['ALIC-123.json', 'BOBB-456-2.json'], f'accounts/ after: {left}', out)
        case("forget: every NAME.* of the account goes (its Lucky Stats key too), another account's name stays",
             forget_everything_of_it)

        def forget_kept():
            sd, _ = card(saved=[('BOBB-456.json', BOB)])
            out = run('menu', sd, answers='YBB')
            expect('Forget Bob (BOBB#456)?' in out, 'no question', out)
            expect((sd / 'slippwii/accounts/BOBB-456.json').exists(), 'deleted after B')
        case('forget, B: nothing is deleted', forget_kept)

        def forget_signed_in():
            sd, usb = card(user=ALICE, saved=[('ALIC-123.json', ALICE)], usb=True,
                           files={'slippwii/direct-codes.bin': history('ZZZZ#001')})
            (usb / 'slippwii/user.json').write_bytes(ALICE)
            out = run('menu', sd, usb=usb, answers='YAB')
            expect(header(out) == 'HEADER! Account : none (online off)', 'still signed in', out)
            expect('LUCKYSTATS change from ALIC-123.json' in out, 'Lucky Stats not told of the sign-out', out)
            for d in (sd, usb):
                expect(not (d / 'slippwii/user.json').exists(), f'user.json left on {d.name}')
            expect(not (sd / 'slippwii/accounts/ALIC-123.json').exists(), 'still saved')
            expect(not (sd / 'slippwii/direct-codes.bin').exists(), 'her codes left')
        case('forget the account signed in: signed out too, on both drives', forget_signed_in)

        def forget_damaged():
            sd, _ = card(saved=[('broken.json', b'not json')])
            out = run('menu', sd, answers='YAB')
            expect('Delete broken.json?' in out, 'no question', out)
            expect(not (sd / 'slippwii/accounts/broken.json').exists(), 'not deleted')
        case('forget a damaged file: it is deleted', forget_damaged)

        # ---- the copy script's old backups ----

        def old_backups():
            backups = {'slippwii/user.json.old-20261101-120000': BOB, 'slippwii/user.json.old-20261103-120000': ALICE}
            sd, _ = card(user=ALICE, files=backups)
            out = run('menu', sd, answers='B')
            expect('BOBB#456' not in out and not (sd / 'slippwii/accounts').exists(), 'a backup taken in', out)
            sd, _ = card(files=backups)
            out = run('start', sd)
            expect('PICKED 0' in out and 'Who is playing?' not in out, 'asked because of backups', out)
            left = sorted(p.name for p in (sd / 'slippwii').iterdir() if p.name.startswith('user.json.old'))
            expect(len(left) == 2, f'left: {left}')
        case("the copy script's user.json.old-* backups: left alone, not accounts", old_backups)

        # ---- at Melee's start ----

        def start_pick():
            sd, _ = card(saved=[('BOBB-456.json', BOB), ('SAMM-789.json', SAM)])
            out = run('start', sd, answers='DA')
            expect('Who is playing?' in out and 'PICKED 1' in out, 'no question', out)
            expect((sd / 'slippwii/user.json').read_bytes() == SAM, 'Sam not signed in')
            expect('LUCKYSTATS change from -' in out, 'Lucky Stats not told of the sign-in', out)
        case("Melee's start, saved accounts, nobody signed in: A signs in the one picked", start_pick)

        def start_none():
            sd, _ = card(saved=[('BOBB-456.json', BOB), ('SAMM-789.json', SAM)])
            out = run('start', sd, answers='B')
            expect('PICKED -1' in out and not (sd / 'slippwii/user.json').exists(), 'B', out)
            sd, _ = card(saved=[('BOBB-456.json', BOB)])
            out = run('start', sd)
            expect('PICKED -2' in out and 'Who is playing?' not in out, 'asked with one account saved', out)
            sd, _ = card()
            out = run('start', sd)
            expect('PICKED 0' in out and 'Who is playing?' not in out, 'asked with nothing saved', out)
            sd, _ = card(user=ALICE)
            out = run('start', sd)
            expect('PICKED 1' in out and 'Who is playing?' not in out, 'asked when signed in', out)
        case("Melee's start: B is no account; not asked with fewer than two saved, or someone signed in", start_none)

        # ---- Lucky Stats: whose key sends whose games (the real luckystats.c, the uploads faked) ----

        def key(tail):
            return f'key=l7u_{tail:064d}\n'.encode()

        def lucky(what, sd, usb=None, answers='', send=1, runs='', dropped=0):
            env = dict(os.environ, SW_SD=str(sd), SW_GAME_DEV='sd', SW_ANSWERS=answers, SW_LS_SEND=str(send),
                       SW_LS_RUN=runs, SW_LS_DROPPED=str(dropped))
            if usb:
                env['SW_USB'] = str(usb)
            res = subprocess.run([str(ls_exe), what], env=env, capture_output=True, text=True)
            if args.v:
                print(res.stdout)
            if res.returncode != 0:
                raise Fail(f'exit {res.returncode}\n{res.stdout}{res.stderr}')
            if 'secret-key' in res.stdout:
                raise Fail('a play key was shown on the screen\n' + res.stdout)
            return res.stdout

        def runs_of(out):
            return [line for line in out.splitlines() if line.startswith(('LSRUN', 'LSDROP'))]

        def own_key_first():
            sd, usb = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('ALIC-123.luckystats.txt', key(1111))], usb=True,
                           files={'slippwii/luckystats.txt': key(9999)})
            out = lucky('start', sd, usb=usb, runs='ok1')
            expect(runs_of(out) == ['LSRUN key=...1111 account=ALIC-123.json devs=3 home=0'], "not Alice's own key", out)
            expect('1 new game sent to Lucky Stats.' in out, 'not said', out)
        case("Lucky Stats: an account's own key, not the card's, sends its games (SD and USB, the sent list on SD)",
             own_key_first)

        def card_key_otherwise():
            sd, _ = card(user=BOB, saved=[('BOBB-456.json', BOB), ('ALIC-123.json', ALICE),
                                          ('ALIC-123.luckystats.txt', key(1111))],
                         files={'slippwii/luckystats.txt': key(9999)})
            out = lucky('start', sd, runs='ok1')
            expect(runs_of(out) == ['LSRUN key=...9999 account=BOBB-456.json devs=1 home=0'], "not the card's key", out)
        case("Lucky Stats: an account with no key of its own uses the card's", card_key_otherwise)

        def no_key_nothing():
            sd, _ = card(user=BOB, saved=[('BOBB-456.json', BOB), ('ALIC-123.json', ALICE),
                                          ('ALIC-123.luckystats.txt', key(1111))])
            out = lucky('start', sd, runs='ok1')
            expect(runs_of(out) == [] and 'Lucky Stats' not in out, "sent with another account's key, or a screen", out)
        case("Lucky Stats: no key for this account and none on the card: nothing runs, nothing shown (not another's key)",
             no_key_nothing)

        def not_saved_yet():
            sd, _ = card(user=ALICE, files={'slippwii/luckystats.txt': key(9999)})
            out = lucky('start', sd, runs='ok1')
            expect(runs_of(out) == ['LSRUN key=...9999 account=- devs=1 home=0'], "not the card's key", out)
        case("Lucky Stats: an account signed in but not saved in accounts/ yet uses the card's key", not_saved_yet)

        def bad_key_file_named():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('ALIC-123.luckystats.txt', b'key=not-a-key\n')],
                         files={'slippwii/luckystats.txt': key(9999)})
            out = lucky('start', sd, runs='ok1')
            expect(runs_of(out) == [] and 'slippwii/accounts/ALIC-123.luckystats.txt has no upload key.' in out,
                   "the account's own file not named, or the card's key used instead", out)
            sd, _ = card(user=BOB, saved=[('BOBB-456.json', BOB)], files={'slippwii/luckystats.txt': b'l7u_123\n'})
            out = lucky('start', sd, runs='ok1')
            expect('slippwii/luckystats.txt has no upload key.' in out, "the card's file not named", out)
        case("Lucky Stats: a key file with no key is named, the account's own or the card's", bad_key_file_named)

        def switch_sends_old_first():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB),
                                            ('ALIC-123.luckystats.txt', key(1111))],
                         files={'slippwii/luckystats.txt': key(9999)})
            out = lucky('menu', sd, answers='DAB', send=0, runs='ok1')
            expect(runs_of(out) == ['LSRUN key=...1111 account=ALIC-123.json devs=1 home=0',
                                    'LSDROP account=ALIC-123.json devs=1'], "not Alice's key, then the drop, as Alice", out)
            expect(out.index('1 new game sent') < out.index('Signed in as Bob (BOBB#456).'), 'sent after the switch', out)
            expect('will not be sent' not in out, 'a drop said with nothing dropped', out)
            expect((sd / 'slippwii/user.json').read_bytes() == BOB, 'Bob not signed in')
        case("Lucky Stats, switching: the waiting game goes with the old account's key, before the switch", switch_sends_old_first)

        def switch_after_skip():
            sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('BOBB-456.json', BOB),
                                            ('ALIC-123.luckystats.txt', key(1111))])
            out = lucky('menu', sd, answers='DAB', send=0, runs='cancel', dropped=1)
            expect(runs_of(out) == ['LSRUN key=...1111 account=ALIC-123.json devs=1 home=0',
                                    'LSDROP account=ALIC-123.json devs=1'], 'not run, then dropped, as Alice', out)
            expect('1 game not sent to Lucky Stats yet will not be sent.' in out and
                   'They were played before this account change.' in out, 'the drop not said', out)
            expect(out.index('will not be sent') < out.index('Signed in as Bob (BOBB#456).'), 'said after the switch', out)
        case("Lucky Stats, switching after Skip: what was left is written down as never sent, and said", switch_after_skip)

        def change_without_key():
            sd, _ = card(user=BOB, saved=[('BOBB-456.json', BOB), ('ALIC-123.json', ALICE),
                                          ('ALIC-123.luckystats.txt', key(1111))])
            out = lucky('menu', sd, answers='UAB', send=0, runs='ok1', dropped=1)
            expect(runs_of(out) == ['LSDROP account=BOBB-456.json devs=1'], 'run with a key, or not dropped', out)
            expect('Lucky Stats' not in out, 'a Lucky Stats screen with no key', out)
            expect((sd / 'slippwii/user.json').read_bytes() == ALICE, 'Alice not signed in')
        case("Lucky Stats, switching from an account with no key: Bob's games are never sent with Alice's, and nothing is shown",
             change_without_key)

        def sign_out_and_forget_send_first():
            for answers, title in (('XB', 'sign out'), ('YAB', 'forget')):
                sd, _ = card(user=ALICE, saved=[('ALIC-123.json', ALICE), ('ALIC-123.luckystats.txt', key(1111))])
                out = lucky('menu', sd, answers=answers, send=0, runs='ok1')
                expect(runs_of(out) == ['LSRUN key=...1111 account=ALIC-123.json devs=1 home=0',
                                        'LSDROP account=ALIC-123.json devs=1'], f'{title}: not with her key first', out)
                expect('SIGNED -' in out, f'{title}: still signed in', out)
        case("Lucky Stats: sign out, and forgetting the account signed in, send with its key first", sign_out_and_forget_send_first)

    print('PASS' if not failures else f'{failures} FAILED')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

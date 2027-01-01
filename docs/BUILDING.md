# Building SlippWii

The build runs on Windows 10/11 from **Git Bash**, with **Python 3.14** (the toolchain fetcher uses
its `compression.zstd`).

```sh
python tools/fetch_devkitpro.py      # a portable devkitPPC r47.1, devkitARM r66 and libogc 2.13.0 in .toolchain/
sh tools/build.sh                    # builds Nintendont: dist/sd/apps/SlippWii/boot.dol
```

That builds with the game's codes as committed (`Nintendont/kernel/gecko/g_online_boot.bin`).
**Rebuilding those codes** (`python tools/build_online_boot.py`: after a change to the rollback
engine or anything else that runs inside Melee, and for every test build of the Wii harness) reads
Slippi's own source, which is not in this repository. Clone it twice beside `tools/`:

```sh
git clone https://github.com/project-slippi/slippi-ssbm-asm slippi-ssbm-asm
git -C slippi-ssbm-asm checkout fcf47f1          # the bootloader
git clone https://github.com/project-slippi/slippi-ssbm-asm slippi-ssbm-asm-next
git -C slippi-ssbm-asm-next checkout d0ce23a     # Slippi 3.7.0's codes: the offsets the engine uses
```

`make` can't handle spaces in paths, so if the path has one, `build.sh` maps the repository to drive
`W:` (`subst`), and stops if `W:` already maps to another checkout. It builds with `-j1`: the upstream Makefile can compile `MeleeCodes.c` before the Gecko headers it
includes have been generated.

## The parts

| Path | What |
|---|---|
| `Nintendont/` | Slippi Nintendont with SlippWii's changes; the online client is `kernel/slippi_online/` (see its README) |
| `Nintendont/kernel/gecko/g_online_boot.bin` | Codes installed in Melee: Slippi's bootloader, the crash reporter, the online settings, the ping display and rollback's savestate engine. Rebuild with `python tools/build_online_boot.py` (committed; `--stall`, `--heartbeat` and `--autoplay` make diagnostic and test builds, `--no-rollback` one without the engine) |
| `tools/css_delay/` | The online settings on the character select screen: delay, rumble, ping display (C, built position independent by `tools/pic_code.py`) |
| `tools/ping_display/` | The ping in a game's top left corner (the same kind of code) |
| `tools/text_args/` | Keeps a text format's `%s` from reading a wild address (the same kind of code; see `HOW_IT_WORKS.md`) |
| `tools/test_loader_settings.py` | The loader's settings file on a PC: what the menu saves comes back on the next start |
| `tools/ppc/` | The crash reporter and diagnostics (PowerPC assembly) |
| `tools/rollback/` | The savestate engine for rollback on the Wii ([ROLLBACK.md](ROLLBACK.md)) |
| `Nintendont/loader/source/slippwii.c`, `vcdiff.c` | Before Melee starts: the account check, and Slippi's menu patches applied to the disc (first start) |
| `Nintendont/loader/source/disc_check.c`, `common/include/DiscHandoff.h`, `kernel/slippi_online/so_disc.c` | The disc image checked as vanilla Slippi checks it: its MD5 (Slippi Dolphin's list of images known to desync, Ranked's `isoHash`) and SHA-1 (the Slippi Launcher's verdict), read once at the first online boot with the file (B skips it; Game Info's *Verify MD5* reads the same) and kept bound to the file (`slippwii/disc-check.txt`); each boot hands the kernel what it knows, `so_ranked_prereq` says whether Ranked can search, and `so_disc_search_refusal` refuses an image known to desync in Unranked, Ranked and Party, as Dolphin |
| `Nintendont/loader/source/accounts.c` | The Slippi accounts saved on the card: the header's *Account* line, *Slippi Account* (sign in, sign out, forget), and who plays when nobody is signed in |
| `tools/test_loader_accounts.py`, `tools/test_copy_account.py` | The accounts on a PC (fake SD and USB folders, scripted buttons), and the account-copy script (needs PowerShell) |
| `release/` | What goes on the SD card besides the app: the Homebrew Channel icon and `meta.xml`, the account-copy script |
| `tools/slippi_files.py` | Slippi's pinned files; `netplay.gct`, and a PC-side patcher for development |
| `tools/slippi_version.py` | Which Slippi the checkout builds for: 3.6.4, or the version after it ([NEXT_SLIPPI.md](NEXT_SLIPPI.md)) |
| `Nintendont/loader/source/hsd_links.c`, `tools/hsd_links.py` | The next Slippi's two game files whose pictures and models are links into the disc: resolved on the Wii, and the same in Python |
| `forwarder/` | The SlippWii Forwarder: what Priiloader installs to start SlippWii from the card ([its README](../forwarder/README.md)); `build.sh` builds it into `dist/sd/apps/SlippWii Forwarder/` |
| `tools/make_release.py` | The release zip (the SD card's files, with the manifest of what the Wii must make) |
| `tools/make_beta.py` | A beta's zip, as rollback's betas were: an app alone (`apps/SlippWii-Rollback`), beside an installed SlippWii |
| `tools/menu_shot.py` | A picture of the loader's Slippi Settings page from a capture card, with nobody at the console |
| `Nintendont/loader/source/update.c`, `update/` | *Check for Updates*: the Wii's part (network, card, screen), and the part a PC can test (the signed manifest, HTTPS, the zip, the update streams) |
| `tools/build_bearssl.py` | BearSSL, the updater's TLS library: its pinned source built for the Wii into `Nintendont/loader/extlibs` (committed) |
| `tools/sign_update.py` | The release key, and a release's signed `update.txt` |
| `tools/test_update.py` | The updater's core on a PC: signatures, a web server playing GitHub, a folder playing the card |
| `Nintendont/loader/source/luckystats.c`, `luckystats/` | Uploads to Lucky Stats: the Wii's part, and the part a PC can test (what is sent, HTTPS with the certificate checked) |
| `tools/make_luckystats_roots.py` | The authorities those uploads trust (`ls_roots.inc`) |
| `tools/test_luckystats.py` | The uploads on a PC: two web servers and a certificate authority of its own, folders playing the drives, power cuts |
| `tools/update_wii_test.py` | The updater on a Wii with nobody there: a test build, a server on the PC, a capture card |
| `tools/online_selftest.py`, `tools/sweep/`, `tools/wii_mirror.py`, `tools/slp_compare.py` | Test tools |

## Tests

```sh
cd Nintendont/kernel/slippi_online && sh tests/run_tests.sh      # unit tests (needs a host gcc)
sh Nintendont/kernel/slippi_online/tests/pc/build.sh            # the client built for Windows (MinGW gcc)
python tools/online_selftest.py pc --game                       # the client vs a fake Melee and opponent
python tools/online_selftest.py pc --game --rollback 2          # the same, rolling back (docs/ROLLBACK.md)
python tools/rollback/test/run.py                               # the savestate engine vs a simulated Wii
python tools/test_update.py [--live]                            # the updater's core (--live: a download from GitHub)
python tools/test_luckystats.py                                 # the Lucky Stats uploads (Linux, macOS)
python tools/test_loader_slippwii.py --iso Melee.iso --zip dist/SlippWii-vX.zip   # the loader's file making, on a PC
python tools/test_loader_accounts.py                            # the accounts: sign in, out, forget, the codes with them
python tools/test_copy_account.py                               # the account-copy script (PowerShell; pwsh on macOS/Linux)
python tools/test_hsd_links.py --iso Melee.iso                  # the next Slippi's linked files, C and Python
python tools/test_disc_check.py [--iso Melee.iso]               # Ranked's disc digest, its cache and the kernel's block
```

The unit tests run twice, as a build for each Slippi version (`SO_SLIPPI_NEXT`).

`online_selftest.py pc` queues the client over the test matchmaking service (`so_pc_lobby_mm.exe`
from `tests/pc/build.sh`, with TLS and STUN stand-ins), against a fake Dolphin peer
(`slippi_fake_peer.exe`, from the Melee 3DS port's Slippi tools); point `--tools` at it.
`--port-offset N` moves every port it uses, beside a harness run that holds the usual ones. Without
gcc, `pip install ziglang` and set `CC="python -m ziglang cc"` (for the Windows build, add
`-target x86_64-windows-gnu`).

## On a Wii

Leave the SD card in the Wii, open the Homebrew Channel, and send a build over the network:

```sh
export SLIPPWII_WII_IP=192.168.1.50    # your Wii's address
python tools/online_selftest.py watch --boot    # sends boot.dol and records the Wii's log
```

The log only goes to your PC (`log_host` in `SD:/slippwii/config.ini`, which `online_selftest.py
setup --real` writes). Release builds log nothing.

## A release

Changes reach `main` by pull request (squash-merged); a release is made from `main` by the
maintainer, who holds the release key.

1. Bump `SLIPPWII_VERSION` in `Nintendont/common/include/Metadata.h` and `<version>` in
   `release/apps/SlippWii/meta.xml`, and add a `CHANGELOG.md` entry.
2. `python tools/build_online_boot.py`, `sh tools/build.sh`, then commit.
3. `python tools/make_release.py X.Y.Z --iso Melee.iso --note "What is new"` makes
   `dist/SlippWii-vX.Y.Z.zip` (the disc gives the patched files' CRC-32s for the manifest; nothing
   else of it is kept) and `dist/update.txt`, which installed copies read when a player presses
   *Check for Updates*: the version, the zip's SHA-256 and the notes, signed with the release key.
4. Attach both files to a GitHub release tagged `vX.Y.Z`, `update.txt` under exactly that name, and
   make it the latest release: `releases/latest/download/update.txt` is the address the Wii asks.
   A pre-release is never "latest", so a beta reaches only those who chose its stream (below).

**A pre-release for an update stream** (*Update Stream* in the settings) is made the same way, with its two
files. Its tag is `vX.Y.Z-NAME.N`, as `v1.10.0-beta.4`: NAME is the stream, up to 12 small letters and digits
starting with a letter, and N counts up. A new NAME makes a new stream, which *Check for Updates* finds by
itself. Mark it as a pre-release on GitHub, and attach its `update.txt`: without it the Wii can only say that
the version is out. For a zip made without one,
`python tools/sign_update.py manifest ZIP X.Y.Z-NAME.N --note "What is new"` writes it. Two streams
may share an X.Y.Z: N is only compared within a stream, and who changes stream gets the chosen one's.

**The release key** signs `update.txt` (`tools/sign_update.py`; ECDSA P-256). Its private half is
one file on the release maker's PC, outside the repo (`SLIPPWII_UPDATE_KEY`, or
`.slippwii/update-key.pem` in the home folder); its public half is compiled into the loader
(`Nintendont/loader/source/update/upd_key.h`). An installed SlippWii installs nothing that is not
signed with it, whatever server answers: without the key no release reaches the Wiis by themselves
(they fall back to the SD card), and a new key is only known to copies installed after it. Keep a
copy of it somewhere safe.

**The zip's layout is a promise to installed copies.** The updater installs the app, Slippi's files
and the notes beside them, and refuses a release with any other file in it (`update_allows` in
`make_release.py`, `upd_name_allowed` in `upd_core.c`): a new kind of file needs the rule changed
one release before the file comes.

**A beta**, as rollback's three were before 1.4.0, is the app alone, as `apps/SlippWii-Rollback`
("SlippWii Rollback (beta)"), beside an installed SlippWii whose `slippwii` folder it uses. With
`SLIPPWII_VERSION` at the beta's version and a clean tree, `python tools/make_beta.py X.Y.Z-beta.N`
builds it, puts the repo's files back and writes
`build/release-beta/SlippWii-Rollback-vX.Y.Z-beta.N.zip`. It is tagged on a squashed commit on top
of `main` and published as a pre-release. (The script's app name and folder are the rollback
betas': change them for a beta of something else.)

`python tools/test_vcdiff_c.py --iso Melee.iso` checks the loader's patch decoder against the
Python one (needs a host `gcc`).

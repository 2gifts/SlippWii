# SlippWii Forwarder

A small program that starts `apps/SlippWii/boot.dol`, made to be installed in
[Priiloader](https://github.com/DacoTaco/priiloader) so that a Wii goes from power-on straight into
SlippWii.

## Why not install SlippWii itself

Priiloader's *Load/Install File* copies the chosen .dol into the Wii's internal storage
(`/title/00000001/00000002/data/main.bin`), and *Autoboot: Installed File* starts that copy at
every boot (`InstallLoadDOL()` and `AutoBootDol()` in Priiloader's
`src/priiloader/source/main.cpp`).
SlippWii's *Check for Updates* writes the new release to the card, so an installed SlippWii would
keep starting the old version and offer the same update every time.

Priiloader also starts the copy with `argv[0]` set to that internal path. SlippWii finds its folder
from `argv[0]`, and *Check for Updates* chooses the device to write to from it
(`Nintendont/loader/source/update.c`).

The forwarder never changes, so it's installed once. At each start it loads SlippWii from the
card, and passes `argv[0]` as the Homebrew Channel would (`sd:/apps/SlippWii/boot.dol`).

## What it does

1. Looks for `apps/SlippWii/boot.dol` on the SD card, then on a USB drive. It reads it into MEM2
   (at `0x92000000`).
2. Copies the booter (`booter/`, 400 bytes, built into the forwarder) to `0x93000000`, and
   `argv[0]` in libogc's form to `0x93200000`.
3. Shuts the system down and jumps to the booter. The booter copies the .dol's sections into place,
   clears its BSS, puts `argv` at the entry point + 8, where libogc's startup reads it, and starts
   SlippWii.

The IOS isn't reloaded: libogc 2.13's startup doesn't, and `meta.xml` has `<no_ios_reload/>` and
`<ahb_access/>`, which Priiloader stores with the installed file. So SlippWii starts as it does from
the Homebrew Channel.

If SlippWii isn't found, or its .dol is cut short, it says so for 10 seconds and goes to the Wii
Menu. It sets Priiloader's "Pune" magic word first, so Priiloader doesn't autoboot the forwarder
again.

The forwarders that came before this one work the same way: jmlee337's
[Nintendont Forwarder for Priiloader](https://github.com/jmlee337/Nintendont-Forwarder-for-Priiloader),
and Slippi Nintendont's (`Nintendont/ci/slippi-nintendont-forwarder/`). They look only in
Nintendont's folders, pass no `argv`, and ship the booter as a binary. This forwarder builds its
booter from source, after Dimok and Segher Boessenkool's GPLv2 app booter (WiiFlow's
`resources/app_booter`).

## Install (on the Wii)

1. Extract `SlippWii-Forwarder.zip` from the [release page](https://github.com/2gifts/SlippWii/releases/latest)
   onto the SD card, next to SlippWii. (Built it yourself? `sh tools/build.sh --sd E: --forwarder` copies both.)
2. Hold Reset while turning the Wii on to enter Priiloader. Choose *Load/Install File*, pick
   *SlippWii Forwarder*, and install it.
3. In Priiloader's *Settings*, set *Autoboot* to *Installed File*.

The forwarder also shows in the Homebrew Channel, and starting it there starts SlippWii.

## Build

`sh tools/build.sh` builds it with SlippWii, into `dist/sd/apps/SlippWii Forwarder/`. On its own:

```sh
. tools/env.sh && make -C forwarder                  # Windows, with tools/fetch_devkitpro.py's toolchain
docker run --rm --platform linux/amd64 -v "$PWD/forwarder":/work -w /work \
    nikhilnarayana/devkitpro-slippi:7 make           # anywhere with Docker (the same devkitPPC r47.1, libogc 2.13.0)
```

The output is `forwarder/build/forwarder.dol`. The build is reproducible: Docker gave the same
SHA-256 on two clean builds.

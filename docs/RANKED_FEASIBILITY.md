# Ranked on SlippWii: does it fit?

Task 04 of [RANKED_PLAN](RANKED_PLAN.md), 2026-12-12. Measured on v1.8.4 (`ebf09c60`; the kernel
and tools are identical at `80679a87`). Everything here comes from PC builds of this tree, the
runner's existing replays and logs, and players' problem reports. No Wii run, no farm job, and no
Slippi host was contacted.

**Verdict: Ranked fits in memory once reclaims are made (tier 3 below). It does not fit as the
code stands.** The kernel's code region has 3,596 bytes free and its data region has 940. A trial
link of four prototype modules (9 KB of code) overflowed the code region by 5,396 bytes. What is
left beside the prototypes, after each tier of measured reclaims, against an unprototyped
remainder estimated at 12 to 16 KB of code and 1 to 2 KB of strings:

| Tier (cumulative, each a trial link with the prototypes) | Code free | Data free | Against 12 to 16 KB |
|---|---|---|---|
| 0: v1.8.4 as it is | -5,396 | (link failed) | does not fit |
| 1: Triforce media board out, 3.6.4's ENet matchmaking out | 6,364 | 1,772 | does not fit |
| 2: and the Bluetooth stack built `-Os` | 14,820 | about 1,772 | marginal (+2.8 KB to -1.2 KB) |
| **3: and the selftest out of the kernel** | **19,964** | **5,228** | **fits, 4 to 8 KB to spare** |
| 4: and HID, USB built `-Os` (instead of or beside 3; the usbstorage half needs load times measured) | about 28,000 (22,940 measured without 3) | 2,060 without 3 | fits |

The heap and the worker's stack have the room. Memory is not the open question. Timing is: the
work does **not** fit in the windows between games by the guesses below, and nothing about it is
measured yet.

The open question is not memory. **Two things need a Wii before integration:**

- whether writing the spool to the card during a game costs frames (the replay stream has to
  leave the 2.5 MiB ring while the game plays);
- how fast the ARM compresses and encrypts the upload, which decides whether that work fits
  between games or spills into the next game or past the set (see "Windows between games").

## Base budgets of v1.8.4

These come from a scratch build of the tree with the runner's devkitARM r66, using the same
`make windows=1` as `tools/build.sh`. Sizes are read from `kernel.elf` (readelf) and `kernel.map`.

| Budget | Limit | Used | Free | Source |
|---|---|---|---|---|
| Kernel code region (`.text`, with the boot codes and BearSSL's tables) | 458,752 (0x70000) | 455,156 | **3,596** | kernel.ld `code` |
| Kernel data region (`.rodata` + `.data` + `.bss`) | 524,288 (0x80000) | 523,348 | **940** | kernel.ld `data`, `__bss_end` 0x12FEFC54 |
| Kernel linker stacks | 61,440 (0xF000) | 61,440 | **0** | kernel.ld: the 17 stacks fill `stack` exactly |
| Online heap (`so_alloc.h`) | 524,288 | peak 266 to 327 KB, 0 failures | about 185 KB at peak | `kernel heap peak` in 80 problem reports from 1.8.1 players. Not yet read on 1.8.4, whose kernel changes since 1.8.1 are small |
| The mm worker's stack (on the heap) | 16,384 | 6,076 (TLS handshake, matched) | 10,308 | `the worker's stack: N of 16384`: 537 lines in the runner's last 600 harness runs and 37 in players' reports; 6,076 is the highest |
| TLS handshake on the ARM | (none) | 630 to 700 ms, rarely up to 2.6 s | (none) | 286 harness runs and field reports; suite c030, AES-256-GCM with `br_aes_small` |
| IOS sockets at once | (no limit in the code) | netplay UDP, log UDP, mirror listen + client, broadcast UDP, plus mm TCP during a search | (none) | `socket(` call sites |
| File handles | FatFS `_FS_LOCK 0`: no table | a `FIL` is 80 bytes (`_FS_TINY`), caller-owned | (none) | sizeof probe built for the ARM |
| Boot codes, release | 40,556 | 40,112 | **444** | `build_online_boot.py`, matching the committed bin byte for byte |
| Boot codes, harness bot build (`--autoplay --small-engine`, delay buttons on) | 40,556 | 40,552 | **4** | autoplay built from a real run's plan in this tree |
| Boot codes, latency bot build (`--latency --small-engine --no-ping-display --no-text-args`) | 40,556 | 40,088 | 468 | the same |
| Boot codes, bot build without delay buttons (`--no-delay-buttons --no-ping-display`) | 40,556 | 42,056 without `--small-engine`, 35,712 with it | over by 1,500 without | see "Plan corrections" |
| Boot codes, `--show-ranked` | 40,556 | 40,096 | 460 | (16 bytes smaller than the release) |
| PPC scratch, EXI response capacity (plan item 9) | | **not measured** | | outside this study's PC builds |
| TLS roots | 6 (GTS R1-R4, ISRG X1, X2) | | | `so_tls_roots.inc`. Google Cloud Storage chains to GTS today (not checked live); an upload or GraphQL host on another root costs about 0.5 to 1 KB of code-region tables |

**Traps in reading `kernel.map`:**

- The 32,896-byte `.rodata.GCAMGetCARDName.str1.1` under `GCAM.o` is not the Triforce board's.
  It is every non-routed object's merged strings, filed under the first object that has any
  (`0x55` bytes of GCAM's own strings "before relaxing").
- `kernel.ld` sends `.rodata` to the code region only for BearSSL and the named `so_tls`, `so_ws`,
  `so_ws_frame`, `so_mm_ws`, `so_tcp`, `so_stun` and `so_stun_io` objects. **A new module's log
  lines and GraphQL text go to the data region**, which is the tighter of the two.

**The heap at 1.8.4, sizeof each object built for the ARM:**

| Object | Bytes |
|---|---|
| Session (mm worker's orders and results) | 13,792 |
| Worker stack | 16,384 |
| Tls | 23,392 |
| Ws | 10,268 |
| Io | 2,144 |
| Netplay | 27,392 |
| Socket rings (32 RxSlot of 1,552 bytes, 16 TxSlot of 1,568) | about 78,600 |
| Log ring and chunk | about 34,300 |
| GCT buffer | 65,536 |

## What Ranked adds

### Prototypes

The prototypes are in `tools/ranked_feasibility/`. They are feasibility code only: they are not
in the kernel's build list (the Makefile's wildcard covers `slippi_online/*.c` only) and are not
wired into anything. They were written for this study, with no third-party code and no licence
question. Each was compiled with the kernel's exact flags (`-Os -mcpu=arm926ej-s -mbig-endian`,
as `slippi_online/`).

| Prototype | What it does | ARM text | rodata | State (heap) | Checked on a PC |
|---|---|---|---|---|---|
| `rf_gzip.c` | Streaming gzip (RFC 1951/1952): greedy LZ77 with a 2 KB window, 2 K hash heads, 16-deep chains, per-block dynamic Huffman (or fixed when shorter), CRC-32 by nibble table. No allocation and no static table | 4,928 (3,752 fixed-Huffman only) | 22 | 32,448 (`RfGz`, W=11, 4,096-symbol blocks) | 200 replays: every output is identical to the input after Python's `gzip.decompress` |
| `rf_http.c` | One HTTP/1.1 exchange over `so_tls_*`: POST or PUT, the body as a buffer or streamed in pieces, status and headers parsed, Content-Length or chunked body, no redirects, one deadline for everything | 1,508 | 160 | 1,560 (`RfHttp`) + a 1 KB request head on the stack | compiled only |
| `rf_report.c` | BD (369 bytes) to `reportOnlineGame` JSON (all 4 players), `reportOnlineMatchStatus`, the answer's `success`/`uploadUrl` through `so_json`. Damage is the f32's exact decimal by integer arithmetic (no float printf on the kernel) | 1,960 | 483 | none (about 0.9 KB of JSON per game) | 32,343 f32 patterns exact against Python `Decimal`; 7,668 refused (inf, NaN, ≥2^32); 0 wrong |
| `rf_spool.c` | A third reader of the replay ring (`SlippiMemoryRead`, which already checks command sizes from 0x35 and stops at 0x39) into a card file under `so_fs_lock`, with the UBJSON wrapper | 624 | 24 | about 4.8 KB (reader 552, 4 KB piece, `FIL` 80) | compiled only |
| **Total** | | **9,020** | **689** | about 39 KB while compressing | |

**Trial link (scratch tree, the four kept by `-u`):** `.text` ends at 0x12F71514, which is
**5,396 bytes over** the code region.

### Not prototyped

The rest is estimated from comparable modules already in the kernel:

| Part | Estimate | Comparable module |
|---|---|---|
| `so_ranked` lifecycle, generations and outbox | 3 to 4 KB | `so_mq.c` 1.1 KB, `so_client.c`'s state machine 7.6 KB |
| Assignment and rank-field validation | 2 to 3 KB | `so_mm_msg.c` 4.3 KB (all of matchmaking's messages) |
| EXI C0/C1/BF/C2/C4/E3/E4, B3 ranks and the BD/recovery hooks | 3 to 4 KB | `so_exi.c`'s handlers |
| Rank tiers and the personal-result query | 1.5 to 2 KB | `rf_report.c` 2 KB |
| Worker job queue (order, retries, reuse of the stream) | 1.5 to 2 KB | `so_mm_ws.c`'s session loop |
| 85/86 validation in `so_netplay.c` | about 1 KB | |
| **Total** | **12 to 16 KB** | the least supported number here: an estimate, not a build |

Together they come to **12 to 16 KB of code** and 1 to 2 KB of strings. The strings belong in
the data region unless they are routed to the code region in `kernel.ld`. All new state belongs
on the heap: the data region cannot hold it.

## Reclaims, each measured by a trial build

| Reclaim | Code freed | Data freed | Notes |
|---|---|---|---|
| Triforce media board (`GCAM.c`, `JVSIO.c`, `JVSIOMessage.c` stubbed) | 8,888 | 928 | The maintainer has said Triforce can go. A proper removal also drops its call sites in `Patch.c`, `DI.c` and `EXI.c` |
| 3.6.4's ENet matchmaking (`so_mm_start`'s body) | 2,872 | 512 | Reachable only with `mm_url` empty (a 3.6.4 config). Little else of 3.6.4 is left. **Side effects:** `online_selftest.py pc` without `--next-mm` uses the ENet fake server (`slippi_fake_mm.exe`), and the unit tests also build with `SO_SLIPPI_NEXT=0`: both need moving first |
| Bluetooth stack (`lwbt/*`, `BT.o`) built `-Os`, as `Patch.o` already is | 8,456 | 0 | Controller support kept; only its optimisation changes. Wiimote and BT pads are unsupported (2026-12-11). `BTUpdateRegisters` and `HIDUpdateRegisters` run in the kernel's main loop every pass, so a reclaims-only kernel needs its own farm accept A/B (below) |
| `HID.o`, `usb.o`, `usbstorage.o` also `-Os` | 8,120 | (included in the row above) | `usbstorage` reads the game from USB: measure load times before taking it. HID alone is the safer half |
| `so_selftest.o` out of the kernel (`so_selftest_start` stubbed, `so_encode_connect_code` kept) | 5,144 | 3,456 + its 4 KB linker stack | Trial build. A config-only hardware test (`selftest=1`); its strings were hidden in the merged blob, so the map undercounted it |
| Bluetooth's pbuf pool (`memb_mem_pool_pbufs`) | 0 | up to 205,440 | **A question for the maintainer**: controller support stays. Shrinking a pool changes behaviour |

**The four prototypes plus the first four reclaims (Triforce, 3.6.4 mm, and Bluetooth, HID, USB built `-Os`), linked together:** 22,940 bytes of code free
and 2,060 bytes of data free. Both kernel link checks pass on the trial ELF:

- `check_kernel_memcpy.py`: nothing uses memcpy's return value;
- `check_exi_layout.py`.

With the selftest out as well (tier 3, measured without the HID/USB half): 19,964 bytes of code
and 5,228 of data free.

**Before integrating any reclaim,** a reclaims-only kernel (no Ranked code) gets its own farm
accept job against the release, so a reclaim's cost is not mixed up with Ranked's (not run):

```sh
python "$WS/farm/farm.py" submit --mode accept --arms "C=ebf09c60,X=$RECLAIMS" --seeds 58-61 \
  --rule-text "Reclaims only: no change in delay, stutter from 84, PC depth or timing at 1F." \
  -- --rounds 4 --net 30,5 --rollback 0 --kernel delay=1 --no-delay-buttons --no-profiler \
  --no-mirror --boot-arg=--small-engine
```

## The replay: sizes, rates and the ring

**Event sizes,** from `slippi-ssbm-asm-next` d0ce23a `Recording/Recording.s`. Each includes the
command byte:

| Event | Bytes |
|---|---|
| frame start | 13 |
| pre-frame | 67 |
| post-frame | 93 |
| item | 45, at most 15 a frame |
| bookend | 9 |
| FoD platforms | 10 each, 2 a frame |
| game end | 7 |

Per game, the stream also carries:

| Part | Bytes |
|---|---|
| 0x35 descriptions | 38 |
| Game info | 829 |
| Gecko list (131 split messages, as the Wii sends it) | 67,727 |

An 8-minute game is 28,800 frames plus 123 of countdown.

**What real games look like,** from 200 Wii replays in the runner's runs (2026-12-12; bot
dittos of Mr. Game & Watch, Luigi, Peach and Ice Climbers; up to 7,078 frames):

- **Rollback re-runs are recorded:** bookends per unique frame have a median of 1.51 and a
  maximum of 1.84.
- **Ice Climbers dittos** carry 4 pre-frames and 4 post-frames every frame.
- **Projectiles are items,** even with items off: up to 10 in one frame.

| An 8-minute 1v1 | Bytes per frame | Raw | rf_gzip (mean 6.29:1) | rf_gzip (worst 5.48:1) | Rate into the ring | Time the 2.5 MiB ring lasts |
|---|---|---|---|---|---|---|
| Event floor: no ICs, no items, no rollback | 342 | 10.0 MB | 1.58 MB | 1.82 MB | 20 KiB/s | 128 s |
| Measured median (reruns included) | 569 | 16.5 MB | 2.63 MB | 3.02 MB | 33 KiB/s | 77 s |
| Measured max (ICs ditto, items, reruns) | 1,316 | 38.1 MB | 6.06 MB | 6.96 MB | 77 KiB/s | 33 s |
| Ceiling: ICs ditto, 15 items and FoD every frame, ×1.84 | 2,497 | 72.3 MB | 11.5 MB | 13.2 MB | 146 KiB/s | 17 s |

- **The upload limit:** the PUT's `X-Goog-Content-Length-Range: 0,10000000` is exceeded only by
  the pathological ceiling. zlib -6 would make 10.5 MB of it too, so Dolphin's reporter would hit
  the same limit there. Measured-max games fit with 3 MB to spare.
- **The ring cannot wait for idle windows.** Every game longer than about 17 to 128 s overruns
  the ring before it ends. A reader that falls one ring behind gets `SLP_READ_OVERFLOW`.
- **The ring is fed in every online game, whatever the settings.** `EXI.c` writes every
  non-online DMA to `SlippiMemoryWrite`, and the engine's queued replay data
  (`so_exi_replay_next`, on from the engine's first frame) goes there from the main loop. Neither
  depends on the replay setting or the mirror. The per-frame EXI transfer is therefore already
  paid in every game today; Ranked adds only a reader and its card writes.
- **So the spool drains during play,** as the SD replay writer (`SlippiFileWriter.c`, 4 KB every
  100 ms at priority 0x48) and the PC mirror already do. Only compression and the PUT can move to
  setup and idle windows.

**Compression of the same 200 replays** (655.8 MB raw). Every rf_gzip output is checked by
decompressing it:

| Encoder | Ratio | State |
|---|---|---|
| zlib -6, 32 KB window | 6.89 | (zlib) |
| zlib -6, 4 KB window | 6.81 | (zlib) |
| zlib -1, 4 KB window | 4.69 | (zlib) |
| rf_gzip, 4 KB window, 8 K-symbol blocks | 6.35 | 61,120 |
| rf_gzip, 4 KB window, 4 K-symbol blocks | 6.33 | 44,736 |
| **rf_gzip, 2 KB window, 4 K-symbol blocks** | **6.29** (5.48 to 7.36 per replay) | **32,448** |
| rf_gzip, 8 KB window | 6.33 | 69,312 |
| rf_gzip, fixed Huffman only | 5.55 | 44,736 |

- A frame repeats within 0.3 to 1.4 KB, so a 1 KB zlib window loses half its ratio while a 2 KB
  one loses almost nothing.
- On this PC rf_gzip runs at about 100 MB/s. On the Wii's ARM926 (243 MHz, no FPU, small
  caches) the rate is **not measured**. A guess of 0.5 to 1.5 MB/s would mean:

| Game | Compression time at that guess |
|---|---|
| Median | 11 to 33 s |
| Measured max | 25 to 75 s |

## SD card traffic, and keeping it off the frame path

| Data path | Card writes during play | Card reads and writes between games |
|---|---|---|
| Raw spool (the plan's) | 20 to 77 KiB/s (146 at the ceiling), in 4 KB pieces | read 10 to 38 MB, write 1.6 to 7 MB of gzip, read it again for the PUT |
| Compress while playing, spool the gzip | 3 to 14 KiB/s | read 1.6 to 7 MB for the PUT |
| Compress twice, no gzip file (once to learn the length, once into the PUT) | 20 to 77 KiB/s | read the raw spool twice, write nothing |
| Share the SD replay writer's file when replays are on | 0 extra | as the raw spool |

- **The risk:** 1.8.1 stopped all card writes during matches because "its writes could cost a
  game a frame now and then" (CHANGELOG 1.8.1). The SD replay writer still writes during play
  when replays are on, and nobody has measured what that costs. The only field number: the
  longest log write in 80 players' reports (1.8.1, menus only) was 33 ms in 2 of them and under
  1 ms in the rest. 33 ms is two frames. A write that long, holding the FatFS lock while the game
  reads from the same card, is the case to look for.
- **The deciding Wii job,** not run here: a farm A/B of v1.8.4 with replays on against replays
  off, at 1 delay frame, on the same seeds. Read it with REAL from frame 84, `game pacing` and PC
  depth. If replays-on is clean, the raw spool is safe. If it is not, the spool has to compress
  in RAM first, which cuts card writes 6×.
- **Priorities:** the worker runs at 0x30, below every thread on the pad and frame path:
  - main loop 0x7C online;
  - net 0x78, HID 0x78;
  - DI 0x50;
  - prefetch 0x48, replay writer 0x48;
  - socket 0x40.

  Its CPU cannot delay them. Two things can:
  - **the FatFS lock:** a spool or gzip write holds `so_fs_lock` against DI and prefetch reads
    of a game on the same card;
  - **the network stack:** an in-game TCP upload shares IOS's network stack with the pad
    datagrams.

  So the PUT belongs only in setup windows or after the set, never during a game.

**The upload is CPU-bound by TLS.** Slippi's hosts chose AES-256-GCM in every logged handshake,
and the kernel's AES is `br_aes_small`. Its throughput on the ARM is **not measured**. At an
unmeasured 150 to 500 KB/s, a median game's PUT takes 5 to 20 s and a measured-max one 14 to 46 s.
A Wii job should time one local PUT of a 3 MB and a 7 MB body (fake sink from task 03).

**Worker stack:**

| Path | Locals |
|---|---|
| `build_lengths` | about 4.1 KB |
| `emit_block` | about 1.3 KB |
| A TLS record under them | about 2 KB (estimate) |
| **Total** | about 8.5 KB, under 16 KB |

The total is on top of the 6,076 bytes already measured, so read `stack_used()` again on a Wii.

**Heap while a set runs:**

| Item | Bytes |
|---|---|
| RfGz | 32,448 |
| RfHttp | 1,560 |
| Spool | about 4.8 KB |
| Tls + Io, allocated again for each request | 25,536 |
| Outbox: 15 game attempts × 369-byte BD, statuses, IDs | about 8 KB |
| **Total** | **about 72 KB** |

The 185 KB of headroom covers it. Tls is freed at the match and allocated again between games,
so the largest free block decides, not the total. Reserve these buffers once, at the set's
admission (the plan's "reserved reporting resources"), rather than allocating per request.

## Windows between games

The plan's setup timers are maximums. Players usually finish faster.

| Window | Length |
|---|---|
| Game 1's setup: color choice (25 s each, only on a matching character and color), then strikes | strikes at most 30 + 30 + 10 s |
| Later games' setup: ban, pick, then winner's and loser's characters | at most 30 + 30 + 45 + 45 s |
| A tie | goes straight to the tiebreak game: **no setup scene, no window** |
| After the set | until the next search, which the plan blocks while reports are unresolved |

By the unmeasured guesses above, one long game needs 25 to 75 s to compress and 14 to 46 s to
upload. A median game needs 11 to 33 s and 5 to 20 s. **So the work spills into the next game or
past the set.**

- Compression could run during the next game: worker CPU at 0x30, plus card reads under the
  FatFS lock.
- The PUT must wait for a window or for the set's end. URL lifetime and report deadlines are
  open questions for Slippi.
- The `game_start_N` status POSTs are emitted at game start. Each would put a TLS handshake
  (about 0.65 s of ARM time) and network traffic inside a game unless it is held for the next
  window. Holding it keeps the order but not the timing.
- None of this is measured.

## Biggest risks, in order

1. **Card writes during play.** The spool is forced by the ring, and nobody has measured what
   such writes cost on the frame path (see above).
2. **ARM throughput for gzip and AES-GCM.** By the guesses, uploads overrun the setup windows and
   spill into the next game or past the set, toward the signed URL's lifetime. Neither number is
   known.
3. **The data region.** 1.8 to 2 KB is free without the selftest reclaim (5.2 KB with it), and every new log line costs data
   bytes unless it is routed in `kernel.ld`.
4. **Boot codes for the tests.** The standard bot build has 4 bytes free, so task 17's Ranked
   selector in the autoplay code does not fit as is.
5. **Fragmentation.** A 23 KB TLS block is allocated between games beside a live Netplay, and
   this host study did not replay that order.

## Plan corrections

- **Wii validation step 2:** the plan's farm command for `C=ebf09c60` passes `--no-delay-buttons`
  without `--boot-arg=--small-engine`. That build is **42,056 bytes, over the 40,556 region**, so
  it cannot build. Every real farm job on `ebf09c60` passed `--boot-arg=--small-engine` (for
  example J1211-007 to -009); add it.
- **Ownership 8 says "prefer setup/idle windows for heavy work".** It should also say that the
  spool's drain cannot wait: it runs during play by necessity, and is a card write during a match
  (see above).
- **Ownership 9 says "first recover space from obsolete 3.6.4-only paths".** Those give only
  2.9 KB. The large reclaims are:
  - Triforce: 8.9 KB of code;
  - building Bluetooth, HID and USB `-Os`: 16.6 KB;
  - the selftest: 5.1 KB of code and 3.5 KB of data.
- **Ownership 9 lists "file handles" as a budget.** They are not one here: FatFS has no handle
  table and a `FIL` is 80 bytes. The FatFS lock is the shared resource instead.
- **Ownership 9 should also name the data region.** It is the tighter kernel region (940 bytes
  free), and new modules' strings land in it unless they are routed.
- **Task 04 says "item-heavy".** "Item-free" undercounts too: projectiles are item events, and
  Ice Climbers double the character events.
- `build_autoplay.py --small` fails to link with this toolchain (`_savefpr_28`, `_restfpr_28_x`
  undefined). It is unrelated to Ranked but matters for task 17's room.

## Reproducing

**Kernel budgets and trial links** are built in a copy of the tree with no spaces in its path
(`git archive HEAD`), with the runner's `.toolchain` reached through a directory junction:

1. `make windows=1` in `Nintendont/`.
2. `readelf -S kernel.elf`.
3. For the trial link, add the prototypes to `OBJECTS` with
   `-Wl,-u,rf_gz_init,...`.
4. Stub the reclaims as described above.

**Boot code sizes:** `python tools/build_online_boot.py` with the flags in the table, deleting
`g_online_boot.bin` before each build, so that a refused build is not mistaken for a stale one.
The working tree's committed bin was never touched.

**Compression:**

```sh
python -m ziglang cc -O2 -DRF_GZ_WBITS=11 -DRF_GZ_HBITS=11 -DRF_GZ_BLOCK=4096 \
  -o host_gz.exe tools/ranked_feasibility/host_gz.c tools/ranked_feasibility/rf_gzip.c
python tools/ranked_feasibility/measure_gzip.py --exe host_gz.exe REPLAY.slp ...
```

**The report's numbers:** build `host_report.c` with `rf_report.c`, `so_util.c`, `so_json.c` and
`tests/host_platform.c`, with the kernel tests' `-I` flags, then run
`python tools/ranked_feasibility/measure_report.py host_report.exe`.

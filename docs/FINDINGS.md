# Findings so far

What has been measured on the Wii, what is still open, and what has been tried. Most of this lived
only in the maintainer's notes until now.

**How to read this page.** It is context, not a list of closed doors. Each entry says what was
tried, what was measured, and why we think it came out that way, so you can start from there
instead of from zero. Many of these results are one afternoon's test on one console. Any of them
could be wrong, or right only for the way it was tried. If you see a way round one, try it: the
entry tells you what to measure to show it works. And if you try something that doesn't work,
please add it here. A negative result with numbers saves the next person the same afternoon.

The only fixed things are what the player gets ([CONTRIBUTING.md](../CONTRIBUTING.md), "What stays
fixed"). How to get there is open.

## Ranked's stage screen after a game: the two crashes of 1.9.0 (2026-12-28)

Players' reports the night 1.9.0 came out: Melee stopped at "Game!", or right after, and the set was abandoned. Two faults, on
the same screen, that have nothing to do with each other.

### 1. A file's bytes replaced by the last game's: the cache (the player's crash report)

Ice Climbers against Sheik, Battlefield, 194 s, game 1 clean and reported: `HSD_Panic tobj.c:589`
(`tobj->repeat_s && tobj->repeat_t`) 40 ms after game 2's GameSetup loaded its file. The same in runs 20261217-053638-L2,
20261228-081447-L2 and 20261228-084100-L4: always after Battlefield, about 1 such screen in 40, never in some 1,600 after other stages.

- **Cause.** Slippi's `FN_EXITransferBuffer`, which hands Melee every file and answer of the kernel's, puts the buffer's cache
  lines out to memory before a write only; after a read it drops them. A line the last game left dirty, sent out by the cache
  between the kernel's write and that drop, takes the place of the file's 32 bytes. Dolphin doesn't emulate the data cache as it comes,
  so Slippi on a PC doesn't show it.
- **Shown.** A test build compares each large file in the game's memory with the card's, before the screen's first frame, and logs
  what memory held there in the game. Without the fix (J1228-044) the line at GameSetup_gui.dat + 0xBFDA0, the wrap, repeats and
  flags of the background's second texture, was the Battlefield game's to the last word; so was the one at + 0xBFB80, and one of
  SlippiCSS_gui.dat held a fighter's action table. The panic is that line with zeros where the repeats are. Most damage is
  silent: a few texels.
- **Fix** (`tools/build_online_boot.py`, `READ_SKIPS_FLUSH`): the flush before a read as well. One instruction.
- **Numbers:** without the flush (J1228-044) 5 of 26 files checked were damaged over 14 stage screens, all after
  Battlefield, and the last was the panic itself: the check named the texture's record 0.3 s before it. With it, 0 of 492
  files over 246 games (J1228-049, -050, -052 to -056; 129 stage screens after Battlefield, 40 of them on the same Wii and
  seed as the panic), every set complete, no crash, 0 desyncs.
- **Cost:** none measured. Release code with the flush against without, 81 games each (J1228-057): the engine's EXI waits
  699 and 699 us, its frame times the same to 0.1%; hitches from frame 84 in 2 games of 81 on both sides (8 frames against 4).
- The routine serves games too (Pokemon Stadium's files, the answers between frames), so a stale line could have done
  harm there. None has been seen doing it.

### 2. The rank icons, read after they were freed

- **Cause.** GameSetup draws the rank icons (InitPlayerInfo) from `SlippiCSS_gui.dat` as the character select screen
  loaded it, by that screen's table (0x80005614). Both are on that scene's heap, freed with it. Game 1's setup comes
  straight after and finds them whole; later ones find what the game left. Where the game's heap reached that high (file at
  0x10E9B40), Melee stops in GameSetup's own read (exception 2 at 0x507C of GameSetup.dat).
- **Shown:** 1.9.0 (with the measuring tools), Ice Climbers against Zelda, Battlefield then Pokemon Stadium: J1228-023, 2 runs of 2
  crashed at game 3's GameSetup; two Ice Climbers, J1228-026: 2 of 2.
- **Fix** (`SO_GCT_ICONS_FIX`, so_files.h): a code at the end of `lbArchive_LoadArchive` loads the file again, onto
  GameSetup's own heap, when GameSetup_gui.dat has been loaded: 2 to 3 ms, 256 KB of a scene that has room, nothing in
  play. The same seeds with it: 4 runs of 4 played their sets out (J1228-024, -026). Keeping the bytes over the game (as
  the netcode branch does for its page pool) starts once the game has loaded, which may be too late here.

### What to keep from it

- **A panic seen once in a set is an open bug until explained.** The first had been seen on 12-17 and left.
- The second fault, found first, explained the player's report well enough to be believed: the wide run (J1228-030) with only its
  fix panicked again. A fix is shown by the reported failure's own signature going away.

## 1.9.0 against 1.8.6, and a crash in the OS's floating point switch (2026-12-27)

What was compared: 1.8.6 with the frame marker against the 1.9.0 candidate (Ranked merged onto 1.8.6, cc5449aa), 1 delay
frame, back to back on the same Wii. In a game the engine is 1.8.6's but for the two fixes below.

**The crash.** With `irq_restore` giving back only the interrupt bit (bc1b741a), games crashed at frame 77 or so from 80 ms of ping
up: exception 2 at 8034564C, data address 1A2, 6 runs of 6 (J1227-097, -100, -110, -111; Ranked and Unranked alike; none at 15 to
30 ms one way). Without that fix, and on the build before the merge: 3 games each, none (J1227-110).

- **Cause.** `OSSwitchFPUContext` (803455DC) sets SRR0 and SRR1, then writes the thread's context, then `rfi`. From 80 ms up a
  capture's copies go in the background with their pages write-protected; a protected context page faults there, and the fault's
  own SRR0 and SRR1 take the place of the handler's. It returned into itself with the game's registers (r4 = 0). The registers
  in the report are those. The hole is as old as background saves; the old `irq_restore` mostly hid it, since it put
  the FP bit back by force and the switch hardly ran.
- **Fix:** `tools/rollback/fpu_switch.s`: the pages the switch will write are written first, before SRR0 and SRR1 are set.
- **After it:** 36 Ranked games in the two cells that had crashed, and 232 on this build in all: no crash, no desync.
- Any handler that writes game memory between setting SRR0/SRR1 and its `rfi` has the same hole. `OSLoadContext` writes before.

**Stutter and the PC's side,** paired, one-sided p that 1.9.0 is worse:

| Cell (one way, jitter) | Pairs | Stutter from frame 84 a run, 1.8.6 / 1.9.0 | p |
|---|---|---|---|
| 30,5 (J1227-116) | 4 | 7.3 / 6.5 | .56 |
| 30,5 with replays (J1227-117) | 3 | 13.3 / 3.3 | .87 |
| 30,5 with the mirror (J1227-118) | 2 | 2.5 / 5.0 | .50 |
| 37,4 (J1227-114, -124, -130) | 28 | 12.0 / 12.5 | .43 |
| 44,4 (J1227-115) | 4 | 155 / 128 | .88 |

- PC rollbacks 2+ deep a minute at 37,4: 5.6 / 7.2 (p .22); frames run again 1990 / 1992.
- **A lead that was chance:** frames shown again after frame 300 at 37,4 read worse in the first 4 pairs of 4 (3.2 / 6.5) and 4.0 / 7.0
  on 8 more (p .20). On 16 new pairs: 5.7 / 5.3. A cell of 4 pairs can't go under p .06: it decides nothing alone.

**Ranked,** on this build at 44,4 and 64,4,1: 68 games, 0 desyncs, every result accepted by the fake, the quality rule ending matches as
Slippi's does. THGH,TTWW without a player's pause at the strikes lost 2 replays a run (J1227-121: two 8-minute games in a set, under
8 s to upload between games; the results were reported); with the pause all 16 were stored (J1227-125).

**A live set on Slippi's service** (166a10f1, 42 ms of ping, Marth against Sheik on Yoshi's Story, won 2-0; an Unranked game before it was
clean: 10,841 frames compared, 0 differing, no slow poll):

- **The set ended as `abnormal_completion`.** Each game's end held the Wii for 0.31 s, so the scene changed 2.03 s after the report and not
  1.77 s; the opponent's client had closed the finished set by then. Cause: with a checksum difference, the end's report flushed the log
  under the client lock, which the flush needs, so it always waited its 300 ms out (1.8.x has it too: runs 20261201-141206, 20261202-193415).
  Now a game's end only logs; the crash paths still flush.
- **Checksums differed, softly, in both games:** 331 of 6,508 frames from frame 226, 180 of 6,509 from frame 214, the low bits only
  (b5cd/b5cf, 4a78/4a74), the summed positions equal at the first of them; Slippi ended neither game. The 18 live Ranked games of the betas had none. The
  cause is open: the opponent's machine or the Wii, not shown. The same pair of characters and stage with bots (J1227-137): 16 games,
  some 35,000 frames compared, 0 differing.
- **After the fix** (60b80b59): local sets with a checksum difference made (J1227-139): the old build 0 of 4 ended normally, the new 4 of 4.
  Two live sets against other opponents (52 and 38 ms, five games): `normal_completion` each, 0 differing frames of 38,564.

**The rank was missing until a set had been played.** The CSS reads it with 0xE3; SlippWii knew it only from a set's lookup (0xE4). Slippi Dolphin
reads the users profile as it starts (`{users}/user/<uid>?additionalFields=chatMessages,rank`, no play key). SlippWii now does too, once the main
menu has asked for the online status (0xB9). The stock CSS shows "????" while it comes and fills it in, and "Failed to get rank" if it doesn't.

- **Never with a match:** only with no search, set or game on; either calls it off and it goes again after.
- The first version went again at the set's end beside that set's lookup and wrote an error over it (tools/test_ranked_sets.py's 2-0 caught it).
- The code region had no room (424 bytes over): `ubj/ubjw.o` and `FST.o` are built for size.

**The updater** with 1.9.0's zip on a Wii (local server): installed, resumed after a broken download, "up to date", a changed zip refused.

**Input delay.** At 83 ms of ping (J1227-129, -131): one main level, 57.1 ms, in both, no press lost, frames shown twice 5.8 / 3.0 a run.

**The timing step at 26,4 (57 ms of ping).** There a run can fall to step 2 (a refresh behind) on one pair of late frames, and the games
after it begin there, so the unit is the run: does either of its two games end at step 2?

| Job | Harness and bot | 1.8.6 | 1.9.0 | p |
|---|---|---|---|---|
| J1227-132 (the latency probe's build) | each build's own | 4 of 12 | 7 of 8 | (failed its rule: presses off the main level, .032) |
| J1227-133 | each build's own | 5 of 18 | 11 of 18 | .046 |
| J1227-135 | 1.9.0's for both | 6 of 18 | 8 of 18 | .37 |
| J1227-135 and -136, whole pairs | 1.9.0's for both | 9 of 27 | 13 of 27 | 0.20 |

- The first two ran 1.8.6 with its own bot and harness, 1.9.0 with its own: not a fair pair. With one harness for both, no
  difference is shown, and game 1's pacing is level (slow polls 2.7 / 2.7 in J1227-135; frames shown again or skipped 22 / 8 in 36 games).
- **Not closed:** 1.9.0 is the higher in every job of this cell, and 27 pairs can't exclude a small difference. 1.8.6's own rate did not
  move with the harness (5 and 6 of 18), so the harness is not shown to be the cause of J1227-133 either. At 30,5 it went the other
  way (4 of 9 / 2 of 9); at 37,4 the two are the same.
- 1.9.0 without the `irq_restore` change: 6 of 18 in J1227-135. That change is not shown to cost anything.
- The stutter table above is from unlike harnesses too.
- For the next comparison: both arms on one harness (the other build's product on a branch of the newer tools).

## Offline read once a loop, as PDF does (PR #27), against 1.8.5 (2026-12-23)

What it is: `tools/ppc/offline_poll.s`, 104 bytes in the boot codes. Outside online mode the controller is read once a game
loop, as Slippi Nintendont's polling drift fix does; online the retrace's read is put back in the menus and a match is left
alone. Rules written before each job. Reference and candidate back to back on the same Wii, 1 delay frame.

| Measure | Pairs or games | 1.8.5 | 1.8.5 + #27 | p (worse) |
|---|---|---|---|---|
| Offline, read to retrace | 34 / 35 games | 16.7 ms in 19, 33.4 in 15 | 33.3 ms in 35 (Slippi Nintendont's codes: 33.3 in 35) | |
| Online read to picture, 40, 60, 70, 83 ms (J1222-001 to -004) | 16 | 50.84 ms | 49.55 ms, no level 1.8.5 lacks, 0 presses lost | .89 |
| Stutter from frame 84, capped at 5 a game, the same pings (J1222-005 to -008, J1223-001) | 24 | 3.21 a run | 3.33 | .43 |
| PC rollbacks 2+ deep a minute, the same runs | 24 | 1.16 | 1.79 | .055 |
| The same at 83 ms, new seeds (J1223-002) | 12 | 5.50 | 9.49 | .20 |
| Game 1 of a boot at 83 ms, capped at 20, new seeds (J1223-003) | 31 | 6.39 | 3.94 | .96 |
| Slow polls, the same games | 31 | 5.16 | 2.55 | .99 |

- **Desyncs:** 0, by the Wii's own check of every game (244 games of 1.8.5, 239 with #27).
- **Two leads that were chance.** After 20 pairs the PC's deep rollbacks read p .047 at 83 ms; over all 53 pairs at 83 ms they are
  worse in 26 and better in 24 (p .10). After 18 pairs game 1's stutter read 8.3 against 16.2; on 31 new pairs it went the
  other way. Game 1 of a boot at 83 ms ranges from 0 to 49 in both builds: a few runs there decide nothing.
- **One run without a game:** 20261223-014636-L2 (#27, Wii 2). One disc command took 8144 ms at the first load, Slippi Dolphin
  left at 7 s. 1.8.4 did the same in 20261219-021233-L3 (the open SD read hang). Once in 84 online runs of #27, 0 in 85 of 1.8.5: not enough to tell apart.
- **Offline, then online, then offline in one boot** (Wii 2; 20261223-001659-L2, -004630-L2 with #27, -003124-L2 without): offline
  33.3 ms on all 59 presses before and after online play with it; 11 of 28 a frame fast without.
- **Not measured:** offline on a CRT by the capture card (these are the console's own clock), a 480p boot, Teams or Party.
- **Room:** the bot build with delay buttons and no profiler has 4 bytes free on 1.8.5, so it doesn't fit with #27; the player's build does.

## Auto Boot, Auto Update and the Priiloader forwarder on a Wii (PRs #22 and #24, with #27, 2026-12-23)

1.8.5 with the three merged (no conflicts; the kernel and engine are #27's build's). A test-only loader pressed the menus'
buttons from a script, with the capture card on its screens; every boot used the card's own settings, as from the Homebrew Channel.

- **Seen to work:** Auto Boot with nothing pressed (twice); B held from the start, in Auto Boot's window, and after the update
  check: the menu, the setting kept; the game missing: the message, then the menu; both settings' rows; Auto Boot turned off and
  still off at the next start; an update declined; 1.8.5 installed from GitHub by Auto Update and by Check for Updates (27 files
  read back each time); the server unreachable: a note, then Melee.
- **Online after it (J1223-005, 10 runs, a game each):** the update check finished, or B at 0.1, 1.5 or 3 s into the network
  start with the game picked at once, or picked 10 s later. All 10 connected and played, 0 desyncs. In 6 the start was still
  going when the game was picked, and the loader waited 50 to 3350 ms for it.
- **The control did not fail:** `net_deinit` part way in place of the wait (2 runs) connected too. So the failure of 2026-12-16
  ("Failed to create mm client") was not reproduced, and these runs don't show that they would catch it.
- **GitHub unreachable costs about 35 s:** three tries at the check, which B doesn't skip (only the network start reads it).
- **The forwarder,** sent to the Homebrew Channel: it started the card's `apps/SlippWii/boot.dol` with its folder right.
- **Priiloader, by hand:** the forwarder installed and set to autoboot started SlippWii at power-on.
- **The replay light** (1.8.5's larger writes let it go out between them): off 4 times in a game before the fix, 0 after, by the
  kernel's log; not looked at by eye.
- **Not tested here:** the forwarder with SlippWii missing, USB, B during a Lucky Stats upload.

## 1.8.5 against 1.8.4: no regression found (2026-12-19)

Both builds carried the same test instruments and differed by the 1.8.5 changes only. Each pair played back to back
on one Wii with one seed, 1 delay frame, replays saving to USB. The rules were written before the runs.

| Per run | Pairs | 1.8.4 | 1.8.5 | p, 1.8.5 worse |
|---|---|---|---|---|
| Stutter from frame 84, a game capped at 5 (38, 60, 70, 83 ms) | 24 | 4.54 | 4.25 | .68 |
| The same, not capped | 24 | 9.96 | 8.46 | .66 |
| PC frames run again a minute | 24 | 922 | 893 | .94 |
| Reading to retrace, the mean (same pings) | 16 | 49.8 ms | 50.7 ms | .27 |
| Frames shown twice, by the probe | 16 | 4.4 | 3.2 | .74 |

240 games on 1.8.5 and 236 on 1.8.4, 0 desyncs. With replays off (8 pairs, 70 ms): 4.62 against 4.88. 24 pairs catch a
doubled stutter about 4 times in 5; a smaller rise is not ruled out.

- **One press lost on 1.8.5:** 83 ms, read and never played (the probe and the replay agree), held 22 ms. 22 further runs lost
  none on either. In all at 83 ms: 1 in 1,585 on 1.8.5, 0 in 2,598 on 1.8.4 (Fisher p .38). Not shown to be 1.8.5's, cause unknown.
- **Open, a second cause of a loss at frame 61:** on 1.8.4 one SD read hung 11.7 s at the first load with no replay open, and
  Dolphin disconnected at 7 s. 1.8.5 does not change that path. The sign is the `prefetch:` line: 18,304 ms for 4 MB
  there, under 2 s in the player's losses that the replay lock explains.

## Replay writer falling behind (1.8.5 candidate)

The replay ring holds 2.5 MiB. Error 3 means the file writer has fallen a ring
behind. At 500 ms per write the old 4 KiB buffer can drain at most 8 KiB/s.
The new writer copies whole commands into a 32 KiB batch on the online heap,
flushes the tail at game end, and keeps the 4 KiB fallback without that heap.
It never asks the game to wait. Sustained throughput below the data rate can
still exhaust the ring.

On a Wii with the game on SD and replays on USB, an opener, a full eight-minute
game and a rematch all saved and matched Dolphin. The middle game saved
9,952,854 raw bytes through frame 28,800. Its mirror had the same length,
last frame and an end event. The longest data write took 256 ms and the peak
unread count at a poll was 32,571 bytes. To repeat, use seed 62, one frame of
delay, `--net 17,2 --rounds 3 --lras-s 25 --idle-rounds 2 --replays` and allow
600 s between game events in the harness. An idle bot ignores the quit timer.

In a host simulation feeding that mirror at 20,700 bytes/s and charging 500 ms
per data write, the old writer overflowed at 207.7 s. The new one wrote the
identical stream in 304 calls. The fallback also matched at 5 ms per write
(2,461 calls). A separate wrap test started the command table at every split
across the end of the ring and checked all 256 payload sizes.

On hardware, adding 500 ms before each replay data write reproduced error 3
after 114 s on the old writer. On a different Wii with that delay, the new
writer saved 8,882,840 bytes through frame 14,278 in a four-minute game
(idle bots allowed to quit normally at 240 s). The mirror agreed on length
and final frame, with an end event. Peak unread was 60,563 bytes, the longest
write 787 ms, and all 13,346 checksum comparisons matched. Dolphin had zero
halts in play. In a separate run with a forced 245 s game clock the Wii saved
the replay, but Dolphin continued past the Wii's end and timed out. Count
that run as inconclusive for disconnects.

## Disconnect during loading with USB replays (1.8.5 candidate)

On 1.8.4 a replay open on USB held the same filesystem lock as game reads on SD.
The path conversion used a shared buffer. A slow open could keep the Wii from
playing before the other player gave up. Frame 61 is the first eligible loss
report, so the event can precede the reported frame by several seconds.

To reproduce on a test build, sleep 7,700,000 microseconds once per replay
inside `openReplay`, just before its first open (inside the old lock). Run the
Direct sweep with `--replays --net 38,2 --rounds 2 --lras-s 20 --no-profiler`,
game on SD. Check the actual game lengths and replay completions. Two empty
replays can compare equal even after a disconnect.

In the crossover on two Wiis (seeds 58 and 59), the original code lost both
games on the working USB volume. The 96-byte disc commands took 7,829 and
7,784 ms. The other Wii lost the first game with a 7,775 ms command and
kept retrying an invalid volume, so that control was stopped. With a private
FatFs path on the separate replay volume, all four games reached 1,242 frames
and had zero checksum differences. Both replays on the working volume saved.
This reproduces the effect of a slow open. It does not establish why a
particular drive took that long.

On a third Wii with slow SD, the full candidate at one frame of delay and
`--net 17,2` opened replays in 7,894 and 7,910 ms with the same injection.
Both games reached 1,241 frames, saved and matched. With no injection, six
games across the first two Wiis matched at one frame of delay. The working
volume saved three files. The invalid volume reported one open error per game.
The three-game 1.8.4 comparison on the working drive had a different opening
stage. Both builds had zero Dolphin halts and 2,577 PC frames run again.
The longest Wii wait was 15 frames on the candidate and 13 on the reference.
This small sample does not establish timing parity.

Separately, forcing the first UDP descriptor's send and receive calls to
return -39 for 1.2 s before discovery exercised socket replacement. The Wii
rebound the same port and completed two matching games. This checks recovery
from a failed descriptor, not recovery from an adapter outage.

## Where things stand (1.8.1)

The reference Wii against Slippi Dolphin 3.7.0, bots on both sides, through a simulated connection
([TESTING.md](TESTING.md)). Bots change their inputs far more often than people, so the rollback
numbers are the hard case.

| Goal | Where it is |
|---|---|
| 1 delay frame online is a tournament console's input delay | Met up to about 50 ms of ping, and confirmed by an independent tester. 8 ms more up to about 70 ms, a refresh behind above that ([INPUT_DELAY.md](INPUT_DELAY.md)) |
| No frame shown twice or late on the Wii | At about 70 ms of ping: 0 to 1 slow frame in 16 games. At about 100 ms (2 delay frames): about 3 a game |
| A PC player gets the same game as against a PC | Not yet: 1.4 to 2 times the rollbacks (problem 1). No halts at the rollback limit and no unhealthy intervals by Slippi's own match quality rule at either ping |
| No desyncs | None in test games. Two players' reports of a Teams desync are unexplained |
| Teams and Party | Playable, without rollback: the Wii waits for inputs, at a delay set by the lobby's ping (4 frames at about 72 ms). Smooth, but a lot of delay |

## Open problems

Roughly in order of how much they matter. Each says what is known; none has an owner.

### 1. The PC player rolls back more against a Wii than against a PC

In the same bot games through the same simulated connection, a PC player's Dolphin rolls back 1.4
to 2 times as often against the Wii as against a second Slippi Dolphin (30 and 45 ms one way,
2026-11-19). What is known about why:

- **The Wii's input for a frame leaves 1 to 3 ms later than a PC's.** Most of that is the send
  path: a `sendto` takes about 2 ms inside IOS, the Wii's system software, and waits about 0.8 ms
  for the sender thread first, because the opponent's pad arrives right around the Wii's own poll
  and the ack and the pad queue behind each other every frame. The cost is per datagram, not per
  byte. Nothing tried inside the kernel moved it ("Network" below); our guess is that the floor is
  IOS's network stack or the USB adapter, and that going lower means going round IOS's sockets.
  Nobody has tried that.
- **Slippi's time sync turns reply delay into lateness.** Dolphin places the Wii's pads by when
  its acks come back, so the Wii's inputs sit late by about half of (receive delay + queue wait +
  `sendto`). Pushing the Wii's game earlier doesn't help: Dolphin speeds up and takes it back.
- **Input suggestions** (Slippi 3.7.0) help a PC with a GameCube adapter more than they help a
  Wii. Between two PCs, a simulation took rollbacks from 738 to 248 a minute at 30 ms one way.
  That simulation is idealized (every change suggested, 1 to 15 ms ahead) and should be checked
  against real adapters. The Wii sends suggestions too, but the console polls the controller
  twice a refresh, so they come later and cover fewer input changes than a 1000 Hz adapter's.
  Simulated, a Wii suggesting 95% of changes instead of 60% took the PC's rollbacks from 1317 to
  1139 a minute at 30 ms one way.
- The harness's bots write their inputs at the game's read, so a normal run doesn't exercise the
  Wii's own suggestions. The bot-side sender used for the numbers above isn't in `main` yet; ask
  for it.

### 2. Slow frames on the Wii at a high ping

At about 100 ms of ping and 2 delay frames, a 40 second bot game has about 3 slow frames (a frame
shown twice, or one that comes late). At about 70 ms there are next to none.

At that ping nearly every frame is a rollback of one or two frames. A pass with a one-frame
rollback costs 14 to 18 ms against a refresh of 16.7 ms: about 4 ms to load the savestate, 2.2 ms
to capture the new one, the rest Melee running the frames again. Matchups differ: a deeper pass
runs about 13.5 ms with Fox and DK or Sheik and Samus, and 15 to 17 ms with Peach and Luigi, the
Ice Climbers and Link, or Bowser and Game & Watch. Between 85 and 105 ms of ping a game runs with
8 ms more room (step 1 in INPUT_DELAY.md). A heavy matchup that follows a light one can still lose
its timing in the first seconds of play, which costs 2 to 10 slow frames before it settles a
refresh behind. The harness changes characters every game, which makes this look worse than a real
set.

### 3. Rollback in Teams and Party

With four characters, a pass with a one-frame rollback measured 19.9 ms (a normal frame is 11.3
ms), and the savestate store holds only 5 or 6 captures of 310 to 390 pages. So Teams and Party
wait for inputs instead, at 2 to 8 delay frames by the lobby's ping. A lobby that had to wait adds a
frame for its next game. A player's verdict at 4 frames: smooth, but definitely a lot of input
delay. Rollback there needs a pass about half as expensive, or a different idea.

### 4. Lag spikes

How a game on the Wii looks when the connection hitches for 100 ms or so (Wi-Fi on the other
side, a busy line) hasn't been measured cleanly: the stall profiler that those runs used turned
out to cause slow frames itself. The relay can make spikes (`--spikes MS,EVERY_S`).

### 5. Reports from players that are unexplained

Instant disconnects; two Teams desyncs; a USB stick that sometimes fails to mount
after a boot from it. Since 1.8.1 every such problem leaves a report on the card
([TROUBLESHOOTING.md](TROUBLESHOOTING.md)), so there should soon be data.

### 6. Not measured at all

- The sound's timing against the picture (INPUT_DELAY.md, "Sound").
- What a 480p display shows; the reference setup can only capture composite.
- Two Wiis in one game or lobby, and real routers and NAT. Every test runs on one LAN.
- The first game after a boot: the PC still waits up to about 20 frames at its start, against a
  few frames at most for later games. Not the drive; cause unknown.

## What has been tried

### Ranked: replays compressed and written to the card during play (2026-12-13)

**Writing each Ranked replay to the SD card during play adds stutter on a slow card.** The design: the
loader prepares one 150 MB file of 15 slots, and the kernel compresses each game's replay as it is
recorded and writes it into a slot between frames, yielding to the disc. Measured on three Wiis
against the same build with capture off (J1213-033 and J1213-034, seeds 58-60, 2-0, 2-1 and tie
sets). Frames shown again or skipped from frame 84:

| Wii | J1213-033, off / on | J1213-034, off / on |
|---|---|---|
| Wii 2 | 37 / 32 | 50 / 33 |
| Wii 3 | 29 / 30 | 20 / 33 |
| Wii 4 (slow card) | 52 / 75 | 51 / 75 |

- On Wii 4 a 4 KiB slot write holds the card for 276-575 ms, and the game's disc reads wait behind it.
  On the other two cards the longest hold is 13-109 ms.
- The kernel's slow polls in play rose by about 10 per run on most lanes.
- No desyncs in 46 games. Every replay that went up was byte-exact.
- Compression costs 4-6 s of CPU for a 1-2 minute game and 40-49 s for an 8-minute one. The encoder's
  backlog stays under 61 KB and does not grow.

A Ranked upload after the last set needs a budget longer than 45 s. Out of a set the client is idle,
and the kernel's main loop passes every 20 µs, so the upload gets what CPU is left. An 8-minute
game's 1.4 MB went up at 26-33 KB/s, against 100-170 KB/s while the next search runs. The upload's
budget is now the URL's lifetime.

### Ranked: replays compressed into RAM, uploaded after the set (2026-12-13)

**The card is no longer touched in play; its stutter is gone, but the job did not pass its own rule.**
Each replay is now compressed into a 4.4 MiB pool that the disc cache lends from its top while Ranked
is played, and uploaded from there. The SD-card store above is removed. Measured on three Wiis against
two controls of the same build: capture off (C), and every replay compressed and then discarded (D:
the encoder's CPU, no pool, no upload). J1213-035, seeds 58-60, 2-0, 2-1 and tie sets, 8 games an arm
on each Wii. Frames shown again or skipped from frame 84:

| Wii | C (off) | D (compressed, dropped) | X (the design) |
|---|---|---|---|
| Wii 2 | 34 | 29 | 104 |
| Wii 3 | 36 | 36 | 30 |
| Wii 4 (slow card) | 81 | 85 | 28 |
| All, from frame 84 | 151 | 150 | 162 |
| All, from frame 300 | 82 | 78 | 66 |

- The rule pinned before the job wanted D and X at or under C on every Wii. X failed on Wii 2 and D
  on Wii 4 (by 4), so the design is not accepted by it. C's own spread across Wiis (34 to 81) is wider
  than either excess.
- X's excess on Wii 2 is one game: the start of set 2's first game lost 24 frames. That same start is
  the set's worst in every arm (C 7, D 5), and nothing of Ranked ran then: the set's uploads had ended
  8 s before, and no upload runs in play.
- The slow card no longer matters: on Wii 4 X has 28 against C's 81 (the card store had +23-24 there).
- No card access in play; disc reads in play and cache hits as C's. 0 desyncs in 72 games.
- Every replay uploaded byte for byte (24 of 24). An upload between games never finishes: its TLS
  setup takes about 1.5 s and the next game comes about 2 s after the last, so it is cut and made
  again after the set. A set now closes 21-27 s after its last game (64-80 s with the card store).
  With the kernel's main loop sleeping 500 µs while idle with uploads to make, uploads run at 76-144
  KB/s: an 8-minute game's 1.45 MB in 13 s, against 54-56 s before.
- The pool's peak was 1.7 of 4.4 MiB, with nothing turned away. The encoder's backlog stays under 61
  KB and does not grow.

A game the opponent leaves is reported with winner -3. Slippi's own code writes -3 over the winner
once its DISCONNECTED was shown, in Slippi Dolphin too (`Online/Core/InitOnlinePlay.asm`), and ends
the game by LRAS in the leaver's name. The replay holds no sign of the disconnect, so a winner computed
from it is -1. The harness's scorer had called the Wii's -3 wrong; it was the scorer.

**Decided by J1214-001 (2026-12-14): the RAM design is accepted.** Capture off (C, e75d5504) against
the design (X, 12ee53a3), seeds 61-68 on all four Wiis, 8 games a run. Seven seeds paired (seed 61's
C run failed: the bot cancelled its search the instant a match came, a harness race, not Ranked).
Score per run = the sum over games of min(frames shown again or skipped from frame 84, 5); paired
differences X-C: -8, +5, +17, +1, +3, -9, +4; one-sided sign-flip p = 0.33 (0.16 if seed 61 is
counted at its worst, X's 20). Totals from 84 on the paired runs: X 307, C 333. 0 desyncs in 128
games; 64 of 64 replays uploaded byte for byte; the pool lent in every X run. Small and within the
rule, kept for the release A/B: the PC's rollbacks 2+ deep 0.5 a minute against 0.2, and frames
84-300 17.3 against 22.6 (X higher). The per-game extractor (`ranked-stats\extract_games.py`) had
dropped the tiebreak play after a tie (it has no "game over" line); counted, it agrees with every
run's score.json.

Why no upload finishes between games (run 20261214-000812-L2): the next set event (game_setup_N)
preempts a PUT in flight (one was cut with 143,390 of 144,550 bytes sent, then made again from zero),
and in GameSetup the upload waits while the next stage's files prefetch (about 2.3 s); the bot's
instant strikes leave little else. "A game coming" turns on only at StartMelee.

### Ranked: uploads between games, GameSetup included, never in play (2026-12-14)

**Accepted (J1214-002).** The maintainer's design: a replay uploads from its game's report through the
GameSetup screens and is stopped by StartMelee (then made again from zero); nothing uploads in play; a set
event no longer cuts a PUT; no disc or prefetch idle gate; X-Goog-Expires read when present (570 s
otherwise); after a set the next search waits for leftovers (at most 90 s) with SlippWii's CSS line
"Uploading replays, then search". Rejected on the way: a paced upload in play (over-engineered) and
holding the ready after strikes (the PC player waits; Slippi ends a set after 15 s).

C = bb46700c (the harness alone: bots pausing as players do in GameSetup, a 120 s upload URL on the second
set's first game), X = 37daac9a. Seeds 69-76 on lanes 1, 2 and 4 (Wii 3 was off the network), sets
WLW at a player's pace and WTW at once, 6 plays a run. Capped score as J1214-001: paired X-C 4, -3, 10,
1, -4, -12, -2, 3, p = 0.59; totals from 84 X 252, C 287. Dolphin's wait for the Wii's loading, X-C:
-3, 0, 1, -8, -4, 4, 0, 4 frames, p = 0.69. PC rollbacks 2+ deep: p = 0.92 (X 0.1 a minute, C 0.6).
0 desyncs in 96 games. X: 48 of 48 replays stored byte for byte, 40 before the next game started, 8
after it; 0 bytes in play; the 120 s URL kept every time. C lost that replay in 4 of 8 runs (expired).

### Ranked branch against the release in ordinary online play (2026-12-14)

**No regression (J1214-007).** C = ruler-1.8.4 2b43fa8e (v1.8.4 + the test-only marker), X = ranked
87a0b7d8, the non-Ranked bot cell of J1212-057 (4 games a run; an 8-game plan overflows the boot codes
in both arms, J1214-006), seeds 79-86 on all four Wiis. Capped score X-C: -5, -4, -3, 0, 0, -1, +3, -1,
p(X worse) = 0.94; totals from 84 X 44, C 88. Dolphin's wait for the Wii's loading p = 0.64; PC rollbacks
2+ deep p = 0.75 (0.1 a minute both). Slow polls in play 1.8 against 6.2. 0 desyncs by the checksums in
64 games (the replays not compared: --no-mirror). Input delay not measured (no probe).

Input delay, J1214-009: C = ruler-1.8.4-lat 0f917ef4, X = ranked-lat2 b7b4501c (the kernel of ranked
87a0b7d8 + the clock-press harness, 8ca058c5/8f1ed695/b59b93e7 picked onto it; the 1.8.4-era harness
can't link the latency bot, J1214-008), 1 delay frame, net 28,4, seeds 89-96 on all four Wiis. Main level
48.4 ms in both. Runs with presses later than it: C 2 (one wholly at 57.1), X 2 (57.1 for 29 of 42 and 25
of 39); by seed pair X later in 2, C in 1: sign test p = 0.5. The game-to-game timing step 1.8.4 has
too (J1213-023), not Ranked's. Probe: shown twice X 14, C 23. 0 presses lost or late on the clock;
0 desyncs. **Equal.**

### Ranked: the one-time disc scan with the Launcher's verdicts (2026-12-14)

0b185965: at a boot with no cached check, the loader hashes the image once (MD5 for Dolphin's desync list
and isoHash, SHA-1 for the Launcher's table, slippi-launcher 850475332d8b verify_iso.ts), shows the
Launcher's verdict, and caches it per file (/slippwii/disc-check.txt). Dolphin's known-desync refusal now
covers Unranked and Party too (IsFixedRulesMode, Ishiiruka 07b2d287). J1214-010, one run on each Wii:
every card scanned once and came out valid ("NTSC-U 1.02"); from the build sent to the Wii's first word
290, 320, 350 and 340 s (a cached boot: 13-23 s), so the scan itself is about 4.5-5.5 min, the slow card
no slower; Ranked admitted, 24 games, 24 of 24 replays stored, 0 bytes in play, 0 desyncs. Wii 1's
capture shows the bar and the time left (build/night/ranked-css-1214). Not yet seen: B to skip, and the
Ranked refusal text after a skip (a person).

### Ranked: Slippi's match quality ending, against Slippi Dolphin's own (2026-12-15)

The ending itself (verdict, poor_performance, reason 1, abnormal_completion) had never fired before: 273
Wii Ranked games at debt 0. A test-only `test_quality_frame=N` forces the verdict; everything after it
is the release's path. Harness: `--standin-delay` (the PC-vs-PC arm's Wii seat at 1F), the relay decodes
ENet DISCONNECT data, score_ranked's quality section reads both sides' verdicts (Dolphin 3.7.0 logs
"Match terminated due to poor performance on frame N").

- J1215-002 (forced at 270): poor_performance once, abnormal_completion, the Wii's game report method 7
  winner -3 as Dolphin's; later sets normal.
- J1215-003..008 (e05b0930, seeds 79-82, Wii arm vs `--baseline` arm). `44,4`: 0 games ended of 48.
  `64,4,1` and `15,3,0,80`: the same games ended in both arms (short games in neither), verdicts at
  frames 720-1920. **Who judges differs:** PC vs PC, the 1F seat mostly judges (1170/1320); against
  the Wii the PC judges every time, the Wii alone never (its debt 20-24). The Wii's count is faithful,
  not low: replays' mean rollback depth Wii seat 3.10 vs stand-in 3.81 (sym), 2.49 vs 3.00 (skew); its
  own count matches the relay's estimate (unhealthy 68% vs 69%, 21% vs 18%). The Wii runs ~0.2 frame
  less far ahead than a Dolphin in its seat, so the PC carries the depth (the PC re-runs 2-2.6x the
  frames: problem 1). Making the Wii judge as a Dolphin would means running further ahead (deeper Wii
  rollbacks): not built, the maintainer's call.
- **Slippi's own bug:** when the disconnect lands on a frame with a rollback load pending, the load
  undoes the game's end and the game plays on alone to the timer (StartEngineLoop.asm). Dolphin did it
  after 32 of its 71 verdicts; the Wii does the same (J1215-009 s101).
- Fixed on the way: a quality ending wrote a "lost connection" problem report to the SD card, twice
  (beeb4e8d); the test-only network-silent watchdog sent a Wii that played on to the HBC (c2596b30);
  **an upload given up at once** when the body's end time (`so_time_ms() | 1`) was a ms ahead of the
  clock, any Ranked upload (77cff45b); scorer/mirror artifacts (2651ab69, 10171d3e).
- J1215-010 (10171d3e, forced at 1320, `64,4,1`, seeds 108-115): 48 games, 0 problems, 48/48 replays
  stored, 0 in play, 0 desyncs; 6 Wii verdicts, each one poor_performance and one data-1 DISCONNECT
  on the wire; 34 PC verdicts, each told to the Wii once; no hang. **Pass.**

### Ranked: the overnight soak (2026-12-15 21:40 to 12-16 06:31 ET)

J1215-011..037 and J1216-001: 135 runs, 906 Ranked games (bots, 1 delay frame, the PC at 2), nets 15,3 /
28,4 / 33,4 / 42,6 / 44,4 (clean) and 60,6,1 / 64,4,1 (quality endings), sets with tiebreaks. Builds
moved forward as fixes landed (b0f4cdc7 to 2984861a). **0 desyncs** (replays and the Wii's checksums),
**906 of 906 replays stored, 0 bytes in play**, 0 hangs in play. Batches 5-8 (309 games on 11b39327 and
2984861a): 0 problems.

- **One Melee panic, cause open:** 20261215-165617-L3 (b0f4cdc7, 28,4), `mpcoll.c:1193` (vanilla Melee's
  NaN ECB assert, mpCollInterpolateECB), Mr. Game & Watch vs Dr. Mario on Fountain, frame ~21478, while
  re-running after a load of 21476. Frame 21477 had confirmed inputs (ours if there), 21478 a predicted
  one (Melee's own possible). No replay of the game survived. Not seen again in 762 later games. Test
  builds now keep an unfinished game's replay on both sides (e75bb7c6) and name the frame and rollback
  state on the PANIC line (851a4b55, test builds only: ccd454f8). The first panics on disk since 11-18.
- **Fixed:** the quality rule kept judging on GAME!'s polls after a game's report and ended a set
  between games, poor_performance refused (79807b2a; Dolphin stops at Game End).
- **Harness, not the Wii:** the bot's every-30-s Z cancelled a just-made match (11b39327: Z only on an
  error); scorer windows for a disconnect's arrival and Slippi's play-on rollback (7635d684, 2984861a);
  sets paired by match (11b39327).
- **Slippi's play-on case** (its game-end undone by a pending load) also lets the surviving side's bot
  take the idle opponent's stocks and report a win (method 2) for a game the other reported as a
  disconnect: Slippi's own, seen on the Wii (20261215-211710-L2) as Dolphin does it.
- Wii 3 held from 20:29: the Homebrew Channel did not come back after a run's normal exit (zero.dol), as
  on 12-12. Needs the power button.

### Ranked: edge-case QA, faults and quits (2026-12-16, 11:06 to 17:22 ET)

J1216-002..049, bots at 1 delay frame against Slippi Dolphin 3.7.0, Wiis 1, 2 and 4 (Wii 3 held from 12:25).
Every flag was read in the logs; what was the harness's is said so. **0 SlippWii desyncs, 0 uploads in play,
0 hangs of Ranked's own** on the final builds.

- **Sets:** the Wii losing (0-2, 1-2, LWL, LTWL), two 8-minute ties in one game (LTTL), player-paced strikes
  (:dwell) on 28,4 and on 64,4,1 with quality endings, short upload URLs (3 s, and 20 s answered 6 s late:
  neither sent, by the kernel's 30 s margin, as designed). Clean.
- **Report-failure policy changed to Slippi Dolphin's** (queue.rs; the design agent's option c; 933428fa,
  5a8ed049): a game report gets 5 attempts (100-400 ms apart, 5 s each, the same payload, between games only:
  a retry due at StartMelee waits for the next gap), a status one, and only HTTP 401/403 turns Ranked off until
  restart. Before, any undelivered report locked Ranked for the boot. Measured on the Wii (`--ranked-fault`,
  faults on the Wii's requests only): two 500s then sent; five `success:false` given up and the set and the next
  played; statuses lost/500/errors dropped; lost, 12 s late, malformed and redirected answers resent and sent
  (the redirect never followed); a retry held across a whole game, sent after it, every replay uploaded; 401 on a
  status and 403 on a game: the set's reports stop and the next search says "Ranked is off until SlippWii
  restarts". Release kernel room: code 1856 -> 1440 bytes free. Still open (live): whether Slippi's server
  counts an identical resent report once.
- **The opponent quitting** (`--ranked-pc-quits`, the PC's Dolphin killed): in play (8 s, and 60 s into a tie),
  in GameSetup, at play's start. The Wii reports the game in play as winner -3 method 7, sends
  abnormal_completion and searches again 13-26 s later; Slippi Dolphin in its seat: the same, again 22-23 s
  later, but its set completion twice (0.8 s apart) where the Wii sends one.
- **The Wii's player leaving** (`--ranked-wii-exits`, the kernel's exit mid-set; the baseline closes the
  stand-in gracefully): abandoned sent once 0.1 s after the request (8 s and 60 s into play, and in GameSetup),
  back at the HBC in 11-19 s; the PC Dolphin ends the set as it does against a Dolphin that left (-against: 0
  problems). The real service's reconnect time inside the 450 ms exit budget is still the live check's.
- **Fixed, harness:** the test-only network-silent watchdog (3 s) sent the Wii home before ENet gave up a
  vanished opponent: 35 s (a2b6ee7c); a play now ends at its game's end, not its report's delivery (a failed
  report had made later uploads look in play); the fake accepts a game after a refused one; slp_compare bounds
  a game both sides cut at the same frame (c87ce04d: run 20261216-154619-L4's "desync" was Dolphin's last-frame
  guess of the Wii's stick; MATCH to frame 1039).
- **Closing batch on the final build** (J1216-046..049, c87ce04d: player-paced 28,4; 64,4,1; faults; a Wii exit):
  63 games, 0 problems, 0 desyncs, 0 in play; every replay stored but the faults' and the exit's.
- **Wii 3:** took the build at 12:10, Melee started, the kernel never logged a line and the Wii did not come
  back (its third such stop; the other Wiis none today). Held for the power button.

### Ranked: the overnight gate (2026-12-16 21:30 to 12-17 08:00 ET)

Bots at 1 delay frame against Slippi Dolphin 3.7.0, Wiis 1, 2 and 4 (Wii 3 held, the power button). Builds
9b4fba90, then eb792baa (the stage text), 32bf7291 and fc5aacd0 (the ledge limit's harness), 222da85e (the
comparator), 0a22ec95 (the scorer). J1216-050 to J1217-016: 110 runs, 773 games.
**0 SlippWii desyncs** (one replay difference, the comparator's: below; 0 checksum differences), **0 bytes
uploaded in play**, 719 of 757 replays stored: the rest are the scripted faults, a test's own error (a PC quit
at 30 s, after the bots' games had ended), and the expiry finding below. One hang: Wii 4 at 05:14, idle in the
Ranked queue 400 s after its last Ranked request (the rank's lookup), off the network after (no ARP); nothing in
its log; Wii 3's stops (12-12 on the night thread's build, 12-16 on Ranked's) are of the same kind.

- **The stage-strike screen's text was garbled on a CRT** (the maintainer's report; the capture card showed dotted
  bars for letters and broken arrows; a Dolphin screenshot was legible). Cause: five TObjs in Slippi's
  `GameSetup_gui.dat` (data offsets 0xb3ad8, 0xb3f90, 0xb6bbc, 0xb6f5c, 0xb78f0) use wrap_t MIRROR on images
  whose height is not a power of two. Dolphin wraps those by the true size; the Wii's GX wraps by the mask
  `t & (size-1)`, which skips rows (a simulation of `t & 39` reproduced the capture pixel for pixel). Fix
  (`so_files.c`, the table `fixes[]`, checked by file name, length and the old bytes before any write): wrap_t
  CLAMP, with scale.y -1 and translate.y 1 so HSD's matrix gives t' = 1 - t, the same rows MIRROR's one repeat
  drew (CLAMP alone drew them upside down: HSD's MIRROR translate). Captured after: every label sharp and upright,
  arrows chevrons. Applied in every later run (no "not the one expected"). PC test: the real linked file
  (`SO_TEST_GAMESETUP_GUI`). Slippi Dolphin is unaffected (it does not read the Wii's copy).
- **The ledge grab limit** (the maintainer's request; `--ranked-sets` G, H, B: the Wii over 45 grabs, the PC
  over, both; the autoplay writes the grab count at 4 s left of an 8-minute game): Slippi's rule holds on the
  Wii and both Dolphins. G credited the PC, H the Wii, B fell to stocks and percent, a tie, then its tiebreak;
  sets ended 2-1 and 1-2 as scripted; every replay MATCH; the Wii's "%s Exceeded Ledge Grab Limit" text_args
  logged, no crash (J1216-067, J1217-007/008/009). Harness fix: the stand-in Dolphin rolled back almost every
  frame and lost the count's write (fc5aacd0, which also moved two objects' rodata to data for room).
  At 64,4,1 Slippi's quality rule ends every game in about 20 s (J1217-013: 37 games, 0 desyncs, every replay
  stored): no game reaches the timer, so the limit can't apply there, on the Wii as on a PC. Under rollbacks at 28,4 (J1217-015, GHW and HBLW, 2 runs): the Wii's 14 reports
  credited G to the PC, H to the Wii, B a tie then its tiebreak; sets 2-1; 14 replays MATCH, all stored.
- **Fixed, harness:** score_ranked counted a reason-1 DISCONNECT ENet resent after the relay's next figures
  twice (run 20261217-043650-L2: seq 78, one Wii verdict); it now forgets a sequence number only at a new
  connection (0a22ec95).
- **Uploads expire in sets of long games: release-blocking** (the design agent's verdict, under RANKED_ARCH's
  "no safe expiry budget means no release"). An 8-minute game's replay is 1.4-2.6 MB compressed; the Wii's PUT
  runs 76-170 KB/s (TLS on Starlet, CPU-bound), so 12-35 s; the URL lives 600 s (570 by the kernel's margin); a
  PUT cut by the next game restarts from 0. With players who don't dwell between games (the bots' 1-3 s gaps),
  two or more long games in a row leave a replay no gap long enough: run 20261217-012859 (J1217-008), set 1 game
  1: 1,867,806 of 1,997,439 bytes (93%) sent in a 20 s gap, cut at StartMelee, then 690 s after its URL: not
  sent; the pool reached 4541 of 4544 KB and game 3's replay was not captured. J1217-009 (THGH, TTWW): all 3 runs
  lost set 1's first two. Short games and dwelling players: every replay stored. Rejected: holding the next game
  (the setup scene's 15 s ready timeout, tiebreaks skip striking, the PC waits unexplained), resuming the PUT (one
  signed URL, no resumable session), more RAM alone. Open, the maintainer's decision: delivery after the set (needs
  Slippi to accept a game's report and replay at the set's end, or fresh URLs), a spool on the SD card written
  between games only, a faster PUT (not measured).
- **A "desync" that was the comparator's** (J1217-010, run 20261217-034407 game 3, 64,4,1): a quality ending; the
  Wii left at frame 602, Dolphin played on to 714 with the Wii's inputs only to 594 (it repeated them, then neutral).
  The old bound (the first side's end less 7) compared Dolphin's guess at 595. Every state the same to 594, the
  Wii's checksums 0 differ. slp_compare now stops at the first input that differs within twice the rollback limit
  of the end (222da85e): MATCH.

### Ranked: a faster replay PUT (2026-12-17, 86cf4386, 7a0c388d)

The design agent's answer to the upload expiry: Slippi Dolphin gets its URL only in the report's answer and never
retries a failed or expired PUT (slippi-rust-extensions 934f373, game-reporter/src/queue.rs:193-384), so no fresh
URL is possible; make the PUT fit a gap instead. Changes: the replay PUT offers only the two ChaCha20-Poly1305
suites (once, every suite, if the handshake is refused; never on a certificate error), and the pre-upload check
uses the nibble-table CRC-32. Nothing in play changes but the capture reading its CRC table from one shared copy
(the same values). Release room after: code 1968, data 2620 bytes free; test build code 376 (one 512-byte root
modulus moved to data).

- **Measured** (J1217-018/019, THGH:dwell,TTWW:dwell at 44,4, the sets J1217-009 lost replays in): the PUT
  1.7x faster, 194 KB/s mean over 48 uploads (146-247) against 112 (97-124, 12 uploads); the fake saw
  CHACHA20-POLY1305. Every replay stored in 7 runs on the new build (43 games in J1217-019), where the old build
  lost set 1's first two in both its runs; the pre-upload check of 2.2 MB 0.5 s, from 1.8. Below the pinned 2x
  (Astra estimated 3-5x: the cipher was only part of the cost), no worse anywhere: taken.
- **Not known yet:** the old figures were the fake's choice (it prefers AES-256-GCM; the Wii always listed ChaCha
  first). Real storage may already have picked ChaCha. The live check reads the new "game N.M's PUT: TLS suite"
  line. The tie into its tiebreak (1.7 s) still has no gap: its replay waits for a later one inside its URL's life.
- **Wii 2 froze** about 2 min into the new build's first game of a boot (20261217-122412-L2; kernel and game, no
  upload yet that boot; answers ping, no HBC): not again in J1217-019's 6 runs; Wii 4 (05:14) and Wii 3 had such
  stops on the older builds. Held for the power button.
- **`mpcoll.c:1193` again** (20261217-132403, J1217-019 s102: Ice Climbers vs Falcon, Yoshi's Story, frame 3696,
  re-running in a 1-frame rollback; the same address 80388260 as 12-15's on b0f4cdc7, a build before this one).
  Both sides' replays survived and match to frame 3457 (the Wii's flushed copy ends there); the 239 frames up to
  the panic are on neither. 2 in about 2,500 games since 12-15; cause still open (the rollback engine's restore
  most likely, both times during a re-run). From the logs: 12-17's frame 3696 was finalized (confirmed inputs)
  and re-run after loading 3695; Dolphin passed it (it reached about 3701 before the disconnect), so the Wii's
  re-run state differed from the true game's. mpCollInterpolateECB's one caller (mpColl_80043754) passes
  `time` in (0, 1]: the NaN came from desired_ecb (the bones' positions, mpColl_LoadECB_JObj) or ecb/x64_ecb.
  No stack (Melee's dump prints symbol names only, and MxDb.dat is absent) and no ECB values were logged. About 1
  in 3.3 million frames of long games (2 in 9.7 million frames since 12-15, both in timer-length games); no
  player has reported it. A `--verify` build of 7a0c388d does not start a run (J1217-020, 3 failed at once).
  No reproduction hunt (the maintainer, 12-17: reassess first; the decision is open). Cheap captures for a
  next one: the PANIC line split under 160 characters; wii_mirror.py saving the unfinished replay when data
  stops (it saves every 10 s, so ~4 s were lost); a kernel dump of every CollData (offsets: fighters at
  HSD_GObjPLinkHead (0x804D782C) entry 8, items 9, user_data +0x2C; Fighter CollData +0x6F0, Item +0x378;
  CollData x34_flags +0x34, x64_ecb +0x64, desired_ecb +0x84, ecb +0xA4, ecb_source.kind +0x104).

### Ranked: the release gate opened, 1.9.0-beta.1 (2026-12-17, branch ranked-gate)

On the maintainer's word (RANKED_PLAN task 18). A release plays Ranked against Slippi's services as compiled:
the GraphQL API `https://internal.slippi.gg/graphql` (slippi-rust-extensions 934f373, slippi-gg-api/src/graphql.rs;
read, not run), replays to `storage.googleapis.com` (exact host, port 443), both names looked up at the admission,
the kernel's six roots only (GTS R1-R4, ISRG X1/X2). No config.ini line changes the destination; a release refuses
Ranked with another matchmaker, `test_mm_addr` or `test_tls_root` set, no account, or a test's dummy account.
Entitlement is Slippi's answer alone (401/403: Ranked off until a restart, as before). The users/profile REST URL is
not used by the kernel (ranks come from the matchmaker's match and GraphQL's getRankedMatchPersonalResult), so a
release needs none. The menu shows Ranked in every build (online_menu.s; `--show-ranked` is gone); the committed
boot codes are rebuilt (40064 of 40556 bytes; the same tools rebuild 1.8.4's byte for byte). Room: release code 1544 /
data 2492 free (1968 / 2620 before), the harness's Ranked test build 288 / 1340. Kernel tests 6198 / 6203 / 24 / 52,
test_online_gates PASS, test_ranked --local-only all passed (551 checks). **Still to confirm live** (one real set,
the maintainer's account, the log streamed): both hosts' chains end at one of the six roots; Slippi's upload URLs
name `storage.googleapis.com` exactly; the API takes `SlippWii/1.9.0-beta.1` as its User-Agent; entitled and
not-entitled accounts get the answers Dolphin's would.

### Ranked: the first live sets, 1.9.0-beta.2 and beta.3 (2026-12-17, branch ranked-gate)

The maintainer's live set on beta.1 uploaded no replay. The first theory, an upload URL longer than the kernel kept,
was answered in beta.2 (URL_MAX 2560, ANSWER_MAX 4096, the fake's URLs a signed URL's 1106 characters,
and a log line per report with the URL's length, never the URL), but the live set on beta.2 said why: every report got
HTTP 200 and `uploadUrl: null: no upload` for both games. Slippi's server asked for no replay, and Slippi Dolphin
uploads nothing then either; results and ranks were reported normally. The same set wrote a false "never started"
report: GameSetup sent at 2352.8 s, 0xBF (the next game's selections) at 2369.7, the report at 2371.8, the game
started at 2374. The 20 s watch counted from the setup while the players were still striking. Beta.3: the clock waits
while GameSetup's strikes go on (0xC4 status 10-16) and restarts at the decision (0xBF); Unranked, Direct and Teams
are unchanged, and a tiebreak (no GameSetup) still counts from the setup (`so_start_watch.h`, test_start_watch: 60 s
of strikes report nothing, 20 s stuck after the decision reports, Direct as before). Each admission now logs the
disc's status, its format and whether isoHash carries the image's MD5 (`ranked: the disc: ...`, never the digest).
Kernel tests 6231 / 6236 / 24 / 52.

### Input delay and timing

**Nintendont's "PDF + 1/2F" lag reduction, online.** It is already in there, in another form.
Slippi's online codeset, which SlippWii runs as Slippi Dolphin does, carries the same code
(tauKhan's polling drift fix with the visual buffer fix). Online, SlippWii's engine drives the
visual buffer part itself: one frame is left undrawn in the countdown, and every frame after it is
shown a refresh sooner. That half frame is what pays for the delay frame the netcode needs, and it
is how 1 delay frame online equals a tournament console offline ([ROLLBACK.md](ROLLBACK.md),
"Frames a refresh sooner"). An independent tester's numbers on 1.6.1, before the timing work,
press to the middle of a CRT: offline through Nintendont about 57 ms; SlippWii at 1 delay frame
about 53 ms; with the loader's *PDF + 1/2F* setting on as well, about 52 ms. On 1.8.0 the same
tester found 1 delay frame in line with their offline results. What the loader's setting does on
top of that online hasn't been measured since. The target is the console's timing, not the lowest
number: a change that makes online faster than a tournament console misses it too.

**A press played a frame late, now and then (1.8.0 to 1.8.3; fixed).** Melee's `PADRead` only
takes a controller answer that nothing has read yet: the SI's new-answer flag clears on any read of
the port's input words. Since 1.8.0 the kernel reads those words too, for the input suggestions it
sends the opponent (the snap, a log-only read at each poll, the tick), and after a rollback the
game's renewal reads a second time behind its early pad. When one of those came first, the game's
read was empty and Slippi played the pad of the frame before. Measured on 1.8.3 with a GameCube
controller in the port, 1 delay frame, a count of what each of the game's reads got (2026-12-10):

| ping | empty reads a game, of about 3600 |
|---|---|
| 44 ms | 0, 0, 0, 1 (and 0 of 8135 with nobody moving) |
| 60 ms | 1, 43, 5, 12 |
| 83 ms | 3 to 116 over 24 games, most 15 to 45 |
| 38 ms, the connection held 200-400 ms every 2 s | 326 to 388 (half of them with no newer answer to lose) |
| 83 ms, suggestions off | 0, 1, 4, 0 (the renewal's second read) |

The test bot never showed it: it writes its pad after the game's read. The fix is in the engine
(`rb_pad_fresh`, rollback.c): an empty read of the player's port takes the answer the SI still
holds, by the SDK's own routine, so the game plays the newest answer whoever read it first. On a
Wii, 28 games across those four cells: every empty read filled (0 to 388 a game); on about 90,000
answered reads the pad it makes was the SDK's own every time, some games with a person on the
controller; no desync; the kernel's slow polls in play at 83 ms 0, 11, 9, 6 a run against the
release's 1, 2, 23, 7. With a person
pressing through six games at 83 ms (2026-12-11), 155 empty reads were filled and 61 of those pads
were not the frame before's (2, 16, 11, 12, 0, 20 a game): inputs 1.8.3 played a frame late, on
time with the fix. Still owed: a run of the player's own build (the runs above had the engine
built for size).

A contributor (Smeag) found the same cause and sent a kernel patch: the snap waits until the game
has read, and the log-only read is skipped while an answer waits. Measured beside the release at
83 ms it left 3, 1, 15, 3 empty reads a game against 31, 15, 32, 74: those after the tick and after
the renewal's second read remain, which is why the fix went in the engine. His counter of "late
frames avoided" (76 to 93 a game here) also counts the spare answer arriving before the kernel
looks, so it reads several times high.

**Offline, faster.** A fix once brought the visual buffer part back to life offline, which made
offline half a frame faster than Slippi Nintendont's. It was undone on purpose: offline is the
reference that online is measured against, so it stays what Slippi Nintendont gives.

**More controller polls, so the Wii's suggestions go out sooner.** Promising for the PC player
(the 1317 to 1139 above). On hold, because the console's polling is what the input delay rests
on. Two things are known. The game plays the controller's answer from 7.8 ms before the refresh
(Melee polls twice a refresh), and a read earlier than that answer plays one 8.3 ms older, which
was the lag that came and went before 1.8.0. And a faster polling rate would make the delay move
with the read's lead instead of staying constant. A version that shows the game's reads and the
delay untouched ([TESTING.md](TESTING.md), "The input delay check") would be very interesting.

**A first game against an opponent starting a refresh behind** (85 to 105 ms of ping). It removed
most of the slow frames of problem 2: about one left per heavy game. Reverted all the same,
because one game then plays 8 ms later than the next for a reason the player can't see. A rule the
player can know, by ping alone for example, would be a different proposal.

**Waiting out frames when the Wii gets ahead** (after the PC hitches). Dolphin catches up too, the
Wii ends up behind, and that costs more corrections than it saved. Removed.

**Staying level by shortening every video line.** The picture was lost on the capture card.
Ending a frame one line early holds a picture, and is what is used, rarely.

### What a rollback costs

Where a pass's time goes at 45 ms one way: the load restores about 255 pages by DMA at 11.5 to 13
µs a page; a capture takes about 2.2 ms; finding the changed pages takes 0.25 to 0.35 ms each time;
the rest is Melee running the frames again. Tried so far:

| Idea | Result |
|---|---|
| Not restoring pages whose contents didn't change | About half of the captured pages are identical, but a load must still restore every page written since the capture, so nothing was saved |
| A checksum at capture to skip identical pages | The checksum (2.8 µs to fetch a page, 1.4 to 2.8 µs to sum it) costs what the skipped store saves (2.6 µs). Same pass time |
| Restoring by CPU copy instead of DMA | 33 µs a page against 11.5 |
| DMA and CPU copies pipelined | 17.8 µs a page against 13.0: they share the bus |
| Capture's stores interleaved with DMA | Capture 2.14 ms became 2.94 ms, the same contention |
| The newest captures, or the page table, in MEM1 | Only about 680 KB of MEM1 is free in a match; the page table's gain measured 0.1 to 0.3 ms a pass |
| Leaving the GX copy destinations out of the savestate | No measurable gain; put back |
| Two sender threads, thread priorities | See "Network" |

About 320 KB is rewritten every frame and so is in every savestate: Melee's object pool, where the
game writes a counter into every process each frame and animations update. We took that as real
state that has to be saved. Skipping animation work while frames are run again has not been tried;
we expect a desync, since hitboxes and platforms follow animations.

Our read is that the copying itself is near what this hardware can do, so the room left is in
saving or restoring fewer pages, or running less again. That is a read, not a proof.

### Network

| Idea | Result |
|---|---|
| Holding an ack 4 to 8 ms to share a datagram with the next pad | Worse: the Wii's inputs reached the PC 3 to 4 ms late instead of 1.9, and the PC rolled back more (1516 to 1649 a minute against 1317) |
| Acks sent ahead of queued pads | Only 11 to 18 a game change places; an ack mostly waits behind a pad already inside `sendto` |
| Two sender threads | The queue wait fell from 0.7 to 0.5 ms and `sendto` rose from 1.7 to 1.9 ms: IOS sends one at a time |
| Smaller pad packets (113 to 91 bytes) | `sendto` 2025 against 2027 µs |
| The network thread below IOS's own | `sendto` 1.1 ms, but received packets then wait 1.1 ms and polls up to 4.4 ms. No gain overall |
| Wi-Fi | Far too slow and uneven on a Wii. SlippWii checks for a wired adapter before it searches |

In Teams, raising the Wii's delay doesn't help the PC players (Slippi's time sync goes by the
frames' numbers); it stops the Wii's own waiting. A 4 ms hold for late inputs gave 30% fewer waits
at 144 ms of ping.

### Loading

**Disc reads as fast as the card allows.** One load in 27 crashed. Reads are paced instead (a 2 ms
seek, 60 MB/s), and the next game's files are read ahead between games. Together they took the
PC's wait at a game's start from about 23 frames to under one.

### The loader

**Stopping libogc's network start partway breaks online.** When B skipped Auto Update while the
network was starting, the loader stopped the start with `net_deinit()` before the game. The next
online match failed with "Failed to create mm client" (2026-12-16, one Wii). Waiting for the start
to finish instead fixed it, with the game picked at once and after 10 s in the menu. A start that
never began is fine (the kernel's `NCDInit` starts the network itself), and so is one that
finished; a start cut off partway leaves IOS's network in a state the kernel's start, which tries
each step once, can't use. Which step it was cut off in isn't known. `main` up to 1.8.4 stops the
start the same way when B skips a Lucky Stats upload, so skipping Lucky Stats and then playing
online probably failed there too; not tried.

**IOS's link state can't tell a missing adapter.** To make Auto Update give up at once with no
adapter or no cable, instead of after 20 s, the loader read the link state from
`/dev/net/ncd/manage` first, as the kernel's `so_net_link` does. With no adapter plugged in, it
still read link 3 ("wired") with the wired connection chosen (`26 a7 26`), so a missing adapter
looked like a working one. Dropped; Auto Update waits the 20 s, B skips it, and with Daily, Weekly
or Monthly a failed look isn't tried again until the next period.

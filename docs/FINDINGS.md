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

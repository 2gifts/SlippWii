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

## L-Cancel Red Flash crashed 1.10.0-beta.1 (12-29, fixed)

Slippi's code finds the fighter's data 0x60 bytes after its GObj, true only when the two lie side by side in the heap. Grouping the game's
objects (`group_objects.s`, new in the beta) puts other GObjs there: the first L-cancel missed online wrote the flash's colour over the
magnifier's draw function (exception 3 at c2000000, lr 80390f5c). A player's two crashes, and J1229-002 with the flash on: the beta crashed in
the first game of both runs with the same values; with the data's own address (`tools/ppc/lcancel_*.s`) 8 of 8 games, 0 desyncs. A code added
later must not count on where two of the game's objects lie. Runs without `--codes` never have the optional codes on.

## The netcode on 1.9.0 (2026-12-27 and -28, branch `rc-190`)

`rc-midwait` (the next section) merged onto 1.9.0, Ranked included. The reference is 1.9.0's product with the merged build's measuring tools (`ref-190`):
one harness and one bot for both. 1 delay frame, the four mirror matches, one run of 4 games an arm, both arms one after the other on the same Wii. The new
build first, 1.9.0 in brackets; columns as in the next section. No desync in any game.

| Ping | Input delay, ms | Presses off | Shown twice | Slow polls | PC rollbacks a minute | PC again per input | Wii again a rollback |
|---|---|---|---|---|---|---|---|
| 46 ms, 20 of jitter (J1227-157) | 40.4 (57.1, 48.4) | 0 (19) | 0 (3) | 0 (2) | 182 (353) | 0.11 (0.19) | 1.1 (1.1) |
| 60 ms (J1227-151) | 40.4 (57.1, 48.4, 40.4) | 0 (50) | 0 (1) | 0 (1) | 15 (5) | 0.01 (0.00) | 1.1 (1.0) |
| 72 ms (J1227-166) | 40.4 (57.1, 48.4) | 0 (12) | 0 (42) | 0 (17) | 106 (1913) | 0.06 (1.05) | 2.0 (1.5) |
| 86 ms (J1227-150) | 40.4 (57.1) | 0 (1) | 0 (34) | 0 (23) | 1832 (1899) | 1.13 (1.14) | 2.1 (1.8) |
| 100 ms (J1227-149) | 40.4 (57.1, 40.4, 73.8) | 0 (20) | 0 (485) | 0 (49) | 1890 (1670) | 1.18 (1.86) | 2.8 (2.1) |
| 116 ms (J1227-167) | 40.4 (57.1, 40.4, 73.8) | 0 (24) | 0 (965) | 0 (50) | 1980 (1765) | 2.27 (2.24) | 3.1 (2.5) |
| 150 ms (J1227-171) | 40.4 (57.1, 73.8, 40.4) | 0 (35) | 1 (2269) | 7 (68) | 2018 (1642) | 3.32 (3.25) | 4.0 (3.4) |

1.9.0 lost 6 presses in all (never played; 100 to 150 ms), the new build none of 723. One run a cell: the order is sure, the sizes are one run's.
**Where the new build costs the PC:** more rollbacks a minute at 60 ms (15 for 5, one frame deep) and at 100, 116 and 150 ms (13, 12 and 23% more). Frames run again a minute: 2130 for 3076 at 100 ms, but 3949 for 3613 at
116 (9% more) and 5916 for 5174 at 150 (14% more), nearly all rollbacks there two frames deep or more on both builds. For each input the Wii changes that is 1 and 2% more: the new build's inputs all arrive as changes of their own.

**Ranked at 100 ms** (J1227-173 and J1227-170: two sets of three games, the frame marker, no probe): frames held or skipped from frame 84, by the Wii's own count, 0 (837); slow polls 9, at most
21 ms (some 30 ms ones in every game); the PC's frames run again 3332 (4623) in 9,400. Every report was accepted, every replay arrived whole, both sets ended as `normal_completion`, and
a game's end still takes 1.77 s from the report to the next screen (1.76).

**What the merge broke, and its repair:**

- **A crash on Ranked's stage screen after a set's first game** (J1227-162 and -163, both Wiis; exception 2 in GameSetup's code, 0x39D8 in its file). That screen draws the rank icons from
  `SlippiCSS_gui.dat`, by the character select screen's table (its address at 0x80005614). Both were freed with that screen; Slippi relies on no game writing so high in its heap. The
  netcode's page pool takes the top 2 MB of that heap. The port kept a copy of those bytes over the game at first; since the merge of 1.9.1 the engine keeps none, and the screen loads the file again
  for itself (`SO_GCT_ICONS_FIX`, "Ranked's stage screen after a game" below).
- **The same screen after Pokemon Stadium, closed by the same fix.** A reader pointed out that on Pokemon Stadium with two heavy characters the pool (99 to
  106 pages) begins above the table, and what the game's own heap writes below it would be lost. It does grow over it: by up to 143 KB in 19 of 1,032 games on record (the `m1=` field of `rb g`; taking the pool's end at 0x811A0000 and the table where the two crashes had it, 0x810EB760, for every game), nearly all of them
  Ice Climbers mirrors on Stadium, which transforms in Ranked too (Slippi sets its frozen mode to 0 there). **1.9.0 has the same overlap, and no crash was seen from it in these runs:** three Ranked sets with an Ice Climbers mirror on
  Stadium as the second game came through (J1228-001, -004, -010), the new build's the same (J1228-002, -005, -009; in the last its heap reached 96 KB past the table). It took Ice Climbers against Zelda, or two Ice Climbers, on Battlefield and then Stadium to show it (J1228-023, -026).
  No other mode has such a screen after a game. **For the next one: memory a scene freed is not free for the taking online; the pool is where to look first.**
- **The match quality rule read the Wii's lead as a bad connection.** Both sides' rollback depths add up to the same (2.89 frames at 100 ms, both builds); the new timing takes some of the PC's onto the
  Wii, whose own reading then lay at the rule's limit of 2.00 in some intervals (debt 23 of 30 in one run). The lead a side takes on purpose is now left out of the depth it is judged by: 1.83 to 1.87 and
  no debt in the Ranked games above. At 116 ms 1.94 and a debt of 8 at most (1.9.0 1.60 and 4). At 150 ms either build's match is ended by the rule. (Only the Wii's own reading leaves the lead out; the PC judges by Slippi's rule as it is.)
- **No room.** The two together were 16.5 KB over the kernel's code region: 40 KB of the data region went over, from the Bluetooth stack's packet buffers (80 where there were 120; no more than 20 can be in use).
  The PowerPC codes outgrew theirs too: what can live in the codeset does (`g_online_extra.bin`), and two of those codes now look at the scene first, since every mode of a boot runs the codeset.
- **A real controller in the Wii's port spoils the latency probe's levels** (Wii 1, plugged in between two arms of J1227-148: two pads 3 us apart). The totals from press to picture stay right.

**Also on the merged build:** the verify build, 6 mixed games at 100 ms (J1227-175): 0 misses, 0 errors, 0 desyncs. A soak of 12 mixed games at 80 ms (J1227-178): 0 desyncs, no slow poll, all at the console's timing to
their end. The product's last commit at 100 ms again (J1228-003): 122 presses, all at 40.4 ms, no frame shown twice, no slow poll. Teams (20261227-234509): 2 games, the four replays alike. Party (20261227-234939): the game alike on every
side and the Wii searching again by itself, but the PC's bots never came back for a second game; the same with 1.9.0's build (20261228-000116), so the bots' own.
**Ranked at 72 ms** (J1227-174: three sets, one with a game played to the 8-minute timer and its tiebreak): 8 games, every report and replay in, every set `normal_completion`, no frame held or skipped. At 86 ms, in 9 games of up to two minutes (J1228-005 and -009; 1.9.0's -004 and -010): 0 frames held or skipped from frame 84 (1.9.0 4199), every report and replay in. (The 72 ms report lists 11 problems: the PC's listener for the
Wii's live replays connected 205 s after the start where it takes 5 to 10, and the scorer held the second set against the first. The test server has all three of the first set's reports and replays. The same
wait of 201 to 205 s is in six earlier runs since 12-11, one of them 1.8.6's (20261225-170244-L2), seven of about 2,400: not the merge's. Its cause is not known; it can delay a console mirror started as the Wii boots.) **At 150 ms** (J1227-176) the quality rule ended all 5 matches on both sides, the replays came in, and the Wii searched again each time.
**Where Slippi's quality rule ends a Ranked match** (one set of three games a cell, `--ranked-play-s 60`; J1228-013 to -016, -018 to -021; "PCs": two Slippi Dolphins at 2 delay frames). The most debt either side had, of the 30 that end it:

| Ping | New build | 1.9.0 | Two PCs |
|---|---|---|---|
| 108 ms | none ended, debt 0 | none ended, debt 4 to 10 | none ended, debt 4 to 8 |
| 116 ms | 3 of 3 ended, at 22 s | 2 of 3 ended, at 37 and 60 s | 3 of 3 ended, at 22 s |
| 133 ms | 3 of 3, at 22 s | 3 of 3, at 22 s | not run |

So at about 116 ms a Ranked match against the new build ends where it does between two PCs; 1.9.0's lasted a little longer, its rollbacks scattered from 1 to 4 frames deep where the new build's and a PC's are steadily 2, which is the rule's limit.
At 108 ms the PC ran again 0.45 frames for each it played against the new build, 0.72 against 1.9.0 and 0.57 against a PC.

**With a player's codes all in** (delay buttons, ping display, crash reporter; J1228-011, -012): 5 games, 0 desyncs; on the capture card the Online Play menu, the code entry, the ping and the delay in the game, the stage select and the character select
screen's options are there and right, and so is the loader's settings page (the release build's own loader).
**Offline** (the bot of branch `offline-game-1.8.4`, `tools/latency/offline_game.py`, on both builds; two boots each, VS and Training in turn): 12 games on each, every press on record 33.3 ms from the reading to the retrace (88 presses in 11 games; 1.9.0 102 in 12), none shown twice. The game missing from the new build's count, and one with 3 presses, are in the log's first minute, before the network is up, where the small log buffer drops lines.
**480p** (J1228-022: Force Progressive and Widescreen, 92 ms or so of ping, rollback on): 2 games, 0 desyncs, no frame shown twice from frame 84, 12 slow polls of at most 21 ms with the live replay stream on. **A player who leaves** a Teams game 30 s in (20261228-014014): the three
others played on to the end, their replays alike.
**By hand, the release build of d4d6a9bf on Slippi's own service** (the maintainer, 2026-12-28 evening; no trouble felt or seen): one Direct game at 5 ms of ping and three Ranked sets, 8 games in 22 minutes, at 52, 52 and 41 ms: no poll over 20 ms, no refresh missed,
0 checksum differences, no wait after the countdown, one frame advanced to stay level in all. Every report accepted, three `normal_completion`. Then an offline game and a clean exit to the Homebrew Channel.
**Not done:** the update check (the loader's source is 1.9.0's, unchanged); a person's game at 70 ms or more, and Teams by hand.

## The picture flickering after a stall: no frame ends a line early any more (2026-12-28, branch `rc-190`)

A player's capture card, 480i: the game's clock stuck for 0.18 s (waiting for the opponent), and then for 2 s fields that went black, at one point every second one, while the game ran on. A BVM had shown "interlacing" in the same way, and 480p
had lost the picture in November.

- **Cause: very likely, not proven** (the player's logs end the night before the video). A Wii over 4.5 ms behind its opponent ended every second field a line early until it was level (`vi_nudge`), 2 ms a
  second, and only after a stall or with the slower clock. A field a line short is one some receivers drop. Ours don't: a line's move at most in some 80 minutes. In the player's logs 3 games of 22 were that far behind. The code was the same from 1.8.4 to 1.9.1.
- **Now the picture's timing is never touched** (2f5c845b), in any video mode. What keeps the two level: the pad read earlier, the second packet's pull (Dolphin runs a little slower), and past 8 ms a frame advanced.
- **The pull had to do more for it.** It was for a Wii with a lead to keep. b97e58de: with no lead, a lag that would cost the PC a frame to run again is made up too (44 to 56 ms of ping, and just over 85). 85d46c9c: twice as fast while over 3 ms short.

Lag spikes of up to 120 ms every 8 s and 1% loss, 1 delay frame, 4 games a run, a minute (J1228-058, -059, -061, -062, -067, -068; "before" is 77b27196: the same build with the short frames). No desync in any game.

| Ping | Build | Runs | PC rollbacks | PC frames again | PC 2+ deep | PC frozen, frames | Wii: shown twice | Wii: jumps | Frames advanced |
|---|---|---|---|---|---|---|---|---|---|
| 52 ms | before | 4 | 112 | 138 | 7.9 | 0.70 | 1.5 | 1.3 | 1.0 |
| | short frames gone | 2 | 173 | 201 | 8.3 | 0 | 2.1 | 2.0 | 1.8 |
| | + b97e58de | 2 | 121 | 150 | 11.0 | 0 | 1.8 | 1.6 | 1.1 |
| | **+ 85d46c9c** | 2 | 100 | 136 | 14.7 | 0 | 2.1 | 1.9 | 1.1 |
| 66 ms | before | 6 | 282 | 340 | 35 | 0.40 | 3.3 | 2.7 | 1.4 |
| | short frames gone | 2 | 352 | 418 | 36 | 0 | 3.5 | 3.0 | 1.8 |
| | + b97e58de | 1 | 303 | 374 | 47 | 0 | 3.9 | 3.6 | 2.2 |
| | **+ 85d46c9c** | 3 | 344 | 388 | 25 | 0 | 3.3 | 2.5 | 1.5 |

- **The rule was missed at 66 ms:** no more than 10% over "before", and it is 14% more frames run again and 22% more rollbacks. By the spread from game to game that is anything from 7% fewer to 39% more (90%), so it may be chance; all the runs without short frames together
  say 16% (2% fewer to 37% more). At 52 ms 2% fewer. The PC was never frozen at the rollback limit in the 12 runs without short frames, 20 frames in the 10 with.
- **Against 1.9.0's netcode** (which 1.9.1 has too; `ref-190`), the final build d4d6a9bf, 66 ms with the same spikes, 2 runs of 4 games each on Wiis 2 and 4 (J1228-070), 1.9.0 in brackets, a minute: PC rollbacks 360 (553), frames again 398 (627), 2+ deep 22 (49);
  frames shown twice 3.6 (5.7), jumps 2.6 (5.0); in all: slow polls 0 (28), PC frozen 0 frames (4). Every one of 167 presses at 40.4 ms (1.9.0: 57.1 and 48.4, 11 of 164 at 40.4). 0 desyncs. 1.9.0 ended 1,187 frames a line early, some in each of its 8 games.
  The strong pull ran 1.2 to 1.6 s a time, 143 to 1,124 frames a game.
- **Slow polls:** 6, of 20 to 26 ms, in 5 of the 16 runs without short frames (steady ones included), none in the 13 with. Five of the six came at frames 93 to 100, the first deep rollbacks of play, in games where the Wii was level or ahead: not where a short frame
  had been at work, and no more frames were shown twice for them. Perhaps chance; not explained.
- **The Wii's picture:** at 66 ms as before; at 52 ms frames shown twice 2.0 a minute for 1.5 (all runs without short frames together).
- **85d46c9c is not shown to help the PC:** its gain over b97e58de is within the noise. At 66 ms the frames advanced on the Wii are back where they were. Its log line was cut off in all these runs, so how often it acted was first read in J1228-070 (below).
- **Input delay:** 40.4 ms on every press that could be read with the last build: 174 at 66 ms, 94 at 52 and 111 at a steady 86 ms (Wiis 2 and 4). Wii 1's runs can't be read (a real controller in its port), and the farm's default scoring tools (5ed5bdc5) take an early renewal's extra read for another delay: read with this branch's.
- **Steady line**, one run each, before against b97e58de: 28 ms, 52 ms and 86 ms the same (no frame shown twice; PC rollbacks 0 and 0, 0 and 0.7, 1861 and 1842 a minute; 1885 with 85d46c9c). At 28 ms the pull never ran: nothing there is late for the PC. The probe reads 39.3 ms there with either build: with hardly a rollback the pad is read 5.9 ms before the retrace and not 7 (`poll_us`), and a real controller's answer, in by 7.4, is the same at both.
- **Ranked** (J1228-063, 86 ms, b97e58de with 1.9.1's two fixes): two sets of three, one with a 113 s Ice Climbers mirror on Stadium. Every report and replay accepted, both `normal_completion`, the six uploaded replays the PC's frame for frame. The farm lists the run as failed:
  the console's live replay stream connected 207 s after the boot and then sent nothing, so the harness never saw a game end. **Open:** the late connection is the one in the section above ("Ranked at 72 ms"), the empty stream was seen once before (20261212-185153). It is Slippi's console mirroring only; the card's and Ranked's replays were whole.

## The Wii ahead by as much as pays, and waits inside a rollback (2026-12-27, night, branch `rc-midwait`)

All of it 1 delay frame, the four mirror matches (Ice Climbers, Peach, Game & Watch, Luigi), the probe on, the PC in the farm's own Slippi Dolphin. "PC": frames
the PC runs again for each input change of the Wii's. "Wii": frames the Wii runs again in a rollback, on average.

**The model that decides all of it.** The two sides' waits for each other's inputs add up to the ping less about 51 ms (the Wii at 1 delay frame, the PC at 2, and 7 ms
of the Wii's own between a read and the picture). A side ahead by 1 ms gives the other 1 ms and takes it from itself. Neither side's cost is a slope: it is flat, and goes up by a
frame with each refresh the inputs' way takes (the PC) or each 14.3 ms (the Wii: a refresh less the 2.4 ms that frame costs to run), with some 3 ms of jitter round each step.
So a lead is worth having where it takes the PC over a step and leaves the Wii short of its own next one, and nowhere else. Where both have a step within the same 8 ms (62 to
70, 82 to 88, 114 to 120 and 144 to 150 ms) one of the two pays whatever is done.

**Against 1.8.6** (`ref-186c` 5a46ef0b: the release and the instruments), the same seed and Wiis, 4 games an arm. The new build first, 1.8.6 in brackets; two PCs from J1226-242 to -248 and
J1227-026 to -028. 60 and 72 to 150 ms were played on f4e8b40f and 46 ms on 37b2d3b1, the product: they differ only under 50 ms of ping. "Presses off": off their game's own level. "The Wii again": frames the Wii runs again in a rollback, on average. No desync in any arm.

| Ping | Input delay, ms | Presses off | Shown twice | Slow polls | PC rollbacks a minute | PC again per input | Two PCs | Wii again a rollback |
|---|---|---|---|---|---|---|---|---|
| 46 ms (J1227-064) | 40.4 (48.4) | 0 (1) | 0 (1) | 0 (2) | 0 (0) | 0.00 (0.00) |  | 1.0 (1.1) |
| 46 ms, 20 of jitter (J1227-065) | 40.4 (48.4) | 0 (0) | 0 (2) | 0 (8) | 144 (326) | 0.09 (0.18) | 0.03 | 1.2 (1.2) |
| 60 ms (J1227-054) | 40.4 (57.0, 48.4) | 0 (16) | 0 (3) | 0 (8) | 1 (39) | 0.00 (0.02) | 0.00 | 1.1 (1.1) |
| 66 ms (J1227-059) | 40.4 (57.1, 48.4) | 0 (41) | 0 (4) | 0 (8) | 197 (914) | 0.11 (0.50) | 0.06 | 1.2 (1.4) |
| 72 ms (J1227-051) | 40.4 (57.1) | 0 (1) | 0 (67) | 0 (20) | 134 (1899) | 0.08 (1.05) | 0.58 to 0.66 | 2.0 (1.5) |
| 80 ms (J1227-052) | 40.4 (57.1) | 0 (1) | 0 (14) | 0 (16) | 172 (1976) | 0.10 (1.12) | 1.13 | 2.1 (1.5) |
| 86 ms (J1227-053) | 40.4 (57.1, 40.4) | 0 (12) | 0 (384) | 0 (34) | 1822 (1825) | 1.13 (1.12) | 1.13 | 2.1 (1.8) |
| 100 ms (J1227-055) | 40.4 (57.1, 40.4) | 0 (11) | 0 (309) | 0 (49) | 1848 (1699) | 1.19 (1.79) | 1.21 | 2.9 (2.2) |
| 116 ms (J1227-056) | 40.4 (57.1, 73.7, 40.4) | 0 (28) | 0 (1610) | 0 (50) | 1965 (1705) | 2.22 (2.22) | 2.27 | 3.1 (2.5) |
| 133 ms (J1227-057) | 40.4 (57.1, 40.4, 73.8) | 0 (29) | 0 (1586) | 4 (68) | 1807 (1584) | 2.30 (2.84) | 2.22 to 2.26 | 4.0 (3.0) |
| 150 ms (J1227-060) | 40.4 (57.1, 40.4, 73.7, 69.3) | 0 (38) | 0 (2631) | 2 (68) | 2022 (1606) | 3.37 (3.26) | 3.47 | 4.0 (3.3) |

**A second seed at the two highest pings, on the product itself** (seed 43, 37b2d3b1, 4 games an arm, 1.8.6 in brackets): the same again.

| Ping | Input delay, ms | Presses off | Shown twice | Slow polls | PC rollbacks a minute | PC again per input | Wii again a rollback |
|---|---|---|---|---|---|---|---|
| 133 ms (J1227-079) | 40.4, all 108 (57.1, 40.4, 73.8) | 0 (26) | 0 (1007) | 4 (68) | 1889 (1620) | 2.27 (2.94) | 4.0 (3.0) |
| 150 ms (J1227-080) | 40.4, all 88 (57.1, 40.4, 74.0) | 0 (35) | 0 (1895) | 5 (68) | 1963 (1659) | 3.42 (3.26) | 4.0 (3.3) |

All nine slow polls came in the first 14 frames of play (84 to 97) of the games of Ice Climbers and Peach, 29 ms at most; none was seen on the screen.

**What each step gave** (the PC's frames run again per input at 80 ms of ping, where two PCs have 1.13, unless said; one run of the four matches each, a run repeats to within a tenth or so of itself):

| Commit | What | PC | Runs |
|---|---|---|---|
| f6ba6ff4 to d1609a8e | the Wii up to 8 ms ahead where that takes the PC over its step; a rollback's frames each wait for their own input | 1.06 to 0.31 | J1227-003, -007, -011 |
| 1f7c59aa, 06e15150 | the opponent's inputs told to the engine as the packet arrives, 1.3 to 1.8 ms before the network thread has taken it | the Wii's side: its waits end that much sooner | J1227-012 on |
| 579402cc | a second packet that would leave as the next pad does goes after it | 0.31 to 0.20 | J1227-011, -020 |
| 6df5fc57 | the pad's datagram made by the kernel's main thread and put with the sender: no network thread, no ENet queue | 0.20 to 0.15 | J1227-033, -037 |
| 170c6fd1 to 5de90a53 | the game's command taken as it is given; an ack about to leave goes in the pad's datagram; what can wait for the pad waits | 0.14 (0.15) | J1227-041, -044, -046 |
| f4e8b40f | the lead kept to 83.5 ms (81) and 1.2 ms more of it at 80, as a pad now leaves sooner | 0.10; at 82 ms 1.05 to 0.70 | J1227-048, -052 |
| 75f707d5, 37b2d3b1 | each pad twice under 50 ms of ping too, 3 ms apart, where the round trips lie more than 10 ms apart | jittery 46 ms: 0.09 to 0.13, to 0.06 and 0.09 (1.8.6 0.18) | J1227-045, -047, -049, -065 |

**Where a pad's milliseconds go** (from the controller's read to the packet handed over by IOS, means over a game at 80 ms, instrumented builds):

| Stage | 72de1f27 | 5de90a53 | |
|---|---|---|---|
| the read to the game's command | 0.02 | 0.02 | |
| the command seen by the kernel | 0.23 | 0.09 | it slept, and passed its whole loop twice a command; now it watches from 60 us before the read is due |
| the command's work before the pad is ready | 0.45 | 0.35 | mostly a cold instruction cache; what can wait (the lead's steer, the suggestion) waits until the pad has gone |
| the pad to the sender | 0.4 | 0.05 | was the network thread and ENet |
| the sender's turn | 0.24 | 0.15 | it runs when the main loop sleeps |
| IOS's sendto | 1.0 | 1.0 | IOS's network module and the LAN adapter's USB: the kernel can only stay out of its way |
| **in all** | **2.3** | **1.7** | |

Two sendto's at once in IOS might hide the last one; the one try at that froze the console, and it needs someone at the power button.

- **A command took two passes of the kernel's loop because of a memory card that is never there.** The game gives each command in two halves (select, then the transfer). 72de1f27 made the kernel look for the second right
  after the first, but only where the select had found a device, and in slot B, Slippi's, it finds one only with a memory card emulated there. So the change did nothing (0.199 against 0.196), and the watch for the command built on
  top of it seemed to catch nothing either: it caught the first half in 89 of 100 and lost the second to the next pass. Counting what the watch saw, and not only what it gained, found it (J1227-044, `rc-answer6`).
- **An `irq_restore` that gave back too much** (4d8029a2). The engine's restored the whole machine state register, floating point bit included, where Melee's own gives back only the interrupt bit. In a wait inside the game's
  thread with interrupts on (new in this line), another thread's floating point state could be taken for this one's: a desync or a panic in the first tries of the waits. The same code is in 1.8.x, `main` and `ranked`, where it runs with
  interrupts on in `input_wait` only. It may be the open `mpcoll.c:1193` panic of 12-15 and 12-17: not shown.
- **A review by GPT-6.3 Astra, read only (6df5fc57): ten findings, nine fixed in 71bad688.** The worst: a late duplicate datagram from before a rematch taken as this game's input; a wait in the game's thread past its time by the length of its
  own question to the kernel; the word "an input changed" set before the input was there; the network thread acking a pad the receive hook had just acked; early inputs off for a whole game if the opponent's first pad came after rollback began.
  The tenth, two instructions in `irq_restore` between its read and its write of the register, stays: the console's own `OSDisableInterrupts` has the same. What came after 6df5fc57 was read by a fresh Claude reviewer, not by Astra (at its usage limit): no crash, hang, desync or lost input, but
  one rare fault (the word "an input changed" could go back to an older frame, at worst a late frame) and an ack lost now and then, which the next frame's covers. Both are fixed on `rc-review2` (ea5d1f99), which is not the product: at 72 and 116 ms it read the same (J1227-083, -084), at the jittery 46 ms 0.117 PC frames again per input against 0.091 (J1227-085, -065; two Wiis, one run each).
- **Pokemon Stadium's change of form: no late read after any of the new builds' 78 of the night** (every ping, `polls after the load` in the logs: the longest 19.2 ms), where 1.8.6 had two of 11 and the builds of the day before 21 of 157, with one frame in 24
  shown twice. What took it away is not shown; the likely ones are the waits inside a rollback and the inputs told early, since the late ones were rollbacks of 4 to 5 frames over the file, begun late.
- **Other checks on the product:** the kernel's PC tests (211,555 checks) and the engine's; Teams and Party, two games each against three PCs, all 8 replays the same (20261227-031544, -032022); a Teams player's connection cut in play (-032457: the Wii waited 369
  frames for the player's time to run out, 384 on a PC in the same game, and played on to the end with the same game). After such a wait the Wii stays about 40 ms behind the PCs, which roll back 2.3 frames for its inputs instead of 1: as on `rc-cand`, not new, not fixed.
- **One game in 98 began with a wait of 5.7 s, the test PC's own** (J1227-055, 100 ms, game 4): its Dolphin sent the pads of frames 3 to 5 and then nothing for 6.3 s, before the Wii's first input had reached it. The Wii waited at its limit in the countdown (`game waits`, frame 13), and the
  game went on at the console's timing.
- **Spikes and loss** (J1227-070: 66 ms, 1% loss, spikes of 60 to 120 ms every 8 s, 8 games an arm, 1.8.6 in brackets): every one of 182 presses at 40.4 ms (57.1, 48.4 and 40.4), shown twice 18 and 12 a run (79 and 54), slow polls 0 (28 and 35), PC frames again per input 0.32 and 0.24 (0.45 and 0.44). What is left is the frames
  the Wii waits for inputs held up in a spike.
- **The verify build** (J1227-068, 80 ms, 8 mixed matchups): 0 misses, 0 errors, 0 desyncs. **A soak at 116 ms** (J1227-069, 12 mixed games): all 12 at the console's timing to their end, 17 slow polls (at most 24 ms; the next entry), 0 desyncs. Both from `rc-smallbt`.
- **The soak's slow polls are the PC's live replay stream's** (the test harness's, as Slippi Launcher's console mirroring; `--no-mirror` leaves it out; recording to a drive is another thing, the harness's `--replays`, and was off in all of these). The soak's games at 116 ms, 1 delay frame:

  | Build | The stream | Games | Slow polls in play | Presses at 40.4 ms | Shown twice |
  |---|---|---|---|---|---|
  | `rc-smallbt` (J1227-078 S) | on | 8 | 14 | all 209 | 0 |
  | the product (J1227-078 X) | on | 8 | 11 | all 218 | 0 |
  | the product (J1227-081, seeds 97 and 98) | off | 16 | 0 | all 426 | 0 |

  With the stream on, the network thread holds the client's lock over 1.5 ms some 30 times in 10,000 frames, for 3 to 5 ms at worst (about once without the stream), and the game's question waits for it. That is likely the stream's larger blocks, ten a second since 37b3574c, going out at that thread's own
  priority; not shown. That commit is not in `rc-cand`, which had no slow poll in a soak with the stream (J1226-236), but on another seed and without the relay's suggestions; the same games on it did not start (J1227-082, an option its relay does not know). Open, for a player who mirrors an online game to a PC: 20 to 22 ms between two polls, no frame shown twice.
- **Recording replays costs nothing** (the product, seed 41, 4 games each, as the acceptance's but with the harness's `--replays`; all runs above had it off): 72 ms (J1227-088, a USB stick), 86 (J1227-089, a drive that cannot be opened: one failed try a game) and 116 (J1227-090, a USB stick, writes up to
  473 ms long). All 322 presses at 40.4 ms, 0 shown twice, 0 slow polls, 0 desyncs; the PC's frames again per input 0.09, 1.12 and 2.27, as without. All eight replays were saved to their last frame by the writer's own log; their files were not read.
- **An answer can take 1 to 2.4 ms where an opponent's packet lands as the game asks** (the network thread has the lock then): 50 to 125 in 10,000 frames in three runs at 72 and 116 ms, 0 to 14 in the others; 1.8.6 about 1. It has cost no slow poll.
- **Two Wiis against each other** (20261227-041754-WA and -WB, 72 ms, 4 games, 21,500 frames): 0 desyncs, 0 slow polls, 0 frames shown twice in play, all 249 presses at 40.4 ms on both sides. Wii 2 waited 41 to 69 frames at the start of each game (frame 9, in the countdown): Wii 4,
  whose card is slow, was that much later.
- **The input suggestions' way, with a bot that plays as a hand on a controller** (J1227-074, 86 ms): the controller's answer made the game's pad in 98 to 99% of the polls and 399 to 517 suggestions went out a game, half as many as the PC sent. What they save the PC: the table at the end of this section.
- **The lobby and verify test builds no longer fit as they were:** the engine is 1.7 KB more than `rc-cand`'s and the bot 1 KB, and the code region has 3.1 KB left in a player's build. Lobby runs: `--boot-arg=--small-engine --boot-arg=--no-delay-buttons --boot-arg=--no-ping-display`. Verify runs and long soaks: branch `rc-smallbt` (test only), which
  gives up Bluetooth buffers. "ld returned 1" is what it looks like.

**Tried and not taken:**

- The rest: the Wii a little behind the PC under 50 ms, so that neither rolls back. 6 to 14 PC rollbacks a minute at 46 ms, for what the waits inside a rollback give without it (J1226-279, -285, -291).
- The whole pass held for the newest input: no better than each frame's own wait, and more to lose when the guess is wrong.
- A lead of 8 ms wherever the PC's step is within 13: at 116 ms the PC gained 0.2 and the Wii's rollbacks went from 3.0 to 3.3 frames (J1227-010).
- The client's lock taken in each poll for the early inputs: the poll waited for the network thread, up to a ms.
- A gap of 16 ms between the two copies of a pad: the second meets the next pad in IOS.
- Two copies of each pad at a steady 46 ms: they move the PC by half the gap between them, and the Wii ran 51% of its frames ahead of an input instead of 28% (the product 21 to 38% a game, 1.8.6 71 to 99%, J1227-064), for a PC that had no rollbacks to lose (J1227-050).

**What stops each lever now:**

- *The PC's rollbacks:* the ping itself. Its steps come at 61, 95, 128 and 161 ms of ping with the Wii level; the lead moves the first to 83.5. From 84 to 95 it has one frame to run again whatever is done, as against a PC; the lead is 0 there, or its least (1 ms) from 90.
- *The Wii's rollbacks:* one delay frame. An input is needed 14 ms after the Wii's own read, and each 14.3 ms later costs one more frame, at 2.4 ms each. That is the price of the console's delay, and why it puts the opponent's moves right up to a frame deeper than 1.8.6, which plays a refresh later.
- *The way out:* 1.0 of its 1.7 ms is IOS.
- *An unsteady connection:* the lead goes by the middle of the round trips, not by how far they scatter, so at 46 ms with 20 of jitter there is none and a tenth of the Wii's inputs reach the PC 0 to 3 ms late (0.09 frames again an input, two PCs 0.03). A lead of some 1 ms more where
  the round trips scatter would halve that; it is less than one run differs from the next, and not built.
- *The input suggestions* (the table below, one run a cell, where a run differs from the next by up to a tenth: the order is likely, the sizes are not measured). A Wii's suggestions save the PC less than another PC's do, as the
  console asks its controller twice a refresh and an adapter 1000 times a second. Asking four times a refresh was simulated and looked no more than a few in a hundred better. Not built: the console's polling is what the input delay
  rests on, and it can only be judged with a real controller plugged in. The simulated try is `rc-polls4b` (test only).

  | The PC's frames again per input at 86 ms, bots as hands on controllers, one seed, one run each | No suggestions | With them |
  |---|---|---|
  | against a PC (all changes, 0 to 16.7 ms ahead) | 1.14 (J1227-077) | 1.00 (J1227-072) |
  | against the Wii, 2 polls a refresh, the product | 1.15 (J1227-075) | 1.10 (J1227-074) |
  | against the Wii, 4 polls a refresh, simulated | | 1.06 (J1227-076) |

- *The Wii's refresh:* at 150 ms four frames again and the new one fill it for Ice Climbers and Peach: the last hitches.

## The PC's bot pressed too little at a high ping (2026-12-26)

**Every run before e1d9f353 (since the bot of 2026-11-11) in which the PC rolled back often had a PC opponent quieter than planned.** The bot holds the game's frame
number, which picks its input, to 120 past its own count of polls (at a game's start the number can be anything). On the PC a rollback puts the
bot's memory back with the game's, so that count lost each rollback's frames; some 120 frames behind, the bot went by the count, slower than the game. By its
input changes in the replays (the plan: about 1,900 a minute):

| Run | PC rollbacks a minute | Changes a minute by the PC's bot |
|---|---|---|
| 72 ms, the candidate (J1226-133) | 406 | 1,680 to 1,750 |
| 72 ms, 1.8.6 (the same job) | 1,907 | 810 to 840 |
| 100 ms, the candidate / 1.8.6 (J1226-134) | 1,897 / 1,717 | 900 / 1,260 |
| 116 to 150 ms (J1226-125 to -131) | 1,900 to 2,200 | 900 to 1,200 |

The Wii's bot was never affected (its codes are not in what a rollback puts back; 95 to 98% of its inputs are the plan's, in both builds). What it means for older
numbers: the Wii's load at a high ping, and so its late frames there, was measured with half to two thirds of the opponent's inputs, for every build; a
comparison of two builds favours the one whose PC rolls back more; PC against PC was quiet on both sides. The PC's own rollbacks are the Wii's
bot's doing and stand.

**With the bot on its plan** (e1d9f353, the product as 24046c96, 1 delay frame, real rules, the four mirror matches, J1226-193 to -198):

| Ping | PC's bot, changes a minute | Input delay | Shown twice in 4 games |
|---|---|---|---|
| 72 ms | 1,881 | 40.4 ms, all 114 presses | 0 |
| 100 ms | 1,922 | 40.4 ms, all 94 | 0 |
| 116 ms | 1,890 | 40.4 ms, all 104 | 0 |
| 133 ms | 1,891 | 40.4 ms, all 100 | 0 |
| 150 ms | 1,918 | 40.4 ms in two games; Ice Climbers and Peach stepped to 48.4 | 7 (3 and 4 in those two) |
| 166 ms (begins at step 1) | 1,754 | 48.4 ms, all 124 | 3 |

At 150 ms a rollback takes Ice Climbers 20 ms, more than a refresh, at every second frame: no room is left at step 0.

## The release candidate `rc-cand` against 1.8.6 (2026-12-26, evening)

Real rules, 1 delay frame, the probe on, the same seeds and Wiis, both arms' PC bots on their plan (above): 80e2eaa4 (1.8.6 and the instruments)
against e1d9f353. The four mirror matches (Ice Climbers, Peach, Game & Watch, Luigi), 4 games a run. In each cell the candidate, then 1.8.6 in brackets. No
desync in any. "Again per input": the frames the PC runs again for each input change of its opponent; two PCs, one run each (`pcref-bot` d77c12b9).

| Ping | Games each | Input delay, ms | Presses off | Shown twice a run | Slow polls a run | PC rollbacks a minute | Again per input | Two PCs |
|---|---|---|---|---|---|---|---|---|
| 46 ms (J1226-202) | 8 | 40.4 (40.4 and 48.4) | 0 (37.5) | 0.5 (0.5) | 0 (0) | 3.6 (0.2) | 0.00 (0.00) | |
| 60 ms (J1226-204) | 8 | 40.4 (48.4) | 0 (0.5) | 2.5 (1.5) | 1 (3) | 67 (38) | 0.04 (0.02) | |
| 72 ms (J1226-199) | 12 | 40.4 (57.1, some 48.4) | 0 (12) | 0 (41) | 0 (22) | 411 (1967) | 0.25 (1.08) | 0.58 |
| 86 ms (J1226-203) | 8 | 40.4 (57.1) | 0 (1.5) | 0 (78) | 0 (26) | 1976 (1874) | 1.14 (1.14) | |
| 100 ms (J1226-200) | 8 | 40.4 (57.1, 73.8, 40.4) | 0 (25.5) | 0 (1017) | 0 (51) | 1864 (1654) | 1.23 (1.81) | 1.21 |
| 116 ms (J1226-205) | 8 | 40.4 (57.1, 40.4) | 0 (21) | 0 (1036) | 3 (62) | 1950 (1775) | 2.26 (2.24) | 2.27 |
| 133 ms (J1226-201) | 8 | 40.4, one game 48.4 (57.1, 73.8, 40.4) | 16 (38.5) | 2.5 (1957) | 7.5 (68) | 1728 (1581) | 2.47 (2.81) | 2.26 |
| 150 ms (J1226-206) | 8 | 40.4, in one run half at 48.4 (57.1, 73.8, 40.4) | 26 (53) | 7 (3125) | 15 (68) | 1976 (1637) | 3.36 (3.32) | 3.47 |

- **60 ms: the 5 frames shown twice are all of one run (20261226-165649-L2, g1), and the test PC's.** By the relay's log no packet of either side moved for 156 ms before
  frame 5191; both games then halted at the 7-frame limit. The other run has none.
- **A soak at 150 ms** (J1226-219, 12 mixed matchups): every game at the console's timing to its end, about 4 hitches in all, 0 desyncs. The steps at 150 ms are Ice Climbers' and Peach's mirrors.
- **Read the PC's cost by the input, not by the minute.** The Wii's bot takes its input from the game's frame number, and a rollback begun before the pad's read has moved that on: now and
  then it gives one input twice and leaves the next out, so it changes 1650 to 1770 times a minute where a PC's changes 1900 (1.8.6 the other way round: 1850 up to 72 ms, 1590 to 1680 from 86 on). A
  controller is not read by the frame, and the probe's presses, made by the clock, show no read lost: every one is in the first read after it.

**A review of all of the day's changes (GPT-6.3 Astra, read only) found eight faults, fixed in 2691df2a.** None had been seen in a run. The worst: the first game since boot, if it waits for inputs (Teams, Party), crashed at its
end, as its report read tables no game had mapped yet. The commit names each; the engine's have PC tests that failed before.
On the fixed build, on Wiis: Teams as the first game after boot (20261226-172318, 3 games), a Party game (-172759; the run then stopped as the test's Dolphins could not open their ports again: "Failed to
create client", a second before the old ones were let go), 480p (-173931) and the update check (-174342): all match.
- **The verify build** (66 ms, 8 mixed matchups): 0 misses, 0 errors, 0 desyncs (J1226-233, d56e9956). Its first try (J1226-224) stopped on Pokemon Stadium, `rb VERIFY 80e55d40`: the last tile of the stage's
  124x80 picture, which the GPU writes (0x80E50FE0 to 0x80E55D60, logged in the other run's Stadium game with the same heap: a pool of 172 to 188 pages, where the pictures lie in the game's heap). Pixels, no fault,
  as in November (below, "They are, by size"); 20261226-083429-L2, before the fixes, is one more. Verify builds now remember every picture of a game (`rb vcopy`), not the last 10.

**The fixed build (2691df2a), the same evening,** 1 delay frame unless said. No hang and no desync in any.

| Run | What | Result |
|---|---|---|
| J1226-237, -238, -239 | the input delay, 60, 86 and 116 ms, 4 games an arm, against 1.8.6 | all 334 presses at 40.4 ms (48.4; 57.1; 57.1, 73.8 and 40.4); shown twice 0, 0, 0 (3, 222, 1145); slow polls 0 (6, 34, 54); PC frames run again per input 0.03, 1.13, 2.27 (0.06, 1.14, 2.25) |
| J1226-241, -240 | the input delay, 133 and 150 ms, 4 and 8 games an arm, against 1.8.6 | 40.4 ms on every press at 133; at 150 all but one Ice Climbers game (48.4), so 25 off in one run and 0 in the other; shown twice 0 at 133 (1760), 6 and 2 at 150 (3344, 2929); slow polls 4 and 10.5 (68, 68); PC frames run again per input 2.62 and 3.39 (2.87, 3.29) |
| J1226-226, -227 | soaks, 100 and 133 ms, 12 mixed games each | every game at the console's timing to its end; 1 slow poll each |
| J1226-234, -236, -235 | games to their own end, 72, 116 and 92 ms, 12, 12 and 3 mixed games of 22 to 121 s | every one at the console's timing to its end; 0 slow polls. The 92 ms run ended at a fourth game of 126 s: with no `--lras-s`, `run_sweep.py` takes 120 s of one game for a hang |
| J1226-228 | grabs, pummels and mashing, 100 ms, 6 games | 0 slow polls |
| J1226-225 | 66 ms with 120 ms spikes and 1% loss, 8 games an arm, against 1.8.6 | slow polls 1.5 a run (27); PC rollbacks 438 a minute (861); the Wii waited 16 frames a run (16), Dolphin halted 2 times (3) |
| J1226-229 | the capture card and the marker, 116 ms, 4 mixed games | 0 frames shown again or skipped from frame 84 by either; 10 in the countdown |
| J1226-230 | 2 delay frames, 70 ms, 4 games an arm, against 1.8.6 | every press at 55.6 ms (65.1 and 57.0); PC rollbacks 533 a minute (1885) |
| J1226-231 | 200 ms, past every limit, 4 games an arm, against 1.8.6 | shown twice 145 a minute (595), Dolphin's halts in play 0 (50), frames the Wii waited 2 (36); 57 ms on most presses in both |
| 20261226-181502 | Teams, one player's connection cut in play | the Wii waited 351 frames for the lost player's time to run out (a PC in the same game 371), then played on to the end with the same game as both |

- **The 100 ms soak's first game was called a desync by the comparer; the game is the same on both sides to its end** (20261226-175340-L4 g1, Ice Climbers against Dr. Mario). One byte differs, the state of Dr. Mario's first cape, in all 35 of its frames;
  the other values of the game's 25,813 records are the same, the random seed among them. Melee picks a cape's state by asking whether its fighter is in the air, but asks the cape (`it_2725_Logic41_PickedUp`, `ftLib_800865CC`):
  it reads the cape's own +0xE0, which nothing has set, so whatever lay in that memory before. 3 of 271 capes since 12-01 differ so, Dolphin's the odd one each time. That memory differs between two PCs too
  (all 6 capes of the 9 lobby runs, by the bytes beside it), though none of those 6 fell on the other state: that a cape's state parts between two PCs is
  read from the code, not seen. `slp_compare.py` lists it with the leftover values now (7fc65acb).
- **That run's 79 halts of Dolphin's "in play", and 111 of the 150 ms soak's, are loads:** Wii 4's card, over 5 s, so the empty first pad went out (`rc-wait`) and Dolphin counted its 7 s again. Dolphin waited up to 6.6 s in
  all, and every game began. None has passed 7 s yet, the case the pad is for.
- **Pokemon Stadium's next form can still cost one frame, about 1 time in 24** (the candidate's transformations read by the probe today: 24, 1 frame shown twice; 1.8.6: 19, 8 of them with frames shown twice near,
  its ordinary stutter included). It is the one frame the candidate showed twice at 46 ms (20261226-162601 g4, 3818). What the log shows: the file taken again 58 ms after its first load, by a rollback of 4 loops, 18.6 ms,
  in a game whose inputs needed 2 frames at most and which put off two rollbacks in all. So those two were probably this one's. Why they were put off is not read: the estimate (`er_no_room`) leaves the file out, which
  makes a put-off less likely, not more. Not fixed. To find out first: `er_put_off`'s numbers at such a load.
- **The PC's cost by the minute is higher than by the input,** as the Wii's bot changes its input more often on this build than on 1.8.6 (above). Final build against 1.8.6, PC rollbacks and frames run again a minute: 60 ms -54% and -54%,
  86 ms +6% and +3%, 116 ms +11% and +7%, 133 ms +11% and +3%, 150 ms +18% and +11%.
- **Read the delay with this branch's `tools/latency/analyze.py`** (`farm.py submit --instrument`). J1226-237 to -239 were scored with an older one, which has no `played()`: their tables show 11 and 6 presses at 43.4 ms, first seen by
  an early rollback's extra read, which no frame plays.
- `score.py` of the farm stops on a report with a depth of `8+` (J1226-231's second arm: read by hand from its log).

## The release candidate from `ultra-net` (2026-12-26)

Against 1.8.6 (61d3101a), 1 delay frame, the same seeds and Wiis, the probe on: each cell the candidate, then 1.8.6 in brackets. No desync in any.
"Presses off": not at the game's main delay. "Shown twice": by the probe, the countdown in it.

| Ping | Games each | Input delay, ms | Presses off | Shown twice | Slow polls a run | PC rollbacks a minute | ... 2+ deep |
|---|---|---|---|---|---|---|---|
| 46 ms (J1226-054) | 8 | 40.4 (48.4) | 0 (40) | 1 (5) | 0 (5.5) | 0.1 (0.1) | 0 (0) |
| 60 ms (J1226-048) | 16 | 40.4 (48.4, one run 57.1) | 10 of 431 (23 of 365) | 9 (19) | 0.8 (4.8) | 45 (48) | 0 (0) |
| 72 ms (J1226-040) | 16 | 40.4 (57.1) | 0 of 415 (27 of 479) | 2 (76) | 0.2 (10) | 1089 (2014) | 0 (0.5) |
| 77 ms (J1226-055) | 16 | 40.4 (57.1) | 7 of 465 (36 of 467) | 4 (130) | 0.8 (13) | 1766 (2000) | 0.1 (3.7) |
| 86 ms (J1226-049, -026) | 24 | 48.4 (57.1) | 0 (30) | 3 (404) | 2.3 (30) | 2118 (1951) | 0.3 (26.5) |

The builds: 2bd9ba84, but 72 ms on 3c37a84d (they differ only after a pass of 30 ms or more) and 16 of the 86 ms games on aff737fe.

- **60 and 77 ms each miss "no press off" by one game of 16:** Ice Climbers on Pokemon Stadium both times, 8 ms more from there on (at 60 ms from two late frames
  close together at frame 5143). Five of the nine frames shown twice at 60 ms are one Luigi game's whose opponent's Dolphin stalled for 64 ms (frame 1738); that game kept its delay.
- **86 ms is dearer for the PC by the count:** 8.6% more rollbacks and 7.1% more frames run again, over the 5 to 7% the maintainer accepts at 1 delay frame. They are one
  frame deep: 2 or more deep 0.3 a minute for 26.5.
- **The card and the marker** (J1226-053, 72 ms, mixed matchups, 8 games each): frames shown again or skipped in play 2 for 22 in 11 minutes.
- **Lag spikes** (J1226-050, 66 ms, 120 ms spikes, 8 games each): slow polls 4 a run for 23.5, PC rollbacks 531 a minute for 979, 2 or more deep 56 for 62; the Wii waited 15.5 frames a run
  for 12, Dolphin halted 4 times for 2. 7 of 8 games kept the console's delay; none of 1.8.6's did.
- **The verify build** (J1226-051, 16 mixed games): 0 misses, 0 errors.
- **A soak** (J1226-052, 70 ms, 36 mixed games of a minute): 0 desyncs, no hang; 2 games stepped down 8 ms. One more game never began (the slow card, below).
- **Games played to their own end** (J1226-057, 70 ms, 14 mixed games, up to 126 s): 0 desyncs, no step down, no game a refresh behind.
- **Teams, Party, 480p, the update check** (20261226-060252, -060737, -061042, and the run after it; 2bd9ba84): all pass; 0 of 9,258 frames' checksums differ in the games of four.
- **A slow card loses the game before it begins, in 1.8.6 as well.** Slippi Dolphin gives up an opponent whose pads have not moved for 7 s (420 stalled frames). Wii 4's card reads
  1.5 MB/s, the others' 4 to 5, and a game with Sheik (Zelda's files too) reads up to 12 MB: 6.1 to 8 s. 2 of the 6 such games on it since 12-24 were dropped (-050239-L4, -060609-L4),
  none of the 340 without her; 1.8.6 played none there, and reads at the same speed. The two sides find each other again and play. Probably the frame 61 loss of 1.8.4 below too.
  Branch `rc-wait` (ffddc7d3, kernel only, not in the candidate): once the opponent has waited 5 s it gets the first frame's empty pad early, and Dolphin counts its 7 s again: 12 s in all.
  Seven games of Peach against Sheik on that Wii all began, but none waited 5 s, their files still cached (J1226-060): undecided. With the pad after 1 s, so that every load sends it (a test
  build, J1226-062, 6 games): Dolphin went from frame 8 to 9 and halted there afresh in all 6, up to 2 s; every game began, 0 desyncs. In one, 4 more halts in the countdown.
- **No crash and no hang of the candidate's in the night's runs.** One game of an earlier build of it (c587d2e7, 20261226-014757-L3) ended as the test Wii's network went silent in
  play: its packets and its log stopped at the same instant, and its kernel, alive, went back to the Homebrew Channel 12 s later. 5 such in some 2,000 runs, on three of the four Wiis.
- **Step downs left: 4 in 116 games at 46 to 77 ms** on the fixed engine (J1226-034, -035, -040, -048, -052 to -055). Those games are short, 69 s on average: about one
  step in 34 minutes of play, so a game of 3 minutes has one more often than 1 time in 30. Two are SlippWii's own, the Ice Climbers mirrors on Stadium above. **The other two
  (the soak's 20261226-044808-L3 g1 and -044602-L4 g2) followed a stall of the PC's Slippi Dolphin,** 32 and 38 ms, less than a second before, by the relay's log. The engine
  excuses a network's late frame only with the opponent's input 5 frames or more behind; by the kernel's count ("game rollback depth needed") these reached 4 (17 and 14 polls).
  No poll of 48 games at 46, 72 and 77 ms was more than 3 behind (3 itself: 0.3% of the polls at 72 ms, 1.3% at 77). So 4 is enough at 1 delay frame and step 0: branch `rc-deep`
  (bf1d2648), engine tests pass, not in the candidate. (3, tried first on the relay's log alone, would have switched the step rule off for much of a game at 77 ms.)
  On a Wii it is not shown to help: 70 ms with stalls of 25 to 50 ms every 8 s or so each way (J1226-061, 12 heavy games each, in brackets the candidate): 1 game stepped down (1), 15 presses
  off (33), shown twice 24 (20), PC rollbacks 1091 a minute (981), 0 desyncs. Such stalls hold a few packets; Dolphin's own slow it for a second, which the relay cannot do yet.
  Not built, for next: a late frame soon after another taken as the same hitch and put level again, bounded; and a cheaper pass of 4 loops.

What changed since the validation below, each with its measurement (1 delay frame; mirrors of Ice Climbers, Peach, Game &
Watch and Luigi unless it says otherwise):

- **A game stuck a refresh behind (57 ms) to its end, fixed.** The countdown's hold makes a game level with no skip asked, and only a
  skip began a run: such a game's first late frame was never put right. 2 of 25 held games at 77 ms (J1225-025). None in the 212 games since.
- **The hold decides by the middle of several offsets, and at step 1 too.** It latched on one reading from frame 36 on. Of
  127 held games of J1225-014 to -025, the 109 latched at 36 were right; of the 18 latched later 5 jumped a whole frame. At
  86 ms (step 1) there was no hold: the Wii began 13 to 22 ms ahead, and 11 of 20 games had late polls in the first seconds, 45 in all.
  With it 5 of 20 and 9 (J1226-005 against -007). At 77 ms as before (3 and 4 late polls; J1226-004, -006).
- **The PC player's rollbacks: the Wii's inputs leave about 3.7 ms later than a PC's, and being that much ahead makes up for it.** The
  clocks used to rest anywhere from level to 8 ms apart (Dolphin only slows from 8 ms ahead, by its own reading). PC rollbacks a minute
  at 66 ms by where the Wii ran against the PC, over every light game of the night: 0.5 ms behind 1650, 1 ahead 1100, 2 ahead 1000 to 1400,
  3 ahead 300, 3.5 or more ahead 35 to 180. What decides it is half the ping less the lead: under 28.5 ms, next to none. Three rules:
  - *The second packet's 8 ms gap closes only where the passes are long.* It used to close in every game, on the Wii's two-deep
    frames. Held in every game it gave 1172 to 513 (J1226-002, 4 pairs), but 31 late frames in 8 Ice Climbers and Peach games, a step down
    among them, and none in the 8 light ones. The mean of a pass of 3 loops tells them apart: 9.5 to 11 ms against 12.5 to 14.
    By character (J1226-010, mirrors): Fox, Falco, Pikachu 10.0; Marth 11.2; Yoshi 11.5; Samus 12.4; mixed pairs with Ice Climbers or
    Peach 11 to 12.3; any pair on Pokemon Stadium about 12.2. The first passes of a game read up to 2 ms high, so a mean of few must say more.
  - *A PC that rests ahead, or level, is pulled back,* by a larger gap for a second or two, from frame 140 on (before that Dolphin
    answers a lead by halting a frame).
  - *How far ahead:* 4.25 ms, no more than the PC gains by (half the ping less 28.5 ms) and no more than keeps the Wii's rollbacks
    at two frames (43.5 ms less half the ping). So from 60 ms of ping (1.5 ms), all of it at 66 to 78, to 84 ms (1.5 ms).
- **The same lead in Ice Climbers' and Peach's games costs the Wii late frames, so they keep the old rule.** Measured twice at 72 ms, 1 delay frame.
  With the skip's bug below (J1226-020, 2 pairs): the PC's rollbacks there 2154 to 787 a minute, all 4 heavy games took the 8 ms step (none
  without the lead); in the 4 light games 1074 to 333, no late frame, no step. Without that bug (J1226-036 and -037 beside -034 and -035, 16 heavy games each,
  the same seeds): 2017 to 645 a minute, but 21 late frames in play for 1, and 5 games stepped for none. Two PCs at that ping: 803. What it
  waits for is a cheaper pass of 4 loops (about 20 ms): the lead is what makes frames wait three deep.
- **At 77 ms holding the gap in full made no difference to the PC:** 2158 to 2138 a minute (J1226-003, 2 pairs), without the pull.
- **What was tried and gave nothing:** the gap held at 6 ms from frame 600 on (J1225-024, -025: 1257 to 1256 and 2143 to 2091). Dolphin
  has settled by then, and a packet more does not move it unless it reads itself past 8 ms, which is what the pull does.
- **One hitch cost the rest of the game 8 ms, fixed.** A step down is for a second late frame within 10 s of the first, and about 1 heavy mirror in
  10 took it at 66 to 77 ms, before and after the rules above. A trace of each frame after a late one (J1226-031, -033) showed why: the skip that
  puts a game level after a late frame was taken back, or never asked for. The engine calls a frame level by the retraces from its read to its picture.
  A read that comes in a rollback is put off to the rollback's end, and was counted from there: past a retrace, if the rollback was the one that made its frame
  late. So the frame after a late one read as level while it was a refresh behind (built 16.59 ms after its "read", 12 us after a retrace: waiting
  for a frame buffer), and a frame 2 to 5 later was "late again": the step. 20261226-031748-L4 g1: late at 1315, 1316 and 1317 "level", the step at 1318.
  The count is the read's line's now. 16 Ice Climbers and Peach games at 72 ms since (J1226-034, -035): one late frame, put level in two
  frames, and no step; 24 before it (J1226-025, -031): 6 with late frames, 5 of them stepped.
- **Pokemon Stadium's transformation cost the game 8 ms of input delay, light characters too, fixed.** The frame its file comes in is late (300 KB, and a
  rollback over it takes the file twice), and so is the one 25 to 27 frames on (the "state 3 + 122" frame of 2026-11-28): two late frames within 600, so the
  8 ms step for the rest of the game (20261226-024040-L3 g4, Luigi, file at 3852, step at 3877; 20261226-022327-L2 g1, 3873 and 3900; 20261226-021341-L3 g1, 505
  frames after its file). The engine's excuse for file loads never fired: it counts loads that wait for the disc, and Slippi's stage files come through the kernel
  (`lw=0/0` in every game on record). Now the kernel says so when it hands a file over in play, by the word it tells a lag spike with. Of 8 Luigi games there with it, none
  had a late frame; 2 of 8 without it did, though neither stepped that time (J1226-032): the cause is read from the logs above, the fix not yet proven by a count.
- **A second review of the engine and the pads (2026-12-26), what it found and what was done.** None of these was seen in a run; each is read
  from the code, and has a PC test where one can reach it:
  - The game's frame, as the kernel reads it, shared its 32 bytes with words the kernel writes, and a write there could put an older frame back.
    It has a line of its own now.
  - A first ping measured after frame 40 could change the kernel's word to a timing step the engine was not playing: from there the engine's holds.
  - A late frame that counts for nothing (a lag spike, a file load) began the step's window by its own recovery, so the next late frame could cost 8 ms.
  - A background save over 1920 pages could overrun its list: copied at once instead.
  - Giving memory back to Melee dropped every captured page's copy: now only as many as the pool can no longer hold.
  - The same offset, read twice, counted as two of the hold's several; a second packet still due could go out after a newer pad.
- **A run that ends with "the Wii's log has stopped" is not a hung game.** 5 in about 2000 runs since 2026-12-09, in old and new builds alike: the Wii's
  network goes silent both ways and the test build's watchdog restarts it 3 s later. Wiis 2, 3 and 4, never 1: the cables or splitters are the
  first suspects, unproven. Test builds now wait 12 s and say so if the network comes back (`NETWORK BACK after N s`).
- **A log line for each game** (`game second packet: ...`): the gap and the lead it ended with, its passes, the times it pulled.

## Shorter passes: what a frame run again costs (2026-12-26, by day)

After the candidate above, all on the Wiis at 1 delay frame, bots, the four mirror matches (Ice Climbers, Peach, Game & Watch,
Luigi). "Step 0 forced" is `rollback_direct=3`: the game can't step down, so what does not fit shows as late frames.
**In that mode the `dir` line's second number is always 0:** the late frames are its first number (skips) less about 1 a game,
the countdown's own. ("No late frame" was first read off the wrong one, and corrected.) A pass is really late at about 19 ms.

**What the time goes to.** A pass of 4 loops (100 ms of ping) with Ice Climbers was 15.2 ms: about 6.4 the frame shown, 1.1 for each
loop more of the game's own work, 1.26 for each of three captures and 1.6 for the load. Copies and restores were the largest part
that could shrink:

| Change | Measured |
|---|---|
| Misses of the second-level cache read 64 bytes (HID4), in a match only (e3afad2c) | with `disc_fresh.s`: a disc read's neighbours came into the cache old (shown by a hardware test, 0 errors with it) |
| Melee's objects of one kind lie together, 16 pages at a time (da133e3a) | pages a capture 183 -> 133 (Peach), 193 -> 150 (Ice Climbers, Stadium), 160 -> 116, 151 -> 118; 4 loops at 77 ms 15.8 -> 12.4, 17.6 -> 13.7, 10.9 -> 8.7, 11.7 -> 9.6 ms |
| The page table and the engine's tables in MEM1 (1a217ca0, J1226-083 against -078) | a scan 191 -> 79 us, a capture 1187 -> 1041, a load 1522 -> 1359; 4 loops 13.0 -> 12.35 ms |

**The timings behind them** (J1226-080, `rb HT`, HID0 0011c264): 4 KB copied MEM1 to MEM1 or MEM2 5.5 us, MEM2 to MEM1 12.4; a page
flushed 0.7 us with nothing of it in the cache, 5.9 all dirty; 64 KB into the locked cache 142 us from MEM2, 46 from MEM1; a first
read of a line 253 ns from MEM2, 67 from MEM1. A flush interleaved with the copies costs 9.4 us a page, more than the two apart
(6.3), and a dcbi 35.6: overlapping them is out.

**What came out:** fetching 128 bytes (a crash, J1226-070), the bus four deep (a crash, J1226-073), the branch and miss settings of
HID0 (BCO, MUM: nothing). The timing test's own crash (J1226-080) was its copies written over the base's.

**At 86 ms the limit moved to 97 holds** (71733f5c against c6e203d5, J1226-081, 8 games each): 40.4 ms in every game where it was
48.4, 0 presses off, 0 frames shown twice by the probe, PC rollbacks 2122 a minute (2129), 0.8 2+ deep (0.3), 0 desyncs.
(Its 26 halts were at frames 9 and 10 of a game, the load, not play.)

**The frame the next rollback goes back to is kept in MEM1, not the two newest** (2555a5c7). The verify build passed on 1a217ca0
(J1226-082: 0 VERIFY, 0 desyncs). At 100 ms, step 0 forced (J1226-084, 8 games): a capture 1062 us, a load 1316, 4 loops 13.74 ms (Peach),
13.98 (Ice Climbers), 15.07 (the same on Stadium), 9.82, 10.64. **Its pinned rule was not met:** pages loaded from MEM1 near 95% were
asked for, and it is 89% where the pool has 512 slots, 65% on Stadium (174), 28% with 106. The gain is kept for what it is.
At 116 ms (J1226-085): 4 loops 12.5 ms on average, late frames Peach 24 in 2 games, Ice Climbers 11 and 38; PC rollbacks 2175 a
minute, all 2+ deep; 0 desyncs.

**Where the rest goes** (profiles, J1226-086, -088, -089): a frame run again is about 1.3 ms, spread thin: animation 17 to 25%, sines
and cosines 11%, Slippi's own codes 8%, Peach's dress 8 to 10%. The frame shown is as flat. The 4.4 ms more that the longest passes take
are Melee's own animation work where a move begins, not copies. No single thing is left to take out.

**A frame left out at the deepest rollback, asked for, could run Slippi's sound log off its start** (from the code, ecf64102): the log
is a ring of 7 frames, and a fallback goes 8 back. The entry before it is the ODB's savestate buffers' addresses. The engine now
puts Slippi's newest frame back to 6 past the one it loads.

**Leaving a capture out in every pass of 4 loops buys nothing** (J1226-093, 100 ms, step 0 forced, `rollback_skipcap` 3 against 2, 16
games each). Means fall 1.1 to 1.3 ms in every matchup, but Slippi asks for about one in ten of the frames left out, and that pass
runs 5 loops: 14.3 ms in Peach's game, 15% of them over 16.7. The pinned rule passed as written (late frames of Ice Climbers and Peach
29 to 9, passes over 19 ms 44 to 15), by the stages: the 2 arm had Ice Climbers on Final Destination and Stadium, the 3 arm
did not. Like for like there is nothing: Peach 7 late and 6, passes over 19 ms 9 and 11; Ice Climbers on Dream Land 1 and 1.

**Only the late ones do** (7f62929f, `SK_LATE_US`: the new frame's capture is left out when the pass is 9 ms in by then and the frame before
did not run with its own input; J1226-100, 100 ms, step 0 forced, Ice Climbers only, 12 games each, against efe5e3fe): passes over 16.7 ms 5.2%
to 2.2%, frames drawn after their retrace 21 to 3, of those still put up 16 and 2, shown twice 8 to 1. Slippi asked for 11% of the
frames left out. PC rollbacks 1884 a minute (1899), 0 desyncs. The pinned rule was met in full.

**The limit at 97 ms, measured on its edge** (017bdab3 against c6e203d5, J1226-092, a ping of 96.3 to 97.3, 8 games each): 40.4 ms where it
was 48.4 (one run 57.1), shown twice 3 (21), frames skipped 3 (20), PC rollbacks 1926 a minute (1939), 2+ deep 364 (372), 0 desyncs, 0
presses lost. **Not the pinned rule** (one level in every game): one of the 8 had two late frames within 10 seconds and stepped to 48.4, 16 presses.

## A late frame still goes up (2026-12-26)

**The idea.** At step 0 a frame that comes late mostly comes very little late, drawn 0.1 to 1.7 ms after its retrace. The retrace's
interrupt comes at a field's first line and its picture starts 21 lines later, 1.33 ms; the VI takes the frame buffer's address in
between, once a field. So a frame done in that time can still be this refresh's: no frame shown twice, no lag.

**Does the hardware take it?** (J1226-095, `rc-fliptest`, the capture card, seed 71.) The retrace's handler held back 0.1 to 3.2 ms, a step
each 64 frames, every other 64 as usual, no rollbacks, the frame's number at the picture's top and at its foot. Held 0.1 to 1.2 ms: 36
stretches, 2304 refreshes, each its own frame, whole. At 1.3 ms the first slip a refresh; from 1.4 on they slip and are torn (the top
the old frame, the foot two frames newer: the buffer let go is drawn into while it is still shown). (That run's last stretch of the log is
labelled wrong, four of its windows were lost: what reads there as 0.2 to 0.7 ms is 2.6 to 3.2.) Hence `LATE_FLIP_US` 1150.

**At the copy's start.** The interrupt for a finished draw comes after the frame's copy to its frame buffer, 0.42 to 0.46 ms (0.7 on some
stages; J1226-096, `rc-tok`, `rb tk`), which starts 1.7 to 2.3 ms after the CPU asks for it. The copy goes from the top down 30 times
as fast as the picture, so the address can be given as it starts. A token to the GPU before the copy (`copy_start.s`) says when.

**How late the late ones are** (`rb fl`: frames due and drawn after their retrace; 100 ms, step 0 forced, the four matchups):

| Run | Put up all the same | Lost |
|---|---|---|
| J1226-096, at the drawn (2 runs, 8 games) | 6 | 5 at 1.25 to 1.75 ms, 1 at 2.25, 1 over 3.75 |
| J1226-098, at the copy's start (2 runs, 8 games) | 4 | 1 at 1.5 to 1.75, 1 at 2.25, 2 over 3.75 |
| J1226-099, at the copy's start (1 run, 4 games) | 5 | 1 at 1.75 to 2.0, 1 at 2.5 to 2.75 |

**The card agrees** (efe5e3fe, J1226-098, seeds 73 and 74): of the 4 put up late it saw none as a repeat, the frames shown twice it saw are the
Wii's own record's, 4 of 4 in both runs, and no picture was torn. The rule pinned (every one put up late unseen, none torn) was met.
480p is left out: when its picture starts after the retrace has not been measured, so a late frame there waits for the next refresh as before.

## Rollbacks begun before the pad's read, at the console's timing (2026-12-26)

**Early rollback is back** (`rollback_early`; `rollback.c`, `rb_idle` and `er_pad`; bots, 1 delay frame, step 0 forced, the four
matchups unless said). It was taken out on 12-11 for buying nothing at 50 ms and at 70 ms with 2 delay frames, and it had never been
measured where it matters: near the limit at 1 delay frame, where the frames run again are what comes late. The two faults that
had counted against it are gone: the desyncs of November were UCF's pad ring (3d3e57b), and the input suggestions it stopped are now
judged at the 0xE0, the pad the frame plays (4d06007d).

| Ping | Without (7f62929f) | With |
|---|---|---|
| 72 ms | 0 shown twice, PC rollbacks 1089 a minute (c6e203d5) | J1226-111 (4d06007d): 0 in 4 games, 611 |
| 92 ms | | J1226-110: 0 in 4 games; a pass of 4 loops 7.8 ms after the read, 0.1% over a refresh |
| 100 ms, Ice Climbers only | 4 loops 13.0 ms after the read, 13 frames due and late, 2.2% over | J1226-101, -103 (d4aa43c8): 8.3 to 9 ms, 7 late (all in one Stadium game) |
| 108 ms | | J1226-109: 0 shown twice in 4 games, 1 late and still put up |
| 116 ms | J1226-104: 43 shown twice in 8 games | J1226-108: 4 in the same 8; 4 loops 11.4 to 13.4 ms after the read |

- 0 desyncs in all of them. PC rollbacks within 1% of without at 116 ms (2147 a minute against 2160), frames run again the same; at 100 ms the
  frames run again are 7 to 13% more (3087 against 2732, 3191 against 2975): the ping where a millisecond decides whether the PC's
  rollback is one frame or two, and these games start about 1 ms later against the PC's.
- **At 72 ms the PC gains by it:** with the frames run again out of the way before the read, the heavy games too leave the room for the Wii to
  run ahead (`so_echo_room`), which it had done only for light ones.
- How much it buys goes by where in the refresh the opponent's inputs land, so by the ping, with a period of 33 ms: 116 ms is about the
  worst, they come in the last 2.5 ms before the read or after it.
- A pass whose work is over before its pad's read is timed from that read (4d06007d; it wrapped before, one game's mean read 46 ms).

**A rollback with no room waits for the next frame** (9a61c4d3, `er_put_off`). What was left at 116 ms are the inputs that come too late
for an early renewal: they are found at the read itself, and 4 or 5 loops then have about 19 ms to the picture. When the engine counts
that they will not fit (`ER_ROOM_US`, by the game's own mean time a loop), the kernel answers that poll with the inputs the game had
already. The frame runs with nothing run again, and the next frame's early renewal, right after the retrace, brings the rollback:
a frame deeper, with 28 ms. Never two frames running, never past Slippi's limit. The player's own inputs are as they were; the
opponent's picture is put right a refresh later. That is its cost, and no measure here counts it: on 133 to 372 of about 2,000 of the Wii's rollbacks a game at 116 ms.

| 116 ms, step 0 forced, the same 8 games | shown twice | due and late | 4 and 5 loops after the read | PC rollbacks, frames run again a minute |
|---|---|---|---|---|
| J1226-104, neither | 43 | | 12.2 ms | 2160, 4297 |
| J1226-108, early rollback | 4 | | 11.4 to 13.4 ms, 1.4% over | 2147, 4295 |
| J1226-115, and the put-off (9a61c4d3) | **0** | 2, both still put up | 8.9 and 9.7 ms, 0.4% over | 2089, 4161 |

The pinned rule was met in full. Further up, the same way (e87de631): 133 ms (J1226-116) 3 shown twice in 8 games, all Ice Climbers and Peach; 150 ms
(J1226-117) 16 in 8, 14 of them one Ice Climbers game on Yoshi's Story, 0 halts, 0 desyncs. A game a refresh behind at 150 ms, 17 ms later, showed 12 in 4
(J1226-114).

**The same check for an early renewal, and two frames running** (a7a7d4aa, 4952afb0). At 150 ms a rollback of 5 or 6 loops begun 3 ms before the read was late
as well: it now waits too. And one put-off at most running left a heavy game stuck: a pass of 6 loops from its read ends 6 ms before the read after the
next one's, so nothing could begin early and each second frame ran its 6 loops at its read (`rb ev`, a Peach game with 10 shown twice). 150 ms,
step 0 forced, 8 games each: without 16 shown twice and 6.0% of the passes of 5 loops over a refresh (J1226-117), with the check 11 and 2.5% (J1226-122), with two
running 6 and 2.2% (J1226-125).

**On an unsteady line** (each packet 0 to 14 ms more of its own, about 72 ms, real rules, J1226-121, 8 games each) against 1.8.6: frames shown again or skipped 0 (23),
games at the console's timing to their end 8 of 8 (1), PC rollbacks 1094 a minute (1739), 0 desyncs.

**The limit.** Over it a game was not simply a refresh behind: at 150 ms two of four games were level by themselves, their late frames unmanaged, and two were not (J1226-123, `dir`
and the passes' times), so the delay went by the game. With the limit at 180 ms, real rules, the same seed: 2 shown twice (4), no game stepped down,
PC frames run again 6348 a minute (6095, 4% more), 0 halts, 0 desyncs.

**Past 150 ms** (166 ms, real rules, the same 4 games each; the last two builds by the probe, which counts the countdown too):

| Build | Shown twice, by game (Ice Climbers, Peach, Game & Watch, Luigi) | Presses |
|---|---|---|
| 85f0e8c5 (J1226-130) | 46, 44, 0, 1 | |
| a lag spike by the ping (50774edd, J1226-132) | 131, 25, 0, 0: the first two stepped down | 40.4 ms, those two 48.4 and 57.1 |
| and the put-off at every step (30791410, J1226-142) | 11, 4, 0, 0 | 40.4 ms, those two 48.4 |

- The engine took inputs 5 frames behind for a lag spike, whose late frames do not count. From about 135 ms that is the ping itself, so no late frame ever counted
  and a game too heavy for step 0 stayed there. Now 50 ms over the ping, by the kernel (`so_net_deep`); nothing changes under 100 ms.
- Stepping down was then worse than staying: a rollback of 6 loops takes Ice Climbers 17 to 21 ms, over a refresh, and at step 1, a refresh behind, and for the frames after a late one
  nothing was put off. A log of each rollback of 6 loops or more that was not (J1226-141): 7 loops at the read, which Slippi's limit does not let wait, make a frame late, and the next one's
  6 loops then ran as well. With the put-off there too, by the room each state has, the run breaks.
- The rule set before the run asked for 8 or fewer to keep the limit at 180 ms. 15: it is 160 ms, and step 1 to 180.
- Not built: more captures left out of a deep pass. In a simulation (an opponent's input wrong 20% or 42% of the time, a loop 2.35 ms, a capture 1.12,
  a state left out that is asked for costs the loops from the one before it) every choice of states saves 0.6 to 1.1 ms a pass of 5 or 6 loops on
  average and makes one pass in ten 2 to 5 ms longer. What decides here is the longest pass. The one left out when a pass is late stays.

**The Wii runs ahead of the PC wherever the PC gains by it** (71a35446, `so_echo_room`). The lead (up to 4.25 ms, by the second pad packet's gap)
was given up to 84 ms of ping and only to light games. What the PC gains goes by half the ping past 28.5 ms, over and over each refresh: a lead
under 10.5 ms that turns a rollback of n frames into one of n - 1 is asked for at any ping, where the passes have the room after the read. At 100 ms
(J1226-112, 8 games an arm, step 0 forced): the PC's rollbacks 2+ deep 893 to 256 a minute, its frames run again 2675 to 2220, the Wii's own
3942 to 3200, shown twice 2 and 0, 0 desyncs. At 72 ms it changes nothing (J1226-111, 595 a minute against 611): with early rollback the old rule
already took every game as light.

**Against a PC at the same ping** (PC against PC, one seed each: J1226-118, -119, -120). The two bots do not change their inputs equally often (the
Wii-side one 1780 to 1865 times a minute, the stand-in's 1375 to 1668), so by the opponent's input changes:

| Ping | PC frames run again an input change, against a PC | against the Wii |
|---|---|---|
| 86 ms | 1.07 | 1.14 (c6e203d5) |
| 100 ms | 1.16 | 1.47, with the lead 1.22 |
| 116 ms | 2.02 | 2.28 |

**Savestate copies behind the game ("background saves") are gone** (e87de631). They ran only in a game a refresh behind, from 80 ms. Off against on at 150 ms
(J1226-114, -113, 4 games each): shown twice 12 and 30, passes over a refresh 27% and 27%. Out went a timer interrupt in the game, the write protection of a
capture's pages and 2.8 KB of codes.

## `ultra-net` against 1.8.6, validated (2026-12-25)

961a358a against 1.8.6 (`ref-186` 61d3101a: the release plus test instruments only), player defaults, the same seeds,
bots, four mirror matches (Ice Climbers, Peach, Game & Watch, Luigi). J1225-017 to -020 are the campaign's; -021 to -023
were run by the session that validated it, their rules pinned first. Recounted from the raw logs. 0 desyncs, 0 presses lost.

| Cell | Reading to retrace, 1.8.6 -> ultra-net | Off the level | Shown twice (probe) | PC rollbacks a minute (2+ deep) | PC against PC |
|---|---|---|---|---|---|
| 1 delay frame, 46 ms (-020, 3 pairs) | step 0 in 3 of 12 games -> 16 of 16 (no probe) | - | - | 0.1 -> 0.0 | 0.4 |
| 1, 66 ms (-017) | 48.4 (one run 57.1) -> 40.4 ms | 15 -> 16 | 52 -> 4 | 1236 -> 1293 (0.1 -> 0.0) | 50 at 1 delay frame, 93 at 2 |
| 1, 77 ms (-018) | 57.1 -> 40.4 ms | 10 -> 17 | 219 -> 4 | 2016 -> 2126 (8.9 -> 0.1) | 1451 (-023) |
| 1, 86 ms (-021) | 57.1 -> 48.4 ms | 49 -> 1 | 211 -> 6 | 1982 -> 2097 (27.6 -> 4.2) | not measured |
| 2, 102 ms (-022) | 65.1 to 73.8 -> 57.1 ms | 4 -> 0 | 89 -> 0 | 1930 -> 1941 (1641 -> 1733) | not measured |
| 1, 77 ms, the card (-019, 2 seeds, Wii 1) | - | - | the card from frame 84: 271 -> 2 | 2037 -> 2185 (14.8 -> 0.0) | |

- **The delay and stutter gains are real, also in two bands the campaign did not measure** (-021, -022): the limit's move from
  85 to 112 also changed 79-99 ms at 1 delay frame and 85-132 ms at 2.
- **At 2 delay frames and 102 ms one clause of the pinned rule fails:** the PC's 2+ deep rollbacks were to be no higher, and rose
  1641 to 1733 a minute, its frames run again 2.9% (one seed of four carries most of it: unresolved). Delay and stutter pass.
- **Not 1:1 in every game.** 2 of the 32 games in -017 and -018 stepped down to 48.4 ms in play, both seed 52's Ice Climbers game,
  at two pings. The jobs
  that said "100% step 0" ran `rollback_direct=3`, which can't step down.
- **The PC player pays 5 to 7% more one-frame rollbacks at 66 to 86 ms**, with far fewer deep ones. Against PC against PC: about 14
  to 26 times the rollbacks at 66 ms, and at 77 ms 47% more (1.8.6: 39%), all one deep. An older note's "about 2000 in every arm
  from net 34,4" was of Wii builds only. Dolphin halted 1 frame in play in 3 of ultra-net's runs (-017 twice, -021), 0 in 1.8.6's:
  not attributed. Its time sync halted none in play on either side.
- **A candidate cause of the gap, not separated:** the Wii's inputs leave 2 to 3.6 ms later than the PC's (a PC's: 0). The
  campaign's last phase as a whole did not reduce it with both arms at step 0: 2.3 -> 2.6 ms at 77 (-014), 3.3 -> 3.3 at 66 (-016),
  1.9 -> 2.5 at 86 (-015). The 1.1 ms claimed for the pad send (960927f8) compares two pings: 3.29 ms before at 66 ms (-008), and
  with the fix 3.24 at 66 and 2.2 at 77; nothing measured 77 ms without it.
- **The countdown hold leaves the Wii level** (a worry from reading the code): the offset after it is -0.6 to +2.2 ms (medians, by
  job) from frame 60 on, as in games without it by frame 180.
- **What limits step 0 is a pass of 4 loops** (the Wii three frames behind). -015, step 0 forced at 86 ms: 3 loops average
  13.5 ms for Ice Climbers and 9.8 for Game & Watch; 4 loops 16.2 and 11.1, over the time there is in 43% and 0%. Late
  frames in 8 games each: Ice Climbers 105, Peach 21, the other two 0.
- **The MEM1 savestate pool gives pages back when the heap runs out.** It cuts the game heap's largest free cell, to 512 KiB at
  the least; a match that then needed more got no memory, and Melee stopped (from the code, not seen). The most a match's heap
  grew was 315 KiB (12 games, sampled every 64 frames; the campaign's 231 was one game's). 110 games on Pokemon Stadium with 117
  transformations ran with the pool in place, none stopped; all mirror matches. Now an allocation that finds no cell gets 64 pages
  at a time until it does (docs/ROLLBACK.md, Savestates). Chosen over keeping a margin free each frame: one frame can ask for more
  than any margin. On a PC (`run.py 200 3`): 19 games, the heap used up in each, 126 give-backs, 1156 loads, 95 of them to before
  a give-back, every byte right. The blocks lie where they would with no pool, but for one that leaves exactly 0x20 bytes under the
  pool's edge: the allocator hands those out too, and the next blocks lie 0x20 higher (17 of 400 random fills; found in review).
  **On a Wii** (J1226-001, `--boot-arg=--mem1-reserve=4`, Pokemon Stadium, five mixed pairs, 66 ms): the heap down to 5 and 0
  KiB in two games, 2 give-backs in each, 0 slow polls, 0 desyncs. A capture after `rb_heaps_reset` would have written to low memory (from
  the code, not seen): refused now.
- **Not run then:** the verify build, a long soak, lag spikes and loss (above); a release-style boot, menus, delay buttons, lobbies, 480p.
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

## Where things stand (the candidate `rc-midwait`, 2026-12-27)

The reference Wii against Slippi Dolphin 3.7.0, bots on both sides, through a simulated connection
([TESTING.md](TESTING.md)). Bots change their inputs far more often than people, so the rollback
numbers are the hard case.

| Goal | Where it is |
|---|---|
| 1 delay frame online is a tournament console's input delay | Met up to 150 ms of ping: all 2,197 presses in 88 games from 46 to 150 ms ([INPUT_DELAY.md](INPUT_DELAY.md)). 1.8.6: about 50 ms, confirmed by an independent tester |
| No frame shown twice or late on the Wii | At 1 delay frame, by the probe: 0 in 88 games from 46 to 150 ms of ping on a steady line or with 20 ms of jitter (the day before still 2 a game at 150). With 1% loss and spikes of 60 to 120 ms, 3 to 5 a game (1.8.6 14 to 20). Pokemon Stadium's change of form: none in 78 |
| A PC player gets the same game as against a PC | Yes, by the frames it runs again for each input its opponent changes: far fewer at 72 and 80 ms, within a few in a hundred of a PC's from 86 to 150, 0.05 more at 66 ms and on an unsteady connection. With Slippi's input suggestions on both sides the PC probably runs somewhat more again against a Wii than against a PC (1.10 and 1.00 at 86 ms, one run each; the first section above) |
| No desyncs | None in test games. Two players' reports of a Teams desync are unexplained |
| Teams and Party | With rollback at 1 delay frame (`teams4`, 2026-12-29): the console's delay, 2 late pictures in 16 games at 60 and 73 ms of ping, 13 in 8 at 85, where one game stepped down 8 ms; the PCs roll back up to 0.8 of a frame deeper against the Wii than among themselves ([FOUR_PLAYERS.md](FOUR_PLAYERS.md)) |

## Open problems

Roughly in order of how much they matter. Each says what is known; none has an owner.

### 1. The PC player rolls back more against a Wii than against a PC

(To 1.8.6. Since `rc-cand` and `rc-midwait` level or better by the input, the first section above; what follows is how it stood.)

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
- **A way round the time sync, on a branch (`parity-night`, 2026-11-21; not in `main`).** Dolphin
  estimates when the Wii sent a pad as its arrival minus half the ping, and its ping is the time
  from a pad of its own to the Wii's ack of it. The Wii answers in 2.5 to 5 ms where a PC answers
  in 0.05 ms, so Dolphin places the Wii half of that too far ahead and never gives the time back.
  Sending each pad packet a second time 5 ms later (now `PAD_ECHO_US` in `so_exi.c`) moves Dolphin's estimate back
  by 2.5 ms: measured at the relay, the Wii's inputs went from 1.5 to 2.3 ms later than a PC's to
  within 1 ms either way. The PC's rollbacks at 30 ms one way: 1551 a minute to 843 (two PCs on
  the same connection: 419 and 1102, 760 between them). At 34 ms: 1910 to 1386. At 45 ms: the
  same count, the average depth 1.59 to 1.16.
  **What it costs.** The rollbacks do not go away, they change sides: with the packets level on
  the wire, the Wii's own frame starts about 2.5 ms before the PC's (its pad takes that long to
  leave the console), so the Wii predicts a frame on nearly every frame where it predicted on 40%
  before, and two frames more often. At about 70 ms of ping, 2 delay frames: 14 slow frames in 28
  games, all in one run whose first game lost its timing step, against 0 in 24 on `main`. At 30 and
  46 ms of ping (1 delay frame) the PC has no rollbacks to lose, and the Wii predicts more for
  nothing; no slow frames there either way. A gap of 4 ms was no kinder to the Wii (9 in 16) and
  gave the PC less. The input delay check is the same but for the read's lead (6.1 ms where `main`
  has 7.0: the engine's lead after one-frame rollbacks; the same controller answer, the same
  refreshes). So it is a dial for who takes the rollbacks. On the branch it is on from 50 ms of
  ping (`PAD_ECHO_PING_MS`): a PC at 2 delay frames has none to lose below about 58 ms (at 61 ms:
  176 a minute to 10). A PC player at 1 delay frame would gain from it lower down; the Wii cannot
  see the opponent's delay.
  **Decided 2026-11-21: off by default.** A one-frame rollback on a PC is next to invisible; a slow
  frame on a CRT is not. Two ways to keep the gain without the cost were tried the same day and
  neither did: stopping the second packet while frames are predicted two deep (still 9 slow frames
  in one of 4 runs, the PC at 1200 to 1340 a minute), and also allowing it only in games whose
  passes are light (no slow frames in 16 games at 30 ms one way, but the PC back at 1450 to 1700:
  the gain is the Wii's deeper rollbacks, so taking those away takes the gain away). What the
  runs did show: every slow frame was in a game where a pass with one frame run again took 12.2 to
  13.9 ms and one with two 15 to 17.5 ms; in games where the first took 10.6 to 11.6 ms there
  were none in over 30 games, even with 30 to 50 passes of two. So it becomes free when a pass
  with two frames run again fits a refresh in the heavy matchups: about 3 ms less.
  **The same day, a third way that did: on only in games that have the room, and then all the
  way.** The engine tells the kernel what a pass with one frame run again takes in this game (its
  mean, in play, at the first timing step); the kernel sends the second packet once 48 such passes
  average 11.9 ms or less, and stops for the rest of the game if they pass 12.4 ms or the game
  leaves its first timing step (`echo_judge` in `so_exi.c`). It is one behaviour, decided by the
  game being played, and it changes nothing the Wii player feels: the pad's read and the picture
  are where they were. Against the same build with the second packet off, same seeds, about 70 ms
  of ping, 2 delay frames, bots (21 pairs of 4 games):
  PC rollbacks a minute 1384 against 1625 in the last 8 pairs (lower in every pair, 9 to 24%); in
  most light games the PC predicted 22 to 57% of frames instead of 67 to 94%.
  Wii slow frames: 10 in 84 games with it, 23 in 84 without:
  all in games where the test PC's Dolphin hitched (a gap of 41 to 204 ms in
  its packets) or in the heaviest matchup of the set (Peach and Ganondorf: below). No desync. The
  input delay check: 40.4 ms (39.5 to 40.4), 3 refreshes, as `main`. At 27 ms one way the Wii
  rolls back too rarely to reach 48 passes, so nothing changes there.
  Heavy matchups (a pass of 12.2 ms and up) never switch it on, so they keep `main`'s numbers.
  **Later that day, a fourth way that replaced the third: wait for the input, and fix the gap.**
  The two sides' lateness adds up to a constant (the ping, plus the Wii's 4.5 ms of receive and
  send, minus the delay frames), and the time sync only decides who gets which share. So the Wii
  takes its share as a wait instead of a rollback: when the opponent's input for this frame is
  the only one missing and no rollback is due, the poll waits for it, through the refresh if
  need be, for as long as a pass with no frame run again still fits before the picture's
  deadline (`input_wait`, `rollback_wait_ms` 11; the wait may not end in the last 2.5 ms before
  the refresh, and the pad's read is where it was). With the wait there, the second packet's gap
  is fixed at 8 ms from frame 200 (`PAD_ECHO_US`; `echo_steer` in `so_exi.c` takes 2 ms off
  whenever 4 frames of 128 were predicted two deep, and sends none in a game off its first
  timing step), which hands the PC's share to the Wii's wait. `echo_judge` is gone.
  Same seeds against the build before, 2 delay frames, bots, 4 games a run, PC rollbacks a
  minute: at 30 ms one way 1157 to 132 and 1183 to 126 (a third seed: 96; two PCs: 760); at
  34 ms 1470 to 519; at 27 ms 18; at 45 ms no change (1811 and 1853: those games are off the
  first timing step). The Wii: no slow frame in 20 games at 27 to 34 ms one way; its rollbacks
  are one frame deep, 600 to 1400 a game at 30 to 34 ms. The input delay check: 40.4 ms (40.3
  to 40.4), 3 refreshes, no frame shown twice.
  Two Slippi Dolphins through the same relay (`--baseline`, 4 games a net, 2026-11-22), the PC
  player's rollbacks a minute and its opponent's: at 30 ms one way 1215 and 91, 862 and 202,
  1165 and 96 (three seeds); at 34 ms 2082 and 43; at 24 ms 0 and 7; at 38 ms 1772 and 632; at
  45 ms 1353 and 1222 (837 and 478 of them two frames deep). Between two PCs the time sync
  leaves one side nearly all of them; against the Wii the PC is now the side with few, up to
  34 ms one way. At 45 ms it is not: 1853 against 1353.
  **Where it does nothing: when the Wii is a whole frame behind.** The wait only runs when the
  input of the frame before is in. At 1 delay frame and 70 ms of ping it never is (one run as a
  release has it, `test_control=0`, which took the card's 1 delay frame against the PC's 2: 4 games, the wait ran 8
  to 11 times a game, the gap went to 0 within each game, PC 1319 a minute, 13 slow frames, no
  hang or desync). At 2 delay frames it did nothing at 45 ms one way either.
  **A gap of its own in games off their first timing step (2026-11-22).** Such a game has 8 ms
  more room, and until now the second packet stopped there. With a steady 5 ms
  (`PAD_ECHO_STEP_US`), same seeds, 4 games a run: at 45 ms one way the PC's rollbacks two frames
  deep fell from 2397 of 5012 to 261 of 5584, and on a second seed from 2675 of 4884 to 799 of
  5305 (two PCs: 837 of 1353 a minute), the frames it ran again by a fifth; with the Wii at 1 delay
  frame and 30 ms one way the PC rolled back 493 times a minute where it had 1352 and 1477. The
  Wii: slow polls in play 2 and 7 against 4 to 6 at 45 ms, 6 against 2 to 7 at 1 delay frame; its
  passes with two frames run again rose by half at 1 delay frame (about 1050 a game from 700) and
  not at 45 ms. 8 ms put the Wii three frames deep in places. At 38 ms one way nothing changes:
  the PC is one frame late on every frame there, with or without.
  **Tried and dropped on the way** (all at 30 ms one way unless said):
  - *A margin of 1.5 ms before the deadline instead of 3.5*: 4 of 8 games lost their first timing
    step. 5 ms and 3.5 ms did not; 3.5 waits longer.
  - *Steering the gap from the lateness the kernel sees* (three versions: a ramp from 0, a ramp
    with a faster way down, a gentle one): Dolphin's time sync only speeds up the side that is
    behind and answers a moving gap slowly, so within a 40 s game the gap sat near 0, or ran up
    to 12 ms and put the Wii two frames deep (slow frames, lost timing steps), or settled with
    the PC worse off than a fixed gap leaves it.
  - *Waiting also when a rollback is due, and for the frame before* (meant for 45 ms one way):
    slow frames at 45 ms 20 and 23 a run against 6 and 12; at 30 and 34 ms 6 of 8 games lost
    their first timing step where none had. A pass that runs a frame again needs all of its
    time; a wait in front of it makes the frame late.
  **A second batch of the same build, 4 games a run** (2026-11-22, both sides at 2 delay frames
  unless said). It shows how far one run is from the next: at 30 ms one way the PC got 671
  rollbacks a minute on one seed and 142 on another, where earlier runs gave 96 to 132.

  | Net (one way, jitter) | Wii slow frames / 4 games | PC rollbacks a minute (depth) | Two Dolphins, the two sides |
  |---|---|---|---|
  | 24,3 | 0 | 0 | 0 and 7 |
  | 30,5 (two seeds) | 1 and 0 | 671 and 142 | 1215 and 91, 862 and 202 |
  | 34,0 | 0 | 1129 | 2082 and 43 |
  | 38,5 | 11 | 2031 | 1772 and 632 |
  | 45,5 | 6 | 1876 (1.48) | 1353 and 1222 (2 deep on 837 and 478) |
  | 30,5, Wii at 1 delay frame | 11 | 1354 | - |
  | 20,3, Wii at 1 delay frame | 8 | 0 | - |

  No desync, crash or unhealthy interval in the 32 games. Up to 34 ms the PC is no worse off than
  the busier of two PCs; at 38 and 45 ms it is worse, and the Wii has slow frames there. The Wii
  at 1 delay frame has slow frames even at 20 ms, where the PC never rolls back: those are the
  Wii's own rollbacks, and the wait does nothing for them.
- **A scratch word the kernel reads every frame must have its 32 bytes to itself.** The kernel
  reads the game's scratch through its own cache (`so_ppc_word`: invalidate, read), which leaves
  the line cached; its next write to any other word of that line writes all 32 bytes back as
  they were read. The first version of the word above sat beside the engine's "locked cache is
  on" flag: about one game in 50 the kernel put a 0 back over the engine's 1, the locked cache was
  turned on twice, and the console stopped with a machine check at the game's first savestate
  (3 in 140 games; none in the 68 since the word moved). A DMA store into memory that the
  normal cache holds a line of is a machine check on this CPU as well.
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

**Where the slow frames are (2026-11-22).** The kernel now lists every slow poll's frame, and
`score.py` counts those from frame 84, where players can move, apart from the countdown's. In 13
runs of 4 games at 46 to 100 ms of ping every slow poll was at frames 85 to 197, and nearly all in
one matchup of the four (Ganondorf and Peach on Final Destination, the second game of a run): a
handful of 20 to 25 ms where the game leaves the tournament console's timing for the step 8 ms
earlier, and one or two of 31 ms where it is put level again. Games that begin at that step (the
later ones against the same opponent) have none. So what is left of problem 2 in these runs is the
step itself, once, in the first three seconds of the first heavy game against an opponent.

**What the picture shows (2026-11-22).** A build that draws each frame's number on the picture
(`--rollback-marker`), read from a capture of the video output, 4 games a run: at 30 ms one way
and 2 delay frames no odd step in 4 games; at 38 ms 3; at 45 ms 4; with the Wii at 1 delay frame
and 30 ms one way 2 (the kernel counted 0, 2, 4 and 13 slow polls in those runs). Half of what was
seen at 38 and 45 ms was one frame left out at frames 87 to 90, in light matchups too: the kernel's
start-of-game sync waited a frame out there, because it looked at frames 30, 60, 90 and 120 and
players move from 84. It now looks at 20, 50 and 80 only (`time_sync_skip`). After: at 45 ms no odd step in 4 games
(0, 1, 1 and 2 frames waited out, all in the countdown); at 38 ms 2 (one pair, a light game's
single frame late in mid-game); at 1 delay frame 6, all in the heavy matchup's game, which began
ahead by less than the rule's 19.7 ms, predicted three frames deep and had 49 passes of four
loops. So what is left on the picture is the heavy matchup while the Wii is deep.

**Three more causes found on the picture the same day, and what was done.**
- *The look at frame 80 read low.* The time sync's reading is the middle of the last 30 pads and
  was still climbing there (6.6 ms at frame 60, 19 at 90, in a game that then ran 19 ms ahead for
  3 s and had 6 odd steps). The look at 80 now goes by the 10 newest pads. With the Wii at 1 delay
  frame and 30 ms one way: 3 of 4 games waited a frame out in the countdown (21.8, 20.2 and 20.6 ms
  ahead; the fourth, at 18.7, did not), no odd step in the 4 games, and passes of four loops in
  one game where all four had them. The PC: 763 rollbacks a minute where the run before had 453,
  because a game that waits lands 3 ms ahead and stays, where one that does not is caught up to
  about 6. A lower threshold (12.35 ms, `SKIP_AT_US`) was worse for both: 4 odd steps and
  the PC at 1234.
- *The wait for a late input, where the input never comes.* At 85 ms of ping and 2 delay frames
  the wait tried 54 times a game and got the input 4 times; each try ran 8 ms with the frame's
  work still to come, and the same frame of the same bot game came up a refresh late in 4 runs
  of 4. After 8 misses in a row the tries now come half as often after each one that misses (one
  poll in 64 down to one in 1024): 12 a game, and no odd step in that run's 4 games. (Tries that
  stop at the retrace never get the input where it is 5 to 8 ms late, and the wait then stays
  off: the PC 110 a minute to 356 at 30 ms one way.)
- *The wait, where it works.* It ran as long as a frame of the game's mean work still fit. A
  frame 3.5 ms heavier than the mean came up late about once in 6 bot games at 30 ms one way (2
  runs of 4 with a pair of odd steps, 2 without). It now goes by the heaviest frame lately (a
  peak that falls 1 ms a second): no odd step in 12 games at 30 and 34 ms one way, the waits
  about 1 ms shorter, 85% of them getting the input; the PC 407, 732 and 31 rollbacks a minute
  (110 to 390 before; 1157 with no wait; two PCs 862 to 1215).

**After those, the picture of 36 bot games** (commit 4cc643e, 4 games a run, 2.6 minutes of play
a run): no odd step at 54 ms of ping (4 games), 70 to 78 ms (12), 100 ms (8, two seeds), nor with
the Wii at 1 delay frame at 46 and 70 ms (8). At 85 ms 4, all in the heavy matchup's game as it
moves to the step 8 ms earlier: a frame late, level again, a second frame late, the step. No
desync. The input delay check on the same build: 40.3 ms (39.6 to 40.4), 3 refreshes for all 249
presses, sr=11, no frame shown twice.

**The step, in two odd steps where it took four.** A game that left its first timing step early
in play showed a frame twice (frame 86), was put level at 141, showed a second twice at 162 and
stepped by 211: the first late frame, before frame 125, was taken for the start's time sync
(which now ends at 80), and the second came inside the window that makes it a step. Now a frame
late from frame 85 on, within 300 frames of the countdown's skip, is the step at once
(`DIRECT_SETTLED` 85, `DIRECT_STEP_START`): the frame shown twice at 86 and the jump back level at
107 to 109, in 2 runs of 2; 18 to 20 frames drawn behind where it was 53 to 66. That game leaves
its step because it begins 9 ms ahead of where it settles (13.4 ms by the kernel's reading, and
the step itself puts it 8 ms further ahead, as the pad's read moves that much earlier). Where the
start's offset comes from was looked at again: the Wii's own catching up after the load made no
advance in any of these games, so it is not that; the reading is near 2 ms or near 12 to 24, a
frame apart, which is Dolphin's own wait at its frames 30 to 120 landing a frame long by a lagging
reading. Nothing on the Wii's side moves it by less than a frame.

**The picture of the build with that step** (00d3823; 8 runs of 4 on seeds not used before): in
28 games at 54 to 100 ms of ping and either delay, 3 frames late (a pair of odd steps each): the
heavy matchup's step at 85 ms, which comes again at the same frames when the run is repeated, and
two single frames in other games that did not come again in two repeats. No desync. The eighth
run was the Wii at 1 delay frame against 100 ms of ping: 69 odd steps in 4 games, the Wii three
frames deep throughout. That is two delay frames short of what the connection needs.

**A soak of the same build**, 8 runs of 4 bot games across 54 to 130 ms of ping and both delays
(the last after the kernel was linked anew): no desync, no crash, no hang in 32 games. At 130 ms
(60 ms one way, far past what the delay frames cover) the PC's rollbacks average 2.5 frames and
Slippi's rule calls 57 of 60 intervals unhealthy; the game still runs.

**There was no room left, in either place** (2026-11-22; since 2026-11-23 the codes for the online games are in the codeset, the Triforce board is out of the kernel, and a release's engine region has about 5 KB free, the kernel 9 KB of code and 2.7 KB of data). The engine's codes have 620 of their 40556 bytes free
in a release; the bot's build fits only without the text fix, the latency probe's without three
report lines, the marker's without one, and the trace build is 6.4 KB over. The kernel's megabyte
has about 2.4 KB free between its code and data regions (a test build's data was full to the
byte: the problem reports' texts now sit in the code region). Moving the engine's report into the
kernel would only move the shortage. What would free tens of KB: Nintendont's support for
Triforce arcade games (`TRI.o`, `GCAM.o`, `JVSIO*.o`, about 20 KB of kernel code Melee never runs)
and its patches for other games (`Patch.o` is 105 KB). Not tried: it touches how a game boots, so
it needs runs as a release has it.

**A game starts with the Wii ahead.** By the relay's times and by the kernel's own reading (test
builds log it: `sync FRAME US`), the Wii begins play 10 to 20 ms ahead of where it settles in most
games, where two Dolphins begin within 7 ms. The kernel waits out a frame at the start only when
ahead by over 19.7 ms; Dolphin takes the rest back in about 5 s, and until then the Wii predicts
two and three frames deep. *Tried: waiting out a frame at the countdown's end (frame 79 to 82)
when ahead by over half a frame of where a game settles.* It levels the start (10 to 16 ms ahead
became within 5 ms; passes with two frames run again fell by half at 1 delay frame and 70 ms of
ping), but a game put behind Dolphin's own reading stays there, because Dolphin does not slow
down when it is ahead by up to 8 ms: the PC rolled back 1851 times a minute against 1352 and 1477,
all game. The reading also lags (it is the middle of the last 30 pads), so the old rule fired a
second time at frame 90. Taken out. What would work is a way to make Dolphin catch up faster, or
a start that lands just ahead of where the game settles.

*Tried: making Dolphin catch up faster (2026-11-22).* Dolphin times its ping by the frame an ack
names, so an ack for a frame up to 5 older reads there as 8.3 ms further behind each, and Dolphin
speeds up by 1% for every 50 ms it reads itself behind (it runs frames in one go only when over
26.7 ms behind after frame 120). A controller in the kernel chose the frame to name every 30
frames for a game's first 10 s, so that Dolphin took back what was left to 6.5 ms and no more.
It did what it was built to do: Dolphin ran at 100.9 to 101% from frame 90 to 150 where it had
run at 100.2%, and games that began 20 ms ahead were at 8 ms by frame 180 to 240 instead of 400
to 600; the PC's rollbacks did not change (30 ms one way: 212 and 256 a minute against 547 in
single runs; 1 delay frame 446 and 552 against 560; 38 ms 2071 to 2123 against 1922 to 2005). But
the picture did not change either. Seven capture runs of 4 games: no odd step with it or without
at 30 ms one way (both delays); in the heavy matchup's game at 38 ms, 0, 2 and 4 odd steps with it
and 2 without, at the same frames (87 and 106 to 118), with the same slow polls (frames 86 to
113, 20 growing to 32 ms). That game is deep before the steer can act: Dolphin's speed moves it
5 ms in 30 frames at most, the first of it from frame 60, and the pad's earlier read at frame 85
adds 8 ms. The slow polls of ordinary games at frames 85 to 116 are not on the picture, with or
without. Taken out (about 500 bytes of the kernel's last 1000); what that game needs is to begin
at the timing step it ends up at.

**The one stutter that comes back on the picture, explained (2026-11-22).** The second game of
the 38 ms run on seed 1 (characters 25 against 12 on stage 32, 85.2 ms of ping) showed two odd
steps, at frame 87 or 88 and at 106 to 121, in 4 of this evening's 10 captures, with slow polls of 20 growing to
33 ms from frame 87 to 112. The plain build has the same slow polls (2 of 9 runs), so it is not
the marker. By the engine's report it is always the same case: the game began at step 0 (the
console's timing), the Wii was 12 to 23 ms ahead with no frame waited out at 80, its passes had
three and four loops (270 and 19 to 22 of them, the four-loop ones 18.3 to 18.6 ms against 19 that
fit), and it stepped down in play. Every clean run of that game either began at step 1 (the game
before it had passes over the fit, which carries) or waited a frame out at 80 (27 to 28 ms
ahead), or both; one began at step 0 and stayed there clean. It is a first heavy game against an
opponent, at a ping in the 15 ms under the step's limit, that starts ahead by less than the
wait's 19.7 ms: two late frames, once, in its first two seconds. *Tried, no change:* the steer
above; the countdown's skip tried again at frame 81 instead of 85 (`DIRECT_SETTLED`; the old
pattern in 1 of 4 captures, a different pair at frame 243 of a light game in another, slow polls
2, 2, 6 and 0 against 7, 5 and 6: too few runs to tell, taken out); the step's ping limit at 80 or
95 ms instead of 85 (clean once each, by the cases above). What would end it is knowing at frame
40 that the game is heavy, or a start that is not ahead; a lower limit only trades it for 8 ms
of lag in games that fit.

**The branch against `main`, like for like** (2026-11-22; `main` at dc8e97a, the branch at 2a1f128;
the same seeds and relay settings, 4 bot games a run, the Wii at 2 delay frames unless said). No
game desynced on either side and no interval was unhealthy by Slippi's rule.

| Net (one way, jitter) | | `main` | branch |
|---|---|---|---|
| 30,5 (8 games) | PC: rollbacks per minute | 1503 | 523 |
| 30,5 | Wii: slow polls / frames waited for inputs | 0 / 8 | 3 / 7 |
| 34,0 (4 games) | PC: rollbacks per minute | 1806 | 42 |
| 34,0 | Wii: slow polls / frames waited | 0 / 2 | 0 / 0 |
| 38,5 (4 games) | PC: rollbacks per minute | 2128 | 2005 |
| 38,5 | Wii: slow polls / frames waited | 6 / 6 | 0 / 4 |
| 45,5 (4 games) | PC: rollbacks per minute, average depth | 1854, 1.54 | 1983, 1.15 |
| 45,5 | Wii: slow polls / frames waited | 4 / 6 | 0 / 7 |
| 30,5, Wii at 1 delay frame (4 games) | PC: rollbacks per minute | 1445 | 569 |
| 30,5, 1 delay frame | Wii: slow polls / frames waited | 9 / 2 | 11 / 2 |

`score.py`'s "in play" row does not compare the two: `main` lists a slow poll's frame only after
frame 130, the branch from the first. The branch's slow polls are where the section above says:
frames 85 to 115 of the games that began 16 to 19.7 ms ahead (3 at 30 ms; 6 of the 11 at 1 delay
frame), 20 to 29 ms long, and one a game of about 24 ms later on (4 in the run at 1 delay frame;
`main` had 1 listed and 8 not listed).

**The picture in games players play (2026-11-23).** Every capture before this was of 40 s bot games,
four matchups and an even 0 to 5 ms of jitter. Six runs on the branch (`build/night/batch40.sh`),
games to 3 minutes (`--lras-s 180`; the bots' games often end sooner), the frame number on the
picture:

| Run | Games | Late or twice-shown frames on the picture |
|---|---|---|
| 38,5 (85 ms), each character against itself, the six stages | 6 | 4, all in the Ice Climbers' game on Battlefield, which then stepped to the later timing |
| 30,5 (70 ms), the same | 6 | 1, Peach against Peach on Final Destination (put level again) |
| 45,5 (100 ms), mixed | 6 | 0; but every game at the later timing step, as the ping is over the step's limit: 8.3 ms more lag |
| 30,5 with 1% loss and 100 ms spikes every 10 s | 4 | 9 in two games, at the spikes; and one game a refresh behind to its end (below) |
| 20,3 (46 ms), the Wii at 1 delay frame, the six stages | 6 | 0 |
| 34,0, Ice Climbers against Ice Climbers, four times | 4 | 0 |

No desync in any of them. The heavy games are the two-character ones and Peach's; the clean light
ones agree with the captures before. **Every bot test build until this day had the engine built
for size (`--small-engine`)**, as the bot did not fit beside the delay buttons: slower than a
player's (25.8 KB against 30.7, -Os). Since the codes for the online games went into the codeset
(below) a test build has the player's engine.

*Open: a spike in the countdown can leave a game a refresh behind to its end.* In the spike run's fourth
game the Wii read itself 43 ms ahead at frame 30 (a spike), had four passes over the fit before frame
85, and `direct_track` then returned before asking for the countdown's skip (its branch for frames too
long before `DIRECT_SETTLED` steps only from that frame on, and clears the retry): smooth, but 16.7 ms
more input delay for the whole game ("dir 0/0/6369/4/2/00000000"). Not retested since early rollback,
whose start rule does not count those passes.

**Early rollback (2026-11-23, `rollback_early`; `rollback.c`, `rb_idle` and `er_pad`).** A rollback
is found at a pad's renewal, so its load and its frames run again all come after the pad's read,
with 19 ms of room at the console's timing. The input that calls for it mostly came while the game
sat idle, its frame done. With delay frames the pad read at a renewal is only stored and sent, so
the renewal can come early: Melee's waiting loop asks Slippi's own loop for it
(`ODB_SHOULD_FORCE_PAD_RENEW`, `ForceEngineOnRollback`) as soon as the opponent's newest changed input
is for a frame already run, and at the read's usual moment the pad is read again, put where the
renewal put its stand-in, and sent. The opponent and the game get the pad of the usual moment; only
the work moves. Bugs found on the way, each from the picture or the logs: the wait for a late input
read the switch's bit as part of its limit; a word beside the command was once read stale by the
kernel (the mark is now in the 0xB0's delay byte); and a read in the middle of the rollback found
`ODB_FRAME` wound back by the load and took the renewal for not made (now known by its 0xB0).

First result (85 ms, Ice Climbers against Ice Climbers on Battlefield, the game that had 4 late
frames and stepped down): 1715 early renewals in 4837 frames, the game at the console's timing to
its end, no late frame on the picture, no desync. After the read, passes with two and three frames
run again took 9.1 and 9.6 ms, where they took 14.4 and 16.2. The renewal's trip is 0.8 ms on
average, as a usual one. It does nothing where there is no idle time: Peach against Peach began 13 ms
ahead, its passes back to back, and stepped down at its first late frame (frame 96), as before.

Two more things it needed. **The start.** A late frame in a game's first seconds stepped it down at
once, and by the carry the games after it (at 85 ms on seed 11: five of six games at step 1 with early
rollback on, four of six with it off); and a clean game at step 0 made the next begin at step 1 for
its share of passes with three loops, which early rollback had made cheap. With it on, a late frame
before frame 420 only puts the game level, those passes do not count, and the share is no part of
the carry: on the same seed, 4 of 6 games at the console's timing to their end (2 of 6 with it off),
the same 3 late frames on the picture, each of those four with 900 to 1400 early renewals.
**The controller's answer.** The early renewal first read the controller, which takes the SI's new
answer: the read at the usual moment then found none and played the frame before's pad, a press a
frame late. Slippi's codeset already has the fix: during a rollback its `SkipNewInputFetchOnRollback`
(0x80376A24) leaves the controller alone, and the usual read (`er_pad`) takes the answer; a stand-in
read of our own (`rb_padread`) was written for it and taken out again, never needed.

**Slippi's codeset was rewound by every load (found 2026-11-23).** The engine saves the regions Slippi
Dolphin saves, among them 0x8065C000 to 0x8071B000. On a PC the codeset sits in low memory, which
Dolphin does not save; on a Wii Slippi's bootloader loads it at the arena's start, inside that range
(`GeckoHeapPtr`, 0x80005600). Code does not change, but codes that keep data inside themselves were
put back at each load on a Wii and never on a PC. It showed when the test bot moved into the codeset:
the input delay check had presses that the Wii sent up to 8 frames late (Dolphin's replay of the Wii's
pads), and presses credited to a later read than the one that took them, more with early rollback on
(its loads come before the bot's read) and some with it off. The codeset is now left out of the
savestates (`codeset_bounds`), as on a PC. No player's game was seen to suffer from it before; but a
Slippi code with data in itself would have played differently on a Wii after a rollback.

**The input delay check with early rollback** (2026-11-23, the build with the codeset left out): at 1
delay frame and 46 ms of ping, 40.3 ms median with it off and on (31-189 early renewals a game), the
same split of refreshes (2: 32 and 29, 3: 223 and 231 of 255 and 260), no frame shown twice; at 2 delay
frames and 70 ms, 55.6 off and 56.2 on (700-1100 renewals a game). Both arms of this build have about
one press in eight shown a refresh sooner than the rest, which the check on 2026-11-21 did not (all
249 at 3 refreshes). The controls, run the same night: the build from before the day's changes
(3f233bf) has it too (32 of 257 at 2 refreshes), and so does the very build of that clean check
(174245f: 32 of 256). It is the test's setup that night, not the code; why is not known.

Two more bugs the pairs showed, both fixed: at an early renewal fewer of the opponent's inputs are in,
and the second packet's guard took that for depth and closed the gap (the PC's rollbacks 738 a minute
to 1172 at 70 ms); and the start's steer, skipped at early renewals and never cleared after frame 600,
left an ack naming an older frame for the rest of a game (a frame shown off its time every 8 s). That
second one could also happen without early rollback, whenever the steer's last word was not 0.

**Early rollback with the start's steer, against both off** (2026-11-23, both fixes in, the build that
has them on by default; the same seeds and relay settings, 6 bot games a run to 3 minutes, the frame
number on the picture, the bot no longer rewound). No desync in 36 games.

| Net (ping), games | Games at the console's timing to their end | Odd steps on the picture | PC: rollbacks a minute |
|---|---|---|---|
| 38,5 (85 ms), each character against itself | 6 of 6 (off: 4 of 6) | 1 (off: 4) | 1981 (2068) |
| 30,5 (70 ms), the same | 6 of 6 (4 of 6) | 3 (4) | 334 (738) |
| 34,0 (68 ms), mixed | 6 of 6 (6 of 6) | 3 (6) | 978 (1511) |

Early renewals: 400 to 3200 a game. The PC's gain is the second packet's: with the Wii's rollbacks
cheap, its gap stays open and the Wii takes them. At 100 ms of ping a game still begins at step 1
(`rollback_direct_ping_ms` 85), where early rollback does not work yet: its renewal would have to come
before the retrace that precedes the read. With the limit at 120 two of six games held step 0 with it
on and with it off; not tried again with the fixes.

On the default build: at 85 ms on the seed whose Peach game always stepped down before, 6 of 6 games
at the console's timing, 5 odd steps, all in that game's first two seconds (put level, no step); at
100 ms every game at step 1 by the ping rule, 1 odd step in 6 games. Input delay checks: 40.3 ms at 1
delay frame and 46 ms (2 refreshes: 32, 3: 222 of 256), 55.6 ms at 2 and 70 ms, no frame shown twice.

### 3. Rollback in Teams and Party

With four characters, a pass with a one-frame rollback measured 19.9 ms (a normal frame is 11.3
ms), and the savestate store holds only 5 or 6 captures of 310 to 390 pages. So Teams and Party
wait for inputs instead, at 2 to 8 delay frames by the lobby's ping. A lobby that had to wait adds a
frame for its next game. A player's verdict at 4 frames: smooth, but definitely a lot of input
delay. Rollback there needs a pass about half as expensive, or a different idea.

### 4. Lag spikes

How a game on the Wii looks when the connection hitches for 100 ms or so (Wi-Fi on the other
side, a busy line) hasn't been measured cleanly: the stall profiler that those runs used turned
out to cause slow frames itself. The relay can make spikes (`--spikes MS,EVERY_S`). Since
2026-12-09 presses on the clock measure what a player's presses go through: under holds of 200-400
ms every 2 s, 2 of 65 presses were never played and 6 shown late (below, "Presses a person makes");
Slippi Dolphin in the same holds is not measured yet.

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

## Two corrections to how runs were read (2026-12-01)

Found while building tools that look at every press and every game (`tools/latency/spread.py`,
`tools/triage.py`), on logs already in hand. Nothing new was run on the Wii.

**"Games at console timing" was read from a field that is sometimes cut short.** The engine's
`rb w` line ends with the timing step, as the last field of a 63-character line. In a game with long
numbers before it the field loses its last digits, and the ruler read whatever digit was last: a
pad zero, or the step the game began at. On the candidate that is 45 of b125r's 312 games, 14 of
b130b's 192, 14 of b136's 96 and 39 of b137's 183; 1.8.1's line is shorter and none of b113's 108 is
cut. Every whole field at 70 ms reads step 0 (181 of 181 in b125r and b137), so "108 of 108" is
likely right, but 61 games at 70 ms were never read, and a cut game is one with long numbers, so
not a random one. From this branch on the marker build says the step again in `rb sh`, and the
ruler reads only whole fields from older logs and counts the rest as unread.

**b137's "9 of 259 presses a refresh sooner" was the probe, not the game.** With a controller
answering in the Wii's port beside the bot, the probe hears of every read twice: the controller's
answer at PADRead's end, then the bot's pad. The first resets what the probe holds as the port's
buttons, so a button the bot still holds one read later looks newly pressed and can be followed
from its second read. Such a press has a reading gap of microseconds. In b137's run
(20261130-223816) the first 86 presses have that gap and all 9 odd presses are among them; the
other 173 have the usual gap and none is odd; b125's run with nothing in the port has no such gap
in 250 presses and no odd press. `spread.py` now counts these apart. The input delay check should
run with the port empty, or with `--hands-off` when a controller is the point.

## What has been tried

### A capture card that sees every refresh (2026-12-13)

The old card took 25 pictures a second, one field in two refreshes: a sample of the screen. It was replaced by an
I-O DATA GV-USB2 (720x480 YUY2 at 59.94, `tools/sweep/capture_card.py`; decoded by `decode_marker.py`).

- **What a picture is.** Each is a weave of the newest field and the one before: exactly one field is new, the even
  and the odd rows in turn. On Wii 1's Homebrew Channel, 1194, 860 and 34,829 fields in a row came with no break in
  that order, at 59.935 a second by the PC's clock. So every field reaches the PC, and the decoder reads the frame
  marker from the new field's rows: steady play is a step of 1 frame a field.
- **The card's own faults are rare and visible.** About once in 35,000 pictures it repeats a whole picture (its clock
  against the Wii's): seen once in 9.7 minutes of the menu and once in J1213-027's play; left out, counted apart. No
  field was lost in any capture.
- **It counts what the Wii counts.** Run 20261213-135913 (Wii 1, 83 ms, 1 delay frame, the marker build, 4 games):
  frames held and skipped equal the Wii's own `rb sh` in every game, before frame 300 and after (game 2: 7/9 and
  3/3), and each of the 5 events `rb ev` lists is within 3 frames of one the card saw. J1213-027 (about 38 ms):
  the Wii 0 in play, the card 4, all four in the last 2 frames of the two short games (GAME!'s freeze); the decoder
  now leaves a game's last 30 frames out, as the ruler's REAL does, and reads 0.
- **What it changes.** The card's count from frame 84 is the screen's, from outside the console, and it sees the
  start of play (frames 84-300) and the countdown, which the old card could only sample. A build without the marker
  can't be read this way (the old card's sampling had the same limit).
- **Not yet:** a clean cell long enough to bound a zero (V1 has one 4-game run), 30 minutes of the menu for the
  slip rate (V3), and the card's sound (nothing heard yet).

### A rollback's frames take the inputs that came during it; a heavy pass leaves out a capture (2026-12-12)

One night's work (farm jobs J1211-056 to J1212-020; branches `night`, `night-cap`, `night-combo`, `night-pub`,
`night-all`, all from the candidate x-measure d9ae775e). Bots, the player's engine, 1 delay frame, the PC's
Slippi Dolphin 3.7.0 through the relay. For every screen below both arms were held at the console's timing
(`--kernel rollback_direct=3`: a skip whenever a frame is behind, never a step down), so each late frame in play
is counted: `dir`'s third field less 9, per game. 4 seeds x 4 games (Luigi, G&W, Ice Climbers on Slippi's pick of
stage, Peach on FD); Ice Climbers' stage differs between arms and confounds their numbers. **No desync in any
game of the night** (replays and the Wii's checksums).

- **The base**, early rollback off (`rollback_early` 0, 24408368: it bought nothing, J1211-053/055). Late
  frames: about 66 ms 404 to 583, 72 ms 544 to 551, 77 ms 700.
- **`rollback_refresh` (7b7a7738).** Slippi runs every frame of a rollback from the answer it had when the
  rollback began, so a frame past that answer's newest input plays a stale prediction, and when the input that
  came meanwhile differs, the next frame rolls back again. The kernel now puts each new opponent pad in a ring in
  the engine's scratch; before each re-run frame's renewal (pad_shim's rollback branch) the engine writes the
  frame's own input, or (mode 2) the newest input come, into `RXB_OPNT_PREDICTED_INPUTS`, the one slot section 10
  copies into both the game's pad and the prediction history. It stays a prediction: section 9 checks it against
  the next answer, so a wrong one is a rollback, never a desync; nothing sent changes. Against the base: 66 ms
  404 -> 119 (Peach 7-69 a game -> 2-5), 72 ms 544 -> 208, 77 ms 700 -> 284; the Wii's 2+ deep rollbacks -11 to
  -24%; PC rollbacks a minute +0.3 to +3.7% (within the seeds' spread). Mode 1 (own input only) against mode 2
  at 72 ms: no clear difference (J1212-005); mode 2 kept (fewer 2+ deep).
- **`rollback_skipcap` (73242405).** A pass of 3 loops (load X, run X+1, X+2) leaves out the new frame's
  capture; when Slippi asks for a left-out state the engine loads the one before and tells Slippi
  (`ODB_SAVESTATE_FRAME`), and the rollback runs one frame more with Slippi's own inputs. Alone: 66 ms 583 -> 117,
  72 ms 551 -> 189; asked for about 12% of the time; never lost.
- **With refresh, the skip must choose (2, 77d5bcf4).** Refresh makes X+2's state wanted far more often (a
  replay estimate: 13% -> 51% at 66 ms). Mode 2 leaves out X+1's capture when refresh gave X+1 its own exact
  input (not marked for an RNG rollback): the next rollback goes to the oldest wrong prediction, never X+1;
  otherwise X+2's. And the rollback's depth for the pad read's timing now comes from the end frame less the
  frame loaded (it was the captures dropped). Against refresh alone: 66 ms 114 -> 14 (10 of 16 games clean),
  72 ms 261 -> 41, 77 ms 259 -> 152; X+1 never asked for in any game; PC equal.
- **`rollback_refresh_early` (f7eb856a).** The receive thread puts a pad packet's inputs in a second ring right
  after the urgent ack is queued, before the network thread takes it (it waited for the ack's send): from arrival
  to the ring 1.7 ms -> 0.1 ms on average. On refresh alone at 72 ms: Peach 92 -> 33. Stacked on the adaptive
  skip it first made things worse (86 against 46 late frames, J1212-012) until an exact input from that ring
  also counted as X+1's own (c48f47bb): **then 72 ms 41 -> 6 late frames, 14 of 16 games clean**, slow polls
  4.0 -> 2.2, PC rollbacks a minute 1940 -> 1889 (J1212-018).
- **Room.** The test kernel's code region was over each time: PatchWidescreen, GCNCard, ES and the Bluetooth
  stack now build with -Os (none runs in a game's frames for a supported setup).
- **At the player's timing policy** (J1212-015, the latency probe, about 66 ms; 1.8.4 / base / stack without
  the last fix): 1.8.4 57.1 ms with 31 presses off its level and 5 frames shown twice; base and stack 48.4 ms
  (step 1, chosen by the ping rule), 0 off, 0 shown twice. The night's gains don't move the delay until the
  ping rule lets a game start at step 0 higher up. With the limit raised (`rollback_direct_ping_ms` 105 and
  110, the latency probe, base N against the stack c48f47bb): **66 ms (J1212-020): the stack 40.4 ms in every
  run, 0 presses off, 0 shown twice**; N 54 off, 13 shown twice; PC rollbacks a minute 753 -> 995 (+32%, depth
  1). **72 ms (J1212-021): the stack 40.4 ms, 0 off, 1 shown twice in 19.9 min**; N 72 off, 10 shown twice; PC
  1685 -> 1888 (+12%). At step 0 the Wii's input reaches the PC later than at step 1: the PC's cost of 1:1.
  77 ms (J1212-022, limit 82): it breaks: 3 presses off, 9 shown twice in 17.6 min (N 88 off, 19), PC equal.
- **Not tried, from the night's advice:** MEM1 placement of likely-loaded page versions (the November trap: the
  game used "free" MEM1); fewer pages a capture (HSD_JObjSetMtxDirtySub's ~20 pages, ~9 unchanged rewrites;
  at most ~0.2-0.8 ms). The timing hysteresis "fix" is 4be82b9 again (reverted by bc43f24): it moves 52-57 ms
  games to step 1, further from offline; shelved.

### Where a heavy pass's time goes, and the deep passes' captures left out (2026-12-12, not yet on a Wii)

Read from the per-game `PERF rb` lines of farm jobs J1212-028, 029 and 034 to 038 (bots, 1 delay frame, 28,4 and
31,4, the player's timing policy; 284 games, every arm together; the averages are per game type, games at step 0
unless said). `rb p` gives passes by loops (count / mean us from the pad read / over 16.68 ms); `rb n` and `rb ld`
the captures' and loads' pages and ticks (60.75 a us); `rb h`'s `ld=` and `cs=` the scans.

| | Ice Climbers (56 games) | Peach (49) | Luigi (71) | G&W (71) |
|---|---|---|---|---|
| Capture: pages, ms (us a page), its scan | 198, 1.67 (8.4), 0.22 | 183, 1.56 (8.5), 0.22 | 158, 1.38 (8.7), 0.22 | 160, 1.39 (8.7), 0.22 |
| Load: pages, ms (whole pages / the parts / the scan) | 198, 2.98 (2.47 / 0.28 / 0.22) | 183, 2.76 (2.26 / 0.27 / 0.22) | 158, 2.42 (1.93 / 0.27 / 0.22) | 159, 2.44 (1.94 / 0.27 / 0.22) |
| Passes of 1 / 2 / 3 / 4 loops, mean ms | 7.75 / 12.22 / 14.66 / 17.65 | 6.81 / 11.78 / 13.97 / 16.48 | 6.47 / 10.00 / 11.20 / 12.54 | 6.39 / 9.19 / 10.44 / 11.77 |
| Each loop more (2 to 3, 3 to 4) | +2.4, +3.0 | +2.2, +2.5 | +1.2, +1.3 | +1.3, +1.3 |
| Passes over 16.68 ms: 3 loops, 4 loops | 8301 of 68617, 2081 of 2745 | 2885 of 43312, 595 of 1271 | 46, 58 | 0, 13 |
| Captures left out (X+1 final / the new frame), the new frame's asked for | 48871 / 13623, 2414 (18%) | 30892 / 6471, 1176 (18%) | 50525 / 24569, 3918 | 45874 / 28414, 4692 |

- **A pass of 3 loops in an Ice Climbers game** (14.66 ms): the new frame about 5.9 ms with its 1.9 ms capture and
  scan, the load 3.0, the two frames run again about 2.4 each. Against Luigi's (11.20) the gap is 3.5 ms: the load
  +0.55, the capture +0.3, the rest Melee's own frames (Nana: a second fighter's work in every frame run again).
  The largest piece is the game's time, which the engine does not choose; what it does is the load (3.0 ms in
  every rollback), the capture left in the pass, and the fallback's extra frame (about 3 ms).
- **The skip's choice is near what it can be.** X+1 left out (final) is never asked for; the new frame left out is
  asked for 18% of the time in every game type, as a prediction right at X+1 and wrong at X+2 would be. Keeping the
  new frame instead puts the pass at about 16.4 ms every time to save a 4-loop pass of 17.6 18% of the time.
  A 3-loop pass with no capture left out (about 11%) is one where Slippi captured only the new frame (X+1's input
  had come before the rollback; by skip_capture's guards, not measured): it has one capture already.
- **Passes of 4 loops and more that are not a fallback kept every capture.** skip_capture acted only in a pass of 3
  loops; a natural 3-deep pass (load X; X, X+1, X+2 run again; X+3 new) took three captures: by the table about 21
  ms in an Ice Climbers game (a 3-loop pass's 14.66, a frame more 2.45, two captures more 1.9 each; the 5-loop
  mean is 23.0). By `4 loops - fallbacks` there are about 7.8 a game in Ice Climbers' games and 4.6 in Peach's (the
  other 87% of 4-loop passes are fallbacks, which this does not change), plus 0.4 of 5 loops. Against the frames
  late (overruns, `dir`'s second field: 160 and 165 in 71 games each; 0 in Luigi's and G&W's) they correlate
  about as the fallbacks do (per game, 0.31 and 0.61 against 0.43 and 0.64); games with 3 or more late frames had
  10.6 and 8.8 of them against 2.7 and 0.6 in games with 1 or none.
- **Built: `rollback_skipcap` 3 (SK_DEEP, this branch's default).** The same two rules in those passes: any frame
  run again whose input is final is left out, and the new frame when a capture was taken in the pass, each only
  when the frame before it is the newest capture (never two in a row; each has the frame before to fall back to);
  but not the new frame of a pass of 4 loops or more when the frame before it ran with its own input (that one
  is not asked for; the new frame is). A 3-deep pass leaves out two when X+1 is final and X+2 not (about 21 ->
  17.5 ms), one otherwise (about 19.5); the fit is about 19 ms (`DIRECT_FIT_US`). How often X+1 is final in such
  passes is not measured (78% of the 3-loop passes' skips in Ice Climbers' games). A request for an older frame
  left out since the last load falls back as the newest does. Passes of 3 loops behave as before. New fallbacks
  of its own come from the new frames it leaves out, and `rb p`'s counters do not tell them from the 3-loop ones.
  Host tests: a pass of 4 loops in each case (X+1 final; X+2 final; none; both; both with X+2 marked), each frame
  left out asked for and run again from the frame before to its bytes; the random test with passes of 4 to 7
  loops one time in 4. Sizes: the engine 36944 -> 37016 bytes; the bot's test build 100 bytes free, the latency
  probe's 12. To measure: late frames in Ice Climbers' and Peach's games, `rb p`'s 4- and 5-loop means and overs.

### A person on the controller: the empty-read fix on the candidate, and early rollback's two reads (2026-12-11)

**Why a person.** The test bot writes its pad inside `PADRead` (`tools/sweep/build_autoplay.py`), before the
engine sees the read. So with a bot no read is ever empty, a pad never is the SI's answer, and nothing a bot
run counts can show what a controller's reads do: the engine's count of early-rollback reads with no new answer
("0 of 5,927") said nothing, and the kernel sends no input suggestions in any bot run (0 in all 24 runs of the
comparison below, on both arms). Only `--hands-off` leaves the controller's own read in a game. These runs had
the maintainer playing the Wii's character: Wii 1, 1 delay frame, about 50 ms of ping (`--net 23,4`), games of
90 s, the pad record on (`--kernel test_pad_record=1`). The Wii's inputs changed in 1,379 to 2,513 frames a game
(counted from the PC's replays).

**The fix (1.8.4's, plus one line for early rollback's second read) fills every empty read on the candidate.**
Arms: F counts every empty read by where it happens and fills it; N counts and does not fill (test builds
`x-padcount`, `x-padcount-off`, then `x-padrec`, `x-padrec-off`).

| | F, fix on (6 games) | N, fix off (6 games) |
|---|---|---|
| Empty reads seen / filled, the renewal | 10 / 10 | 11 / 0 |
| the pad sent ahead in a rollback | 13 / 13 | 17 / 0 |
| the early-renewed frame's own read (the one it plays) | 16 / 16 | 14 / 0 |
| the early renewal's own read (not played) | 2,013 / 2,013 | 3,790 / 0 |
| Frames in play whose pad was not the controller's answer at the read (second job, 3 games an arm) | 0 | 21 |
| Desyncs | 0 | 0 |

With the fix off, an empty read plays the frame before's pad, and a run of them holds an input on: in one game
16 reads in a row of the pad sent ahead came up empty, a released R press was played for 16 more frames, and the
stick move and X press made meanwhile came 14 and 4 frames late (the PC's replay against the kernel's samples of
the controller); in another an X press was played a frame after the controller gave it. With the fix on, none in
three games.

**A frame renewed early plays what the controller answered at its second read.** Early rollback renews a frame early
(its 0xB0 carries that early read) and reads again at the usual line (`er_pad`, sent with an 0xE0); the frame
plays the second. The kernel's pad record compared the 0xB0's pad, so in the first job it called 1,522 of one
game's 5,543 polls "before" or "neither", fix on or off alike. Judged at the 0xE0 instead (test only,
`pad_record_on_er`): **the pad each of the 4,253 frames renewed early in F's three games played was the SI's
answer at the moment of that second read**, none unsampled, while the 0xB0's pad of the same frames differed
from the read before's in about 2,350 of them. N's three flagged frames among its 4,885 show the record sees the
fault there. Where the second read falls: J1211-053 (below) measured it with the bot's presses. Of 60 presses first
seen at a second read, 29 were read 0.25 to 2.2 ms after the usual line; most had come before the line and show as
a read at the line would show them, and 4 were shown up to 1.4 ms sooner than a read at the line allows.

**Not shown by this:** the rate in ordinary play (the record samples the SI between the reads at every poll,
which changes how many reads come up empty; the count with the record off is J1211-054's), a press's time on the
wire before the SI has it, and the feel.

**The same fix with nobody on the controller** (J1211-054, 2026-12-11; the count's builds, the record off, 8 one-minute
games an arm, 2 seeds of the 4 pinned): with the fix, every empty read filled at every site in every game (11, 15, 74
and 4,792), none left empty in a frame renewed early, over 13,088 early renewals, 0 desyncs by the replays and the
Wii's checksums. Without it, 14, 33 and 181 empty reads left at the three sites that are played (0 to 104 a game; 181
at the early-renewed frame's own read, the line `er_pad` adds). A count of reads, not of late inputs and not a rate.

**Early rollback at 1 delay frame and about 50 ms, on against off** (J1211-053, 2026-12-11; `x-measure` 40456a8b
against `x-measure-eroff` 83455e43, `rollback_early` 0, which switches off only `rb_idle`'s renewals; the bot's
presses on the clock, 3 seeds, 12 games of 120 s an arm, 0 desyncs). The farm reads both arms as failing one level,
and neither is early rollback's doing:
- **The candidate's presses between the levels are the probe's stamp, not a press's time.** With early rollback on,
  117 of 354 presses were first read before the usual line (E: 1 of 333): the early renewal's own read, not played.
  Press to retrace, the press's own time, is the same on both arms: median 49.2 against 48.7 ms, 99% 59.4 against
  58.8, the longest 57.0 on both outside a stepped game. Shown sooner than a read at the usual line allows (under
  40.3 ms): 7 of 354 with it on (4 at a second read, up to 1.4 ms sooner), 3 of 333 off, 1 of 369 on the release
  (J1211-044).
- **Reads 1 to 1.5 ms after the usual line, a whole refresh after the read before, are the timing's own:** with it
  off 19 of 333, the release 6 of 369, at the same lines (169, 431, 439), in games whose read was tracked to 6 ms
  before the retrace (`earl` 6000).
- **One game in 12 stepped to 48.4 ms on each arm**, the same Ganondorf-Peach game on different seeds (the release:
  3 of 12 at this ping). Why is open: no log line names it.
- **What early rollback buys here: nothing a player sees.** The same level in 11 of 12 games, 0 frames shown twice
  and 0 jumps by the probe on both, the kernel's slow polls 0.7 a run on both; the PC player's rollbacks 1.6 a
  minute against 2.6, lower on each seed, all one deep, with no suggestions on either arm (bot presses).
Its gain was measured on 2026-11-23 at 2 delay frames and 68 to 85 ms, in dittos.

**And at 2 delay frames and about 70 ms** (J1211-055, the release `rel-measure` b74fefec, the candidate and the
candidate without early rollback; 4 seeds, 16 games of 120 s an arm, mixed characters; 0 desyncs, 0 games stepped,
0 frames shown twice by the probe, 0 slow polls on all three). The candidate made 839 to 2,817 early renewals a game
and gained nothing by them: the PC player's rollbacks 590 a minute with them, 452 without (lower without on 3 of 4
seeds), 2 deep 0.2 against 0.0 a minute; one level on both (55.6 ms read to retrace), press to retrace median 63.2
against 63.1 ms. Both are far ahead of the release: 1,845 PC rollbacks a minute, its level 57.0 ms (the candidate
reads 5.5 ms before the retrace where the release reads 7.0: 1.4 ms nearer offline's on every press), median 65.6.
The candidate's PC gain at 2 delay frames is its other changes', not early rollback's (11-23's came before them).
**So, by the job's pinned rule: early rollback earns nothing measured at 50 or 70 ms, and with a real controller it
stops the input suggestions.** The recommendation is to take it out of the candidate (`rollback_early` 0); the
dittos 11-23 measured at 70 and 85 ms were not rerun.

**Found on the way, open: with a real controller, early rollback stops the input suggestions.** The shipped
agreement check (`suggest_on_poll`, 60 agreeing polls in a row before any suggestion goes out) also compares an
early-renewed frame's 0xB0 pad, so the run keeps breaking. Suggestions sent a game: 587, 499, 534, 594 in the
four played games with 139 early renewals or fewer; 0, 11, 3, 7, 0, 1, 7, 39 in the eight with 1,392 or more.
The release has no early rollback and by its code judges every frame at its own read, so it would send them
there too: read from the code, not measured (every game here is the candidate's, and each one with many
suggestions was stepped or not level). What the loss costs the PC player is not measured either, and no bot run
can measure it. The check should judge such a frame at its 0xE0.

Jobs J1211-050 and J1211-052 (runs 20261211-212156, -212915, -214058, -214727).

### Presses a person makes, at instants the console doesn't choose (2026-12-09)

A top player's report (12-09): "jump wouldn't register... all the sudden, all the inputs". No instrument could
see that: the bot's presses follow the game's frames, so it never presses while the game waits, and the probe
starts at the game's read. `--clock-presses` makes the Wii's bot press on the time base as a person does (TESTING.md,
"Every press"), and `analyze.py` counts the presses lost (the probe's, and the replays' as a second instrument) and
late. Every rule below was written before its runs (the farm's jobs J1209-038 to 052).

- **The probe reads alike on the four Wiis** (one menu run each, then a second boot each): 60-66 presses a run,
  none lost or late, every first read within a refresh of the press, every age under the gap before it.
- **On the main menu, on this branch's line, the offline delay changed between boots.** Press -> retrace was 24-26
  ms in five of the eight boots and 42-43 ms in three: the console took the press 2 ms after reading it
  (`copy=2068`), or a refresh after (`copy=16703`), the same for every press of a boot. Wii 1 gave 42.8 then 25.9;
  Wiis 2-4 each repeated theirs. Reading -> retrace 16.7 or 33.4 ms. Not the Slippi version (lane 3, on 3.7.0, gave
  33.4 twice). In November this menu read 33.4 ms on vanilla with the polling drift fix and 16.7 only with tauKhan's
  VB flag live offline, which was undone to keep offline vanilla ("Input delay and timing"): one build here, one
  boot a build there, so build and boot were not told apart. **The release splits too** (PO2, J1209-067: 1.8.3
  with the test harness against this branch, four boots each on the four Wiis): the release 16.7 ms on one boot and
  33.4 on three, this branch 16.7 on three and 33.4 on one, every press of a boot the same. So the split is not
  something this line brought; whether it changes how often a boot is fast is not shown (the release fast on 1 boot of
  4, this line on 8 of 12 today). The menu's offline reference is a pair, 24-27 or 38-42 ms press -> retrace by boot. Whether an offline VS game does the same is not measured (the harness has no offline game); nor is
  stock Slippi Nintendont.
- **On a clean connection the Wii loses and delays no press.** 1 delay frame, about 38 ms, 2 runs, 8 games
  (20261209-133925, -134131-L2): 212 presses, none lost by the probe or by the replays (every press in them, in
  order), no first read over 1.25 refreshes, none a refresh over the median. Press -> retrace 47.7-49.0 ms median,
  99% 56.7-57.0; reading -> retrace 40.4 ms.
- **Under long holds the Wii drops and bunches presses** (this branch's line, without 8603ebe's pad-ring fix, in a
  cell far harsher than anything a player reported: the report's symptom reproduced in kind, not the report
  measured; the release is not measured yet). The relay holding each direction 200-400 ms about every 2 s
  (`--spikes 400,2`), 1 delay frame: in 20261209-134136-L4's 3 games the Wii waited 1177 frames (up to 24 in a
  row), showed 1356 frames twice and skipped 509. Of 65 presses, 2 were never played (numbers 0 and 8 of game 3,
  missing from its replay too) and 6 shown a refresh or more late (up to 296 ms after the press). No first read was
  late: the Wii reads the controller through its waits, then the game takes only what is still held when it goes
  on, and shows the rest late, together: 33 of the 63 shown came at another number of refreshes than the most
  common (2:1 3:26 4:30 5:4 8:1 18:1), where the clean runs had all at 3. Whether Slippi Dolphin does the same in
  the same holds is not measured; until it is, these count as SlippWii's.
- **At 83 ms without spikes nothing is lost, but the delay is a refresh more and can grow mid-game.** 1 delay
  frame, 4 runs on the four Wiis, 16 games (20261209-135829, -L2, -L3, -L4): 387 presses, none lost (probe and
  replays) and none a refresh over its run's median. Reading -> retrace 57.1 ms (4 refreshes) against 40.4 at 38 ms,
  press -> retrace 64.8-66.9 ms median against 47.7-49.0: the "a refresh behind above about 70 ms" of "Where things
  stand", now measured on presses a person makes. 19 presses came at 3 refreshes: Wii 2's second game began there
  (15 presses over 43 s) and then moved a refresh behind for the rest (its log: "staying level: 1 times behind"),
  so its player felt the delay grow by a refresh in the middle of play. The engine's timing step (`rb w`'s `dir`
  field) read 0 at the end of every one of these games while the presses ran a refresh behind: the refresh behind
  is outside the step (at 60 ms the field reads step 1, `00000011`, and the presses 8 ms more, rightly). The probe's
  screen count in these runs: 10 frames shown twice and 9 skipped in 18 minutes of play (Wii 1 alone 6 and 6),
  against 0 at 38, 44 and 60 ms (5 runs): stutter at 83 ms on this line, under the bar's 85.
- **By ping at 1 delay frame, presses reach the screen 1:1, then 8 ms later, then a refresh later.** Reading ->
  retrace 40.4 ms at 44 ms (2 runs, 227 presses, all at 3 refreshes; the acceptance table's point), at 71 ms 48.4 ms
  in all 8 games (step 1, which the step field reads); at 59-60 ms step 0 or step 1 by game: one run's first two games
  40.4 ms and its last two 48.4 at the same ping, another run's four all 48.4, each game holding its delay. 57.1 at 83
  ms (above). None lost or
  late at any, and the screen 0 frames shown twice up to 60 ms, 1 in 11 minutes at 71 (J1209-056 to 058).
- **Extra reads at 44 ms show no press later.** About 1 press in 4 at 44 ms (58 of 227) was read under 12 ms after
  the read before. 23 were an extra read in the refresh: each shown within 1.2 ms of the refresh the next regular read
  gives, so on the same picture (their reading -> retrace 47-50 ms only because the read came early). 35 were the
  regular read after an extra one, shown at 38.9-40.4 ms. At 38 ms, 5 of 102. Where the extra reads come from is not
  looked into; `analyze.py` counts them as `short_gap` and leaves them out of its delay levels.
- **The release (1.8.3) against the candidate, as an arm of the same jobs** (branch `rel-measure`: v1.8.3 with the
  test harness only, the clock's presses ported; J1209-063 to 065, rules in the farm's calib folder):
  - clean, 38 ms: alike. 40.4 ms, every press at 3 refreshes, none lost or late, 0 frames shown twice, on both;
  - 83 ms: the same delay on both, a refresh behind (57.1 ms), none lost or late on either. So the refresh more at 83
    ms predates the candidate. The screen: the release 43 frames shown twice and 39 skipped in 8.5 minutes of play
    (one run 7.5 a minute), the candidate 5 and 3 in 9.5;
  - under holds of 200-400 ms every 2 s: the release, playing its games to their end, never played 13 of 105 presses
    (each read, then dropped), the candidate 2 of 58 before both its runs stopped on the pad-ring bug. The players'
    "jump wouldn't register" reproduces in kind on what they run, in a cell far harsher than they reported.
    Whether Slippi Dolphin drops presses under the same holds is not measured.
- **The candidate stops under those holds.** 20261209-134136-L3 ended at play frame 191 on "PAD SENT AHEAD IS
  WRONG": `exact-catchup` does not have 8603ebe's pad-ring fix (on `cand-all`). A spike cell on this branch needs it.

### Four Wiis at once: is it still one instrument? (2026-12-09)

Four Wiis on one PC, each a lane of its own (TESTING.md, "Several Wiis at once"), so that up to four runs play at
once. Before any comparison was trusted, the setup was measured against itself. The cell, unless said otherwise:
9cc1135 (the drift-late branch, its hold off), 6 games at 38,5 (85 ms), seed 58, `--repeat-round 4`, the
relay's `--suggest B`, the four marker flags. Every rule below was written down before its runs.

- **Four at once measures the same as one alone.** The same day, each Wii played the cell 3 times with all four
  playing and once with the other three idle. The PC's rollbacks a minute came out 7 higher loaded, averaged over the
  four Wiis (the largest on one Wii 26, against a same-Wii spread of up to 46 between runs); the Wii's rollbacks a
  minute 3 higher (largest 16). No frame shown again or skipped in play in 72 loaded games, no Dolphin halt in play,
  Dolphin's speed never under 99.5%. The one-frame waits for the opponent's inputs came as often alone (2 runs in 12:
  that day's 4 and 8 from the day before) as loaded (2 in 12). Not resolved: the count in the first 300 frames (countdown included) was 2.3 a run higher
  loaded on 3 Wiis of 4. Keep a comparison of the start of play under one load (all its arms in one job).
- **The capture card under load.** Wii 1 captured a 6-game run while two other Wiis played: those two played 6 of 6
  games, 0 in play, their PC rollbacks a minute within 5 of each other. The card agreed with the Wii's own count
  except for one pair of pictures (a step of 1 then 5, no frame missing between them), not attributed: the same cell's
  capture alone was deleted unread, and the past decodes can't be traced to their builds. A second capture's decode
  ran while another Wii played: that run 4 of 4 MATCH, 0 in play, no Dolphin halt; that card 0 unexplained steps.
- **The noise floor of a 4-seed comparison with its arms side by side.** One build under two names, 4 seeds, each
  name on each Wii once: the names differed by 17 PC rollbacks a minute (0.8%), 13 of the Wii's (1.4%), 33 of the
  Wii's frames run again a minute, 19 of its 2+ deep rollbacks a minute (13%), 1.4 in the first 300 frames' count.
  So a difference smaller than about twice that is not a lead, and a lead is checked with its arms on the same Wii
  before it decides anything.
- **Wiis differ, but not steadily.** Played one after another on 12-08 (the order 1 2 3 4 4 3 2 1), the Wiis looked
  like fixed offsets: 1996-1998 PC rollbacks a minute on the first, 2035-2053 on the fourth. On 12-09 the fourth was
  among the lowest. Never compare runs from different Wiis or days; compare arms that played alike in one window.
- **The four Wiis count stutter alike.** Every cell above had 0 in play, so a cell with a known count: lag spikes
  at 1 delay frame (15,3, the relay's `--spikes 150,10`, seed 60, 2 games), one run on each Wii. Frames shown again or
  skipped in play 18, 18, 15 and 13, all MATCH; read per spike of the relay (the spikes are not the same from run to
  run), 0.56, 0.62, 0.50 and 0.33. The fourth Wii's second run: 15, 0.50. Its first run had 40 spikes against 29 to 32;
  whether the extra ones came while its slow card loaded is not measured.
- **A build's own episode, not the load's.** On the candidate f00a5b9, seed 52 at 38,5, game 1 had an episode at
  frames about 630 and 665 in 2 runs of 3, one of them with the other Wiis idle (runs 20261209-091228, -095704,
  -100115; the last also 2461-2487). It came up in the first two-Wii run and looked like the load's until the Wii
  played alone.
- **What broke on the way** (fixed in the harness or the queue, worth knowing for any parallel harness):
  - A lane's clean-up knew its processes by its checkout's path anywhere in their command line, but every lane's run
    folders were in one checkout's `build/`, so lane 1 ended the other lanes' helpers mid-game. Now only programs run
    from the lane's own `tools/` are its.
  - A folder lock released with `rmtree(..., ignore_errors=True)` fails silently on Windows while another process has
    the owner file open; its waiters then sat until the lock aged out (60 s), and the lanes started a minute late.
    Six processes on such a lock: waits of 60 and 120 s. The release now retries until the folder is gone, and
    waiters read the owner file only once a lock is 2 s old. `mkdir` on a folder still being deleted fails with "access
    denied", not "exists".
  - A run stopped while its build was being sent leaves the Wii in the game, waiting for a matchmaking server that is
    gone ("failed to connect to mm server"). The test build's exit (UDP, `SLPWII EXIT`) brings it home in about 10 s.

### Catch-up proven on lost refreshes, REAL 0 in 60 games, a desync, and what the heavy frames are (2026-11-24/25)

Builds on `exact-catchup`. Their only difference from 072da72 is marker-build diagnostics; the release's codes
are byte for byte the same.
- **X** = ae94c25: `rb ev` in the game's own count, and the wait histogram `rb wg`/`rb wm`/`pk`.
- **Y** = cc9f812: adds `rb ph`/`rb pt`, the heavy frames' place in the refresh.
- **Z** = d640fd9: adds `rb pa`, every frame's place.

Batches b98, b99, b100 (`build/night/` in the runner), all through `wii_run.sh`. Its first real Wii batch ran
11 jobs cleanly.

**The catch-up fix makes up exactly what is lost** (`--rollback 4` on the LAN; b98, runs 20261124-220317 X and
-221153 bbf09ed):

| | X | bbf09ed |
|---|---|---|
| Refreshes lost, per game | 522, 1202, 139, 218, 1060, 192 | (not counted) |
| Made up | the same, every game | |
| Desyncs | 0 | 0 |
| Dolphin's halts at the limit, in play (all), from each run's report.md | 4 (37) | 5 (55) |
| PC rollbacks a minute | 68 | 98 |

The Wii stutters there by design: the opponent is shown 4 frames late.

**The input delay is unchanged** (run 20261124-223126, 1 delay frame, 15,3): median 40.4 ms (40.3 to 40.4), 252
of 252 presses 3 refreshes, 0 frames shown twice or skipped.

**100 ms is no worse.** b98's first look (depth 1.28 against b91's 1.13) was not like for like. `--shift 0`
plays a ditto every game, and b91 ran the default shift 12. `--seed` changes the bots' inputs, not the
characters. Like for like on the same night (b99, seed 13, shift 12):

| | PC rollbacks a minute | Depth | Desyncs |
|---|---|---|---|
| Y | 1959 | 1.22 | 0 |
| b91's 1888dc5 | 1966 | 1.32 | 0 |

**REAL, the Wii's count of frames shown again or skipped in play: 0 in 60 games at 70 and 85 ms, on the marker
builds** (the control below: 072da72 still has episodes on the same night).

| Ping, seed | Runs | REAL | PC rollbacks a minute (b95 on 072da72) |
|---|---|---|---|
| 70 ms, s12 | 20261124-223701, 20261125-000123 | 0, 0 | 625, 624 (647) |
| 70 ms, s22 | 20261124-224601, 20261124-235049 | 12*, 0 | 1026*, 752 (684) |
| 70 ms, s31 | 20261124-225658, 20261125-003223 | 0, 0 | 865, 708 |
| 85 ms, s21 | 20261124-230833, 20261125-000945, 20261125-004046 | 0, 0, 0 | 2042, 2028, 2075 (2072) |
| 85 ms, s11 | 20261125-002230 | 0 | 2029 (1974) |

Games at the console's timing to their end (`step0`): 6 of 6 in every run but 20261125-004046 (85 ms, s21),
4 of 6 there; the same seed was 6 of 6 in b98 and b99, and 1.8.1's was 0 of 6 (the table below).

\* One hitch on the PC. Game 3 of -224601 had one frame up for 8 refreshes at frame 806, then 6 stalls at the
rollback limit. The relay's `relay-passes.txt` shows the PC player's pads stopping for 218 ms before frame 800
while the Wii's came every frame. Dolphin logged no halt there (its 49 are all in loading). It is a lag spike from
the opponent's side, not the Wii.

**The control: the zero belongs to the marker builds with the new counters, not yet to the candidate.** b95 had
2 episodes in 24 games on 072da72, and zero in 60 since would be about a 1-in-200 chance at that rate. b101 ran
072da72 against Z interleaved on the same night (70 ms, seeds 12, 22, 31, run95's flags):

| Seed | 072da72 run | REAL | PC rb/min | Z run | REAL | PC rb/min |
|---|---|---|---|---|---|---|
| 12 | 20261125-005717 | 2 (game 1) | 556 | 20261125-010727 | 0 | 462 |
| 22 | 20261125-011630 | 0 | 639 | 20261125-012732 | 0 | 758 |
| 31 | 20261125-013745 | 2 (game 4) | 791 | 20261125-014808 | 0 | 974 |

- 072da72's two episodes are judged by `rb sh`'s in-play pair, not by its `rb ev`: 1 again and 1 skipped each,
  the last at engine frame 4634 of a 7542-frame game and 3458 of 4757. Both are well inside play. Each `rb ev`
  pair is "2/1" then "1/2" 3 frames later, the same shape as b95's.
- The PC sent steadily through both games. In every game of all four runs, the longest gap in the PC's sends
  in play (`relay-passes.txt`, "S A") is 19 to 21 ms. So neither is a hitch from the opponent's side.
- Every line Z adds to `rollback.c` is inside `RB_MARKER`, and `rb sh`'s counting is untouched. The added code
  does run in every frame of a marker build, in `count_frame` and `input_wait`: a few divisions and stores, and a
  different code layout.
- Pooled, 072da72 has 4 episodes in 42 games and the builds with the new counters (X, Y, Z) 0 in 78. All four
  episodes landing on 072da72 by chance is about 1.5%. One 18-game arm alone shows zero about 15% of the time at
  this rate.
- So either the counters' few µs or their layout hide the episodes, or something about the runs differs that
  isn't seen yet. **The release, built without any marker code, matches neither, and its rate in play is not
  measured.** REAL needs a marker build, so the release can only be judged on the capture card.
- **The capture card agrees** (the ruler without `--no-decode` at d837874, b98 to b101):
  - It sees 072da72's two episodes at the same frames as `rb sh`: 4632 and 4634 of game 1, and 3456 and 3458
    of game 4.
  - It sees game 3's PC hitch in -224601 (825, 830).
  - Every other odd step it finds in play on X, Y or Z falls in a game's last 6 frames, or just past the end
    of the desynced game (2414 of 2383). These are -224601 games 2 and 4, -004046 game 5 and -012732 game 6:
    game ends, not stutter.
  - So on the card too, the builds with the counters show 0 in 78 games and 072da72 shows 2 in 18.
- So the episodes' mechanism (below) is still there; this is not a fix.

**A floor on the wait's cap does not remove the episodes (b102, 2026-11-25, branch `wait-cap`).** The cap through
the retrace assumes the next frame takes the recent peak, which decays to about 4 ms; F counts it at no less than
7.5 ms. P is the same code with a floor of 64 µs that never binds (the builds differ in 2 bytes); both also log
where each pass starts in the refresh. 072da72, P and F interleaved at 70 ms on seeds 12, 22, 31, 41 and 51, 30
games an arm:

| Arm | Runs (seed 12 first) | Episodes in play | Desyncs | PC rb/min, by seed |
|---|---|---|---|---|
| 072da72 | 20261125-060207, -063148, -070229, -072856, -080023 | 1 (s12 game 1, 3518 of 5088) | 0 | 624 1039 699 728 641 |
| P | 20261125-061141, -064239, -071131, -073819, -081050 | 1 (s51 game 4, 4746 of 5562) | 1 (s31 game 5) | 633 619 667 883 735 |
| F | 20261125-062135, -065245, -071904, -075021, -082045 | 1 (s41 game 2, 302 of 2681) | 1 (s12 game 2) | 648 686 701 683 538 |

- `rb sh` also shows a 2/1 or 1/2 at 1507 in P's s31 game 5 and at 5875 in F's s12 game 2. Both are the last
  frames of a game that a desync ended ("No contest"). They are not counted as episodes.
- One in 30 an arm: F is no better than the placebo, and 30 games an arm could not separate them at this rate.
  The floor is not taken. F's input delay run (20261125-083159) was not scored.
- **Two kinds of episode,** from `rb ev`. In its words, a pass starts at the pad's read, after the wait
  (`pass_start` is reset at the read), and its time runs to the frame's end.
  - P's episode: three passes read 1.2 ms after the retrace with 4.6 ms of work and waits of 3.7, 3.7 and
    0.1 ms. Then a pass waited 7.8 ms, was read 14.6 ms into the refresh, ran 4.6 ms, and was shown twice.
    This is the wait kind the floor was aimed at.
  - F's episode: a pass with a one-frame rollback (2 loops) read 1.9 ms after the retrace ran 15.6 ms with no
    wait before it, then was shown twice. It is two heavy frames in one refresh, and no wait cap touches it.
  - Which kind dominates, and where the true deadline lies for a pass read late in a refresh, is not settled.
    The next run needs counters of near misses by kind, not more episode counts.
- **Desyncs: 2 in 60 games on P and F, 0 in 30 on 072da72.** In both, `tools/desync_compare.py` finds the same
  setup, seed and opponent's inputs (12 of 12), so the Wii's game went another way by itself. Each ended its
  game 12 frames on, as the two earlier ones did (frames 2804 and 2374; 2 in about 2,270 games before).
  - P's diff from 072da72 touches only the cap and the marker's scratch words, not game memory.
  - The Wii's own pad changed 2 to 4 frames before the first differing checksum (the replay's Wii port:
    1493 for 1497, and 5861 for 5863).
  - No early renewal is logged near either. What starts it is not known.
  - b103 runs 072da72 against P on 5 more seeds to see whether the rate follows P's build.

**b103: the desyncs are not P's, and they come with early rollback** (2026-11-25, 70 ms, seeds 61, 71, 81, 91,
101, interleaved, 30 games an arm). P (72f337a): runs 20261125-084219, -090034, -091908, -094023, -100027; 0
episodes, 0 desyncs; PC 627 693 467 759 599. 072da72: -085134, -091045, -092911, -095033, -100839; 1 episode
(s91 game 4, 3682 of 8657), 1 desync (s71 game 4, frame 359, the game ended at 371); PC 713 684 803 739 717.
- 072da72's desync has the same setup and opponent's inputs as the replay, as the others. So it is not P's code.
- 072da72's episode is the wait kind (its `rb ev`, 072da72's words): passes of 4.1 and 6.1 ms after waits of
  7.9 and 7.7 ms, then a pass of 9.9 ms with no wait, shown twice.
- Pooled over b102 and b103 at 70 ms: episodes 2 in 60 games on 072da72, 1 in 60 on P, 1 in 30 on F; desyncs
  1 in 60, 2 in 90.
- **Every in-play desync since 20 November is in a run with early renewals.** Counting every run's "game
  checksums" lines from 20 to 25 November: runs with early renewals 6 desyncs in 951 games (all after early
  rollback went on by default, 19bde49, 23 November 05:37); runs without 0 in 1,826. At 70 ms: 0 in about 810
  games on 20 to 22 November, 4 in 371 since 24 November. Early rollback is the suspect; the mechanism is not
  found. The polls around the 359 desync are evenly spaced, and no 0xE0 is logged near any of the three.
- `--kernel rollback_early=0` turns it off in a test, but at about 1 in 100 games an A/B by count needs
  hundreds of games an arm. b104 instead soaks P at 70 ms with the Wii's replay mirrored, to compare both
  sides' replays of a desynced game (`tools/slp_compare.py`).
- **b104** (P at 70 ms, the Wii's replay mirrored, seeds 111, 121, 15, 25, 35; runs 20261125-102448, -103545,
  -104627, -105652, -110746; PC 997 858 805 721 958): 0 desyncs, every game's two replays the same, in 30 games.
  REAL 5 on seed 25 is not the Wii's: 9 frames again and 9 skipped at 4301 follow a 102 ms gap in the PC's own
  sends before frame 4293 (`relay-passes.txt`; 7-loop passes in its `rb ev`), and the other pair is at 2232 of a
  2234-frame game. So 0 episodes. Seeds over 125 fail: `--seed` S gives the bots 2S+1 and 2S+2, one byte each
  (116 and 117 give the reserved menu seeds 0xEA to 0xEC). b105 continues the soak on 24 more seeds.
- **b105** (P at 70 ms, mirrored, seeds 42-47, 52-57, 62-67, 72-77; runs 20261125-111944 to -150249, 144
  games; PC 644 to 1047 rb/min): **2 desyncs, 5 episodes in 4 games.**
  - Episodes (the in-play pair well inside the game): s64 game 2 (2751 of 2990), s66 game 4 (4589 of 5392),
    s72 game 3 (3914 of 4411), s73 game 4 twice (game frame 1928, and a second `rb ev` pair at engine frame
    5366; the game ran 6900). None follows a gap in the PC's sends. Not counted: pairs in a game's last frames
    (s44 games 2 and 3, s65 game 3, s66 game 3, s75 game 4). So about 1 game in 36, as before.
  - Their `rb ev` "2/1" lines, the four passes oldest first (loops, where the pad was read in the refresh,
    work after the read, the wait before it; ms):

    | Run, frame | Pass 1 | Pass 2 | Pass 3 | Pass 4 (newest) |
    |---|---|---|---|---|
    | s64 3591 | 1L 1.8 4.8 w7.3 | 1L 4.5 4.8 | 1L 11.8 6.6 | 2L 11.1 7.1 w7.2 |
    | s66 6488 | 1L 1.8 5.7 w8.0 | 1L 5.0 4.7 | 1L 12.0 6.4 w7.9 | 2L 4.0 11.5 |
    | s72 4827 | 1L 1.3 2.6 w8.2 | 1L 5.4 2.5 w4.7 | 1L 1.3 2.6 w5.4 | 1L 2.6 2.5 w9.8 |
    | s73 2850 | 2L 11.1 5.5 | 1L 11.1 5.5 | 2L 11.3 5.5 w8.2 | 2L 4.9 10.5 |
    | s73 5366 | 1L 1.3 4.1 w5.2 | 1L 2.2 4.0 w5.3 | 1L 2.2 5.7 w4.1 | 1L 1.5 14.0 |

    - Three fit the kinds above: a pass read 11 to 12 ms into the refresh after a 7 to 8 ms wait, ending
      past the next retrace (s64, s66, s73 2850), with a 2-loop pass beside it.
    - Two do not. In s72 no pass ends near a retrace: every pass is 1 loop of 2.5 ms, after waits up to
      9.8 ms. In s73 5366 the newest pass is 1 loop of 14.0 ms with no wait, read 1.5 ms in, ending 15.5 ms
      in: before the retrace by the field's length.
    - So which pass in these four is the one shown twice, and the true deadline for a pass, are not pinned.
      The "1/2" line 3 frames on always has a pass ending at the retrace (busy to 16.6 or 16.7 ms), which is
      the hold to the retrace, and the same shape is in the game-end pairs: it is not a cause.
  - **The first five desyncs since early rollback went on are one event: a shield SDI in hitlag** (b110's
    sixth is not: an Ice Climbers' Nana, below) (both b105
    desyncs with both replays, and the three earlier ones from Dolphin's replay alone).
    - s44 game 2 (Peach dittos, Final Destination, replay frame 1248) and s65 game 3 (Game & Watch dittos,
      Dreamland, 513). The Wii plays port 2 (`exi: the game ... ports` marks it), so P1 is the PC's player.
    - Every pre-frame field of both ports is the same in both replays (`slp_compare`'s inputs: stick, c-stick,
      trigger, buttons, physical L and R, raw stick), from 10 frames before to the split. The only first
      difference is P1's post-frame x.
    - At the split, P1 has just been hit on the shield (action 0xB5, shield 60 to 50.1 and 57.5 to 55.1,
      hitlag 7 and 4), and its stick goes from neutral to full in the frame of the hit (to -1, 0 and to
      -0.7, -0.7). On Dolphin, x then jumps 3.96 and 2.77 in a frame of hitlag, with no change in speed:
      the shield's SDI. On the Wii one of those SDI steps is missing: none of one in s44, one of two in s65.
    - The earlier three, from Dolphin's replay at the frame of the first differing checksum less 123: b102 P
      s31 game 5 (P1 shielding, x -3.96 then -3.81 in hitlag), b102 F s12 game 2 (P2, **the Wii's own
      player**, -3.96 in hitlag), b103 072da72 s71 game 4 (P1, -3.96). Each time the stick goes from neutral
      or the other side to full in the frame of the hit or the next (s31: 0 at the hit, -1 the frame after).
    - So a frame of shield SDI simulates another way on the Wii, with the same inputs, and only with early
      rollback on (0 desyncs in 1,826 games without it). SDI is decided by how recently the stick moved, so
      the suspect is the stick's history at a load or an early renewal: state saved in an early renewal's
      frame on one side of the pad's renewal and in an ordinary frame on the other. Not measured yet.
    - Early rollback is not in 1.8.1 (19bde49 is not in `main`), so players don't get this. It does hold
      up the candidate: the acceptance table needs 0 desyncs.
  - **A re-run from the engine's load loses the SDI, with the same inputs** (the Wii's replay keeps every
    copy of a frame a rollback ran again, oldest first; `slp_compare` keeps only the last).
    - s65 game 3, frame 513: run live with P1's stick at (-0.7, -0.7), x goes from -59.50 to -62.27, Dolphin's
      value (an SDI step). Then 513 is run again after a load, with the same stick and the same pre-frame
      state: x stays -59.50. That copy is the one kept, and the game is out of step from there.
    - s44 game 2, frame 1248: run live with the predicted stick (-0.9875), x -0.85 to -4.81, Dolphin's value.
      Run again with the real stick (-1.0, also a full smash): no step.
    - In both, the frame before was itself a re-run inside a rollback (512 and 1247, where the stick
      went from neutral to the smash). So the state captured after that re-run, and loaded for the next
      frame, seems to lack something the re-run wrote that SDI reads (the stick's smash timer is the
      likely one). Not yet measured where.
    - Across the 29 mirrored runs of b104 and b105 (about 30,000 re-runs of a frame from the same start
      with the same inputs on the Wii, 24,000 on Dolphin), 513 is the only one that moves a fighter by more
      than 0.5. Smaller differences (air speeds of about 0.01) and character-specific action states (0x163
      to 0x174, on each side's own player) are on Dolphin's side as well: an input detail the replay's
      pre-frame record leaves out, not this. Scratch scanner: `rerun2.py` in the session's scratchpad.
    - Next: a verify build (`--rollback-verify --rollback-verify-all`: every load checked against its
      capture, and pages changed without the engine seeing a write) with the `--shieldy` bot, to name the
      address.
  - Items only in one replay ("N events only in the Wii's/Dolphin's replay", item spawns) are in 20 of the
    29 b104 and b105 runs, on both sides, in games whose state matches throughout. Not a desync.

**b106: where the late frame loses its refresh, and the shield bot** (2026-11-25, branch `late-pass`, L =
b7b7a69, 70 ms, mirrored, 2 delay frames, capture card):
- **18 runs, 108 games** (seeds 81 to 89 and 91 to 99, runs 20261125-163329 to 20261125-191712): 0 desyncs,
  5 episodes in 5 games (REAL 2 each: s89 game 1, s91 game 4, s98 game 2, s99 games 4 and 6), each a frame
  shown twice and a few frames later one skipped, all well inside the games. About 1 game in 22, as before.
- **The late frame's own pass is ordinary** (`rb ev`, decoded with `tools/sweep/rb_ev.py`):

  | Episode | Late frame's pass: start, work, end (ms into the refresh) | Pass before: wait |
  |---|---|---|
  | s89 g1, frame 3189 | 5.2, 6.7, 12.0 | 8.3 |
  | s91 g4, frame 2744 | 6.1, 4.9, 11.0 | 9.1 |
  | s98 g2, frame 2302 | 3.2, 12.0 (3 loops), 15.2 | 7.6 |
  | s99 g4, frame 3864 | 4.0, 10.7, 14.7 | 7.0 |
  | s99 g6, frame 1859 | 4.1, 3.4, 7.5 | 7.4 |

  The passes of 14 to 21 ms that `rb ev` shows come after the repeat and end on the retrace (16.6, 16.7 or
  33.3 ms): holds, as in b99/b100. Every game has about 10 one-loop passes over a refresh (`rb p`), in the
  103 games without an episode too, so a long pass is not the episode's mark. The longest input wait in
  each window (7.0 to 9.1 ms, against about 5) is the late frame's own: `rb ev` prints a pass's record when
  the next pass starts, and with the early poll the next frame's input wait comes before that start, so
  the wait on a row is the next row's frame's (corrected after b110). The late frame then started 3 to 6
  ms in: the known mechanism (below) still fits.
- **The time is lost after the pass's end.** The late frame's drawn (`HSD_VIDrawDoneXFB`, the event's line)
  came at lines 286, 1, 14, 266 and 263, just after a retrace, while its game work had ended 1.5 to 9 ms
  before the retrace. Nothing in `rb ev` covers the time from a pass's end to its frame's drawn. b110
  (L = 7034eae) adds `rb ef`: the last 4 frames' copy (`HSD_VICopyXFBAsync`) and drawn against the retrace.
- Three of the ten events don't reconcile: the running pass's start plus time so far is 5.4, 9.5 and 8.5 ms,
  but the line is 1 or 263. Those lines may be read inside the retrace's handler, before `last_retrace_tb`
  moves. `rb ef` stamps the time itself.
- **The `--shieldy` bot makes too few SDI steps:** 11 in 3 games (b107's check, run 20261125-192611; the
  A/B did not run). Its shield hitlag runs last 3 or 4 frames (jabs), and the shielding bot's stick lands on
  the 4th hitlag frame or later: its reaction plus 2 delay frames. 84c1eef makes the attacker forward-smash
  (about 8 frames of hitlag): b109.
- **b109, the shield-SDI A/B: 0 desyncs either way** (L = 84c1eef, `--shieldy`, 70 ms, mirrored; check run
  20261125-195729 had 44 SDI steps in 3 games). Seeds 42 to 44, early rollback on (`_er1`: runs
  20261125-200342, -202408, -204426) against `--kernel rollback_early=0` (`_er0`: -201355, -203423,
  -205439), 4 games a run, 24 games: all MATCH.
  - `_er1`: 1,045 shield hitlag frames, 254 SDI steps; `_er0`: 845 and 212. One game of 24 had no shield
    at all (s43 `_er1` game 3), so the bot still varies with the matchup.
  - What the field desyncs had is narrower: an SDI frame **run again inside a rollback**, after a re-run
    frame where the stick moved. Only 35 of the 254 `_er1` SDI steps were in a re-run frame (26 of 212 for
    `_er0`), and no same-start re-run ended differently (`rerun2.py`, 14 same-start re-runs in `_er1`). So
    this is 35 tries of the trigger, not 254: too few to clear early rollback. b110's desync (below) is
    the same kind of fault in another mechanic, so a sharper SDI bot is not the next step; the verify build
    with `--shieldy` (b111) is.
- **b111, the verify build with that bot: clean** (L = 84c1eef, `--verify-all`, seeds 42 to 44 twice, runs
  20261125-235834 to 20261126-004649, 24 games): all MATCH, no `rb VERIFY`, no `rb unmarked`: every load
  gave back what its capture held. 371 SDI steps, but only 23 in a frame re-run inside a rollback, none lost.
  Weak for the trigger; it does say that the loads are exact in these games. If the fault is a capture taken
  a step late, or state outside what is captured, verify cannot see it.

**b110: each late frame's copy and drawn** (2026-11-25, L = 7034eae, `rb ef`; 18 runs, 108 games, 70 ms,
mirrored, runs 20261125-210434 to -234737). Decoded with `tools/sweep/rb_ev.py` (79b3c85 fixes its unit:
`rb ef` counts 244 timebase ticks, about 4 us).
- **8 episodes in 7 games** (REAL 2 each but s98 g1, 3): s89 g1, s98 g1 and s99 g1 (Ice Climbers dittos),
  s99 g4 and s93 g4 (Luigi), s91 g5 (Samus), s82 g2 (Peach, two). s96 g1's pair at frame 723 is the
  harness stopping a desynced game (a 65 ms pass), not an episode. Ice Climbers' game has 3 of the 8.
- **In every one the late frame was drawn just after the retrace** (0.1 to 3.6 ms), so the question is
  what put the copy late. Two kinds, 4 each:
  - **Waited through the retrace, then not enough room** (s89 g1, s99 g1, s99 g4, s93 g4). A 1-loop
    pass of ordinary work whose input wait (6.9, 7.2, 8.4, 7.4 ms) ran through the retrace and ended 4.4
    to 5.2 ms past it. Copy then at 9.8 to 15.4 ms into the refresh, and the GPU's copy to drawn of 9.5,
    5.7, 5.9 and 1.7 ms took the drawn past the next retrace. The wait's budget (`input_wait`, the
    `through` branch) leaves the game's peak 1-loop pass + `POLL_RENDER_TO_SCREEN` 3.5 ms + `POLL_SPARE`
    0.5 + `INPUT_WAIT_MARGIN_US` 3.5. In s89 the GPU alone took 9.5 ms (8.7 to 8.9 for the 3 frames
    before: two Ice Climbers a side); in s99 the GPU took 5.7 and 5.9 and the work 2.4 ms over the
    usual; in s93 the work was 10.7 ms with a 1.7 ms GPU. So the budget's fixed 3.5 ms for the GPU is too
    little in a heavy game, and its margin too little for a heavy frame. Whether the input came or the
    budget ran out in those waits is not in this build (`TR(8)` is only in the trace buffer).
  - **Back-to-back 3-loop passes** (s91 g5, s98 g1 twice, s82 g2 twice): 18 to 21 ms each, no wait, the
    copy at or after the retrace (1.7 ms before it to 10.7 after). The 4 passes `rb ev` keeps don't show
    what started the run; the cause is not named yet. s91 and s98 come within the game's first 600 frames.
- **Next for the waited kind:** a measured copy-to-drawn peak in the budget, in place of the 3.5 ms. A
  shorter wait means more predicted frames, so its A/B has to show REAL, the Wii's rollbacks and the PC's
  rollbacks a minute together.
- **A sixth desync, not a shield SDI** (s96 g1, Ice Climbers dittos on Battlefield, frame 575): P2's Nana
  goes to 0xF4 (Pass: through the platform, from the shield) on the Wii, stays 0xB2 on Dolphin. Dolphin's Nana
  passes too, a frame later: at 576, from where the Wii's was at 575 (12.42, 53.80 against 12.41, 53.80). So the
  re-run is one tick ahead in something of Nana's, as a lost SDI step can be a stick timer one tick past its
  window. The Wii ran 575 twice: live with P1's
  stick predicted (0.7, -0.7), Nana 0xB2 as on Dolphin; then after a load with P1's real input, the same
  pre-frame as Dolphin's for every port and the same random seed (0682357c), and Nana 0xF4. 574 was run
  once. So a re-run from a load with the right inputs comes out another way, as with the shield SDI, but
  in Nana's own decisions: input-stage state that the live run moved on and the load does not put back,
  or a capture taken after that step (which the verify build cannot see). The random seed is not it. Whether this load was an
  early rollback is not in the log.
  - **Likely the same fault as the shield SDI (2026-11-27, from UCF's code, not measured).** A Pass from the
    shield is shield drop, and UCF 0.84's "Shield Drop Extended" (C2 at 8009A0B8) reads UCF's pad ring: it
    finds the ring from the branch at 8006B460, then reads byte 9 of the port's 12-byte entry (Nana plays her
    port's). The pad buffer's code rewrites that byte on every push (its `stb r10,9(r29)`). A Wii re-run that
    pushes again leaves it a push ahead: the "one tick ahead" seen here. The ring fix (3d3e57b) rewinds it.
    b123's `rb fu` measures the ring at every load.

**b112: the GPU's measured time in the wait's cap, A/B** (2026-11-26, G = 702ab82 on branch `gpu-budget`
against C = 8dc92b8; the marker build, 18 seeds as in b110, interleaved, 108 games an arm, 70 ms, runs
20261126-005555 to -064042, `build/night/b112.txt`). G replaces the fixed 3.5 ms for the GPU in
`input_wait`'s `through` branch with a measured peak from a frame's end to its drawn (floor 3.5 ms, falling
about 1 ms a second).
- **Not taken: no effect that can be told from noise.**
  - REAL 22 (11 episodes in 9 games) against 36 (18 in 14). The waits that ran through the retrace
    (below) had a GPU part of 1.3 to 3.8 ms, under G's 3.5 ms floor or near it, so G's cap was C's there too.
  - G's peak (`rb vl`'s 10th number) was under its floor in most games. Medians by game were 1.5 to 2.6 ms,
    highs 2.8 to 5.8 ms.
  - Near misses (`rb vl` bins 3, 7 and 8) were 3,127 against 3,382. That is inside the A/A spread
    (b106/b110: 2,763 against 3,280). Ice Climbers dittos fell 1,154 to 757 and Luigi rose 883 to 1,099.
  - PC rollbacks were 14,124 in 126.7 min (111/min) against 13,989 in 133.3 min (105/min). Step 0 was 6/6
    in every run but C's s91 (4/6). No desyncs.
- **What the 29 episodes are** (`tools/sweep/rb_ev.py` on each). A late frame's own wait is the one printed
  on the row above it (the column is one row off). A wait longer than the pass's read time began before
  the retrace and ran through it.
  - **Waited through the retrace, 13** (G 5, C 8). Waits of 6.1 to 9.5 ms ended 0.6 to 5.6 ms past the
    retrace. Then the pass ran out of room before the next retrace: 8 passes of 1 loop with 8.8 to 11.3 ms
    of work, and 5 of 2 loops with 10.7 to 14.6 ms. The GPU took 1.3 to 3.8 ms, and the frame was drawn 0.1
    to 1.6 ms past the retrace. This is b110's waited kind, but here the work ran over, not the GPU. The cap
    counts the recent peak of 1-loop passes, decayed to about 4 ms, and no 2-loop pass at all.
    - Had each wait stopped at no more than 1.7 ms past the retrace (b102's F: the pass counted at no less
      than 7.5 ms), the work and GPU as measured would have fitted for 11 of the 13. The other two,
      s82 C 1717 and s97 G 445, need the read before 0.4 and 1.3 ms.
    - In the three read in full, the passes after the repeat end exactly on retraces with 9 to 15 ms of
      "GPU": holds, as in b106.
  - **A run of deep passes, 14** (G 6, C 8). These are 3- to 7-loop rollbacks of 18 to 37 ms each. They
    come back to back, so the frame shown is the running pass's or older. Their waits, where `rb ev` shows
    them, were 0. This is b110's "3-loop kind". Every one follows a gap in the PC's sends (the relay's
    `relay-passes.txt`, when each side's pad for a frame reaches it). Dolphin sent one frame 36 to 112 ms
    after the one before, where 16.7 is usual, 6 to 130 frames before the episode.
    - **3 (s86 G g1, 7-loop passes in frames 624 to 627) are a freeze of the test PC's relay.** The relay
      logged nothing at all for 96 ms, either side, then delivered everything at once. For the Wii that is a
      lag spike both ways.
    - **11 follow a stall of Dolphin's own** (7 stalls of 36 to 48 ms, with the relay passing the Wii's
      pads all through). Over b112's 216 games Dolphin stalled past 35 ms 14 times. The 7 stalls followed
      by an episode were 36 to 48 ms, and the 7 without were 35 to 41 ms. Dolphin's log has no line for
      them: they are not its rollback-limit halts.
    - After such a stall the Wii is 20 to 30 ms (1.3 to 1.8 frames) ahead of the PC, against about 0
      otherwise. It stays ahead for seconds: in s88 G g2 it fell from 25 to 12 ms over 190 frames, 0.07 ms
      a frame. All that time it predicts a frame more, so a changed input is a deeper rollback that does not
      fit in a refresh (mostly runs of 3-loop passes: see b113 below).
    - **That rate is Slippi Dolphin's own rule** (its `shouldAdvanceOnlineFrame` and
      `shouldSkipOnlineFrame`, in the runner's `build/night/src`):
      - after frame 120 neither side skips a frame for time sync;
      - the side behind speeds its emulation up by its offset over 3 frames times 1%, at most 1%: 0.5% at
        25 ms, about 0.08 ms a frame, as measured;
      - it advances a frame only past 26.7 ms behind, checked every 30 frames.
      So the side ahead stays ahead the same seconds against a PC. What a PC does in those seconds is not
      measured here.
    - The capture card's recording is not the cause. Over every `--net` run in November, Dolphin's gaps
      past 35 ms come 0.58 per 100,000 frames with `--capture` (51 in 2,213 games) and 1.77 without (170 in
      3,872). The runs without include higher pings, where Dolphin's rollback-limit halts count too. Whether
      the stalls are Dolphin's own or the test PC's is not known. Scratch scripts `stallscan.py` and
      `deep.py`, `ahead.py`, `hitch.py`, `hitchrate.py` and `whose.py`.
  - **Waited through the retrace, with the GPU over, 2, both C** (s83 g6 and s97 g6, Yoshi). The waits were
    7.6 and 6.9 ms, and the passes started 4.6 and 5.1 ms past the retrace with 3 to 4 ms of work. The GPU's
    part had grown over 3 frames (4.6 to 9.2 ms, 7.1 to 8.8 ms), so the copy came 8.5 to 9.2 ms before the
    retrace and the drawn on it. This is the kind G was for, b110's s89. Ended at 1.7 ms past the retrace,
    both would have fitted, so the floor covers 13 of the 15 waited episodes.
- **Next:** b102's F floor (7.5 ms) again, on 8dc92b8, against it on these seeds. 30 games an arm in b102 could
  not separate F, and its PC rollbacks were no higher. For the deep passes: the same count on the release
  (b113) and on runs without `--capture`. Then three ways round:
  - a 4-loop pass that fits in a refresh;
  - a deep rollback spread over two refreshes;
  - one frame held when the Wii sees the opponent stall.
  The last is a frame shown twice, so it is the maintainer's call.

**b113: the release on b112's seeds** (2026-11-26, 1.8.1 with the frame marker, `ruler-main` 64cfcee, 18 seeds
at 70 ms, 108 games, runs 20261126-065529 to -094125).
- **Against b112's C, the same seeds:**
  - PC rollbacks: 1,881 a minute against 784.
  - Games at the console's timing: 71 of 108 against 106.
  - Vi nudges: 1,253 against 106.
  - Slow polls in play: 18 against 24.
  - Desyncs: 0.
- **1.8.1 has no REAL.** It has no `rb sh` count and no `rb ev`, so its stutter is on the capture card only. The
  card's odd steps have to be decoded for both builds and compared with each other. One caveat in a marker build:
  the card counts a step after a vi nudge, and the kernel logs nudges only as a game's total. So only games with no
  nudge compare cleanly.
- **Dolphin's stalls past 35 ms:** 4 in 108 games (0.85 per 100,000 frames), all Dolphin's own (the relay never
  silent more than 15 ms). Against the candidate it was 14 in 216, not counting the relay freeze. About 6 would
  be expected at an equal rate, so the stalls are not shown to come from the candidate.
- **The normal offset differs** (the median over games of each game's median, Dolphin's send of a frame minus
  the Wii's, from frame 600):
  - 1.8.1: −4.1 ms, 10% to 90% of games −4.5 to −3.1; the Wii sends a frame 4 ms after the PC.
  - The candidate: 0.0 (C, −1.2 to 1.1) and −0.0 (G).

  After a stall both close at the same rate: on 1.8.1, 10 to 24 ms ahead in the first second, about 2 ms after
  300 to 600 frames. But the candidate starts 4 ms further ahead, so after the same stall it spends more frames
  where a changed input is a deep re-run. That 4 ms is plausibly part of why its PC rolls back half as often, so
  giving it back is a trade the bar rules out. Scratch `after.py` and `offset.py`.
- **b112's deep kind, read again** (`rb ev` on all 14):
  - 7 are runs of 3-loop passes, back to back with no wait. Their work is 15.4 to 18.2 ms each, against a
    refresh of 16.7, plus a read 10 to 12 ms into the field. Each ends later past the retrace than the one before,
    until a frame is shown twice (s91 C g0 3454 to 3458: ends 25.9, 27.6, 28.7, 30.4).
  - 4 are a single 4-loop pass of 19.7 to 21.8 ms of work.
  - 3 are 7-loop passes, after the relay freeze.

  In 2 of the 4-loop ones (s81 C g0 6264, s95 G g1 2147) the Wii was not ahead after the stall (−4.0 and
  −3.2 ms): the stall's own late inputs made the rollback deep. The offset doesn't decide those.
  - For a run of 3-loop passes to fit, the heaviest must be about 10% faster, to under 16.7 ms of work. That is
    beyond the store-skipping rounds above (a 2-frame pass 15.5 to 15.1 ms).

**b115b: 1.8.1 against the candidate on the capture card** (2026-11-26).
- **What was compared:** b113's 1.8.1 runs and b112's C (8dc92b8, the same 18 seeds at 70 ms).
  - Every odd step the card shows was counted per game, beside that game's vi nudges. The tool is `card_all.py`
    in the runner's `build/night`, decode_marker at 7a3588d with every event kept: the ruler's list stops at 12
    and drops those the engine recorded.
  - The card counts a step after a vi nudge in a marker build, and the kernel logs a game's nudges only as a
    total. So the clean comparison is the games with no nudge.

| | 1.8.1 | the candidate |
|---|---|---|
| Games with no nudge | 79 of 108 | 106 of 108 |
| Their odd steps in play (about 2 a late frame) | 25 | 34 |
| The 78 games with no nudge on both builds: odd steps, games with any | **25, 12** | **26, 12** |
| Games with a nudge: odd steps in play | 62 in 29 (with nudge artefacts) | 6 in 2 |

- **On the comparable games the candidate stutters as the release does, no more.** Its card count matches its own
  count: 40 odd steps in play against REAL 36 over the same 108 games. 1.8.1's 29 nudged games hold 62 more
  steps that can't be told from the nudges: its real count is at least the candidate's.
- **The stall kind is the release's too.** 3 of 1.8.1's 4 Dolphin stalls show on the card within 0 to 55 frames:
  - s91 g1, frame 2415: steps at 2414 to 2421;
  - s86 g1, frame 2944: steps at 2954 and 2959;
  - s93 g0, frame 1567: steps at 1574 to 1622.

  s95 g3 (frame 2096) shows none. Players of 1.8.1 get that stutter today.
- So "never more than the release" holds for stutter. Zero is met by neither build.

**b114: b102's wait floor again, A/B: fewer near misses, held** (2026-11-26, F = ba61d59 on branch `wait-floor`, the pass
counted at no less than 7.5 ms in the wait's cap through the retrace, against D = 8dc92b8. The same 18 seeds at
70 ms, interleaved, 108 games an arm, runs 20261126-095249 to -154023).

| | F | D |
|---|---|---|
| REAL | 16 | 26 |
| Dolphin's stalls past 35 ms (all its own: `whose.py`) | 2 | 5 |
| Episodes after a stall (deep passes, 6 to 130 frames on) | 2 (s82) | 9 (s82, s87, s96) |
| Waited through the retrace | 3 (s83, s88, s96) | 4 (s99, s98, s92, s95), and s98's GPU follow-on |
| Other | s95 a 2-loop pass read 12.7 ms in; s97 a 3-loop pass; s84 g1's game end | none |
| PC rollbacks a minute | 773 | 821 |
| Games at the console's timing | 106 | 107 |
| Desyncs | 1 (s84 g1, below) | 0 |

- **F's lower REAL is the stalls'.** Its s97 episode follows a stall of 31 ms, under the 35 ms cut, with the Wii
  22 ms ahead: a 3-loop chain. Its s95 episode followed no stall: a 1-loop pass of 13.4 ms, then a 2-loop pass of
  19.1, in ordinary play. Leaving out the stalls, the episodes are 4 on F (3 waited, s95) and 4 on D (and s98's
  GPU follow-on).
- **The floor binds** (`rb w`: waits, those that got the input, the mean wait, over all 216 games):
  - F made 190,846 waits, 81.5% of them getting the input, with a mean of 5,084 µs.
  - D made 222,101, 89.9% getting it, with a mean of 5,194 µs.
  - F's shorter caps miss more, so after 8 misses it tries less often (`INPUT_WAIT_MISSES`). The PC's rollbacks
    did not rise with it (773 against 821 a minute).
- **The prediction failed, and the reason is a column misread.** It was from b112: 7 or 8 episodes on D, 1 or 2
  on F, through the retrace.
  - D had 4 and F 3.
  - `rb ev`'s "read" is the pass's start: after the wait end come the 0xB0's trip and the rest of the poll,
    which `INPUT_WAIT_MARGIN_US` puts at 1 to 3 ms. F's starts at 4.0 and 4.2 ms fit a wait that ended at the
    floor's 1.7 ms, plus about 2.3.
  - b112's "ended at 1.7, 11 of 13 would have fitted" took "read" as the wait's end. Counted again with the
    pass starting no later than 4.0 ms and then its work and GPU as measured, 6 of b112's 13 fit.
  - The 7 that don't are 2-loop passes of 10.7 to 14.6 ms, plus two heavy 1-loop ones. A 2-loop pass that
    starts after the retrace and its poll does not fit, however soon the wait ends. Of b114's 7, F's s83 and
    s96 are of that kind, and F's s88 missed by about 0.1 ms.
  - So **the waited kind has two parts**:
    - a light pass that a tighter cap saves (6 of b112's 13; F takes those);
    - a rollback found by the input that the wait went through the retrace for, run after it. No cap fits that.
      The one way round is to leave such an input for the next frame: past the retrace, an input that would
      roll back (it differs from the prediction) is not taken in this poll, and early rollback takes it in the
      idle time after. Not built.
- **Near misses: a measured gain.** `rb vl`'s bins 3, 7 and 8 count the frames drawn late in the field.
  - F had 1,922 against D's 3,273 (−41%), fewer on 16 of 18 seeds (by a sign test, about 1 in 1,400 by chance).
  - Bins 3 and 7 both halved: 561 against 1,103, and 1,359 against 2,168.
  - The same commit as D, run as C in b112, had 3,382. Two A/A batches (b106/b110) differed by 16%.
  - So the floor moves frames away from the retrace, as the 6 light episodes say it should. At about 15
    episodes a batch, whether REAL falls can't be separated from noise.
- **The Wii's own rollbacks went up** (each run's `report.md`, "Its opponent's rollbacks"):
  - F 1,111 a minute against D's 986 (+13%), the same depth (1.023 frames).
  - Early renewals 164,820 against 140,997 (+17%).

  F's shorter waits get the input less often, so the Wii predicts more and rolls back more. Those rollbacks are on
  time (near misses fell), but early renewals are the suspect in the shield-SDI desync.
- **The verdict, against the bar:**
  - better: near misses only;
  - equal: REAL (the gap is the stalls'), PC rollbacks (773 against 821), the input delay check (b116), games at
    the console's timing (106 against 107);
  - worse: the Wii's rollbacks (+13%), early renewals (+17%), and **desyncs, 1 against 0**.

  F's 2 desyncs (b102 s12, b114 s84) in 138 games are both on the Wii's own player. C, D, G and W since b112
  have 0 in about 350.
  - That is not significant, but F does raise the early renewals that are this desync's suspect.
  - In s84 the Wii polled 2849, 2850 and 2851 within 18 ms, 4 to 6 frames before the hit (2855, replay 2732),
    so there was an early renewal near it. Whether its pad is the one played at the hit is not read.
  - **F is held:** not taken until the shield-SDI desync is fixed. (The A/B at 85 ms asked for here is b118,
    below: equal.)
- **b117, the `rb wt` counter** (`wait-count` 1fe7747, 4 runs, 24 games, runs 20261126-160706 to -163859; REAL 6,
  0 desyncs):
  - 38,305 passes followed a wait through the retrace, and 16,250 a wait that ended before it.
  - All the passes counted as ending past 16.7 ms are in the run's two games with episodes (s89 g2, s81 g1).
    They are the holds to the retrace after a run of 4-loop passes (`rb ev`: read 0.0, work 16.6), not late
    frames.
  - Leaving those out, **no pass after a wait through the retrace ended past 13.2 ms in 24 games**, and only 5
    were 2-loop.
  - So a waited input that brings a rollback too late is rare. Leaving such an input for the next frame is not
    worth building on this evidence.
  - The counter needs the holds left out (a pass ending exactly at the retrace) to be used again.
- **The desync (s84 g1, Ice Climbers dittos on Dreamland, replay frame 2732) is a shield SDI again.**
  - P2 is the Wii's own player. It is hit on the shield (0xB5) with its stick going from neutral to (−0.725,
    0.675) in the frame of the hit.
  - On Dolphin, x moves −2.77 in hitlag at 2732. On the Wii it does not, with the same pre-frame inputs for
    both ports in both replays (`slp_compare`) and the same opponent inputs (`desync_compare`, 8 of 8).
  - Every frame there has two copies in the Wii's replay (2727 to 2733): at this ping nearly every frame is run
    live and then again in a one-frame rollback. Both copies of 2731 to 2733 are the same, with no step in
    either. So unlike s65 it is not a re-run losing the step: the live run did not make it either.
  - b102's F desync (s12 g2) was also the Wii's own player. The other desyncs of this kind came on P,
    072da72 and the commits between. So F is not shown to cause it: 2 in 138 games on F, 0 in 324 on C, D
    and G since b112.
  - The suspect is still the stick's history at an early renewal: the Wii's own pad renewed after the game
    had seen it once.

**b118: F against D at 85 and 100 ms: close, because there is little to wait for** (2026-11-26, the same
F = ba61d59 and D = 8dc92b8 as b114, interleaved, b112's flags. 85 ms (`--net 38,5`) on seeds 11, 21, 31, 12, 22
and 32, 36 games an arm; 100 ms (`--net 45,5`) on seeds 13, 23 and 33, 18 games an arm. Runs 20261126-165359 to
-194352).

| | F 85 | D 85 | F 100 | D 100 |
|---|---|---|---|---|
| REAL | 12 | 8 | 10 | 2 |
| Of it after a Dolphin stall of 35 ms or more (`whose.py`, all Dolphin's own) | 12 (s31, s12, s32) | 6 (s31) | 6 (s33) | 2 (s23) |
| The rest: chains of 3-loop passes, no wait | 0 | 2 (s11 g2, Peach) | 4 (s13 g1, s23 g1, both Ice Climbers) | 0 |
| PC rollbacks a minute (mean of the runs) | 2,051 | 2,061 | 1,955 | 1,965 |
| The Wii's rollbacks a minute | 885 | 867 | 954 | 959 |
| Early renewals | 37,994 | 34,497 | 153 | 99 |
| Near misses (`rb vl` bins 3, 7, 8) | 57 | 61 | 24 | 40 |
| Waits / that got the input | 3,061 / 1,305 | 2,689 / 884 | 120 / 0 | 115 / 0 |
| Games at the console's timing | 35 of 36 | 32 of 36 | 0 of 18 | 0 of 18 |
| Desyncs | 0 | 0 | 0 | 0 |

- **b114's "85 ms is where F costs most" was wrong.** It came from b98's wait histogram. At 85 ms a run of 6
  games made 82 to 1,595 waits (F) and 113 to 936 (D), against about 1,770 and 2,060 a game at 70 ms (b114).
  They are not paired by seed (s11: 97 on F, 936 on D), and two or three runs an arm hold nearly all the waits
  that got the input. At 100 ms no wait got it. So the floor has little to cut there.
- **Small, and in b114's direction:**
  - the Wii's rollbacks are higher on F on 6 of 6 seeds at 85 ms (+2%) and 8 of 9 overall;
  - early renewals are +10% at 85 ms;
  - PC rollbacks are lower on F on 8 of 9 seeds, by about 0.5%.
  F's PC gain and the Wii's cost were measured where the waits are, at 70 ms: 773 against 821, 1,111 against
  986 (b114).
- **The REAL gap is the stalls' again.** F's runs had 5 of the 8 PC send gaps over 35 ms (`whose.py`; the
  relay's longest silence inside each was under 12 ms, so they are Dolphin's own). Its s31 episode follows a
  gap of exactly 35 ms (frame 1138, the Wii 18 ms ahead), the kind b114 saw on s97.
- **A kind with no wait and no stall: 3-loop chains.** The 3 episodes after no stall are runs of 2 to 4
  passes of 3 loops in a row, wait 0.0 (`rb_ev.py`):
  - 185632 (F s13 g1, Ice Climbers, 100 ms) frames 736 to 739, 17.7 to 19.0 ms each;
  - 191430 (F s23 g1, Ice Climbers, 100 ms) frames 3994 to 3996, 19.4 to 21.5 ms;
  - 170312 (D s11 g2, Peach, 85 ms) frames 409 and 410, 11.9 and 20.5 ms, starting 10.9 ms in.
  The Wii rolls back in about 27% of frames at 100 ms (7,301 in 27,300, nearly all 2 deep), and thousands of
  3-loop passes fit. Why these took 17 to 21 ms is not measured. F and D both have it. It is the next kind to
  read after the stalls.
- **F's verdict stands as held.** b118 shows the same small trade as b114 and nothing new. What blocks it is
  the shield-SDI desync (b114).
- **Against the bar:** the candidate (D) at 85 ms had REAL 8 in 36 games, 2 of it with no stall. The cell is 0
  at 85 ms and under, so it is not met.

**The shield-SDI desyncs read again from every copy of each frame** (2026-11-26, PC only: the replays of b105
s44 and s65 and b114 s84, both sides; scratch `sdiwin.py`, `sdirule.py`).
- **Melee's rule, from the decomp** (`Fighter_Spaghetti_8006AD10`, `ftCo_80093240`): a shield SDI step in hitlag
  needs the stick at 0.7 or more in x and the x timer (0x670) under its window. The timer is 0 in a frame the
  stick crosses the line, counts up while it stays, and is 254 at the shield hit and after each step. The
  stick's "last frame" is copied from a third slot (`lstick[2]`) when flag `x221D_b3` is clear.
- **The rule holds on Dolphin's ordinary steps:** over b109's 24 Dolphin replays it predicts all 462 steps
  with ±1 sticks (14 predicted that did not come, mostly a bot tapping every other frame).
- **The desync steps are not of that kind:** sticks of 0.7 to 0.725 (s65, s84), or held from the hit's frame
  (s44). And they follow one pattern across both sides:
  - s65 513 (P1, the PC's player): the Wii's first run of 513 followed its re-run of 512 in one pass and
    took the step, as Dolphin did. Its run of 513 after a load of 512's end did not, with Dolphin's inputs.
  - s44 1248: the same.
  - s84 2732 (P2, the Wii's own player, so the side Dolphin predicts): Dolphin re-ran 2731, ran 2732 in that
    pass and took the step, and took it again after its load. The Wii ran 2731 live: no step in any copy.
  - So the step comes when the frame the stick moved in is run in a rollback pass and the next one follows
    in it. It went missing on the Wii after a load, or after a live frame. What differs is state the
    replay does not record, kept or lost at a frame's boundary. Which state is not measured: `rb fs`
    (branch `load-log`) checks every load against the frame's start.
- **b119, `rb fs`'s check: loads and captures are exact for that state** (load-log 8bfeed8, run
  20261126-201806, 3 games, shield bot, 70 ms, 0 desyncs). Every load gave back its frame's newest start
  (994 of 994) and every capture matched its frame's start (6,657), in 32 words of each fighter and Nana:
  action, x, the input block 0x620 to 0x684 (the sticks, their history and third slot, the buttons, SDI's
  timers), hitlag, and the flag words with `allow_sdi`. The self-check matched each game's last frame to
  the replay. So no capture or load loses SDI's state, in these games.
- **The 0.7 kind of step is common, not the desync's mark.** Dolphin's replays have it outside desyncs:
  8 in b112's 216 games (0 desyncs), 8 in b114's, 3 in b118's 108, some twice in a row with the stick
  held. So the threshold in the rule above is not the one shield SDI uses. The Wii gets these right.
- **b120** soaks the ordinary bots at 70 ms (as b105) with `rb fr` added: at each loop's start with a
  fighter in GuardSetOff, the words SDI reads and whether a load or a pass came before, the last 256 a
  game. A desync's frame can then be read on the Wii against Dolphin's replay.

**The shield-SDI desyncs are UCF's pad ring, which the Wii did not rewind** (2026-11-26 and 27, b120, b121
and the replays of b105, b114, b120 and b121). Corrected by b121: Dolphin's ring behaves as rewound (below).
- **b120** (load-log f607d40, marker build with `rb fs`/`rb fr`, ordinary bots, 70 ms, b105's 18 seeds,
  mirrored; runs 20261126-203004 to -231456, 108 games):
  - **1 desync:** s43 game 5 (run 20261126-203919, Samus against Samus, P2), at frame 1846.
  - **Loads and captures exact again**, in the 105 games that logged `rb fs`: 125,303 loads gave back
    their frame's newest start, and 257,972 captures matched their frame's start, with 0 stale and 0 other.
    The self-check matched in 90 games:
    - 15 fail because three runs logged 5 blocks for 6 replays, so the pairing shifts;
    - the check now compares action and x only, since the stick moves after a game ends (load-log fadd4ef).
  - **REAL 23** (the ruler, build/night `ruler.py`) in 9 games; in b105, 5 episodes in 144.
    - None follows a gap in the PC's sends (corrected with b121's `epgap.py`: the gaps once named here, s47
      game 2 at 1594 and s54 game 1 at 1113, are 600 to 800 frames before those games' episodes).
    - 1 is the desync game.
    - End-of-game pairs are not separated.
    - This is an instrumented build (a 32-word snapshot of each fighter every loop), not the candidate.
  - **`rb fr`'s frame numbers** are the game's counter (0x80479D58), which runs 123 ahead of the replay's
    frame: ring 1969 is the start of replay frame 1846.
- **The desync frame:**
  - P2 enters GuardSetOff at 1844 (stick 0). Raw x is −88 from 1845 on (stick −0.7125, then −0.70).
  - Dolphin ran each frame once. It stepped at 1845 (x −35.57 to −38.39) and again at 1846 (to −41.16).
  - The Wii ran 1841 to 1850 twice each (live, then after a load). It stepped at 1845 in both copies and at
    1846 in neither.
  - At the start of 1846 the Wii's state was the same live and after the load: timer 0x670 254,
    `allow_sdi` 1, the stick and its history.
- **Neither 1845 step fits Melee's rule as `sdirule.py` has it** (the timer at 254 and the stick under 0.8),
  and nothing in the 32 words differs. Both steps are UCF's.
  - UCF 0.84 adds a shield-SDI "second chance": its C2 at 0x80093294, inside `ftCo_80093240`. It takes a
    step when:
    - timer 0x673 ≤ 1;
    - the stick's last-frame x is under 0.7, as a signed compare, so a held negative stick passes;
    - (raw x less the raw x two samples earlier)² > 3844, that is 62 units.
  - The samples come from UCF's pad buffer (C2 at 0x8006B460): a ring of the last 4 raw sticks per port,
    48 bytes **inside the code itself** (a `bl` over them), filled from HSD's pad queue. One push per frame
    run.
  - The engine left the codeset holding it out of every savestate (`codeset_bounds`, made for the test
    bot's state, 442a747). So on the Wii every re-run of a frame pushed again:
    - straight, 1844, 1845, 1846 puts 1844's 0 two before 1846, and the step comes (Dolphin);
    - re-run, 1845, 1845, 1846 puts 1845's −88 there, and it does not (the Wii).
  - **Dolphin's ring is not pushed again by its re-runs** (measured from its replays; why is not read in its
    source: it may save the codeset, or its replays may log copies that leave the ring alone). Of the 4
    Dolphin copies where the two models disagree, Dolphin did what the rewound ring says in 3:
    - b114 s84 2732 (the copy the per-copy sim missed);
    - b120 run 20261126-211034, game 1, P2, 766;
    - b121 s66 (20261127-022204) game 2, P1, 3250: Dolphin ran 3249 twice and still stepped at 3250.
    - the fourth, b121 s66 game 4, 3780, is the sim's extra below: no step on either side, though on the
      Wii both ring models predicted one, so it says nothing about the ring.
    - So it was the Wii alone, and every shield-SDI desync so far (b105 s44 and s65, b114 s84, b120 s43) is
      the Wii's ring moving where Dolphin's did not.
- **Checked over every copy in run order** (`tools/sweep/ucf_sdi.py`, branch `ucf-ring`; Melee's rule
  plus UCF's, the timer line 0.65, window 4). These are the per-copy model's results for both sides. b121
  superseded them for Dolphin: the one Dolphin copy they leave out (s84) fits the rewound ring.
  - b120's Dolphin replays: 14 steps of 103 unexplained without UCF, 1 with it.
  - b120's Wii replays: 103 of 103 with the ring pushed once a copy.
  - The desync games, both sides:
    - b105 s44 1248, b105 s65 513 and b120 s43 1846 are predicted exactly, every copy;
    - b114 s84 2732 has one Dolphin copy the sim does not predict (the sample two before was −91);
    - b110's 3849 (the Nana) is not SDI.
  - The discriminator for a fix: with the ring rewound with the game (`RING=rewound`), the Wii's copies at
    s43 1846 are predicted to step, as Dolphin did; with one push a copy, not.
  - Not measured exactly: the line timers 0x670 and 0x673 reset at. 0.65 to 0.7 fit; 0.8 leaves the
    0.7-stick steps unexplained.
- **The fix tried: `ucf-ring` 3d3e57b.**
  - `codeset_bounds` finds UCF's pad buffer in the codeset, and the exclusion is split around its 48 bytes,
    so a load rewinds the ring with the game. The report's `er` field ends in `u` when it was found.
  - A Wii's runs then match a straight run, which is what Dolphin's replays show for its own.
  - Engine PC test passes; 5,148 bytes free.
  - b121 tests it (24 seeds as b105, 144 games). It passes when:
    - every Wii copy fits `RING=rewound`;
    - desyncs are only of Dolphin's kind (written before b121 showed there is no such kind).
- **b121** (ucf-ring 3d3e57b, marker build, bots at 70 ms, b105's 24 seeds, 144 games, runs 20261126-234423
  to 20261127-033221): **0 desyncs** (b105 2 in 144, b120 1 in 108).
  - The ring was found in every game (`er` ends in `u`, 144 of 144).
  - Wii copies against the sim: 6 steps, 0 missed, 1 extra (s66 game 4, P1, 3780, x moved 0.07). Dolphin's
    replay has the same extra, so the sim is wrong there, not either side.
  - 0 desyncs in 144 alone is weak (about 1.7 expected at b105 and b120's rate; 0 has about a 1 in 5 chance).
    And b121 did not exercise the fix: no Wii copy split the two ring models, so what a load does to the ring
    on a Wii is not measured yet (`u` says only that the ring was found). What carries it is the
    mechanism: all four shield-SDI desyncs are the Wii's ring alone, and Dolphin's ring follows the timeline.
  - REAL 54 (the ruler, 7a3588d), 30 of them in s46 games 1 to 3. Each episode against the PC's send gaps
    over 35 ms in the same game (`build/night/epgap.py`, a gap ending 0 to 40 frames before the episode):
    - 15 episodes; 4 follow a PC gap: s46 game 1 at 5776 (55 ms), game 2 at 3518 (104 ms), game 3 at 844
      (312 ms, the relay itself silent 307 ms: the PC host stalled), s66 game 1 at 854 (44 ms).
    - **11 follow none: the Wii's own**, nearly all a single pair (2 events). They were in s46 g1, s47 g2,
      s52 g5, s65 g4, s66 g4, s72 g3 and g4, s73 g2, s74 g2 and g4, and s77 g4.
    - b120 by the same count, corrected 2026-11-27: 7 episodes, **2 after a PC gap** (s47 g2 at 1599, 54 ms;
      s54 g1 at 1119, 61 ms: the 4- and 5-loop chains) and 5 the Wii's own. `epgap.py` v1 read late-pass
      builds' `rb ev` by its first number, frames shown (2418 there), not the logic frame (1599), which is
      Slippi's (`rb fc`'s offset is 0). b121's older format has only the first number, and it is on the
      relay's base (the 312 ms stall at 842 against the episode at 844). v2 reads each format right; b121's
      count stands. So 11 in 144 against 5 in 108: about 1 in 13 games against 1 in 22, within chance at
      these counts. The ring change is not shown to move it.
    - **The Wii's own episodes by kind** (b120 and b122 from late-pass `rb ev` with `rb ef`; b121's older
      record has no read point or GPU, only loops, work and waits):
      - waited through the retrace, then the CPU's work over: b120 s44 g2 2154 (wait 8.3, 10.4 ms of work),
        s55 g4 3743 (7.6, 14.2);
      - waited, then **the GPU over** (8 to 11 ms from copy to drawn for several frames running, over 2.3 to 4
        ms of work): b120 s47 g1 2161; b122 s42 g3 2053 and g4 3262 (both of b122's);
      - runs of 3-loop passes, no wait, each starting 10 to 13 ms in as an ordinary frame does and taking 17.5
        to 19.4 ms (Peach and Ice Climbers): b120 s64 g5 1461, s65 g1 3385;
      - b121: 7 a wait of 4.7 to 8.2 ms then a 1- or 2-loop pass of 9.6 to 14.5 ms, 4 runs of 3-loop passes of
        17 to 20 ms (s46 g1, s52 g5, s73 g2, s74 g2; no PC send gap over 32 ms in the 60 frames before).
      So two in three are the waited kind, which the cap through the retrace decides. b124 tests b114's floor
      and b112's measured GPU part together (`wait-fg`).
    - **Not a lever for the 3-loop chains: skipping captures of frames whose inputs are in.** Slippi's own loop
      (StartEngineLoop.asm, CAPTURE_CHECK) already captures only a frame with predicted inputs past
      ODB_STABLE_FINALIZED_FRAME: about one capture a pass (b120 s64: 2,648 captures, 959 loads in a game).
- **b126 and b126h: the late frames' passes split, and a desync on Pokemon Stadium** (2026-11-28, 70 ms,
  stutter-zero; `build/night/b126.txt`, `b126h.txt`):
  - b126, 42306b9 (the candidate's marker build with rb eb/ec, rb pb, rb wr/wx), 18 runs, 108 games (runs
    20261128-043855 to -073504): 0 desyncs, REAL 17. 6 of 8 episodes follow a PC send stall of 37 to 48 ms. The
    Wii's own 2 are on Stadium: a one-off 10.3 ms frame after frames of 4.1 that started 2.9 ms past the retrace
    after waits (b124's kind), and a 2-loop pass started 12.5 ms into the refresh. The one-loop frames of 15 to
    16.5 ms after them end at 16.6 or 33.3 ms with GPU 11 to 13 ms: the hold after an episode (b117), not its cause.
  - b126h, d47a698 (the same with the heavy build's sampler), 12 runs, 72 games, the same flags and seeds on FD and
    Stadium (runs 20261128-074626 to -094231): **1 desync** (below), REAL 26, **11 of 13 episodes the Wii's own**
    (b126 on these seeds: 2 of 8). 7 are one shape: a 1-frame rollback (2 loops; load 2.6 ms, capture 1.5, game 7
    to 8) that starts about 3 ms into the refresh after an input wait and ends 14.6 to 15.7 ms in, so its
    drawing misses the retrace by under 1 ms. rb_pb gives the same game work a frame in both batches (FD 4.38 against
    4.39 ms, Stadium 4.92 against 4.93), so why that pass misses more often in the heavy build is not explained.
  - **The sampler took 0 samples in all 72 games.** rb_dec's hook comes with a game's first background save, and
    at 70 ms there are none. So in play b126h ran the marker build's code. 001ee2b hooks it at each game's start.
  - **The desync** (run 20261128-094231, game 5, Samus against Samus on Stadium, 9,863 frames): an item of type 0x60
    (spawn 63, owner 0) went from state 1 to 3 at frame 7907 on the Wii and at 7911 on Dolphin; another (spawn 64,
    owner 1) left state 4 at 7971 on the Wii and after 7973 on Dolphin. Nothing else differs: the fighters,
    positions and the RNG match to the game's end, and the Wii's Slippi checksums (7,963 frames) all agree. The
    Wii's item ran 4 frames ahead, and the game had 3 rollbacks 4 frames deep: likely an item timer that a load
    did not restore (not measured). Compare the "Pokemon Stadium verify stops" (WORK.md, 3 in about 23 games at
    0x80dcXXXX). b127 runs the candidate's verify build on Stadium.
  - **b127, c68335e's verify build on Stadium, 70 ms** (runs 20261128-100400, -101705, -102859): seeds 88 and 83,
    12 games MATCH with no stop; seed 85 stopped at frame 937 of its first game, `rb VERIFY 80dc3b67 have=98
    want=66 depth=0`: a byte that changed after a load with no write the engine saw, the 4th such stop on
    Stadium at 0x80dcXXXX. Lead, not measured: ARAM transfers. HSD's ARAM queue (lbArq, .bss 0x804316C0 to
    0x804318B0, ARQPostRequest 0x80352114) is rewound by loads, unlike the other drivers in excludes.py, and a
    transfer that lands after a load gives its completion another game frame than on Dolphin. Next: log the ARQ
    requests in play on Stadium (destination, size, posted and completed frames, loads between).
    - **The transfers story does not fit as stated:** the verify stops come at frames 842 to 1265 and 937, and
      the first transformation in b127b's replays starts at frame 3576 or later. The log should cover ARQ
      requests from the game's start, and a stop should print how many bytes of the page differ and over what
      extent. One byte, a 32-byte block or a long run point to different writers, and GX copies to a texture
      and the kernel's DVD reads are also writes the engine does not see. The desync came once, in the heavy
      build (0 in b126's 108 games, 0 in b127b's 36, and the verify run on its seed matched). Its link to the
      verify stops is not shown.
  - **b127b, the heavy build with its sampler working** (stutter-zero 001ee2b, 70 ms, runs 20261128-103249 to
    -112752, 36 games: FD seeds 89 91 98, Stadium 84 87 88): 0 desyncs, REAL 6, all on Stadium and all the Wii's
    own (no PC send gap over 25 ms in the 900 frames before).
    - **2 of the 3 episodes are the frame 122 after the transformation starts** (state 3 in the replay's 0x41
      events: 3742 and 3864, 3586 and 3708). It is a 1-loop pass with no rollback: 10.0 to 10.3 ms of Melee's
      work and 1.4 to 1.5 of captures, started 3.2 to 3.5 ms into the refresh, drawn 0.1 to 0.4 ms past the
      next retrace (GPU 2.1). With the GPU's part, 13.6 ms of work and drawing fits a field; it missed because the
      input wait before it went through the retrace to its cap, 1.8 ms past (`INPUT_WAIT_PASS_LEAST` 7.5 ms: the
      cap counts the next frame at 7.5, it took 11.5). The engine's "wait end" in `rb ev` is against the pass's
      start, about 1.5 ms before it on every row. The third (s87 g2, frame 2723, a game with no transformation)
      is the 2-loop pass after a wait. The 15 to 17 ms rows after each are the hold.
    - **The sampler, 18 games a stage:** heavy frames (no rollback, over 9 ms) FD 31 against Stadium 187,
      7.1-7.2 ms against light frames' 4.5-4.9. The extra time is spread thin: the 30 pieces at the top hold
      about a third of it, led on Stadium by SelectThread (0.24 ms a heavy frame: the OS idle, a thread waiting)
      and lbArq_80014BD0 (0.23; it leads FD's list too). By game, the heavy frames do not follow the
      transformations: games with none have 15 and 19. So this set mixes several kinds, and it does not explain
      the transformation frame.
    - **Where the waits end** (b126, 108 games, `rb_pb.py`): of the waits that ended past the retrace, the input
      came in 100,966 ending in its first 0.5 ms, 29,993 in the next, 9,396 and 4,354 in the two after; 22,641
      waits ran to the cap at +1.5 to +2 ms without it. b128 counts a frame at 9 ms in the cap (f34d4e1), A/B
      against 001ee2b.
    - **b128: the 9 ms floor is not taken** (`build/night/b128.txt`, runs 20261128-114835 to -160006; 12 seeds,
      both arms on each, alternating, 72 games an arm, 0 desyncs). REAL: 7.5 ms 11, 9 ms 10. By episode
      (`epgap.py`): at 7.5, 2 follow a PC send gap (s87, s88 g1) and the Wii's own are s88 g2 (2, no
      transformation near); at 9, 4 follow a PC send gap (s89 x2, s88 g3, s99) and the Wii's own is one: **s88 g2's
      transformation frame (3845 = state 3 + 122) was late again**, and not from the wait: its read came 1.9 ms
      into the refresh as usual, it ran 13.0 ms of game work (10 in b127b) and was drawn 0.1 ms past the
      retrace. PC rollbacks rose: 108.4 a minute against 99.6 (10588 in 97.7 min, 10054 in 100.9), higher at 9 ms
      on 8 of 12 seeds, as b114 found for the 7.5 floor. So raising the floor costs the PC and does not remove
      the frame; that frame needs its game work, or where the pass starts, to change, not the wait.
    - **b129: no verify stop in 30 Stadium games** (stutter-zero 4aca574's verify build, on f34d4e1; seeds 85 86
      84 87 89 at 70 ms, runs 20261128-161126 to -165804; `build/night/b129.txt`): every replay matched, 0
      checksum differences, and the new `rb vdma`/`rb vpage` lines never fired, so the ARAM lead is neither
      confirmed nor ruled out. s85 stopped in b127 on c68335e's verify build; the stops are rare enough that 30
      games without one says little (and this build has the 9 ms floor and the extra reads, which move timing).
    - **b130's soak: two verify stops, not the ARAM DMA; disc reads are the lead** (stutter-zero verify-dma
      51ef2f9 = c68335e + the ARAM report; Stadium at 70 ms, `build/night/b130v.txt`, runs 20261128-222949 to
      20261129-024240). 15 runs played (90 games, every replay matched, 0 desyncs); s113 and s114 stopped:
      - s113 (run 20261129-011423), frame 2544, depth 1: 80dc3482 have 8 want 0; the page differs in 1655 bytes
        over 0x460-0xFFF.
      - s114 (run -012207), frame 1960, depth 0: 80e42000 have 140 want 156; 2551 bytes over 0x000-0xC5F.
      - In both, no ARAM DMA was running (the DSP's control word 0x0958: its DMA bit clear), the last one was
        ARAM→MRAM into 0x80EE7C20/0x80EE86A0 (count 0, done), far from these pages, and no ARQ request was
        pending. The bytes differ in a block, not one byte: a bulk writer the engine can't see.
      - Disc reads were out: the stops' status lines count 42 and 7 captures taken with the drive busy (`dvd=`).
        Nintendont's kernel puts a disc read into main memory with no CPU store, so a page a read lands in after
        its capture is never marked written. Not restoring it is right for a file's data, but it shows up
        as a stop, and a page the CPU also writes would get its whole copy back, the file's bytes with it. That
        could be the desync. stutter-zero 5180719 prints the reads seen at captures (`rb vdvd`): b131.
      - s116 and s117 played no game: the test Dolphin started and never searched (a PC-side failure; the Wii
        answered and went back to the Homebrew Channel), which stopped the batch at 02:49. b130b re-ran the
        acceptance half.
    - **b131: the disc reads are not it either; the lead is now the GPU's copies into Stadium's screen
      textures** (stutter-zero 5180719, Stadium at 70 ms, `build/night/b131.txt`, runs 20261129-080137 to
      -091033). 7 runs played s114 and s121-s126 (42 games) with no stop; s113 stopped again:
      - frame 2503, depth 0: `rb VERIFY 80e47000 have=41 want=49`; no ARAM DMA running (0x0950), none pending;
        and `rb vpage 0`: at the report the page matched its copy again. The byte was changed and changed back:
        something writing while the engine read.
      - The disc reads seen at captures (`rb vdvd`, newest first, frame dest length) all went to
        0x804C4540-0x804CE340: alternating 0x4000-byte reads into 0x804C6340 and 0x804CA340 every 100 to 300
        frames (a streaming double buffer) and 0x20-byte reads at 0x804C4540/60. None near 0x80E47000.
      - Six of the nine Stadium stops since 11-04 are at 0x80DC3xxx, three at 0x80E42000-0x80E47017: fixed
        addresses, a bulk writer, changing while the engine reads, Stadium only.
      - **Melee itself has such a writer on Stadium** (the melee-3ds decomp, read only): `grpstadium.c`
        allocates three images on the heap (`lb_800121FC`, HSD_MemAlloc: 250x160, 640x406 and 124x80,
        RGB565) and copies the GPU's frame into them (`lb_800122C8` → HSD_ImageDescCopyFromEFB → GXCopyTex)
        for the big screen. The GPU writes main memory with no CPU store, after the CPU has moved on. That fits
        all of it: Stadium only, fixed heap addresses, a block of a page, and a page that changes under the
        engine's check. Not measured: whether 0x80DC3xxx and 0x80E4xxxx are those images.
      - **They are, by size:** s113's page (b130) first differs at 0x80DC3460 and s114's last differs at
        0x80E42C5F. That span is 0x7F800 = 522,240 bytes = 640 x 408 x 2, the 640x406 RGB565 image's buffer
        (GXGetTexBufferSize rounds the height to 4-row tiles). The two b130 stops are that one image's first
        and last pages, the only ones it shares with heap data the CPU writes, so the only ones captured and
        checked. 0x80E47000 and 0x80E47017 fall in the 124x80 image (0x4D80 bytes) allocated right after it.
      - So these stops are the verify build's false alarm: pixels, not game state. At worst a load puts old
        pixels back at the image's edge. Verify builds already skip the GPU's copies (gx_copy_dst.s,
        gx_copy_tex.s: the last 10 destinations); the screen's copies are one-shot (grStadium_801D2FD0 and
        801D3084 copy only when their flag is clear), so they can fall out of those 10. stutter-zero 1379177
        prints the 10 at a stop (`rb vcopy`): b132, s113 once (run 20261129-141620):
        6 games MATCH and no stop this time, so the eviction is not measured. Not rerun: the sizes settle what
        the stops are, and a verify build that never forgets a copy's range would end them if they matter.
      - The item-timer desync of b126h s88 is a separate question; these stops don't explain it.
      - s127 never started: the bots' seeds are 2*seed+1 and 2*seed+2, one byte each, so seeds above 126 fail in
        `build_autoplay.py` (struct.error). Seeds 127-130 were not run.
- **Release readiness of the candidate c68335e, against 1.8.1 (2026-11-29)**: the acceptance table, row by row.

  | Rule | Result | Runs | State |
  |---|---|---|---|
  | Input delay 1:1 | 1 delay frame 40.4 ms median, 250 of 250 presses 3 refreshes; 2 at 70 ms 55.6 ms, 289 of 289 4 refreshes | b125 20261127-191115, -191608 | Pass |
  | No stutter (REAL), 85 ms and under | 70 ms 0 in 48 games (b130b), 23 in 108 (b125r); 85 ms 14 in 72 games: 10 in s29, after Dolphin's send stalls of 33 and 35 ms (excused: the maintainer counts a stall of the opponent's game as a lag spike, 2026-11-29); 4 not excused, 2 episodes with no PC send gap over 21 ms in the 60 frames before: s18 g3 frame 3218 (the input waits below) and s28 g2 frame 360 (6 s in, the Wii 6.2 ms behind the PC against +2.8 for the game: the start's catch-up) | b130b, b125r; b136 | **Open, narrowed**: 4 frames in 72 games, the rule is 0. **b136** (2026-11-30, 85 ms, seeds 75-91 without 85, runs 20261130-030944 to -053738): 96 games, 96 MATCH, REAL 2, one episode (s86 g1 frame 3850: a one-off 2-loop pass of 25.2 ms of work, its neighbours 11 to 13, no PC send gap; cause not measured); PC 2000 to 2101 rb a minute; 90 of 96 games at console timing. With stalls excused: **6 frames in 168 games, 3 episodes** |
  | No stutter, never more than the release (the capture card, odd steps in play) | 85 ms 14 against 14 (s29 12 against 10: 1.8.1 stutters at the same stalls); 100 ms 25 against 40; whole runs 85 ms 30 against 141, 100 ms 43 against 130 | b130b, decoded in `b130d.ruler.out` | Pass in sum; by seed, 3 of 12 seeds have 1 to 3 more (85 s29, 100 s16, s37) |
  | PC no worse | 70 ms 596 against 1860 a minute; 85 ms 2034 against 2110; 100 ms 1953 against 1859 (+5%, all 6 seeds) but depth 1.23 against 1.78 (frames rolled back 2395 against 3305, -28%) | b130b; b125r the same | 70 and 85 Pass; **100 ms open** by count, better by frames |
  | Timing kept | 70 ms 24/24 against 19/24; 85 ms 35/36 against 3/36; 100 ms 1/36 against 0/36 | b130b | Pass |
  | No desync | 0 in b129 to b132: 30 + 90 + 192 + 42 + 6 = 360 games, Stadium 168 of them, every replay matched. 1 in b126h (a heavy test build, Stadium, an item 4 frames ahead, never seen again) | b129-b132; b135 | Pass; b126h's is not explained. **b135** (2026-11-30, runs 20261129-234116 to 20261130-025540): the default build as a player gets it, 70 ms, seeds 55-70 on their own stages and 71-74 on Stadium: 120 games, 120 MATCH, 0 game-loop stalls: 480 games in all since b129 |
  | Verify stops on Stadium | Its screen image (640x406 RGB565, written by the GPU), by size: pixels, not game state | b130, b131 | Not a blocker |
  | Nothing lost | Teams lobby (4 players, net 30): 3 games, 6 of 6 replays match, 0 frames waited, delay 4 | b133 20261129-143309; b134 20261129-233113 (480p), -233628 (default build) | Teams Pass. **480p** (`--force-480p`): 1 game played to its end, MATCH, 0 stalls (the run was then cut by a reboot: 480p shows black over composite, as expected). **Default build** (ping display and delay buttons in): 2 games MATCH, 0 frames waited; the capture shows "Ping" top left and "Delay: 2f" bottom right in play. Not run on c68335e: pressing the delay buttons, an offline game, the release-style boot (need the maintainer) |
  | Tests | kernel 828 checks 0 failures; engine 200 frames, 0 misses | PC, 2026-11-29 | Pass |

  - The Wii's own stutter at 100 ms (s36 g1, s17 g1) is chains of 3-loop passes, 19 to 21 ms each: the depth of
    rollback at that ping. The 85 ms one (s18 g3) is input waits of 11 to 13 ms that left the pad read 14.5 ms
    into the refresh; no PC send gap over 21 ms in the 60 frames before it (`epgap3.py`).
- **The release at 85 and 98 ms on the candidate's seeds (b143 _M, 2026-12-02; runs 20261202-025958 to -032832).**

  | Cell | PC rb/min | Frames the PC runs again a frame | Depth | Wii's input later than the PC's | Games at step 0 at the end |
  |---|---|---|---|---|---|
  | 85 ms s52: release / candidate (b141, 9b071d5) | 2068 / 2032, 2048 | 0.613 / 0.570 | 1 mostly | 3.1 / 1.0 ms | 4 / 6, 4 of 6 |
  | 85 ms s53: release / candidate (b141) | 2012 / 2054 | 0.606 / - | 1 mostly | 3.1 / - | 1 (its step carried from game 1) / 5 of 6 |
  | 98 ms s64: release / candidate / line at 100 | 1745 / 1935 / 1707 | 0.851 / 0.628 / 0.739 | 2 / 1 / 1-2 | 4.0 / -0.1 / 2.4 ms | 1 / 0 (all step 1) / ~6 |
  | 98 ms s65: the same | 1788 / 1880 / 1765 | 0.853 / 0.657 / 0.742 | 2 / 1 / 1-2 | 3.7 / -0.1 / 2.2 ms | 0 / 0 / ~4 |

  No desync in 24 games. At 98 ms the candidate's PC rolls back 5 to 10% more often than against the release, but one
  frame deep where the release's are two: a quarter fewer frames run again, and its input reaches the PC 4 ms
  sooner. By count the cell is over the release; by depth and work it is under. The release at these pings mostly
  plays a refresh behind, its step carried from game to game (`deep_carry`); the candidate step 1 in every game.
- **Lag spikes, measured against the release (b142, 2026-12-01/02; `build/night/b142.txt`).** The relay held a
  direction up 75-150 ms about every 10 s each way (`--spikes 150,10`) at 70 ms, the release (ruler-1.8.1 64cfcee:
  1.8.1's netcode, 1.8.3's) and 763d998 taking turns on seeds 60 and 61, both captured. Scored on the card by
  hitches per spike (`spk.py`: a hitch is a run of pictures off the 2/4 rhythm, freezes kept, the card's own slips
  on its lattice left out; the spikes counted from the relay's delivery gaps over 60 ms).

  | Seed | Spikes | Hitches a spike | Odd pictures a spike | PC rb/min | Dolphin halted in play | Games ending at step 0 |
  |---|---|---|---|---|---|---|
  | 60, release | 100 | 0.86 | 2.82 | 1382 | 23 frames | 0 of 6 (4 a refresh behind) |
  | 60, candidate | 89 | 0.73 | 2.34 | 901 | 29 | at most 3 of 6 |
  | 61, release | 87 | 0.63 | 2.29 | 1478 | 31 | 0 of 6 (5 behind) |
  | 61, candidate | 90 | 0.62 | 1.97 | 949 | 35 | at most 2 of 6 |

  No desync in 24 games. The candidate is the better of the two on the screen and for the PC. **But both step games
  down for good:** two late frames within 10 s are a step down (8.3 ms more lag, then a refresh behind) for the
  rest of the game, and a spike every few seconds makes them. A spike's hitches are excused; lag that outlasts it
  is not. 9b071d5: within 2 s of a poll that found the opponent 5 or more frames behind, a late frame re-levels and
  counts toward no step (b143).
- **The night's build, c3dd2ae (763d998, the spike step fix 9b071d5, the second packet's gap kept through spikes
  f8919d9/c3dd2ae), accepted against the bar (b145, 2026-12-02; runs 20261202-035942 to -044215).**

  | Cell | c3dd2ae | Before / the release |
  |---|---|---|
  | Input delay, 1 delay frame, about 46 ms | 40.4 ms (40.3-40.4), 284 of 284 presses 3 refreshes, 0 frames shown twice | 40.4 |
  | Input delay, 2 delay frames, 70 ms | 55.6 ms (55.5-60.7), 282 of 282 presses 4 refreshes, 0 frames shown twice | 55.6 (2026-11-23) |
  | 70 ms, seeds 40 and 41, 12 games | REAL 0 in play, 12 at step 0, nx 0, PC 941 and 1056 | b141: REAL 0, 794 and 920 |
  | 85 ms, seeds 52 and 53, 12 games | REAL 0 in play, 10 at step 0 and 2 begun at step 1 by the ping (86.4 ms), nx 0, PC 2026 and 2085 | b141: 2032, 2054; release 2068, 2012 |
  | Spikes, 70 ms (b144) | see the spike tables above; 9 of 12 at step 0 | release 0 of 12 |
  | Desync | 0 in 24 games here and 0 in 24 with spikes | |

  On the card from frame 84 (the 85 ms runs, `decode_marker.py`): 2 and 4 steps off the rhythm, all in the Peach game,
  at frames 86 and 103, and 85, 114, 121 and 146: the start of play, which REAL (from frame 300) leaves out. That is
  the start-of-play problem that also holds step 0's line back, at 85 ms already, and a hitch a player can see.
- **Step 0's line raised from 85 to 100 ms of ping: lag and the PC better, a late pair in about 1 game in 6 to 12
  (b143, 2026-12-02; not taken).** `rollback_direct_ping_ms` 85 (2026-11-10, before the exact catch-up, early
  rollback and the wait's fixes) against 100, on 763d998, interleaved on the same seeds:

  | Ping (net), seeds | Games at step 0: 85 / 100 | Late frames in play: 85 / 100 | PC rb/min: 85 / 100 |
  |---|---|---|---|
  | about 92 ms (41,5), 64 and 65 | about 3 / 11 of 12 | 1 pair / 2 events (+6/6 after a 62 ms stall of Dolphin's, excused) | 2019, 2049 / 1981, 1941 |
  | about 100 ms (44,5), 64 and 65 | 0 / about 10 of 12 | 0 / 2 single pairs | 1935, 1880 / 1707, 1765 |

  No desync in 48 games. Step 0 gives the player 8.3 ms less lag in nearly every game, and the PC about a tenth
  fewer rollbacks at 100 ms: early rollback works at step 0 only. The late frames: at 92 ms both at the start of play
  (frames 326-329, Peach and Ice Climbers, passes of 3 loops of 14-22 ms read at 10 ms); at 100 ms one Ice Climbers
  pair mid-game (2067) and one Peach. By the first copy of each pad at the relay the Wii runs 5-7 ms ahead of the PC
  in a game's first seconds and settles to 1-2 ms by frame 500, at step 0 2-3.6 ms ahead around frames 300-420
  against 1-1.4 at step 1: the start's deeper rollbacks. So the line waits for the start at step 0 over 85 ms (and
  the heaviest characters' passes there) to hold. The line at 85 also has a hysteresis that keeps a ping in step 1's
  band at step 0 for its next reading (`direct_wanted`'s `was` is 1 for both): most games at 85.8 ms start at step 0
  by it. Fixing that alone (4be82b9, reverted) would start them all at step 1; the line and the fix go together.
  - **At 1 delay frame (about 62 ms, 25,5, seed 66) the line at 100 is worse:** 4 of 6 at step 0 but 3 late events
    (Ice Climbers 2/2 at 2074 and a step down, Peach 1/1, Luigi 1/1) against none, PC 583 against 543.
  - **Step 1's band to 120 ms: a candidate (about 110 ms, 50,5, seeds 62 and 63).** The line at 100 puts 110 ms in
    step 1's band, where at 85 it is a refresh behind (b142's c100 runs on the same seeds): all 12 games at step 1
    (8.3 ms less lag), late frames in play 2 single pairs against 14/13 (an Ice Climbers start, passes of 3-4 loops
    of 16-21 ms: they fit step 1's 27 ms) and 2 single frames, PC 2069 and 2093 against 2084 and 2084. On the line
    at 85 it is `rollback_direct_early_ms` 20 to 35. Not taken tonight: that also moves 1 delay frame's band to
    72-87 ms, not measured (at 1 delay frame and 100 ms even a refresh behind does not hold).
  - **`rollback_direct_early_ms` 35 itself, on c3dd2ae (b146, 2026-12-02): better at 1 delay frame, not shown to
    be a pure gain at 115 ms; not taken.** As set (K) every game below is a refresh behind (`earl` 7000, direct off;
    `ruler.py`'s step0 and `stepcmp.py`'s "0->0" count such games as step 0, so read them by `earl`):

    | Cell (runs K / W) | Games at step 1, W | Late frames in play: K / W | PC rb/min (depth): K / W | Frames a line early (`ndg`): K / W |
    |---|---|---|---|---|
    | 1 delay frame, about 80 ms (35,5), seeds 67, 68 (-045244, -051304 / -050309, -052433) | 12 began, 11 ended (Ice Climbers s68: 8/9 late in the first 300 frames, none in play; what stepped it is not read) | 9 (Ice Climbers 3/3, Peach 1/1, Samus 0/1) / **0** | 2024, 2033 (1.00) / 2092, 2023 (1.00) | 105 / 135 |
    | 2 delay frames, about 115 ms (52,5), seed 69 (-053413 / -054508) | 6 began, 5 ended (Ice Climbers stepped at its first late frames in play, 2963-2981) | 27 (Ice Climbers 13/13, Samus 1/0) / 41 (Ice Climbers 20/19, Peach 1/1) | 2061 (1.99) / 2108 (1.99) | 0 / 180 |

    No desync. At 115 ms W's Ice Climbers game stepped down at its first late pair (2963-2981, at step 1) and its
    later ones (4379 on, `rb ev`) came a refresh behind, the state K plays all game: one seed, inside the 0 to 39
    spread of Ice Climbers games between seeds whatever the step, so not shown worse, nor shown a pure gain. The
    PC is equal everywhere. With b143's 110 ms cell (a different knob, `rollback_direct_ping_ms` 100, against
    b142's runs, not interleaved): 65 late frames as set and 45 with step 1 there, in 30 games an arm. The gain is
    8.3 ms less lag in every game in the band; the cost seen is a late pair and a step down in 2 of 18 games, both
    Ice Climbers. Next: more seeds at 105-120 ms (2 delay frames), the one cell short; until then, 20 stays.
- **A desync of the item kind again: Samus's item type 0x60 changes state a frame early on the Wii** (b143 c50s63_H,
  run 20261202-025007, game 5, Samus against Samus on Fountain of Dreams, about 110 ms, step 1). Item 26 (type 0x60,
  the Wii's player's) went from state 4 to 0 at frame 3159 on the Wii and 3160 on Dolphin; no fighter record differs
  to the game's end (4368); the other item differences are the scratch bytes. b126h's was the same type in a Samus
  game (state 1 to 3 four frames early, fighters equal). Two of two item desyncs: Samus, type 0x60, early on the Wii.
  The lead for the desync thread: what that item's state change reads that a load does not give back.
  **Both parted at step 1** (2026-12-02, every run since the UCF ring fix of 11-27, `build/night/desyncrate.py`):
  b126h's game stepped down at about frame 1450 and parted at 7907; b143's played at step 1 throughout. Samus games
  at step 1 at their end: 35 of the candidate's, 2 desyncs; other Samus games 248, none; all other games 1 desync
  (b140's one ULP) in about 1,900. p about 0.02. The release: 13 Samus games at step 1, none (too few to say).
  Step 1 reads the pad 15 ms before the retrace (`poll_target`), runs no early rollback, and gives the kernel the
  second packet's steady 5 ms. Widening step 1's band waits on this.
- **Start of play at 85 ms: the release has more slow frames than the candidate** (2026-12-02, from the logs:
  `build/night/startplay.py`). Kernel slow polls in frames 84-300, which REAL leaves out. b125r and b130b, 12 seeds
  interleaved: the release 87 in 21 of 72 games (Ice Climbers 50, Peach 18, Samus 12), the candidate 54 in 12 of 72
  (Peach 39, Ice Climbers 14), the release having started 41 of the 72 at step 1 by its carry against the
  candidate's 9. On seeds 52/53 alone, c3dd2ae 17 (its two Peach games, at step 0) against the release's 3 (its
  Peach games at step 1): two games, not the rule. Over 12 games c3dd2ae has 1.42 a game; b137 1.02, b141 0.47.
- **The player's engine fits a test build** (2026-12-02): c3dd2ae's marker build with the bot and without
  `--small-engine` leaves 300 bytes of the boot codes' region; every stutter run so far was the `-Os` engine.
  1.8.1's does not fit (45680 bytes of 40556), so its arm stays `-Os`.
- **A late frame after a lag spike no longer steps the game down (9b071d5; b143, 2026-12-02).** Within 2 s of a
  poll that found the opponent 5 or more frames behind, a late frame puts the game level again and counts toward no
  step (as in a game's first seconds); `rb sh` says how many (`nx`) and the step whole (`st`). The same spikes and
  seeds as b142 (runs 20261202-001915, -003034):

  | Seed | Games ending at step 0: release / candidate / 9b071d5 | Excused | Late frames in play a 1000 frames: candidate / 9b071d5 | PC rb/min: release / candidate / 9b071d5 |
  |---|---|---|---|---|
  | 60 | 0 / at most 3 / **6** of 6 | 24 | 5.0 / 4.3 | 1382 / 901 / 1163 |
  | 61 | 0 / at most 2 / **4** of 6 | 17 | - / - | 1478 / 949 / 1057 |

  No desync. The two that still stepped down had late frames with no deep prediction before them: a hold of the
  Wii's inputs toward the PC makes the PC wait at its limit (the Wii then stalls or advances), which the rule does
  not see. Without spikes it does not fire: c70s40 (run -004053) nx 0 in all 6 games, REAL 0, every game at step 0;
  c85s52 (-005210) nx 0, PC 2048 against b141's 2032 on the seed, one Ice Climbers game stepped by a late pair of
  the Wii's own at frame 3473. **The PC's numbers above are single runs:** c70s40 gave 1016 against b141's 794 with
  no difference that can act, so one run of a seed spreads by about a quarter.
  **The second packet's gap closed for good after spikes.** echo_steer took 2 ms off for each 128 frames with 4 or
  more predicted two deep, never given back, and a spike is such depth: half the spike games ended with the gap at 0
  (`exi: gap` at the next game's setup). f8919d9 leaves spike depth out (so_pads.c, so_echo_steer; tested); b144.
  **c3dd2ae, the night's build (b144, runs 20261202-033647, -034835): the second packet kept, mostly.** The relay's
  record shows it (each Wii frame's second `S B`), so the gap is read per game, free of the PC's run-to-run spread:

  | Spikes, seeds 60 / 61 | Frames with a second packet | Hitches a spike | Odd pictures a spike | Games ending at step 0 | PC rb/min |
  |---|---|---|---|---|---|
  | release (b142) | (none: 1.8.1 sends one) | 0.86 / 0.63 | 2.82 / 2.29 | 0 / 0 | 1382 / 1478 |
  | candidate 763d998 (b142) | 90% | 0.73 / 0.62 | 2.34 / 1.97 | at most 3 / 2 | 901 / 949 |
  | 9b071d5, the step fix (b143) | 39% / 62% | 0.65 / 0.67 | 2.22 / 2.56 | 6 / 4 | 1163 / 1057 |
  | c3dd2ae, and the gap fix (b144) | 78% / 100% | 0.78 / 0.53 | 2.52 / 2.07 | 4 / 5 | 880 / 1112 |

  No desync in 48 games. The candidate builds' hitches a spike are within one another's spread and under the
  release's; what they gain is the timing kept. The gap still shrinks within some spike games (8 to about 4 ms; one
  game sent it on 29% of frames): holds of the Wii's inputs toward the PC make depth the rule cannot tell from the
  connection's own.
- **About 110 ms of ping (50,5), the same two (b142 c100, seeds 62 and 63): equal.** Both play a refresh behind
  there (over step 1's band; `earl` 7000 in every game). PC rollbacks a frame 0.579 and 0.579 against 0.569 and
  0.573 (saturated: nearly every change of the Wii's input), the candidate's input leaving 2.9 and 1.9 ms after the
  PC's against 4.2 and 3.7. On the card 80 odd pictures in 12.8 minutes against 98 in 12.9, most of the candidate's
  in one Ice Climbers stretch (seed 62 game 1 from frame 312: passes of 3 and 4 loops of 16 to 21 ms). The earlier
  "100 ms PC cell 5% over 1.8.1" was at another ping and seeds.
- **The wait for a late input ran into rollbacks it could not see: fixed, measured to 0 (2026-12-01, cand-183;
  `build/night/b138.txt` to `b140.txt`).** 7 of the 10 unexcused late frames since b125r came right after an input
  wait, into a pass of 2 or 3 loops; 2 more were light frames after a wait whose GPU part ran to 12 ms. The marker
  build now counts, in play, rollback passes that follow a wait ("rb wm ... wr A/B/C/D": after a wait, with none,
  plain after a wait, and A's that end within 3.5 ms of the retrace).
  - **Base (2ff678f, b138, 70 ms s93 and 85 ms s121, 12 games):** 3 rollback passes after a wait against about
    4,800 waits, in the Luigi and Game & Watch games only. REAL 0 in play.
  - **A wrong input suggestion was not it (e19e703, b139):** the kernel now counts a frame predicted with a
    suggestion that proved wrong as changed (by the game's own check, TriggerSendInput), and counts those the
    changed word missed: 0 in 12 games (the relay's suggestions come from Dolphin's real inputs). Kept: correct for a
    person's controller, untested there. A after it: 7 in 6 games at 70 ms, all in games 2 to 4.
  - **The cause: Slippi's random-bits mark (763d998).** Games 2 to 4 of every seed are Peach, Game & Watch and Luigi
    (`--shift 0`): a turnip, a Judge or a misfire by this side spends the opponent's random bits, and when those were
    predicted Slippi marks the prediction and runs the frame again when the input comes, whatever it is
    (`PAD_RNG_ROLLBACK_MARKER`, Slippi 3.6.5). The changed word cannot see it. The wait now returns while any of the
    opponent's pending predictions in Slippi's data has the mark (80 bytes; 4444 free in a release).
    **b140 (seeds 93, 95, 104 at 70 ms, 121 at 85 ms, 24 games): A = 0 in all 24.** REAL in play 0 (one frame
    skipped at 7941 of a 7941-frame game: its end). PC 811, 677, 674 a minute against b137's 1068, 805, 700 on the
    same seeds; 85 ms 1981 against 2006.
  - **The wait's room after the retrace (ab6b9c6):** with a frame with no rollback and the GPU's peak taking the
    whole refresh, the room was clamped to 0 and the wait still ran to the retrace (b137 s99, s104: light frames
    read 1.3 to 2 ms past it, GPU 12 ms, drawn 1.6 to 1.8 ms late). It now ends what is missing before the retrace,
    and out of its last 2.5 ms. Not seen to fire on its own in these runs (no such episode in b139/b140).
  - Input delay on e19e703 (both kernel and room fixes; the mark check changes only which polls wait):
    40.4 ms median, 276 of 276 presses 3 refreshes, 0 frames shown twice (b139 `lat_f`, run 20261201-140446).
  - **A desync in b140** (run 20261201-141206, game 4, Luigi against Luigi on Pokemon Stadium): the replays first
    differ at frame 5567; the Wii's soft checksum at 5691 (536e003d against 536d003d), 0 hard. It is the Stadium
    kind (b126h, and the verify stops at 0x80dcXXXX) by its stage; whether the mark check made it likelier is not
    known. Stadium games since b126h: about 230, this the only desync. Open.
    **Read byte for byte (2026-12-02): the game never parted.** Player 1's x differs in its last bit at frame
    5567 (c1d7b51a against c1d7b519) and in the next frame's pre-frame record, and nothing else in either
    replay differs in any record to the game's end (7,808 frames). Player 1 was standing on Stadium's moving
    ground (ground 42, y 21.0001, x swinging -29.7 to -26.7 over 10 frames). The rollbacks before it were 1
    and 2 frames deep. So it is not b126h's kind (an item 4 frames ahead, fighters equal): one float of a
    position on moving ground rounded another way once and put right the next frame. Not looked into: what
    on Stadium's moving ground the Wii computes from (a value a load did not give back, or the hardware's and
    Dolphin's floating point).
  - Not covered: 2 of the 10 episodes had no wait (s86's one-off 25 ms pass, s31's heavy 2-loop passes at 85 ms),
    and s18's waits of 11 to 13 ms at 85 ms (b130b) are not explained.
  - **The soak (b141, 763d998: 70 ms s40 to s51, 85 ms s52 to s57, 102 games; s47 played none, UDP 51450 held by
    something else for its 46 minutes):** A = 0 in every run; desync 0 (17 Stadium games); REAL in play 1 against
    b137's 14 in 183 games. That one had no wait: c85s57 game 1 (Ice Climbers, Pokemon Stadium) at frame 306 (run
    20261201-181556): a frame with no rollback of 16.6 ms, then passes of 3 loops (2 frames run again) of 16.7 and
    14.6 ms, the second read 2.8 ms late. With a late frame in the start window it was the second in 10 s, and the
    game stepped down to step 1 there (8.3 ms more lag for the rest of it; its read ended at 15 ms, `earl 15000`).
    The ruler counted it at console timing: the `rb w` line is cut at 63 characters and lost the step's digit
    (180dd0a reads `earl` too; 1 game so in each of b137 and b141). PC 845 a minute at 70 ms (11 runs), 2036 at 85
    ms (6), on new seeds, so no before to set against.
  - **The 85 ms "heavy pass" is mostly the step.** `rb p` counts a pass over when its own work, from the frame's
    start to its end, passes 16.68 ms. Of b141's 151 such passes with 3 loops at 85 ms, 85 are in the four games
    played at step 1 (s53 g2, s54 g6, s56 g2 began there, the ping 85.7 to 85.9 ms being on the step's line; s57 g1
    stepped down), where a frame with no rollback averages 14 ms against 6.5 to 7.5 (a Yoshi game alike): the step's
    earlier read holds each frame. In games at step 0, 3-loop passes over a refresh: Ice Climbers 20 of about 900,
    Peach 46 of about 600, the rest 0 to 14.
  - **No more pages to take with look-first stores (census b142, run 20261201-225446, 85 ms, Ice Climbers and
    Peach on 763d998).** Of the first writes to a sampled capture's pages, 22% left the page as it was: about 9 of
    190 pages a capture, the largest writer about 4 (fn_80192938 from ftParts_80074D7C, then HSD_JObjMakeMatrix,
    HSD_JObjSetMtxDirtySub). All of them would save about 0.15 ms a pass. The rest of a capture is real change.
- **b137: the candidate merged with 1.8.3 (cand-183 cdde75f), 183 games, 0 desyncs; 70 ms has 5 episodes of the
  Wii's own** (2026-11-30/12-01, the marker build; `build/night/b137.txt`, runs 20261130-223816 to 20261201-041844,
  the ruler in `b137.ruler.out`. No 1.8.1 arm: a soak of the candidate on new seeds.)

  | Ping (seeds) | Games | Games at console timing | PC rb a minute (range) | Slow polls | REAL | Desyncs |
  |---|---|---|---|---|---|---|
  | 70 ms (93-110) | 108 | 108 / 108 | 865 (612 to 1068), depth 1.00 | 25 | 10 | 0 |
  | 85 ms (111-115, 119-124) | 66 | 61 / 66 | 2031 (1975 to 2093), depth 1.00 | 67 | 4 | 0 |

  - Input delay (1 delay frame, about 46 ms): 40.3 ms median (38.9 to 40.4), 250 of 259 presses 3 refreshes and 9
    of them 2 (a refresh sooner: the split seen on 2026-11-23 in old builds too, put down to that night's setup;
    b125 had 250 of 250 at 3); 0 frames shown twice or skipped in 2.6 minutes of play. The median passes (40.4
    within 0.2); the split is not the same as b125's, so the probe is worth one more run before a release.
  - Check for Updates before the games (`--update-first`, the "up to date" answer): result 1, then 2 games, 2
    MATCH. Teams lobby (net 30,3): 3 games, 6 of 6 Dolphin replays match.
  - **Episodes**, each against the PC's sends (`epgap3.py`, with the end-of-game filter on the game's frame; v3
    filtered on `rb ev`'s count of frames shown and so dropped episodes late in long games): none follows a PC send
    gap over 21 ms, so none is excused. 70 ms: s93 g2 frame 7473, s95 g2 2284, s99 g1 3563 (2 episodes, 4
    frames), s104 g4 4797; 85 ms: s121 g4 7912. s113 g4 frame 4093 is the switch at the game's end (a game of 4108
    frames), not play. In `rb_ev.py` each is the known kind: 1- and 2-loop passes that run past the refresh, read
    10 to 16 ms plus work 7 to 18 ms (s93: one 1-loop pass of 33.3 ms, read 15.7 and work 17.6).
  - Against the earlier 70 ms soaks of the same engine (b125r 2 of the Wii's own in 108 games, b130b 0 in 48),
    5 in 108 is more. The merge changed no engine code (`g_online_boot.bin` byte-identical) and 13 lines of
    `so_netplay.c` that a harness game never runs, so this is seed variance in the same open problem: the 70 ms
    rule is not met either. 85 ms with stalls excused is now 8 frames in 234 games (4 episodes).
  - Seed 118 played nothing (45 minutes on the menus): it gives the bots 0xED and 0xEE, the menu tests, like 116
    and 117. `run_sweep.py` now refuses 116 to 118 (cand-183 b7ad9c4).
- **b130b: the candidate against 1.8.1 on new seeds, interleaved: better at 70 and 85 ms, the 100 ms cell still
  open, and 85 ms still has stutter** (2026-11-29, N = exact-catchup c68335e's marker build, M = 1.8.1 64cfcee,
  each seed N then M; `build/night/b130b.txt`, runs 20261129-025034 to -075023, 32 of 32 played, the ruler in
  `b130b.ruler.out`; its table printed empty, the numbers below are summed from its per-run lines.)

  | Ping (seeds) | Games | Games at console timing N / M | PC rb a minute (depth) N / M | PC frames rolled back a minute N / M | Slow polls N / M | REAL (N) | Desyncs |
  |---|---|---|---|---|---|---|---|
  | 70 ms (51-54) | 48 | 24 / 19 | 596 (1.00) / 1860 (1.00) | 596 / 1860 | 0 / 0 | 0 | 0 |
  | 85 ms (18 28 38 19 29 39) | 72 | 35 / 3 | 2034 (1.00) / 2110 (1.00) | 2034 / 2117 | 29 / 65 | 14 | 0 |
  | 100 ms (16 26 36 17 27 37) | 72 | 1 / 0 | 1953 (1.23) / 1859 (1.78) | 2395 / 3305 | 96 / 38 | 13 | 0 |

  - **70 ms: the PC rolls back a third as often as on 1.8.1** (513 to 713 against 1760 to 1954, every seed), and
    every game kept the console's timing. 0 REAL. This cell passes.
  - **85 ms: PC rollbacks 4% fewer, on 5 of 6 seeds; 35 of 36 games at console timing against 3.** It passes the
    PC rule but not "0 REAL at 85 ms and under": 14, of which 10 in s29 (run 20261129-060644).
  - **100 ms: the PC rolls back 5% more often than on 1.8.1, on all 6 seeds (1921 to 1975 against 1829 to 1892),
    and 31% shallower** (1.23 against 1.78 frames; frames rolled back 28% fewer). The same as b125r's 3 seeds:
    by the acceptance table's count of rollbacks this cell is still open. Slow polls 96 against 38 (s17 30).
  - **The episodes, against the PC's send gaps** (`epgap2.py`, 10 of the 27 REAL with a readable frame):
    - s29 g1 and g5 (85 ms): 26 frames after a PC gap of 33 and 35 ms. Dolphin's stalls, as in b125r.
    - With no PC gap in the 900 frames before: s36 g1 frame 1615 (100 ms, Yoshi's Story), s17 g1 frame 1667
      (100 ms, Final Destination), s18 g3 frame 3218 (85 ms, Dreamland). The Wii's own.
    - Others are within the game's first 40 frames, where the PC's gaps at frames 10 and 32 come every game.
    - Of the 8 games with an episode, 4 are Ice Climbers (the bot plan's Battlefield replaced, per the report:
      Yoshi's Story twice, Final Destination, Stadium). Not yet looked at.
- **b125r: the merged candidate against 1.8.1, 0 desyncs; its stutter is Dolphin's stalls but for 2 episodes**
  (2026-11-27/28, N = exact-catchup c68335e's marker build, M = 1.8.1 64cfcee; `build/night/b125r.txt`, runs
  20261127-193403 to 20261128-042046. At 70 ms the release's arm is b113, the same seeds, not interleaved. The
  latency checks are b125's runs 20261127-191115 and -191608.)

  | Ping (seeds) | Games | Games at console timing N / M | PC rb a minute (depth) N / M | Slow polls N / M | Desyncs |
  |---|---|---|---|---|---|
  | 70 ms (18) | 108 | 108 / 71 (b113) | 776 (1.00) / 1880 (b113) | 35 / 18 (b113) | 0 |
  | 85 ms (6) | 36 | 31 / 7 | 2042 / 2128 | 43 / 54 | 0 |
  | 100 ms (3) | 18 | 2 / 0 | 1950 (1.30) / 1869 (1.82) | 49 / 44 | 0 |
  | 46 ms, 1 delay frame (6) | 36 | 36 / 36 | 0 / 0 | 0 / 0 | 0 |
  | 70 ms shield soak (4) | 24 | 24 | 224 | 0 | 0 |

  - Input delay: 1 delay frame 40.4 ms median (40.3 to 40.4), 250 of 250 presses 3 refreshes; 2 delay frames at
    70 ms 55.6 ms, 289 of 289 presses 4 refreshes; 0 frames shown twice in either.
  - **100 ms: the PC rolls back 4% more often than on 1.8.1, on all 3 seeds** (1957/1870, 1930/1870, 1964/1867),
    but 29% shallower: frames rolled back a minute 2,535 against 3,402. The same as on 2026-11-24 (1980 at 1.14
    against 1870 at 1.57). Under the acceptance table's "never more" this cell is open; by frames rolled back it is
    better.
  - **REAL (1.8.1 has no count; its stutter is on the capture card only):** 70 ms 23 in 108 games, 85 ms 7, 100 ms
    9, the soak 4. 12 episodes in play. **With the episode's logic frame against the relay's** (`epgap2.py`, below),
    9 of them come 7 to 41 frames after a PC send gap of 37 to 55 ms (Dolphin's stalls), each a chain of 3- and
    4-loop passes of 17 to 22 ms. The Wii's own are 2: 70 ms s88 g2 (a wait through the retrace, 6.5 ms, then 12.3
    ms of work) and 85 ms s31 g1 (a 2-loop pass of 20.8 ms); one more at 100 ms (s33 g2, 3 loops, 20.9 ms). The
    soak's 4 are both games' last frame (the event at frame 8360 of a game of 8359; 8249 of 8248): the switch at
    the game's end, GPU 10.3 ms, not play. The ruler counts them.
  - **`epgap.py` (v2) compared the wrong frames:** it took the episode's frame from `rb ev`'s count of frames shown
    and matched it against the relay's logic frames, 670 to 1,355 apart. Its "no PC gap" missed stalls. `epgap2.py`
    (the session's scratchpad; to go into tools/sweep) uses the shown logic frame. Over b112 to b124 again: 72
    episodes, 29 after a PC gap, 43 without. Of the 34 without whose frame reads cleanly, Pokemon Stadium 14 and
    Final Destination 12: the stage finding below holds; its counts (57) are the old script's.
- **The Wii's own episodes come with stage events: Stadium and Final Destination** (2026-11-27, from the
  replays; no new run). All 57 episodes since b112 with no PC send gap over 35 ms before them (`epgap.py` v2 over
  b112, b114, b118, b120, b121, b122 and b124; recounted in b125r's entry above: 34 with logic frames), by stage,
  against the frames played in those batches:

  | Stage | Episodes | Frames played |
  |---|---|---|
  | Pokemon Stadium | 23 (40%) | 24.2% |
  | Final Destination | 22 (39%) | 21.4% |
  | Dreamland | 4 | 22.3% |
  | Fountain of Dreams | 4 | 17.5% |
  | Yoshi's Story | 3 | 11.6% |
  | Battlefield | 1 | 2.9% |

  - **Stadium's are at a fixed point of its transformation:** 11 of the 23 come 119 to 125 frames after the
    transformation's state 3 in the replay's stage events (0x41), 8 of them exactly 122; one more 89 frames
    after its return to normal (b124 s89 g4). Stadium as Slippi's online modes play it is often frozen (no
    transformations); Direct is not.
  - Final Destination has no stage events in the replay; its 22 episodes show no cycle in frame number
    (the best period's concentration, 0.47, is what chance gives over 3,700 periods with 22 frames).
  - **They miss by under a millisecond:** b124's 8 waited-then-CPU late frames were drawn 0.0 to 0.9 ms past the
    retrace (one 1.6), copied 1.2 to 2.4 ms before it (`rb ef`). The constraint is read + work + GPU within the
    field, and the frames before them took 3 to 7 ms: the work is a one-off spike, and the spike is the stage's.
  - **Correction:** "a tighter cap costs PC rollbacks" (b124's reading, from 2026-11-22's 110 against 356 a
    minute) compares waits with none. b114 and b124 cut the waits that got the input from 90% to 82% with the PC's
    rollbacks flat. What a cap ending the waits sooner after the retrace gives up is not measured; b126's
    `rb wr`/`rb wx` count the waits by where they ended.
  - **Next:** b126 (the heavy build, stutter-zero 4229775): where every frame over 9 ms spends its time, by
    sampled code, on Final Destination, Stadium and the seeds' stages; and each late frame's pass by part
    (captures, loads, background faults, EXI calls, the game's own).
- **b124: b114's floor and b112's measured GPU part together, on the ring fix: fewer late frames, 0 desyncs**
  (2026-11-27, FG = `wait-fg` 335a8ea, which is the ring fix's marker build 2f64d3e plus 702ab82 and ba61d59, against
  D2 = 2f64d3e. 18 seeds at 70 ms, interleaved, 108 games an arm, the ordinary bots; runs 20261127-082324 to
  -141329. Latency check on FG: run 20261127-081830.)

  | | FG | D2 |
  |---|---|---|
  | REAL (the ruler) | 8 | 19 |
  | Episodes after a PC send gap over 35 ms (`epgap.py` v2) | 0 | 1 (s93 g2, 42 ms: a 3- and 4-loop chain, 6 REAL) |
  | **The Wii's own episodes** | **4** (s99 g2, g4; s84 g2; s87 g1) | **7** |
  | of them waited through the retrace, then the CPU's work over | 4 | 4 (s89, s91, s87, s95) |
  | waited, then the GPU over (8.5 to 11 ms copy to drawn) | 0 | 2 (s84 g1, s97 g6) |
  | runs of 3-loop passes, no wait | 0 | 1 (s99 g1) |
  | Near misses (`rb vl` bins 3, 7, 8) | 2,113 | 2,779 (−24%; fewer on 13 of 18 seeds) |
  | PC rollbacks a minute (mean of the runs) | 782 | 778 |
  | Games at the console's timing (of those whose step lines came) | 105 of 105 | 106 of 106 |
  | The Wii's rollbacks a minute (`report.md`) | 1,107 | 1,037 (+7%, the same depth) |
  | Early renewals | 170,157 | 143,496 (+19%) |
  | Waits / that got the input | 190,103 / 81.6% | 199,682 / 90.1% |
  | Desyncs | **0** | 0 |
  | UCF's ring at the Wii's loads (`rb fu`, 106 games an arm) | 149,288 ok, 0 not | 132,935 ok, 0 not |

  - The input delay check on FG: median 40.4 ms (10% to 90%: 40.2 to 40.4), all 249 presses in play 3 refreshes,
    0 frames shown twice or skipped in 2.6 minutes. The same as the release.
  - Every run played its 6 games and every replay matched; the 2 or 3 games an arm without step lines lost
    log lines, not games.
  - **What G adds to b114's F:** no GPU-over episode against D2's 2 (and b112's C's 2): consistent with b112,
    not shown at these counts. What F adds is b114's again: fewer near
    misses, more Wii rollbacks and early renewals, the waits shorter and getting the input less.
  - **F's desyncs are not repeated on the ring fix:** F had 2 in 138 games (b102 s12, b114 s84, both shield SDI on
    the Wii's own player, both after early renewals); FG has 0 in 108, with 19% more early renewals than D2. That
    fits the ring as the cause (an early renewal rewrites the ring's byte 9, the load did not give it back), but
    108 games is not proof.
  - **FG's four episodes are one kind:** a wait of 5.5 to 6.4 ms that ran through the retrace, the pass starting
    2.6 to 3.3 ms after it, 11.7 to 12.8 ms of work, ending at 14.9 to 15.3 ms: late by a hair. Two are 2-loop
    passes (s99 g2, s84 g2), a rollback the waited input brought, and two are 1-loop (s99 g4, s87 g1), heavy
    frames with no rollback. D2's four of this kind are all 1-loop. So leaving a rolling-back input for the next
    frame would reach at most 2 of the batch's 8; the larger part is a heavy 1-loop frame (10 to 13 ms) after a
    wait that ended past the retrace.
  - **The codeset in play, over 212 games (`rb fk`, ordinary bots): UCF's ring is the only game state in it.**
    Chunks of 512 bytes that changed, by offset in the codeset (1.8.1's netplay.gct, 0xE638 bytes of codes):
    - +0xF600 and +0xF800 in every game: past netplay.gct, the test bot (appended last);
    - +0x2400 (45 games) and +0x2600 (33): Slippi's replay-recording statics, a word inside each code reached by
      a `bl` backwards (which `gctdata.py`'s forward-only scan misses): SendDreamlandInfo (80211bf8, the wind
      last sent), SendStadiumInfo (801d4fd8) and AllocSceneBuffer (801a4cb4). They decide which stage events
      go into the replay, not the game;
    - +0x600 (21 games) and +0xC00 (1): UCF 0.84's DBOOC SquatRv Fix (800D65EC) and Shield Drop (800998A4),
      whose shared routine converts a float with `stfd` into its own body and reads it back at once: scratch,
      nothing kept from one frame to the next.
    So the ring fix covers the codeset's game state; a Wii replay may differ from Dolphin's in a Dreamland or
    Stadium event after a rollback, which is a replay matter only (not looked at).
  - At about 4 against 7 episodes, the REAL gap alone is within chance; with the near misses (−24%, as b114's
    −41%) and no GPU kind, FG is the better build on every stutter measure. The Wii's +7% rollbacks are 1-frame
    and on time (fewer near misses), which the bar allows only with zero added late frames: there are fewer.
- **b123b: the ring check proven both ways** (2026-11-27, 579cb85 fix against 70eae36 off, `rb fr` not sent, shield
  bots, 70 ms, s42, 3 games each; runs 20261127-142355 off, -143409 fix). 0 desyncs, all 6 replays match.
  - **Off: 3,130 loads, 0 gave back their frame's ring** (4 an older timeline's, 3,126 neither). Every other word
    checked (`rb fs`) was ok at all 3,134 loads. So without the fix the Wii's ring is wrong after nearly every load.
  - **Fix: 1,716 loads, all ok.**
  - The codeset is 0x11360 bytes (70,496) in this build; +0xF600 is inside it, in the test bot's place; +0x2400
    (SendDreamlandInfo) changed in the Dreamland game, as in b124.
  - A wrong ring after every load gave no desync in 3 games: it matters only when UCF reads it (a shield drop or
    a dash back on the frame after a load), which is why the desyncs it causes are rare.
- **b123** (ring-check 2f64d3e against ring-check-off b21ce9d, shield bots, 70 ms, s42; runs 20261127-075440
  off, 3 games, and -080335 fix, 6): **the instrument mostly lost its reports.**
  - 0 desyncs in 9 games.
  - The off arm's log has no game's report at all, the fix arm's 2 of 6: `rb fr`'s 256 lines a game (shield bots
    fill it) crowd out the rest. With the ordinary bots the loss is small (b120: `rb sh` in 105 of 108 games), but
    b122's shield-bot reports are incomplete (`rb sh` in 4 of 6 in s42), so its counts above are partial.
  - What came: the fix's 129 loads all gave back their frame's ring (`rb fu` 108 and 21 ok, 0 stale, 0 other),
    and its 3,276 captures matched. One codeset chunk changed in play, at +0xF600 (71 and 38 of its visits),
    past Slippi's own netplay.gct (57,576 bytes) and SlippWii's online codes: most likely the test bot (autoplay,
    7,232 bytes, appended last), which keeps its state inside itself. Nothing else in the codeset changed in play.
  - Not shown: that the check sees a wrong ring (the off arm reported nothing). b123b reruns both arms with
    `rb fr` not sent and the codeset's size in `rb fk` (579cb85, 70eae36).
- **b122** (ring-shield 34ef7a1 = load-log fadd4ef plus the fix, the shield bots at 70 ms, seeds 42 to 45, 24
  games, runs 20261127-035112, -040809, -042324, -043919): **0 desyncs** in 24.
  - The ring was found in every report line (`er` ends in `u`, 8 of 8).
  - Wii copies: 2136 in hitlag, 60 with UCF's check open, **0 that split the two ring models**. The shield bots
    give about 5 times b121's hitlag copies a game but not more split copies, so b122 did not exercise the fix
    on a Wii load either.
  - `RING=rewound` against the Wii's replays: 557 steps, 0 missed, 63 extra (the sim's own, as in b121).
  - So the fix is still carried by the mechanism, not by a measured load. b121 had no split Wii copy in 144
    games either; the four known ones are the four desyncs of b105, b114 and b120. Measuring it directly needs
    a test that forces the case (a load landing inside shield hitlag with a stick flick), not more games.

**What the heavy frames are** (`rb ph`/`rb pt`/`rb pa`, b99 and b100). Phases are counted from just after the
retrace's handler (`last_retrace_tb`).
- **At 70 and 85 ms, at the console's timing (step 0):** ordinary frames with no rollback mostly start 8 to
  12.5 ms into a refresh and end 0 to 2 ms after the next retrace. At 70 ms, in games with many early renewals,
  a second group starts 0 to 4 ms after a retrace and ends 4 to 8 ms after it (run 20261125-003223, games 3 to
  5: up to 2614 of about 5000). The frames over 8 ms are nearly all of the first kind, ending 2 to 6 ms after
  the retrace. Almost none has a pad read inside it (`rb pt` "in", 0 to 11 a game). They are the long tail of
  the frame's own work, not something holding them at a fixed moment. The heaviest is 7.1 to 11.8 ms a game.
- **At 100 ms, and in the 85 ms games off the console's timing (step `0x11`):** every frame over 8 ms (1192 to
  5472 a game) starts about 2.2 ms after a retrace and ends within 11 µs of the next. Those are holds until the
  retrace, by the timing step. That is why `pk` reads 14.48 ms in every 100 ms game. Not stutter.
- **So the episodes' mechanism stands as described in the section below.** A wait that goes through the
  retrace starts the frame late. The cap allows the recent peak frame plus 3.5 ms, and the peak falls 1 ms a
  second. A tail frame heavier than the decayed peak then misses its refresh.
- **The wait histogram** (b98, `rb wg`/`rb wm`):
  - at 70 ms most waits that got the input took 4 to 7 ms;
  - at 85 ms most miss, but in some games inputs arrive at 7 to 9 ms;
  - a cap that stops waits at the retrace would lose those, and those waits are what keep the PC's rollbacks
    down (110 against 356 a minute at 70 ms, 2026-11-22).
- **Not tried yet:** a slower-falling peak, or a peak from the game's tail rather than the last seconds. It needs
  an A/B with PC rollbacks on the same seeds, since REAL is now 0 on both arms' likely seeds.

**A desync at 70 ms on X** (run 20261124-223701, game 1, frame 2374):
- The checksums differ from 2374, 4 of 1891 frames compared. Seed and setup are the same as the replay's, and so
  are the opponent's inputs (12 of 12, `tools/desync_compare.py`, fixed to take the game's own setup line from a
  whole run's log).
- So the Wii's game went another way by itself.
- Just before it, 2370, 2371 and 2372 were polled within 16 ms (an early renewal at 2371), the engine loaded
  2371, and the Wii's own stick turns from +1 to −0.97 at 2371.
- The pad queue never passed 3 (`pq`), so it is not the pad-queue overflow of the Multishine review.
- The game then ended in "No contest" from the Wii's port (the replay's game end, method 7), 3 frames on, as
  did the frame-2804 game; every other game ends by stocks. So the desync ends the game: both desyncs are in
  play (stocks 4 to 3 here), not caused by a game's end.
- Not known: whether the Wii played the pad it sent. `--no-mirror` runs keep no replay of the Wii's own game.
- One in-play desync in about 2,270 games since 21 November, the other being 23 November's at frame 2804, which
  had no such burst.
- Next: a soak with the Wii's replay (`--mirror`, `tools/slp_compare.py`) to catch one with both sides' inputs.

### What the remaining odd steps are, and catch-up made exact (2026-11-24)

Measured on branch `exact-catchup` and the diagnostic builds under it. All runs: 2 delay frames, bots,
capture card, 6 games each.

**The capture card's odd steps are three different things.** Marker builds now count, on the Wii, every
frame shown again or skipped in play (`rb sh`, from `HSD_VIDrawDoneXFB`), and log each one with the four
passes before it (`rb ev`: loops, time, input wait, pad queue). Over 48 games (b92, b93):
- **Nudges, not stutter.** 4 games had frames ending a line early (`ndg` > 0): 9 card odd steps, none
  seen by the Wii. A LAN run with no rollbacks at all still showed them, only in games with nudges. This is
  the card's sampling changing phase (`decode_marker.py` filters it only in trace builds, which log where
  nudges stop). Open: whether a TV shows the one-line moves (players' "slight vertical shift").
- **Real, seen by the Wii:** 8 of the other 10 card odd steps. 1 pair unexplained (run 20261124-173613,
  game 4).
- Score stutter with the Wii's count (`build/night/ruler.py`, REAL), not the card's.

**Most real in-play skips were catch-up advances nobody owed.** The kernel made up a refresh when the
time between `0xB0` polls, less a refresh each, added up to 3/4 of a frame. The input wait and the pad
read's moves add to that with no refresh lost. At 70 ms (b92, b94): 12 advances in 84 games, each a
frame never shown, with no frame late before it, and those games ran 4 to 5 frames more than their
refreshes (2 to 3 otherwise). Each one matched the kernel's count, game by game. None at 85 ms or on the
LAN.

Fix (`072da72`): the engine counts what really loses a refresh. That is a pad renewal put off during a
rollback that finds one put off already, since the two renew once (`T_LOST`). The kernel makes up only
those. On the same 4 seeds (b95, 24 games): 0 catch-ups, 0 refreshes lost, 0 desyncs. PC rollbacks
unchanged (85 ms 1974/2072 a minute, 70 ms 647/684). Real in-play events at 70 ms: 2 episodes, against
the same seeds' 7 skips and 2 episodes before (b94).

**What is left: the input wait before a heavy frame.** Every remaining episode follows the same steps:
1. The engine waits 5 to 9 ms for a late input.
2. The next frame is heavier than the wait's cap allowed for: 8 to 13 ms with no rollback, where a
   frame usually takes about 4, or a pass with a frame run again. The cap allows the recent peak plus
   3.5 ms. What makes a frame with no rollback take 10 ms or more is not known yet.
3. That frame comes up a refresh late, and the engine skips one frame to get back on time.

That is 2 in 24 games on b95's seeds, and 3 in 36 on b94's. To size a safe cap, the diagnostic branch
`wait-hist` (`d5f4e5c`) logs the waits by ms, got and missed, and the heaviest frame per game. It has not
been run yet.

**The ruler's REAL still counts a game's last frames.** A third pair on b95 (run 20261124-201121, game
5) sat 2 frames before the game's end: the same wait and heavy frame, but under GAME!, where the capture
decoder does not count either. The ruler meant to leave those out, and cannot yet: `rb ev` gives an
event's place in the engine's frame count, which runs ahead of the game's length ("game over: N
frames"), while `rb sh`'s last number (the first event in play) is in the game's own count. (Fixed in ae94c25:
`rb ev` stores the game's count, and `tools/sweep/ruler.py` drops events from 30 frames before a game's end.)

### 1.8.1 against the simplified build on the capture card (2026-11-24)

The same eight configurations on both, 6 games of 3 minutes each, the frame marker and the capture card,
both with the engine built for size (1.8.1's bot build fits no other way, see below). Odd steps are
pictures whose frame step is off the card's rhythm, at the start (frames under 300) and in play; runs
20261124-073544 to -103822 (`build/night/ruler.py`).

| Ping, delay, seed | Odd steps 1.8.1 (start/play) | Simplified | Games at the console's timing | PC rollbacks a minute (depth) |
|---|---|---|---|---|
| 85 ms, 2, s11 | 10 (6/4) | 3 (3/0) | 1 → 6 of 6 | 2072 → 2000 |
| 85 ms, 2, s21 | 6 (2/4) | 3 (3/0) | 0 → 6 of 6 | 2156 → 2024 |
| 70 ms, 2, s12 | 2 (0/2) | 6 (0/6) | 6 → 6 | 1844 → 423 |
| 70 ms, 2, s22 | 8 (0/8) | 4 (0/4) | 6 → 6 | 1994 → 748 |
| 100 ms, 2, s13 | 5 (4/1) | 0 | 0 → 0 | 1870 (1.57) → 1980 (1.14) |
| 100 ms, 2, s21 | 9 (3/6) | 0 | 0 → 0 | 1911 (1.8) → 1962 (1.25) |
| 56 ms, 1, s25 | 16 (8/4) | 3 (3/0) | 1 → 5 of 6 | 7 → 3 |
| 46 ms, 1, s24 | 9 (7/2) | 1 (0/1) | 3 → 6 of 6 | 0 → 0 |

65 odd steps against 20, no desync in 96 games; both builds with the engine built for size. The gap is at
85 ms, 100 ms and 1 delay frame. At 70 ms three more pairs of runs (seeds 12 again, 31, 32: 8/0/6 against
2/1/3; PC 1881 to 2031 a minute against 421 to 648) make five each: 24 odd steps in play against 16, so
no difference shown there. The same seed and build vary from 2 to 8: a single cell decides nothing. The kernel's slow polls (over 20 ms) are more on the
simplified build at 85 and 100 ms (2 to 8 a run against 0 to 5), but all of them fall in frames 82 to 150
and are 20 to 25 ms; 1.8.1's are 30 ms, at frames 169 to 360. At 100 ms the simplified build's 7 and 4
slow polls show no odd step on the picture. The 70 ms odd steps of both builds are hold-then-skip pairs
in mid-game; on the simplified build some line up with the engine's direct skips (`dir 2/1/…` against
the usual `1/0/9`), others do not show in any counter. Two traced runs of the simplified build at 70 ms (20261124-123626, -124820,
12 games) have 4 such events in play: 2 after a run of input waits of 4 to 5 ms (`input_wait`; the frames
took 17 to 19 ms from the read to the screen until one missed its refresh: 3 frames at a refresh more,
then a skip back), 1 after the disc was busy at three polls, 1 with nothing near it. The traces' long
holds (45 refreshes) are each game's end, not play.

### Verify stops on Pokemon Stadium (2026-11-24)

The candidate (8d1e205) with `--verify` (the engine built for size: the player's engine with the verify
code overflows the kernel's code region by 468 bytes) at 85 ms: 3 of about 23 games on Pokemon Stadium
stopped on `rb VERIFY` (a load put a byte back that differs from its copy) at frames 842 to 1265, at
0x80dc3281, 0x80dc3b03 and 0x80e47017 (runs 20261124-132053, -133354, -140043), and none of about 35
games on other stages. 0x80dcXXXX also stopped verify runs on 4 and 5 November. Plain Stadium games on
the capture card (18, runs 20261124-143306 to -145537): no desync, no freeze; odd steps 1.8.1 10 against
the candidate 5 on the same seed. Not explained: likely the stage's transformation, whose files arrive
by ARAM transfers that finish in real time (Melee's lbArq lists, 0x804316C0-0x804318B0, are rewound by
our savestates; an independent project, Multishine, leaves them out and runs Stadium's switches in
lockstep). Nothing a player sees has been tied to it.

### Two changes that came out again (2026-11-24)

- **Early rollback's delay buffer slot** (branch `er-slot`, ea84044, after the desync of 23 November
  at frame 2804: same opponent inputs, the Wii's own game went another way). `er_pad` wrote the real
  pad only into the slot recorded at the renewal's exchange, and only if the buffer's index had moved
  since. With 1 delay frame the buffer has one slot: the index never moves, the pad was never written,
  and every game of a latency check desynced between frames 95 and 245 (run 20261124-104802; the
  same build at 2 delay frames, 24 games: none). The old rule (the slot before the index now) has 0
  desyncs in every 1-delay-frame run since. The frame 2804 desync is still unexplained; a change to the
  delay buffer needs a 1-delay-frame run before anything else.
- **The read from early in the countdown** (branch `opening-read`, e0f9e5e: from frame 40 the read stood
  where the early read starts, up to 7 ms, not 2 ms). 85 ms: 4 and 4 odd steps against 3 and 3; 70 ms:
  3 against 6; 100 ms: 0 against 0; slow polls about the same. No gain that the run spread doesn't cover.

### Measuring 1.8.1 on the capture card

1.8.1 has no `--rollback-marker`. A test branch (`ruler-main`, never for release) backports it. 1.8.1's
bot build fits its codes' region only with the engine built for size (the harness's default with the
delay buttons), the text fix out (`--no-text-args`) and the panic and OS report hooks out
(`--no-crash-report` on that branch). Without the delay buttons, or without its crash reporter, 1.8.1's
bot never leaves the character select. 1.8.1's latency build does not link on its own commit
(`_savefpr_28`: the bot needs libgcc's register saves) and does not fit on the test branch; its input
delay is the one in this page's earlier checks (40.4 ms at 1 delay frame).

The kernel's "0xE0 of frame N, not an early renewal's" lines, six a game in every run, are the long
input wait's pads sent ahead (`input_wait`, from frame 120), not early rollback: harmless.

### What the simplification took out (2026-11-23)

After the night of early rollback, a pass for fewer moving parts: one behaviour, rules a player can be
told, fewer settings. The last commit with everything below as it was is 0db08e5.

**The number carried from game to game** (`deep_carry`, `early_carry`, `direct_end`'s rules). The
engine counted each game's passes too long for its timing step (over 19 ms at step 0, 27 at step 1),
and at its end made a number for the opponent: half of the old one, two for each such pass, 8 more
if a run level ended in play, 8 more if over 1 pass in 16 was a rollback of two frames or more. Over
2, the next game began a step down (8.3 ms more lag), and the same for step 1 against a refresh
behind. It came from 2026-11-10, when heavy games at 83-100 ms lost their level run in the first
second of play, and it kept the next games from stuttering into the step. What it cost: a game's
lag hung on the games before it, by nothing a player could see (AGENTS.md: "a hidden one that makes
one game differ from the next is not"). With early rollback the passes after the read take 7-10 ms
where they took 14-16, and the number mostly fired after clean games: at 85 ms on seed 11, two clean
games with one long pass each sent the next to step 1; on seed 21 (2026-11-23, the default build),
two of six games began at step 1 for the game before, in each of two runs. Now each game begins at
the step its ping gives, and only a frame late in it moves it. With it went the rule that stepped a
game down at the countdown for passes too long by then, and `DIRECT_STEP_START` (a late frame in the
first 4 s of play was a step down at once). In their place one rule for every game, with early
rollback on or off: a frame late before frame 420 (`DIRECT_CALM`) puts the game level again and
never steps it down; after that, a second within 600 frames is a step down for the rest of the game.
`deep_game` stays, as the report's count of long passes; the report's `dir` field lost the carry
(`dir skips/overruns/behind/long passes/step`).

**Settings that were experiments, now constants** (same values, no change in play): `pad_echo_us`
(`PAD_ECHO_US` 8000), `pad_echo_ping_ms` (`PAD_ECHO_PING_MS` 50), `pad_echo_step_us`
(`PAD_ECHO_STEP_US` 5000), `rollback_skip_at_us` (`SKIP_AT_US` 19683), `rollback_steer_us`
(`STEER_TO_US` 6500). `rollback_early` stays as the one switch for early rollback (as
`rollback_direct` is for the timing steps): a problem report's off-switch, not a player's option.

**The start's steer was measured on its own, and kept, on thin evidence.** It had only been measured
together with early rollback. Early rollback on in both arms, 6 bot games a run, the frame number on
the picture:

| Net (ping), seed | Steer off: odd steps / PC's rollbacks a minute | Steer on |
|---|---|---|
| 38,5 (85 ms), 21 | 11, 9 / 1918, 1956 | 5, 2 / 2029, 2109; and 3 / 2025 on the simplified build |
| 38,5 (85 ms), 11 | 3, 5 / 1922, 1917 | 1, 3 / 1981, 1955; and 3 / 1986 |
| 30,5 (70 ms), 12 | 4, 2 / 602, 703 | 3, 4 / 334, 560; and 6 / 721 |

What it rests on is one game: seed 21's Peach game, at step 0, had 9 and 7 odd steps in its first
seconds with the steer off, and 5 and 3 with it on (in the on run with 2, that game began at step 1 by
the carry, so it says nothing). The PC's rollbacks at 70 ms are within the spread between runs (334 to
721 with it on). Every game at the console's timing in both arms (but those the carry moved), no
desync. Keeping it changes nothing for players; taking it out would be the simpler code, at the cost
of that heavy start. It is the most fragile piece (it names older frames in acks so that Dolphin's time
sync catches up faster; a change there in Slippi would undo it), so it stays a constant with these
numbers, and is the first thing to recheck, or to drop, after a Slippi update.

**The simplified build checked on the Wii** (f43d4b4, 2026-11-23 afternoon; 6 bot games a run to 3
minutes, the frame number on the picture; "before" is the default build 0db08e5 on the same seeds):

| Net (ping), seed | Games at the console's timing to their end | Odd steps | PC: rollbacks a minute | Before |
|---|---|---|---|---|
| 38,5 (85 ms), 11 | 6 of 6 | 3 | 1986 | 6 of 6; 1, 3 odd; 1981, 1955 |
| 38,5 (85 ms), 21 | 6 of 6 | 3 | 2025 | 6 of 6 and 4 of 6 (2 at step 1 by the carry); 5, 2 odd; 2029, 2109 |
| 30,5 (70 ms), 12 | 6 of 6 | 6 | 721 | 6 of 6; 3, 4 odd; 334, 560 |
| 30,5 (70 ms), 22 | 6 of 6 | 2 | 844 | 6 of 6; 0 odd; 531 |
| 45,5 (100 ms), 13 | 0 (step 1 by the ping rule, as before) | 0 | 1945 | 0; 1 odd; 1965 |
| 45,5 (100 ms), 14 | 0 (the same) | 1 | 1978 | not run |
| 25,3 (56 ms), 1 delay frame, 25 | 4 of 6 (2 over that delay's limit, 52 ms) | 0 | 5 | 4 of 6; 0 odd |
| 20,3 (46 ms), 1 delay frame, 24 | 6 of 6 | 1 | 0 | 6 of 6; 3 odd |

No game began a step down for the game before it, and none in 48 had a desync. At 70 ms the two builds
play the same (every game at step 0, where the carry never acted, and the constants unchanged), so the
PC's 721 and 844 against 334 to 560 is the spread between runs (the steer-off runs on seed 12: 602
and 703). Input delay check (1 delay frame, 46 ms): 40.4 ms median, all 253 presses 3 refreshes from
the reading to the picture, no frame shown twice (the one in eight a refresh sooner of the night before
was not there: the setup, as its controls said). Teams, 4 players, 3 games: every replay matches. A
soak, 28 games at 70 and 85 ms: all match, no failure.

Two more on the simplified build, the cases the pass changed most. Heavy mirrors at 100 ms (45,5,
seed 21, `--shift 0`), where the carry used to begin later games a refresh behind: all 6 games at
step 1 (the ping rule), 4 odd steps, all in the first game's first seconds (put level, no step), PC 1966
rollbacks a minute, no desync. Early rollback switched off (`rollback_early=0`, 38,5, seed 11), the
off-switch a problem report would use: 5 of 6 games at the console's timing (the first at step 1 by the
ping rule: its ping sat at the 85 ms limit, 84.9-85.1 ms), 2 odd steps, PC 2116, no desync; the old
build's off arm on seed 21 had 2 of 6, the next three games at step 1 by the carry.

**Left for later** (each a rewrite that a hand test should not wait on): the timing has several
adjusters that each act on the same thing, the Wii's place against Dolphin's clock: the second
packet's gap and its guard (`echo_steer`), the start's skip (`time_sync_skip`) and steer, the line
nudge (`vi_nudge`), the long wait for a late input (`input_wait`), and the timing steps. Two of the
night's bugs were two of them acting on each other. One owner for "where the Wii stands against
Dolphin" would be the next simplification. And with early rollback settled, the code only reachable
with it off can go.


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

**More controller polls, so the Wii's suggestions go out sooner.** It looked promising for the PC player
(the 1317 to 1139 above). Simulated at 86 ms, one run each, four polls a refresh left the PC 1.06 frames to run again an input and two
1.10 (J1227-076, -074): less than two runs of one build can differ by. On hold, because the console's polling is what
the input delay rests on, and a try needs a real controller. Two things are known. The game plays the controller's answer from 7.8 ms before the refresh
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
| The load done in the idle time before a frame, or a frame's work started early | Not built: it moves work without removing any, and a frame that is late already starts at once, so it cannot help passes that come back to back |
| Background copies in the first timing steps as well | A capture 0.33 ms shorter, an ordinary frame 0.25 to 0.8 ms longer (the faults). Left off there |
| Not animating materials, textures and shapes (`HSD_DObjAnimAll`) in frames run again | The profiler has 30% of a run-again frame there, but skipping it on every frame saved only 0.2 to 0.55 ms a frame. And it is not only looks: stages end platforms and collision on a material animation's end (Yoshi's Island 64's clouds, Rainbow Cruise's blocks; others not ruled out). Dropped |
| Why a load costs twice a capture | The copy engine reads MEM2 at 8.8 µs a page and MEM1 at 2.8; writes are 2.6 to both. Not the kernel's doing: the same with its loop at 1 or 2 ms. A copy of the newest capture in MEM1 would save about 6 µs a page, for the pages that fit in what is free there |
| Two sender threads, thread priorities | See "Network" |

About 320 KB is rewritten every frame and so is in every savestate: Melee's object pool, where the
game writes a counter into every process each frame and animations update. We took all of that as
real state that has to be saved. A good part of it is not.

**Who writes the pages a savestate takes (`build_online_boot.py --rollback-census`).** A capture
costs by the page (about 8 µs to save one, 14.7 µs to load it back), and a page is taken when any
byte of it was written. The census build write-protects a capture's pages after every 8th capture;
the first write to each faults, and the fault handler counts the writing instruction and its
caller. The report ("rb cq") ranks the instructions that put pages in savestates. In a match about
260 pages (1 MB) are saved a frame to hold about 20 KB of change, and the largest single group,
about 60 pages a frame, comes from stores that write the value that is already there: the drawing
code sets each texture's id, matrix id, coordinate and palette name (`HSD_TObjAssignResources`,
`HSD_TObjSetup`) and each TEV expression's register (`HSD_TExpSetupTev`) again every frame.

**Those stores look first (built and measured, not in a release yet).** For an online game the engine
replaces each of the 18 stores by a branch to five instructions: load the word, compare, skip the
store if it is the same. Nothing the game computes changes; a page is simply not written, so not
saved and not loaded. The patches go in at a game's start and come out at its end. Measured over 6
same-seed pairs of 4 bot games (both arms with the second pad packet):

| | without | with |
|---|---|---|
| Pages a capture, the heavy games (Final Destination) | 260 to 273 | 191 to 205 |
| A load | 3.7 ms | 2.9 ms |
| A capture | 2.1 ms | 1.7 ms |
| A pass with a one-frame rollback, Ganondorf and Peach | 13.0 ms | 11.7 ms |
| Wii slow frames, 30,5 / 34,0 / 45,5 (8 games each) | 7 / 2 / 18 | 0 / 0 / 11 |
| PC rollbacks a minute, 30,5 / 34,0 / 45,5 | 1187 / 1782 / 1805 | 917 / 1691 / 1807 |
| Desyncs, crashes (24 games each) | 0 | 0 |

The PC's gain at 30,5 comes by way of the second pad packet: a shorter pass keeps more games under
its 11.9 ms rule. The input delay check is unchanged (40.4 ms, 40.3 to 40.4, 3 refreshes, sr=11, 0
frames shown twice). Not yet run as a release has it (`test_control=0`), and not soaked overnight.

**A second round (2026-11-22, branch `parity-night`).** The census now also sums each page it sees
written first and looks again at the next capture ("rb cq ... same"): in the heavy matchup
(Ganondorf and Peach on Final Destination) 48 of about 190 pages a capture had been written and
were unchanged. 24 more stores go through the looking copy (a `stb` too), and
`HSD_JObjSetCurrent`, which counts a reference up around every joint the display draws and down
again (15 pages a frame for a count that ends where it began), only sets the current joint in an
online game. Same seeds against the build before, 20 games each: pages a capture 166 to 198 down
to 144 to 180 (10 to 25 fewer), a capture 1.59 to 1.48 ms, a load 2.8 to 2.6 ms; no desync. A pass
with two frames run again in the heavy matchup: 15.5 to 15.1 ms, so it does not change which games
have slow frames. It costs 740 of the 900 bytes the codes had left.

What the census shows next, not done: `HSD_JObjSetMtxDirtySub` (about 20 pages a frame; real flag
toggles, so it needs more than a compare), the animation requests (`HSD_FObjReqAnimAll`,
`HSD_AObjReqAnim`: float stores, a bitwise compare would do), `HSD_WObjSetPosition`, the reference
counts in `HSD_JObjSetCurrent`, `TObjUpdateFunc` and `MObjUpdateFunc`. A rule for anything of this
kind: only a store that writes what is there may be skipped, in the game's first run of a frame and
in every run again alike, or the two machines' memory differs.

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
| The ack sent before the network thread is woken, and the time sync fed arrival times (branch `parity-night`) | The Wii's answer time 2.55 to 2.31 ms at 26 ms one way, 4.80 to 4.06 at 30, 5.25 to 3.81 at 34. Small, free |
| The kernel's loop every 2 ms instead of 0.6, or the network thread above IOS's (`online_loop_us`, `online_net_priority=48`) | Answer time 5.1 to 3.1 ms and to 3.3, 2.6 with both, but 250 to 570 slow polls a run, and pads leave later |
| The network thread waiting for the ack to leave; the loop sleeping through the quiet part of a field; a spin of 0.3 ms | `sendto` up to 2.6 ms; no gain; no gain |
| The socket threads at a priority above their creator's (0x7A) | The Wii hung in the menus with no log. Not understood; put back |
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

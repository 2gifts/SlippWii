# Rollback on the Wii

**Status: released in 1.4.0**, after three betas. The Wii predicts and rolls back the way Slippi
Dolphin does, running Slippi's own rollback code unchanged, with a savestate engine in the boot
codes. Releases up to 1.3.1 played lockstep: the Wii waited for late inputs while its opponent's
Slippi Dolphin rolled back. `rollback=0` in `config.ini` still does that, and so does a game next to
a virtual memory card of 1019 blocks or more, which leaves the engine no memory (`ISO.c`). The
research that led here, with the first measurements, is in [research/ROLLBACK.md](research/ROLLBACK.md).

## What Slippi needs from the console

Slippi's rollback is Melee code (slippi-ssbm-asm) that SlippWii already runs. It asks the EXI
device for two things ([EXI_DEVICE_SPEC.md](EXI_DEVICE_SPEC.md)):

- **The opponent's inputs, or permission to predict them** (`0xB0`): the kernel's answer
  (`so_exi.c`), as Dolphin's `prepareOpponentInputs`.
- **Savestates** (`0xB1` capture, `0xB2` load): only memory, Slippi Dolphin's four regions less the
  parts it leaves out. No CPU or hardware state.

On a PC, Dolphin copies the regions. The Wii's kernel runs on the ARM, far too slow for that, so the
savestates are made on the PowerPC by a Gecko code, the **savestate engine** (`tools/rollback/`).
It takes `0xB1` and `0xB2` before they reach the kernel; every other command goes through unchanged.

## The engine

| File | What it is |
|---|---|
| `glue.s` | The engine's entry (a C2 code at `HSD_PerfSetStartTime`, each frame), its data (the regions and the excluded ranges), the `FN_EXITransferBuffer` wrapper, and the CPU helpers (caches, BATs, the MMU, the locked cache's DMA). |
| `rollback.c` | Write tracking, the savestates, the alarm queue, the report. Position independent: no globals, no constant data (`tools/pic_code.py`). |
| `excludes.py` | The ranges left out of savestates, written into `glue.s`. |
| `frame_end.s` | Times each frame's work for the report (C2 at `HSD_PerfSetTotalTime`). |
| `sync_loads.s` | Makes the game's file loads finish inside the frame that starts them (C2 in `lbFile_800164A4`). |
| `heaps_reset.s`, `alloc_short.s` | A scene's heaps are about to go (C2 at `lbHeap_80015900`); the game's heap has no cell of the size asked for (C2 in `OSAllocFromHeap`). |
| `fpu_switch.s` | Keeps a background save's page fault out of the OS's floating point switch, whose return address it would overwrite (C2 in `OSSwitchFPUContext`). |
| `gx_copy_dst.s`, `gx_copy_tex.s` | Verify builds: where the GPU copies the screen into textures (shadows, refraction). It writes them with no C bit, so verify leaves them alone. |
| `find_engine.inc` | How the hooks find the engine: through the branch at `HSD_PerfSetStartTime`. |
| `test/` | The engine on a PC, against a simulated Wii: `python tools/rollback/test/run.py`. |

`tools/build_online_boot.py` puts the engine in the boot codes (`--no-rollback` leaves it out);
`--rollback-verify` adds the checks below (test builds only).

### Write tracking

A savestate only needs the pages the game wrote since the last one: about 0.8 MB a frame of the
7.9 MB Slippi saves. The CPU's MMU can tell which. At a game's first frame the engine maps MEM1 above
2 MB through a page table instead of the game's BATs. The hardware then sets a page's C (changed) bit
on the first write to it. The first 2 MB (code and low data) stay on a BAT and are always copied.

The page table and the savestates live in a 16 MB MEM2 scratch the kernel sets aside
(`SO_PPC_SCRATCH_SIZE`). The engine reaches it through the Homebrew Channel's own MEM2 BAT. It never
maps MEM2 again: two BATs for one address are undefined.

In a match the page table (64 KB) and the tables a capture and a load go through (from `T_PTE_OF` to `HOT_END`)
lie in MEM1, above the MEM1 pool: a first read of a line takes 67 ns there and 253 in MEM2, and the 64 KB come
into the locked cache in 46 us where they took 142 (J1226-080). The game itself gains too: each TLB miss reads
the page table. The tables are seen at 0x81800000 through a BAT of their own (DBAT6, which nothing else uses), so
that they can move: to MEM2 when the game's heap has no room for them, when it runs out, and at the game's end
(`hot_to`). The kernel finds both by the two words at `T_HOT_AT`.

**The page table is read from memory, never through the data cache.** A C bit that the MMU sets in
memory need not reach a cached copy of the table's line. Reading the cached line would hide it.
Writing the line back after clearing another PTE's bit would erase it. Either way a page changes
without being saved, and a later load leaves it half old, half new. Each scan flushes the table's
lines first (`changed_pages`).

### Savestates

- **The base.** At a game's first frame, every page Slippi saves is copied to MEM2.
- **A capture** (`0xB1`, frame F) copies the pages written since the last capture, each as a new
  version of its page.
- **A load** (`0xB2`, frame F) writes back every page written since F's capture, from its newest
  version up to F, or the base. It then drops the later captures. Only the bytes Slippi Dolphin saves
  are written back: not the parts it leaves out, and not the blocks the load must preserve (Slippi's
  ODB, RXB and SSCB, given with the request).
- **A load's list** is the pages written since the last capture and the pages of the later captures,
  each once: a bit a page (`T_MARK`) says which are on it already. A load clears the bits it set, and
  the engine clears them all at a game's start. MEM2 outlives reboots, and until 24f5ab6 the table
  was used as found: a bit set there was a page no load took from a later capture (Known issues).
- **Eight captures are kept**; Slippi needs seven. The oldest is folded into the base by moving
  pointers, without a copy.
- **The MEM1 pool.** Up to 512 pages cut from the top of the largest free cell of the game's heap (512 KiB left)
  hold the newest copies: a load reads MEM1 about three times faster than MEM2. In the game's idle time the copies
  older than the frame the next load asks for (Slippi's `ODB_SAVESTATE_FRAME`) go to MEM2, and those of that frame
  that are in MEM2 come to MEM1 (`mem1_idle_reclaim`). When the heap has no cell
  of the size the game asks for (`alloc_short.s`, in `OSAllocFromHeap`), 64 pages go back to it from
  the pool's low end and the game looks again, until it finds one or the pool is empty (the tables' own place goes
  last): no memory only when
  there would have been none without the pool. Pages given back are the game's, saved from their first write. A
  load of a frame from before puts back a free list without them, and adds them to it again. At the game's end
  the rest goes back. Once a scene's heaps are gone (`heaps_reset.s`) nothing is captured or loaded until the next
  game. Ranked's stage screen after a game drew the ranks from the character select screen's file, freed long before
  and lying where the pool does; it now loads that file again for itself (`SO_GCT_ICONS_FIX`, `so_files.h`).
- **The copies** go through Broadway's locked cache and its DMA engine (four 4 KB buffers, the queue
  kept full). That is about three times faster than the CPU. Melee never uses the locked cache.
  HID2's queue length need not count the transfer in progress, so the engine never trusts an empty
  queue on its own. A buffer is refilled only with at most 4 operations queued. Waiting for the copies
  means queueing one 32-byte fence store and waiting for the engine to take it: it runs its queue
  in order (`dma_wait`). Without this, copies came out with another page's bytes or zeros, and
  restoring them corrupted the game.

### What is rewound, and what is not

One rule: **what the game's main thread writes is rewound; what interrupts and I/O completions write
is not.** On a PC, the disc and ARAM finish their transfers at once, so a savestate never falls inside
one. On a Wii it often does. A driver rewound under a transfer crashes or hangs the game.

Left out of savestates, besides what Slippi Dolphin leaves out (`excludes.py`):

- **The I/O drivers' state:** the disc, the controllers (OSSerial, PAD), VI, AI, ARAM, the DSP, and
  HSD DevCom's requests and buffers.
- **The sound engine** (AX, HSD's synth and audio driver), and the bank loader of Melee's sound
  manager. Its loads are completed by interrupts.
- **The audio heap and its descriptor**, found at run time by walking its cells; and the GPU FIFO's
  tail.
- **The OS alarm queue.** It links the drivers' alarms with the game's, so each load rebuilds it
  from the alarms armed now and at the frame loaded (`relink_alarms`).

Two consequences are handled explicitly:

- **DMA writes are not tracked.** What the disc, the GPU's texture copies or the DSP write sets no C
  bit. That is right for I/O. The game's own disc loads are made to finish inside the frame that
  starts them (`sync_loads.s`), so their data never spans a savestate.
- **Loads in flight at a capture.** Slippi Dolphin never sees one; `sync_loads.s` makes sure the Wii
  doesn't either.

### The kernel's side

`so_exi.c` answers `0xB0` as Dolphin does:

- **Prediction**, within the finalized frame plus `ROLLBACK_MAX_FRAMES` (7), with Dolphin's exact
  skip rule.
- **The opponent's heads** never go back: the game never predicts a frame again once it has its
  input.
- **Time sync.** In the first 2 s, the kernel waits out up to 5 frames when ahead by over 10 ms.
  After that, when behind by over a frame and 10 ms, it runs up to 3 frames twice (one every 5).
- **The second pad packet** (one opponent, from a 50 ms ping). Slippi Dolphin places the Wii by when its pads come, less half a ping that
  holds the console's slow answers, and so runs a few ms ahead of it; the Wii's inputs then reach it late. Each pad goes out
  a second time 8 ms after the first (or twice the lead below, where the Wii has one), and the middle of what Dolphin reads is right again. What it costs
  is the Wii's own rollbacks, two frames deep where they were one. Most games have the room: the engine tells the kernel how long its
  passes of 3 loops take (`T_PASS2`), and only where they average over 12 ms (Ice Climbers, Peach, Pokemon Stadium) does the gap close, 2 ms
  at a time, on frames predicted two deep (`so_echo_room`, `so_echo_steer`). One that would leave as the next pad does goes
  after it (`so_echo_second`). Under 50 ms there is none on a steady connection, which has nothing to gain by it; where the game's round trips lie more than 10 ms
  apart (`so_ping_mid_add`) each pad goes again 3 ms after the first, and one that comes late or not at all is made good.
- **The Wii a few ms ahead** (`so_echo_room`, `so_echo_pull`). How many frames the PC runs again goes up by one with each refresh that the Wii's inputs take to
  reach it, and is flat between; so does the Wii's, with each 14.3 ms. So the Wii plays ahead by what takes the PC over its last step (its first is at 61 ms of ping with the two level),
  up to 8 ms, no further than its own next step, and not at all where that does not get the PC over: 1 ms at 60 ms of ping, 8 at 80, none from 84 to 89.
  Dolphin runs faster when it reads itself behind, but slower only from 8 ms ahead: where a game's start or the
  two clocks leave it, it stays. So in a game that is short of its place, each pad goes out three times (13 and 14.5 ms on),
  Dolphin reads itself 13 ms ahead less the Wii's lead, and runs 0.1% slower until the Wii is there: a millisecond or so a second. More than
  3 ms short, as after a stall, the two go 27 and 28.5 ms on, and it is 3 ms a second until 1.5 ms are left. A game
  too heavy for it, or a ping where a lead pays nothing, has none: there the Wii may lag as far as costs the PC nothing, 1 ms short
  of the PC's next step, and is brought level from there.
- **The opponent's inputs, told as they arrive.** The receive thread takes the pads out of a datagram itself and gives the engine the frame and whether it guessed right
  (`so_exi.c`), 1.3 to 1.8 ms before the network thread has it. The network thread then goes over the same datagram as before.
- **The pad's way out.** The game gives each command in two halves: the kernel looks for the second right after the first, and watches for the command from 60 us before the pad's read is due.
  The pad is then the first thing it does: the kernel's main thread writes the datagram ENet would make of it straight into the sender's queue, with
  any ack that is about to leave in it, and what can wait until the pad has gone waits. From the controller's read to IOS having sent it: 1.7 ms, of which IOS's `sendto` is 1.0.
- **The countdown's hold.** The pad's read moves 7 ms earlier at tick 40 (15 at step 1), which puts the Wii that much further ahead. Where
  that is too far the engine holds one refresh there, in the still picture, by the middle of the offsets read from
  frame 35 on (`so_start_offsets`, `so_startup_hold_1f`), and only if the Wii is then no more than 4 ms behind.
- **Missed refreshes made up.** Melee runs one frame per screen refresh, so a frame over 16.7 ms
  (a deep rollback) leaves the Wii a frame behind for good. Slippi Dolphin's frame limiter paces
  by the clock and makes such a frame up at once. The kernel does the same: for each refresh
  lost it answers *advance* (two frames in one refresh), at most one every 3 frames. A refresh is
  lost when a rollback spans two retraces: Slippi puts off a pad renewal that comes during a
  rollback, and two put off renew once. The engine counts those (`T_LOST`); until 2026-11-24 the
  kernel guessed from the time between `0xB0` polls, and at a 70 ms ping 12 advances in 84 games
  were for nothing, each a frame never shown. Left to the network time sync alone (3 frames every 30), a run of slow frames
  put the Wii several frames behind, and Dolphin halted at its rollback limit: frozen frames
  for the PC player.
- **Desync detection** with Slippi's per-frame checksums.

**Loading.** Slippi Nintendont paces disc reads like a real drive; Slippi Dolphin reads at once,
so the Wii starts a match after its opponent. Online games read at a 2 ms seek and 60 MB/s
(`ReadSpeed_Quicker`; a drive is 50 ms and 3 MB/s). Reading with no pacing is not safe, for a reason
not understood: about one stage load in 27 crashed (a stack frame just under Melee's frame buffers
overwritten). At 10 ms and 15 MB/s hundreds of loads were clean; at this pace 108 so far, and the
PC waits under a frame a game for the Wii's load (was ~7, 21 in the first game).

**The opponent does not wait for that.** It used to stop at its rollback limit near frame 8, for about
35 frames every game. But Slippi's `TriggerSendInput` clears the inputs of the frozen frames, whatever the
controller says (those for frames under `START_SYNC_FRAME`, 78), so those pads are known before the game
runs them. While the game loads they go out on the opponent's time (`so_netplay.c`, `send_frozen_pads`),
each pad of its bringing ours up to where they must be by now. Once running, the game runs the frames it
missed two to a refresh (`catch_up_after_load`), to the last pad sent, then until within half a frame by
the time sync's reading. To the opponent, this is a player on time from the first frame.
`--kernel test_no_frozen_pads=1` turns this off, for comparing.

- **Not faster than the game takes its polls.** HSD's pad queue holds 5, and merges the oldest away when one
  more comes. The frame numbers then run one ahead of the game's for good: every input a frame early, a
  desync. A game's first frames can take several refreshes, so the engine says how many frames the game has
  started (`T_GAME_FRAMES`), and there is no advance with more than one waiting.
- **Too late to be level in time,** a game holds the opponent at frame 41 (`FROZEN_PADS_BEFORE_GAME`, 34, plus
  its 7-frame limit), frozen anyway. Unheld it would stop at frame 85, as GO comes up, where a player sees it.

**After a power cut** MEM2 holds garbage, where a warm restart keeps what was there. The engine runs in
every scene once installed, so any word it reads from MEM2 must be set by the kernel first
(`clear_engine_words`). One that was not hung Melee's first scene, on a black screen, after a real power loss only.

**Threads.** Nintendont's kernel has one ARM core, shared with IOS, whose modules are separate
processes: a switch into or out of IOS's network module costs far more than the code it runs. What
wakes above that module (it sits between 0x30 and 0x38) slows its sends by about 200 µs a time.

| Thread | Priority | Why |
|---|---|---|
| Network (ENet, the client's work) | 0x78 | Runs briefly, a few times a frame. |
| Socket threads (receive, send) | 0x40 | They only wait for IOS. Higher, they cut in as each call ends. |
| Kernel main loop, online | 0x7C, 500 µs between passes | It answers the game's polls, which wait with interrupts off. |

Nothing the socket threads hold is wanted by a higher thread: the rings have one writer and one
reader each, each counter one writer, and `so_time_us` takes no lock.

The game waits for each `0xB0` with interrupts off, so the time the kernel takes is gone from a frame's
16.7 ms. With the main loop below the network and disc threads, a third of polls took over 2 ms and some 5,
and a heavy frame on top of that missed its refresh: shown twice, then one skipped. That was most of the
stutter a player felt with no rollback at all. Above them it costs the network module, which it preempts
at each pass, so the passes are spaced out, and a pass comes at once only when the game is reading an answer
(`so_main_loop_quick`). Fountain of Dreams, no latency added:

| Main loop | Polls over 2 ms a game | Ping | `sendto` |
|---|---|---|---|
| 0x30, 200 µs | 556-756 | 3.2 ms | 1.1 ms |
| 0x7C, 200 µs | 0 | 4.7 ms | 2.1 ms |
| 0x7C, 500 µs | 4-9 | 2.9-3.7 ms | 1.0 ms |
| 0x7C, 1000 µs | 813-955 | 4.3-5.2 ms | 1.0 ms |

**A stuck `sendto`.** A blocking `sendto` that does not return would stop the game's inputs. A sender stuck
for 250 ms is replaced by a spare, and the game goes on after a hitch (`--kernel test_stuck_frame=N`
sticks one on purpose). What looked like this was a lost wake-up: `so_event_wait` cleared `pending` before
dropping the queue's extra messages, so a signal between the two left `pending` set with the queue empty, and
the sender thread, which waits with no timer, slept for good (sent count frozen, `send_dropped` rising, about
1 game in 18 at 25-30 ms). It drains first now. The same code is in release 1.2.0.

**Waits inside a rollback.** At a high ping an input that comes a ms after a rollback began used to cost the next poll another rollback, a frame deeper. Now
what is known runs again at once, in the idle time before the pad's read, and before each further frame the engine waits for that frame's own input (`pass_waits`, `refresh_wait`),
as long as it is due by the usual lateness of the opponent's inputs and what is left to run still fits: the rest of the frames at the game's own
time for one run again (2.4 ms), and the new frame begun no later than its picture allows (`start_most`). A read with nothing due waits likewise for an input whose
frame has already run (`hold_for`). These waits are in the game's own thread, with interrupts on.

**The input wait and the retrace.** `input_wait` spins for a late input with interrupts on, for the sound's sake.
The next retrace must stay out: its poll, nested in the waiting one, is a whole frame's input with that frame's
number, and the outer poll then sends the number again. The game's frames run ahead of its polls for good, and
every later input goes out for the wrong frame: a desync or a lost savestate, about 1 game in 6 at 45 ms. The
tell in the last-polls dump is one frame twice in a row. The hardware's mask is not enough, as the OS's
dispatcher goes by its own: a retrace pending when the AI's interrupt comes still runs. So `__OSMaskInterrupts`.

**A race in Slippi's savestates.** A game behind runs queued inputs on one copy of the rollback flags
(`ForceEngineOnRollback`, once per outer loop). A poll between two of them can find frame F, not yet run,
mispredicted: it sets the finalized frame to F, so StartEngineLoop's check (`frame > finalized`) leaves F
uncaptured. F runs, and the next loop asks to load F: "Load state requested ... but frame was not found", and
`b 0` with interrupts off, a frozen console. It needs a frame to be late, rare on a PC and not on a Wii at a
high ping. The kernel changes that one `ble` to `blt` when it reads `netplay.gct`
(`so_gct_fix_capture_check`). This costs only a capture of a frame that turns out not to need one.
`--kernel test_slow_frame_ms=4 --kernel test_old_capture_check=1 --net 45,5` freezes within seconds of a game;
without the old check the race was counted 206 times in 8 games (` sv=` in `PERF rb`), with no savestate lost
and all replays matching. It is in Slippi's own codes, so a PC could hit it too. An engine safety net
stays: a load of a frame never captured ends the game with `rb LOST` and the flight recorder's last polls.

**The handshake** (EXI `0xD9`). The engine says *starting* (0) at its game's first frame, then
*ready* (1) or *failed* (2). The kernel predicts only in a game whose engine said ready, from the
first poll after it. A slow stage load can put that before or after frame 1's poll; any frame is
fine, since the savestates start at the game's first frame.

### Frames a refresh sooner (`rollback_direct`)

Melee has two frame buffers. With one on the screen and one waiting its turn, a frame's copy waits
for the retrace, and the next frame's work starts when that copy is done: every frame goes up two
retraces after its controller poll. That is the game's own pipeline (on the main menu 41.7 ms from
the poll to the retrace with Melee's own polling, 33.4 ms with the polls at the retrace;
tools/latency). Slippi's codes carry tauKhan's fix for it, the "VB" of "Polling Drift Fix + VB": a
frame that had to wait for a buffer sets a flag, and the game's loop leaves the next frame undrawn,
once. Online the flag is the engine's: with the poll a few ms before the retrace a frame that is
only fast waits too, and no frame of a rollback may be the one left out. Offline it is never set,
on purpose (see "Offline" at this section's end). Without a skip, at 2 delay frames, a press took
74.8 ms from the controller's reading to the retrace that shows it, at any ping.

One frame not drawn puts the game *level*: each frame starts at its own poll and goes up at the
next retrace, 16.7 ms sooner. It stays there as long as every frame's work fits: the poll's lead and
a refresh, less the GPU's part, about 19 ms. A frame that does not fit is shown a refresh late (the
one before it twice), and the game is a refresh behind again, where a late frame costs nothing.

A frame that comes only a little late is still this refresh's (`late_flip`). The retrace's interrupt comes at a field's first
line; the VI takes the frame buffer's address 1.3 ms later, just before the picture starts. So a frame whose copy to its
buffer starts within 1.15 ms of the retrace (`LATE_FLIP_US`, measured with a capture card) goes up at once: nothing is shown
twice, and the game stays level. The copy runs from the top down far faster than the picture is read, so its start is soon
enough; a GPU token before the copy says when (`copy_start.s`), and the finished draw's interrupt is the second chance.
Not in 480p, where the time to the picture has not been measured.

The engine (`direct_track` in tools/rollback/rollback.c):

- asks Slippi's visual buffer code to leave one frame out, in the frozen countdown (tick 49;
  players move from 84), where it is not seen. That flag is game memory, so in the savestates:
  after every load the engine sets it again to what it means. (Found the hard way: a rollback
  between the asking and the skip erased the request, 10 of 23 times at a 70 ms ping, and the
  engine took the erased flag for a skip taken.)
- begins each game at the step its ping gives (step 0, the tournament console's timing, under the
  ping limit; step 1, the pad read an answer earlier, 8.3 ms more, in a band over it) and carries
  nothing from one game to the next. (Until 2026-11-23 it kept a number for the opponent from game
  to game, by each game's passes over 19 ms, and began later games a step down when it was high; it
  made one game's lag differ from the next's for reasons a player could not see, and with early
  rollback it mostly stepped down after clean games. docs/FINDINGS.md has its history.);
- in the first seconds of play (420 frames) puts a game with a frame late level again, never a step
  down; after them, a second frame late within 600 frames is a step down for the rest of the game;
- asks in the countdown, and in play only to put a game level again after a frame late: one frame shown twice, one left
  out, and the timing the player's hands have settled on is kept;
- counts a frame's retraces from its read's line, also when Slippi put that read off to a rollback's end (`poll_count`; until
  2026-12-26 from the renewal, so the frame after a late one read as level and the skip was taken back);
- withdraws a skip not yet taken when the game is found level by itself (Melee's loop ran two
  waiting frames and drew one);
- counts a game level by itself in play (the kernel's hold at tick 40 does it with no skip) as a run
  like any other, so that its first late frame is put right too;
- does not count a late frame toward a step down within 2 s of a network event (either way 50 ms over what the ping
  makes usual: `so_net_deep`, `ack_late`), or of a file the kernel hands the game in play (Stadium's transformations);
- drops a skip it has asked if the kernel's word goes to 0 before it is taken (the ping is first
  measured in the countdown).

The kernel says how a game starts (`rollback_direct`, default 1 since 1.4.0-beta.3; `rollback_direct=0`
in `config.ini` is never, the off-switch for a problem report: there is no menu entry, everyone runs
the same). With 1: the skip in the
countdown under `rollback_direct_ping_ms` (193, 85 to 1.8.6, less 33 ms for each delay frame under 2: a frame
less of delay is a frame more of each of the Wii's own rollbacks). In the 20 ms over it (`rollback_direct_early_ms`) the
game is level with the pad read an answer earlier, 8.3 ms more; over that it is a refresh behind. The ping is
the middle of the last 15 round trips, and what the engine reads at tick 40 holds to the game's end
(`so_direct_in_game`; a 0 may still become 1 until tick 75). (With the
ping not measured yet, a new connection's first seconds, the first game against an opponent is
played a refresh behind; the opponent is known by a hash of the connect code, kept in
memory only.)

`rollback_direct_try_ms` (0) is a band over the limit in which the engine does the same as with an
unmeasured ping: the first game against an opponent counted, the next ones level if it fitted. It
was 15 ms for a morning. At 83 ms, in 36 games, 13 were level throughout and clean, 10 asked and
lost the run, 9 of them in the first second of play (the first rollbacks of two frames come before
the pad's read is as early as they need, and the one more skip at tick 125 is then past its last
tick, since ticks count a rollback's loops too), and most of the rest were a refresh behind by the
opponent's number: 1 frame shown twice in 23 minutes, but a lag of 58 ms in one game and 75 in the
next, by nothing the player can see. At 100 ms 1 game in 3 that started level lost the run in play.
So it is off until level play holds there: the pad's read early from the countdown on in a game
that has asked for the skip, and the second skip's limits counted in frames, are where to start.

Measured with bots, from the controller's reading to the retrace (add about 8 ms for the press
before the reading and 9 ms to the middle of a CRT's picture), 2026-11-09/10:

| Delay, ping | Before | Level | Games in sync | Frames shown twice in play |
|---|---|---|---|---|
| 2, 38 ms | 72.6 ms | 55.9 ms | 12 of 12 | 0 |
| 2, 70 ms | 74.8 ms | 58.1 ms | 133 of 136 (80 on 2026-11-10; the 3 others a refresh behind by the opponent's number, after a game with 3 passes too long) | 1, in about 90 minutes |
| 1, 38 ms | 58.1 ms | 41.3 ms | 46 of 46 | 0 |
| 2, 83 ms and 100 ms (cce69d8: over the limit) | 74.8 ms | 74.8 ms: no skip is asked, as with the setting off | 8 of 8 at 100 ms | as with the setting off (in that run the PC's side stalled twice for 0.1-0.2 s, with rollbacks of up to 8 frames: 19 frames shown twice around them, none elsewhere) |
| offline, Melee's own polling and no lag reduction code (a stock console) | 41.7 ms | | | |
| offline, SlippWii since 1.4.0: the polling drift fix, as Slippi Nintendont's default | 33.4 ms | | | |

With 1 delay frame under about 42 ms of ping, a Wii online answers as a stock console does offline.
The PC player sees no difference: the Wii's inputs leave when they did (about 2 ms after a PC's
would), and a lower delay on the Wii deepens only the Wii's own rollbacks (Slippi keeps the two
games' input frames in step, so the game with less delay runs that much ahead).

Not done, and why:

- **Above about 85 ms, heavy games.** Their 2- and 3-frame rollbacks do not fit level (by the
  characters: Peach, Luigi, Kirby, Mario and the Ice Climbers cost about 3 ms more a rollback than
  Fox, Falcon, Sheik or Samus), so the engine leaves them a refresh behind, where they are as
  smooth as with the setting off. Behind, a game at the edge of what the Wii can run (1 delay
  frame at 70 ms: every frame a rollback of 2 or 3) still loses a frame now and then, a jump and
  a frame shown twice, 1-2 times in 4 minutes with the setting on or off: after several passes in
  a row of over a refresh the game is a whole frame behind the clock, two polls are waiting a
  millisecond apart (one that Slippi put off during the rollback, and the next), and Melee's loop
  runs both frames and draws one. Running two waiting polls one a loop (a test in the engine, since
  taken out) was tried for it on 2026-11-10: it never came into play at
  1 delay frame and 70 ms or at 2 and 100 ms (its polls a refresh apart did not occur), and the
  runs with it were the same as without. What is left there needs cheaper rollbacks.
- **The restores checked while level.** A `--verify` build's checks make every frame too long, so
  the engine never asks for the skip in one: the verify runs with the setting on say nothing about
  level play. What stands for it: the games' checksums against the opponent's (about 130 games
  level, all in sync) and the replays of 8 level games compared with Dolphin's, frame by frame.
- **Frames ending a line early** (until 1.9.1: `vi_nudge`, a Wii over 4.5 ms behind shortened every second field
  by a line) are gone. Some receivers drop such a field: black fields on a player's capture card. The picture's timing is
  never touched now; `sync_early` in `rollback.c` says what keeps the two level instead.

**Offline.** Outside Slippi's online scenes no engine runs, and tauKhan's fix is on its own. Its
flag is set by an instruction of its own in `HSD_VICopyXFBAsync`'s buffer wait (0x80376200: the
buffer's number is -1, none free), and `tools/ppc/xfb_wait.s`, in every build since 1.4.0-beta.1,
does that wait itself and hands back a buffer, never -1. So offline the flag is never set. Offline
play should be a console player's Melee with the polling drift fix (Slippi Nintendont's default *Lag
Reduction: PDF*) and Slippi Nintendont's usual codes, nothing faster (the user, 2026-11-12). In 1.3.1
and before, without `xfb_wait.s`, the flag was live offline.

That was not enough: up to 1.8.4 most offline matches could still be a frame faster than with PDF. The
fix's other half reads the controller at every retrace, PDF once a game loop, and only PDF's loop
always settles two refreshes behind. With a read at every retrace, a scene that starts with no frame
waiting for the screen shows each frame at the next retrace, until a frame takes longer than a refresh;
then it is two behind for the rest of the scene. The measurements below, on the main menu, missed it: a
scene keeps the timing it has, so 75 presses in one are one result. `tools/ppc/offline_poll.s` now reads
the controller once a game loop offline, as PDF does, and leaves online play as it was. In Dolphin
(`tools/offline_timing`, 2026-12-22; about 79 presses in 11 or 12 matches each; *not measured on a Wii
yet*), from the controller's reading to the retrace:

| Codes | VS, at 1 refresh / 2 | Training, at 1 / 2 |
|---|---|---|
| Slippi Nintendont's PDF | 3% / 97% | 1% / 99% |
| SlippWii 1.8.4 | 91% / 9% | 65% / 35% (82% / 18% in another run) |
| With `offline_poll.s` | 3% / 97% | 1% / 99% |

Found on 2026-11-12, when a player asked whether SlippWii used "Polling Drift and Full Visual
Buffer Fixes - Wii Only" (the same 14 lines as Slippi's `Binary/LagReduction/PD+VB.bin`, and one
for the crash screen). On the main menu, the bot on the d-pad, from the controller's reading to
the retrace:

| Build | Presses | Reading to retrace |
|---|---|---|
| The game's own wait, as in 1.3.1 (`run_sweep.py --boot-arg=--no-xfb-wait`) | 75 | 16.7 ms, all at 1 refresh |
| 1.5.1 | 74 | 33.4 ms, all at 2 |
| A test build with `xfb_wait.s` setting the flag outside the online scenes (not kept) | 75 | 16.7 ms, all at 1 |

The polling drift fix alone (`--kernel test_lag_reduction=2`, Slippi Nintendont's PDF code in
place of Slippi's PD+VB) measured 33.3 ms on 2026-11-09: the same as SlippWii offline.

### Rollbacks begun before the pad's read (`rollback_early`)

A rollback is found at a pad's renewal: the opponent's input for a frame already run is not what was predicted. The load,
the frames run again and the new frame then all come after the pad's read, in the 19 ms there are at step 0. Yet that
input mostly came well before the read, while the game sat idle with its frame done.

With delay frames the pad read at a renewal is only stored and sent; the frame it starts plays an older one. So when an
input that changes a frame already run is in, and the game idles after the retrace that follows its last read (`rb_idle`),
the engine has Slippi make the renewal at once, with the pad as it reads then. The rollback runs in the idle time. At the
usual line (`er_pad`) the pad is read again, put where the renewal put its stand-in and sent to the opponent (`0xE0`): the
pad that plays and the moment it leaves are the usual ones. The kernel holds the stand-in back (bit 7 of the `0xB0`'s
delay byte). The frame goes up at the usual retrace, never sooner. Only in a game level with its retraces, against one
opponent, from frame 90.

An input that comes in the last 2.5 ms before the read, or finds the frame before still at work, is too late for that. When
the rollback it brings would not fit in what is left (`er_put_off`: the frames to run by this game's mean time for one), the
engine puts it off (bit 6): the kernel answers with the inputs the game had, nothing is run again, and the next frame's
early renewal, right after the retrace, brings the rollback a frame deeper, with 28 ms for it instead of 19. The opponent's picture is
put right a refresh later. Never more than two frames in a row, and never past Slippi's 7 frames.

The same goes for a frame after a late one, for step 1 and for a game a refresh behind, each by the room it has. No early
renewal follows there, but past about 150 ms of ping a heavy game's rollback takes longer than a refresh, and one after
another they fall further behind; a frame with nothing run again gives about 10 ms back.

### Slippi Dolphin's optional codes

Five of the codes a player can turn on in Slippi Dolphin are switches on the loader's Slippi
Settings page: Flash Red on Failed L-Cancel, Disable Screen Shake, Center Align 2P HUD, Freeze
Final Destination Background and, since 1.6.1, Show Friendly Player Indicators ("Team Indicators":
432 bytes, three hooks that nothing else here patches) (`Nintendont/kernel/gecko/g_opt_*.bin`, byte
for byte from slippi-ssbm-asm's `Output/Netplay/GALE01r2.ini`). They change what is drawn, not the
game, so two players need not agree on them: 12 games with the first four on matched Dolphin's
replays frame for frame, and with the fifth on, three Teams lobbies and two games against one
opponent (2026-11-15).

- **Where they go.** A normal boot runs Slippi's online codeset in every mode, the offline ones
  too, so the kernel adds the codes that are on to that codeset as it loads it (`so_files.c`,
  `so_gct_append`; the codeset is 57 KB of the 64 KB its buffer holds, and all of these are under
  1 KB). The Screen setting's code goes with them: it is Dolphin's "Widescreen 16:9" byte for byte.
  A boot without the online codeset (no account, Slippi on port A) gets them after its other codes
  (`Patch.c`, `SlippWiiOptionalCodes`).
- **Where they are kept.** Bits 16-24 of the loader's settings (`CommonConfig.h`, `NIN_CFG_SW_*`;
  Quick Chat's two bits are among them),
  which Slippi Nintendont and SlippWii 1.3 leave as they find them. The file keeps its layout and
  version, as the rollback beta and 1.3 share `/slippwii_nincfg.bin`.
- **What a log says.** The boot's own lines about the codeset are dropped before a PC's listener
  has them, so the engine's first word of a boot (at the online CSS) says how many bytes of optional
  codes the codeset got and what the game has at the four places they patch.

### The log on the SD card

`so_logfile.c`. Every log line also goes through a ring of 16 KB. In `/slippwii/logs/` on the game's
drive:

- **`crash-N.txt`, always.** When the game's crash report or a panic comes over the EXI, the ring's
  lines, the report (the `post:` lines among them) and what follows. The game has stopped, so it
  costs nothing.
- **`desync-N.txt`, always.** When a frame's checksum is not an opponent's for that frame
  (`check_sums`), the game gives an opponent up and goes on without it, or all three opponents
  leave a game of four in its middle (they gave this console up): the ring's lines, a
  `desync:` block and what follows to that game's end. The block is the game as set up (mode, stage,
  each port's character/colour/team/shade, the delay) and, for a checksum, the inputs this console had
  from each opponent for the 12 frames up to it. The ring before it has each player's choices
  (`np: selections from player`, `exi: our selections`), the connections, and a player taken for gone
  (`np: no connection left with player`, `exi: player N has left at frame`). The file ends with the
  game, so the games after it have no writes. Read with a replay of the same game from a PC in it:
  the same inputs with another result is the game's state (its setup, a player gone); other inputs
  is the netcode. `test_desync_frame=N` makes one of a game that is in step. The same file is
  written for a game that was set up and has had no poll 20 s later (`so_exi_start_watch`: all had
  picked and the game never came), with the kernel's side of a disc read: the disc command in hand,
  the file system's lock, the prefetch. `test_start_limit_ms=N` makes one of a game that starts.
- **`log-N.txt`, with the loader's Diagnostic Log switch.** Every line of the boot: between games a
  write a second, in a game one every 5 s, at once when a match stops for 100 ms or more or a crash
  comes. In a match it also says every 5 s how the match goes, and when no pad poll has come for a
  second: a game that hangs or is switched off leaves its last seconds on the card.

The writes are on the network thread, not the game's loop; a pad can still wait for one, which is
why it is a switch. Each file starts with the version, the console, the drive and the settings. N
goes round 1 to 8 for each kind, and a file ends at 1 MB. The last two numbers of every IPv4
address and all of a connect code but its first character are masked on the way in; the two lines
with a name in them go to the PC's log only (`so_log_private`); the play key is in no line.

### Each game's numbers

The engine reports to the kernel's log every 1200 frames and at a game's end (EXI `0xDA` kind 4,
logged as `PERF rb ...`):

| Line | Values |
|---|---|
| `rb n=` | frames; `bus=` the frame's work and `per=` the frame period, average/max µs |
| `base=` | the base copy, in timebase ticks (60.75 per µs) |
| `cap=` | captures; `pg=` pages and `t=` ticks per capture, average/max |
| `rb ld=` | loads; `pg=`, `t=` as above; `dep=` the deepest; `miss=` loads of a frame never captured; `err=` |
| `rb h=` | frames by work time: under 8, 10, 12, 14, 15, 16, 16.7 ms, and over |
| `rb wrote` | where the captured pages are: the 7 busiest 64 KB blocks, each with its pages per capture × 10 |
| `ld=` | a load's ticks: scan / whole pages / partial pages, and partial pages per load; `cs=` a capture's scan; `dvd=` savestates taken with a disc read out; `lw=` file loads waited for (`sync_loads.s`), the longest in µs |
| `rb p` | passes of the game's loop, by engine loops in the pass (1, 2, then 3, 4, 5 or more): each count / average µs / how many went over a refresh |
| `rb exi` | the CPU's waits on the EXI, by what for (the `0xB0` sent, its answer, the rest): each count / average µs |
| `rb g` | write faults no page was waiting for; `m1=` the MEM1 pool: its pages at the game's start / pages captured into it / pages loaded from it / copies moved from it to MEM2 / the least the game's heap had free below it, in KiB / times the heap ran out and got pages back |

The kernel's own lines at a game's end (`game over`, `game rollback`, `game checksums` and the rest) are followed by two
`game quality` lines: Slippi's match quality rule as this game would have been judged by it (`so_mq.h`): the intervals
judged, the highest debt of the 30 that end a Ranked match, the average depth (how far the game ran ahead of the
opponent's newest input, in frames, without this side's own lead), the unhealthy intervals by signal, that lead
(`own lead`, in frames: a depth SlippWii chooses, for the opponent's sake, and the connection is not to be blamed for),
and whether a Ranked match would have been ended. During the game, a `quality:` line for an unhealthy interval (a game's first 10) and for the one that reaches
the limit.

## Testing

| Test | Runs on | What it checks |
|---|---|---|
| `python tools/rollback/test/run.py [frames] [seed]` | PC | The engine against a simulated Wii (MEM1, MEM2, the locked cache's DMA, C bits, the heaps, the alarm queue). Random writes, captures and loads. After every load, all memory is compared with a snapshot of the frame. The engine's tables start as junk, as MEM2 may hold (but for the words the kernel clears at boot). Games that use up their heap (`test_give_back`): every block where it would be with no MEM1 pool (but for the 0x20 bytes left at the pool's edge, which the allocator hands out too), every load exact across pages given back. Then `test_direct`: the decisions of `rollback_direct` (when a frame is left out, when a game stays a refresh behind, what a savestate load does to a skip asked), frame by frame with no console. |
| `python tools/online_selftest.py pc --game --rollback LAG [--drop PCT]` | PC | The kernel's side: its online client built for Windows, driven by a fake Melee that plays as Slippi's online code does with the engine. It does the handshake before frame 1's poll, predicts, and rolls back. Every confirmed frame must have run with the opponent's real input, and no rollback may need a frame older than Slippi's 7 savestates. With `SO_PC_SLOW_EVERY=N` in the environment it plays like a console with slow frames (every Nth frame takes 1.3 refreshes, a missed refresh is lost) and must keep time. It also checks the connect-code suggestions against Slippi Dolphin's rules. Build the tools first: `sh Nintendont/kernel/slippi_online/tests/pc/build.sh` (MinGW gcc, or `CC="python -m ziglang cc -target x86_64-windows-gnu"`). The fake matchmaking server and opponent come from `--tools`. |
| `CC="python -m ziglang cc" sh tests/run_tests.sh` (in `Nintendont/kernel/slippi_online`) | PC | The online code's units: pads, time-sync maths, whose games the engine has counted (`SoPeerGames`), matchmaking messages, the config, files. |
| `python tools/sweep/run_sweep.py --rollback LAG [--spike MS] [--verify] [--rounds N]` | Wii and PC | Real games against a local Slippi Dolphin, both driven by autoplay. Every game's replays are compared frame for frame (`tools/slp_compare.py`). `LAG` frames of injected input lag make the Wii predict, and roll back, every frame; `--spike` holds the opponent back `MS` every 5 s, so the Wii waits at the rollback limit, then rolls back 7 frames. The report opens with what the PC player felt, from Slippi Dolphin's own log: its halts at the rollback limit (before the Wii's first input, and in play), its time sync's halts, its speed. Against another PC on a LAN all of them are about 0. `--repeat-round N` plays every round with round N's characters and stage (a set against one opponent), `--lras-s S` sets a game's length. One sweep at a time: a second refuses to start, and `python tools/sweep/stop.py --wii-ip IP` stops one and its helpers properly. |
| `python tools/sweep/run_sweep.py --wii-ip IP --rollback 0 --human --net 30,5 --rounds 20` | Wii and PC | A person plays the Wii against the PC's bot over a simulated connection; D-pad presses are marked in the record. `--kernel rollback=0` for delay. |
| `python tools/sweep/blind.py prepare --wii-ip IP --net 30,5 --delay 3`, then `next`, `stop`, `reveal` | Wii and PC | A blind comparison of rollback and delay: a person plays both in a random order, and the key comes last. |
| `python tools/sweep/soak.py --wii-ip IP --nets 45,5 60,8,1 --rounds 8 --hours N` | Wii and PC | Games through a list of connections, other inputs and matchups each run, until something fails or the time is up. High latency finds what constant `--rollback LAG` does not: both the savestate race and the HSD crash below came from here. |
| `python tools/sweep/ab.py --wii-ip IP --rounds 4 --nets 30,5 45,5 --pc-nets 32,5` | Wii and PC | The same games through the same connection against a second Slippi Dolphin and against the Wii, from the PC player's side (below). `--pc-nets` runs a PC alone, for comparing at the same ping. |
| `python tools/sweep/match_quality.py RUN [--games]`; `--selftest` | PC | Slippi's own match quality rule (what its development source ends a Ranked match by: `so_mq.h`), scored for a `--net` run's games: the PC player's side from the relay's record of every pad (`relay-passes.txt`) and Dolphin's own halts, the Wii's from its kernel's count in its log. `ab.py`'s table has the PC player's columns. `--selftest` plays 200 random games through this tool's version of the rule (in doubles, as Slippi's) and the kernel's (`so_mq.c`, whole numbers): they must agree on every interval. |
| `python tools/sweep/input_lateness.py RUN_DIR...` | PC (after a run with `--net`) | How late the opponent's inputs are as the PC player has them, from the relay's record: how much later than the PC player's own they were sent (a Wii: 1 to 3 ms; a second Dolphin: about 0), how late they are in hand, and that in whole frames, which is the rollback depth Slippi's rule counts. Shows why depth moves in steps with the ping, and the tail of a Wii that falls behind at a high ping. |
| `python tools/test_online_gates.py` | PC | The rules of a guest on Slippi's servers (docs/RANKED_READINESS.md), on the online client built for Windows: a matchmaking server that turns the client's version away and names a newer one (`tests/pc/pc_fake_mm.c`) locks the online modes, the lock holds over a restart with no ticket sent, and lifts for a client that speaks the new version; a console on Wi-Fi sends no search; the forms of the client's name reach the server. |
| `python tools/sweep/run_sweep.py --wii-ip IP --rollback 0 --rounds 1 --timeout-min 4 --mm-turns-away 3.6.5`, then the same with `--kernel test_latest_keep=1` in its place; `--kernel test_wifi=1` | Wii and PC | The same on the console. No game is played: the Wii's log must say that online is locked (and, at the next start, that the game was told an update is required), or that the search was refused on Wi-Fi, and the server's log must show no ticket from the Wii after that. |
| `python tools/sweep/run_sweep.py --wii-ip IP --rollback 0 --rounds 1 --menu-exit --capture`; `--menu-exit update --kernel test_latest_keep=1` | Wii | The Online Play menu's Exit (docs/HOW_IT_WORKS.md, "A way out"). The Wii's bot moves the cursor down to Exit, opens Slippi's "Are you sure?", closes it with B, opens it again and says yes: the Wii's log must say that the menu's Exit asked to leave, and the Wii must be back at the Homebrew Channel with nobody asking it from the PC. The recording (`capture.mkv`) shows the option's name, its line under the menu and the box. Ranked is shown (1.9.0 on): the list has six options. `update`: the same by the menu's Update, which shows when Slippi's server has named a newer version. With `--kernel test_control=0` the kernel is as a player's (it takes no exit request from the PC): the run that matters, since a test build's kernel also brings the console back in cases a player's would not. |
| `python tools/sweep/lobby.py --mode teams\|party [--wii-ip IP] [--rounds N] [--net D,J,L] [--no-mirror] [--wii-seat N] [--drop P,S] [--capture]` | PC, or Wii and PC | Slippi's four-player modes, played by bots with no Slippi server: three copies of Slippi Dolphin and the Wii (or, without `--wii-ip`, a fourth copy: what four PCs do), matched by `so_pc_lobby_mm.exe` (`tests/pc/pc_lobby_mm.c`; Teams by a shared lobby code, Party by a queue). Every player's replay of every game is compared with the first Dolphin's. `--net`: through `lobby_relay.py`, a delay, jitter and loss between every two players; the report then scores each Dolphin against each other player by Slippi's match quality rule and says how much later the first account's inputs left than each one's own. `--no-mirror`: without the Wii's replay stream, as a player's Wii is (the stream is a load of its own with four players: the Wii's own count of matching checksums then stands for its replay). `--wii-seat 1` makes the Wii the host. `--drop 4,15` closes a Dolphin copy 15 s into the first game: the others play on. `--lag N` (with the kernel's `test_multi_rollback`): the Wii rolls back against its three opponents, every input shown N frames late: what that costs. `--lockstep`: a build without the engine. `--boot-arg=--stall-all`: the stall profiler in every scene (from 90 retraces without a logic frame), with the interrupt masks. |
| `python tools/test_loader_slippwii.py --iso Melee.iso --zip dist/SlippWii-vX.Y.Z.zip` | PC | The loader's start-up on fake cards, and with it SlippWii's own changes to Slippi's menu files (`tools/menu_edits.py`): all there after the first start, nothing done at the second, and a place that does not hold Slippi's bytes left as it is. `python tools/menu_edits.py --check` says whether the loader's table is current. |

**Verify builds** (`--verify`, `RB_VERIFY`) check, on the Wii:

- **Captures:** every 8th, each copy against its page.
- **Loads:** every 4th, each restored page against its copy. A difference is `rb VERIFY`, which stops
  a sweep.
- **Every 16th load, all saved pages.** A page that differs without having been restored changed
  without a C bit. Each run of such pages is logged at once (`rb unmarked <first differing byte> |
  frame F now <word>`). The GPU's texture copies (shadows, the screen copy for refraction) show up
  here as expected; anything else is a bug.

**Crash reports** (`tools/ppc/crash_report.s`) send the exception, the faulting thread's 32 registers
and its stack to the log. In test builds the Wii then exits to the Homebrew Channel by itself.
The report first writes the caches' lines to memory, and the kernel then sets the crash against the
engine's copies (`post_mortem`, `post:` lines): for each cache line a register points into, in a
page the engine saves, the line as it is now, in the page's newest copy (what the last load put back,
if the page was on its list), in the older copies kept, in the ones a load has dropped since the last
capture (the frames rolled back), and in the base.

**The loader's settings for a run** (run_sweep.py): `--codes BITS` (Slippi Dolphin's optional codes:
1 L-cancel flash, 2 no screen shake, 4 center 2P HUD, 8 freeze FD), `--screen N` (3: widescreen) and
`--diag-log` (the log on the SD card), beside `--replays`.

**The log on the card, on a console.** The card is in the Wii, so the tests go by what the kernel says
of its writes in the PC's log ("on the card as /slippwii/logs/...", and with `--diag-log` each 5 s
line's count and times of the writes) and by reading a file back:

- `--kernel test_crash_frame=N`: at frame N the kernel does what it does with a crash report, the game
  going on: the crash file.
- `--kernel test_hang_frame=N`: the PowerPC hangs at frame N: "the game has hung" and the file after
  5 s (with `--diag-log`, "the game has stopped" after 1 s).
- `--kernel test_logfile_dump=1`: at the online CSS the newest file in the folder is read back and its
  first lines go to the PC's log (`card>` lines): what an earlier boot wrote is on the card.
- `python tools/menu_shot.py --wii-ip IP --rows 5 6 ...`: the loader's Slippi Settings page, from a
  capture card (the loader's launch argument `slippwii-menu-test=ROW`).

Seen 2026-11-10: a crash file 0.4 s after the report, a hang's file 5.4 s after the last poll, and
with the switch on 65 writes in three games, 21 ms each on average, the longest 101 ms (an SD card;
the file stays open between writes: opening it each time made them 88-120 ms).

**MEM2 as a console may find it.** The engine's tables are in MEM2, which a reboot does not clear.

- `--kernel test_scratch_junk=1` fills the engine's part of the scratch with junk at boot. With
  `--spike 150` (a rollback of 4-7 frames every 5 s) it is the test for a table trusted before it is
  set: an engine without 24f5ab6 crashes at the first spike's first load.

**Checks for a deep load** (run_sweep.py, each with `--no-delay-buttons`; test builds only):

- `--verify-deep`: each copy keeps a sum of its page as the CPU had it; after a load 4 or more
  captures deep, every page put back is summed again (`rb VD l`), and the base's copies once, when
  they are made (`rb VD b`). It answers "is a copy what its page was, and is the page now the copy".
- `--walk`: Melee's free lists (HSD's memory pieces and object pools, the scene's heap) are walked
  after each load, before each capture and at each frame's end; a pointer that is none or a list of
  the wrong length is `rb WALK`, with the page's copies (`rb WALP`).
- `--hwtest`: at each game's start, a few thousand writes each read back at once the ways the engine
  reads (the locked cache's DMA, a cache line's fill), with and without the SDK's bus sync, in MEM1
  and MEM2 (`rb HW`). 393,216 reads on the test Wii, none stale.

`--verify`'s and `--verify-deep`'s passes over every other page cannot see a page left out by a
stale mark: they skip marked pages too. The PC test and `test_scratch_junk` can.

## Measured

On a Wii with a LAN adapter, against Slippi Dolphin on the same LAN, release builds (no verify),
2 frames of injected lag: the opponent is always predicted, and a wrong guess (about one frame in
five) is a 2-frame rollback.

| | |
|---|---|
| A frame's work | about 8.5 ms on average, at most 17-21 ms |
| Capture | about 225 pages, about 2 ms |
| Load | about 250-290 pages, 3.1-4.1 ms |
| Frames within 16.7 ms | over 99% |
| Replays compared with Dolphin's | full games match frame for frame |

Verify builds check memory as they go, and take much longer: judge the speed only from release
builds. About 40% of a capture is the particle pool (`rb wrote`: a few hundred KB of the heap, where
depending on the stage): Melee's particle update (`hsd_8039CEAC`) moves every live particle each
frame, and live particles are scattered over the pool's pages. They are game state like any other
(the update draws from the game's random numbers), so they are saved as Slippi Dolphin saves them.

With deeper rollbacks the frames get longer: at 4 frames of injected lag, 95% of frames still fit in
16.7 ms (the longest 22 ms), and the Wii makes up each refresh a late frame missed.

### What the PC player feels

Slippi Dolphin's own log, release builds, four games each (sweeps of 2026-11-03), on a LAN with
the lag injected on the Wii's side:

| Injected | Replays | Dolphin halted in play | Its time sync in play |
|---|---|---|---|
| none | match | 0 | 0 |
| 2-frame rollbacks | match | 0 | 0 |
| 4-frame rollbacks | match | 0 (58 before missed refreshes were made up) | 0 |
| lag spikes (`--spike 300`) | match | about 5 frames a spike | 0 |

**Against a PC, through the same connection** (`tools/sweep/ab.py`; `--net D,J[,L]`: D ms each way,
up to J ms more and L% lost, a relay between the players; `--baseline` puts a second Slippi Dolphin in the
Wii's place), four games a run with the same inputs, on the final kernel (2026-11-04):

| Connection | Rollbacks a minute: PC | Wii | Frames rolled back a minute: PC | Wii | PC 2 ms further: rollbacks | frames |
|---|---|---|---|---|---|---|
| 28,5 | 34 | 215 | 34 | 215 | 172 | 172 |
| 30,5 | 172 | 337 | 172 | 337 | 443 | 443 |
| 33,5 | 578 | 514 | 578 | 514 | 629 | 629 |
| 45,5 | 661 | 580 | 694 | 754 | 615 | 947 |
| 60,8,1 | 640 | 611 | 1363 | 1314 | 609 | 1498 |

All replays matched. Dolphin did not halt at its rollback limit in play against either opponent, and its speed
stayed within 1%. Each run is short and 30 ms is a knife edge against the frame boundary: run to run, a
number there moves by about a quarter.

**Why the Wii's inputs arrive later.** Dolphin's time sync takes half the round trip as the way
here. The Wii's ack turnaround T is part of its round trip, so at rest the Wii's inputs reach Dolphin
**T/2 later than level**, whatever their send path. Dolphin's T is 0.04 ms, the Wii's 3.3 ms: a
receive through IOS, a `sendto` of 1.25 ms and, at times, the wait for a send already under way.
Raising the Wii's input delay does not move this (it goes by frame labels), and neither does sending
earlier.

The Wii's clock also runs slower than Dolphin's (about 70 parts per million here), and nothing pulls
it back until the Wii is 2 ms behind by its own reckoning (about 4 ms at the relay): it advances one
frame (fine sync), Dolphin speeds up by about 0.3% for some 10 s and they are level again. That is
once or twice a minute. Advancing sooner did not help the PC player (1 ms: 375 rollbacks a minute
over 4 games) and costs the Wii: while it is ahead it rolls back every frame, and misses refreshes.
At most 12 a game, as Dolphin warns its player of poor performance after 25 s spent over 10 ms behind.

**So the honest comparison.** The Wii adds about 3.6 ms to the round trip (its own reading of the ping, over
the relay's delay and jitter; Dolphin does not log its). On the same wire a PC player gets more rollbacks against
it just under a frame boundary (here 28-30 ms), where a PC is only now starting to roll back, and fewer above it;
frames rolled back are within about 10% from 33 ms up, either way. At the same ping, the last two columns, the
Wii comes out ahead in four rows of five and within run-to-run variance in the other (28,5).

- **A lag spike** above holds Dolphin's inputs back from the Wii alone. The Wii waits at its
  rollback limit, and Dolphin, which may not run more than 7 frames past the Wii's last input,
  waits a few frames too, as it would for a PC whose connection hiccupped.
- **At a game's start** Dolphin waits 10-20 frames a game, against 2-4 against a PC: at frame 42 and in the freeze
  before anyone can move (Loading, above). At 45 ms and over, about one game in four it also halts 1-2 frames at
  frame 120, by the time sync, just after the freeze.
- **After a KO** Dolphin's log fills with "Halting ... rollback limit" (about 95 lines) and at times "packet
  too small", as the Wii has stopped sending pads for a game that is over. Neither is a wait: the game
  runs on through GAME!, the frame in those lines rising 60 times a second. A true halt repeats its frame.

**The player's lag.** Melee reads the pad at the retrace (the polling drift fix's post-retrace callback), so a frame
has one refresh to reach the screen, and on a Wii a rollback's frame does not fit: a load of about 4 ms, then each
frame again. A third frame buffer gave every frame two refreshes, 33 ms from poll to screen, which nearly none needed.
Now the pad is read before the retrace, on a line interrupt of its own (`poll_early_on`, DI2 and DI3, with the SI's polls
moved to match), and a frame has one refresh and that much. Replay data and the `0xB0`'s answer no longer wait for the
kernel's main loop, which stays awake when a poll is due, and `input_wait` runs when no rollback is due.

- **`rollback_poll_early_us`, 5500 by default:** how early while there are rollbacks: a load must end before the retrace,
  or the frame the retrace puts up shows a refresh late with no sign of it in the record but `retraces by VI line`.
- **Without rollbacks** it stays at 2 ms, as on a regional connection with a low ping. The first load raises it, and 120
  frames without one bring it down by 1 ms.
- **Not further than that.** A fast frame drawn before the coming retrace would show a refresh sooner than a slow one
  beside it: up to 12 ms early, hundreds of frames a game shown twice, then a jump.

Bot games, `--no-mirror`, 2 games each, frames shown twice in play:

| Connection | Stage | Poll to screen | Shown twice | The PC player's rollbacks a minute |
|---|---|---|---|---|
| 15,3 | any | 18.7 ms | 0, 0 | 0 |
| 30,5 | any | 22.2 ms | 7, 0 | 243 |
| 30,5 | Pokémon Stadium | 22.2 ms | 2, 6 | 307 |
| 45,5 | any | 22.2 ms | 38, 34 | 587 |

What is left is at a high ping, where a rollback's frames still pass 22 ms: their load and captures are what to make
faster. With 2 frames of input delay the player's lag is 52-56 ms from pad to screen, against 50 with delay based netcode.

**The PC must keep up too.** A sweep's Dolphin starved for CPU runs slower than 60 frames a
second, and the Wii then waits for its inputs at the 7-frame limit: that looks like a slow Wii.
The sweep runs Dolphin at high priority and gives the PC's CPU load in its report.

Without injected lag, rollbacks happen only when an input is actually late, a few per second at
most on a regional connection.

**Without the replay stream, as a player's Wii** (`ab.py --no-mirror`, 3 games a connection, 2026-11-05). The PC player against a PC / against the Wii. Replays are not compared here; checksums are, and none differed. No halts in play on either side.

| Connection | Rollbacks a minute | Frames a rollback | Frames waited while frozen | Opponent's input later by |
|---|---|---|---|---|
| 15,3 | 0 / 0 | - | 1 / 31 | -0.2 / 2.8 ms |
| 30,5 | 257 / 204 | 1.00 / 1.00 | 2 / 30 | -0.2 / -0.6 ms |
| 45,5 | 664 / 652 | 1.12 / 1.91 | 2 / 31 | -0.2 / 4.5 ms |
| 60,8,1 | 644 / 653 | 2.17 / 2.94 | 8 / 32 | -0.6 / 7.5 ms |

## Known issues

- **Fixed (a56facd, 1.5.1): in 480p a game ran at half speed and the picture blacked out.** Every
  rollback build up to 1.5.0 had it, for a player with a component cable (or the loader's *Force
  Progressive*); nobody here had ever run 480p. The engine reads the pad on a line interrupt before
  each retrace, and took 480p for one field a line count (1-525) with one read. VI counts a frame of
  two fields in 480p as in 480i: 1-1050, retraces at 526 and 1. One read a frame was a frame every
  other refresh: polls 33 ms apart, `per=31180` in `PERF rb`, a game of 980 frames in 20 s. So far
  behind, the kernel asked for frames ending early all game, and in 480p the engine shortened both
  fields: a 524-line picture at nearly every refresh (`ndg 3880` a game), which a digital display may
  blank on. The player's log (the **Diagnostic Log** switch) and a run here with the same settings
  gave the same slow frames, number for number (`132:31 133:33 135:33 ...`). Now both fields' lines
  are set (`poll_line_pair`), and in 480p no field is ever shortened: the Wii stays level by the
  pad's earlier read and the kernel's time sync. **480p cannot be seen here** (the capture card is
  composite): `run_sweep.py --force-480p` runs Melee in 480p timing with no picture, and the Wii's
  log and the frame-for-frame comparison with Dolphin are the test. What a 480p display shows is
  known only from players.
- **Fixed (24f5ab6): the crash after a lag spike's deepest rollback, and games desynced at frame 87.**
  A load keeps a bit a page (`T_MARK`) for the pages on its list, so that a page of a later capture is
  listed once, and clears the bits it set. Nothing cleared the table before a game: it was whatever
  MEM2 held from the session before, a power cut or another app. A page whose bit was found set was
  never taken from a later capture, so a rollback of two frames or more left it as the frames rolled
  back had made it. A page written every frame is on each load's list by its C bit and cleared its
  own mark at the first load; a page written rarely kept the mark for as long as the console stayed
  on. So it came and went by boots, not by builds: a hand test's crash and 2 sweeps of 8 one
  afternoon (2026-11-10), then every game for 36 minutes that evening, whatever the kernel, the build
  or `rollback_direct`, then none. Those games' first rollback went back over the countdown's end
  (frame 84), where the "READY" HUD's entry in a static table is cleared and the fighters' inputs are
  unlocked: the fighters came back locked and the entry did not, nothing unlocked them again (the
  Wii's own checksum stood still from frame 87), and three of the games then ran a freed object's
  process. Shown three ways: the PC test with junk in the tables leaves 5733 bytes wrong at its first
  load two frames back, and passes with the change; on the Wii with `test_scratch_junk`, the engine
  before the change crashed at its first game's first deep load and the engine after it played 3
  games of 3 in sync; and with only that one page's mark set at boot (`test_mark_page=1017`), the
  engine before the change desynced 3 games of 3 at frame 87, with the very checksums of that
  evening's games, and the engine after it played 3 of 3 in sync. The mark was still in memory at the
  next boot (the kernel's log says what each boot finds).
  Every build with the engine before this has it (1.4.0-beta.1 and beta.2); 1.3.1 has no engine.
- **Fixed: crashes creating objects** (`HSD_ObjAlloc`, `hsdNew`) **and desyncs at the first playable
  frame.** They came from savestate copies corrupted by the DMA wait above. Logging each mismatch's
  word in the copy as well as in memory showed it: memory right, copies wrong. Since the fix, sweeps
  of 2-frame rollbacks match Dolphin's replays in every game, verify builds included.
- **Most likely the same: a "GO" left on screen, and a desync at the first playable frame.** Both came
  in one run where a starved Dolphin kept the Wii at the rollback limit for most of each game, and not
  again with Dolphin at full speed. A stale mark on the HUD table's page does exactly this (above), and
  a starved Dolphin is not needed for it; that run's marks were not logged, so it cannot be shown.
- **Going back to the Homebrew Channel** through Nintendont's reload stub hangs after IOS is
  reloaded. The test exit works around it: when the PowerPC has not reloaded IOS, the kernel
  launches the Homebrew Channel itself (`so_launch_title`).
- **Open: Dolphin's time sync advances 2 frames near frame 300,** about one game in five against the Wii, never
  against a PC (4 games of 20). It reads about -27 ms there: the Wii has moved two frames ahead, soon after its first
  fine sync, though some of these games logged only one fine sync and no missed refresh. Not yet explained.
- **Open: the PC player's rollbacks are deeper at a high ping** (45,5: 1.91 frames against a PC's 1.12; 60,8,1:
  2.94 against 2.17), at about the same rate. The Wii cannot change its speed as Dolphin does, Dolphin only
  slows for an opponent over 8 ms behind, so a Wii drifts to 4-8 ms behind. A lower fine sync threshold would close
  that at the price of a skipped frame on the Wii about every 30 s.
- **Open: the PC player waits about 31 frames at each game's start,** against 2 with a PC, while the Wii
  loads. `test_frozen_pads` removes the wait at the price of the Wii fast-forwarding its first frames.
- **Open, and likely the same: rare crashes while drawing at a high ping.** `HSD_TExp*` once at 60,8,1,
  not seen since on this branch. `HSD_DObjDisp` on a dangling DObj of an item once, right after a
  load, on `rollback-async-exi` only so far. An object's page left out of a deep load is what a stale
  mark does (above); neither run's marks were logged. If one recurs on an engine with 24f5ab6, the
  crash report's `post:` lines say which copy the object's page is.

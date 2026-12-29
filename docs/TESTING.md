# Testing a change

Every change is compared with `main`: the same Wii, the same simulated connection, the same seeds.
Absolute numbers differ between setups; the difference to `main` on one setup is what counts. The
maintainer's own changes go through the same runs.

The Wii runs need hardware and an afternoon of setup. If that is out of reach, send your change
with the PC tests and say what you couldn't run. The maintainer can run the rest on the reference
Wii.

## What a change needs

| The change touches | Needed |
|---|---|
| Anything | It builds; the PC tests pass; no desync |
| Netcode, timing, the kernel's game loop, the rollback engine | The **A/B on a Wii** |
| Frame timing, the pad read, video, the delay | The **input delay check** as well |
| Boot, exit, hangs, the drive, the SD card | One run **as a release has it** |
| Teams or Party | Two or more lobbies (below) |
| The loader's menus, docs, tools | Whatever covers it; a picture of the menu if it changed (`tools/menu_shot.py`) |

## What counts as better

**Must not get worse:**
- The input delay at 1 delay frame: the same as `main`.
- Desyncs: none.
- Slow frames on the Wii (a frame shown twice, or late): no more than `main`.

**Better** is any of: fewer or shallower rollbacks for the PC player, fewer halts, fewer slow
frames on the Wii, fewer frames waited. When a change helps one and costs another, show both: that
is a judgment to make together.

**Mind the noise.** On the reference setup, four runs of one build gave 1525 to 1749 rollbacks a
minute at 30 ms one way. At 45 ms they gave 1808 to 1851, and runs had 8 to 22 slow frames each. A
difference inside that spread needs more runs before it means anything.

## On a PC

```sh
cd Nintendont/kernel/slippi_online && sh tests/run_tests.sh      # the kernel's logic (a host C compiler)
python tools/rollback/test/run.py 200 3                          # the rollback engine, simulated (pip install ziglang)
```

Without gcc: `pip install ziglang` and `CC="python -m ziglang cc"`. More tests, and what each
needs, are in [BUILDING.md](BUILDING.md).

## Setting up the Wii harness

A real Wii plays Slippi Dolphin on your PC, bots on both sides, through a relay that adds a
connection's delay and jitter. Nothing reaches Slippi's servers: the harness runs its own
matchmaking server with dummy accounts, on a copy of Slippi Dolphin that can't reach the real
ones.

**So far the harness has only run on the maintainer's PC.** This is what it is known to need.
Expect to find something that isn't on the list, and please fix the list or the tool when you do.

1. Windows with Git Bash and Python 3.14, the toolchain and a full build ([BUILDING.md](BUILDING.md)),
   including the two checkouts of Slippi's code that the boot codes are built from.
2. A Wii on the same LAN by cable, with the Homebrew Channel, and an SD card with SlippWii
   installed and a game started from its menu once.
3. Where things are:
   ```sh
   export SLIPPWII_WII_IP=192.168.1.50          # your Wii
   export SLIPPWII_ISO="D:/games/Melee.iso"     # your NTSC 1.02 disc image, for Slippi Dolphin
   ```
4. The loader's settings, saved from the card (with the card in the PC, here as `E:`):
   `python tools/wii_boot.py --save-cfg E:`
5. A dummy account on the card, `slippwii/test-user.json`:
   `python tools/online_selftest.py setup --sd E:` writes it. It also writes a `slippwii/config.ini`
   for another test and keeps yours as a `.bak`: delete the new one or put yours back, or a normal
   SlippWii on that card will look for your PC instead of Slippi.
6. Slippi Dolphin 3.7.0 (Slippi's `FM-Slippi-3.7.0-Win.zip`) unpacked into
   `build/next/dolphin-3.7.0`.
7. The test matchmaking server:
   ```sh
   python tools/build_bearssl.py --host --cc "$CC"
   sh Nintendont/kernel/slippi_online/tests/pc/build.sh
   ```
   (`CC="python -m ziglang cc -target x86_64-windows-gnu"` if you have no MinGW gcc.)
8. Slippi's game files in a test folder on the card, over the network, once:
   `python tools/sweep/push_next_files.py --wii-ip $SLIPPWII_WII_IP --iso "$SLIPPWII_ISO"`
   (a leftover from following Slippi 3.7.0; it could be made unnecessary).
9. Windows Firewall will ask about Python and the test server: allow them on private networks.

## The A/B on a Wii

With the Wii on the Homebrew Channel, on `main` and then on your branch:

```sh
export SLIPPWII_RELAY_ARGS="--suggest B"
for seed in 1 2; do for net in 30,5 45,5; do
  python tools/sweep/run_sweep.py --rounds 4 --net $net --seed $seed \
      --rollback 0 --no-mirror --no-profiler --timeout-min 15
done; done
```

That is 4 runs of 4 games, about 25 minutes, for each of the two. `30,5` is 30 ms one way with up
to 5 ms of jitter, about 70 ms of ping as the Wii measures it; `45,5` is about 100 ms. The relay
option plays the PC player's input suggestions to the Wii, as a PC with a GameCube adapter sends
them since Slippi 3.7.0; the bots don't send any by themselves. If the two results are close, run
`main` once more at the end: the room changes too (the network, the PC's load). If the Diagnostic
Log could matter to your change, repeat with `--diag-log`.

Then:

```sh
python tools/sweep/score.py --base MAIN_RUN... --change YOUR_RUN...
```

It prints each run (the folders under `build/sweep/runs`) and then the table for the pull request.
Where the numbers come from:

| Number | From |
|---|---|
| Wii: slow frames | The kernel's `game pacing: N polls over 20 ms apart`, each game: a frame shown twice, or one that came late |
| Wii: of those in play | From the kernel's `game slow polls (frame:ms)` list (up to 12 a game): the ones from frame 84, where players can move. Before that is the countdown |
| Wii: frames waited | `game over: ... waited N frames`: the Wii waiting for its opponent's inputs |
| Desyncs | The kernel's `game checksums: ... N differ`: the Wii's game against its opponent's, frame by frame |
| PC: rollbacks a minute, depth | Slippi Dolphin's own replays (`slp_rollbacks.py`) |
| PC: halts | Slippi Dolphin's log: halts at the rollback limit in play |
| PC: unhealthy intervals | Slippi's own match quality rule, as the PC scores the game (`match_quality.py`) |

## The input delay check

The latency probe times each press inside the console, from the game's read of the controller to
the refresh that shows it:

```sh
python tools/sweep/run_sweep.py --latency --rollback 0 --net 15,3 --kernel delay=1 \
    --no-delay-buttons --no-mirror --rounds 4
python tools/latency/analyze.py build/sweep/runs/RUN
```

In its row "online game, delay 1", against the same run on `main`:

- **Reading -> retrace, the median: the same.** On the reference Wii it is 40.3 to 40.4 ms: two
  refreshes of 16.68 ms and the read's lead of 7 ms.
- **Its 90% figure: no higher.** A read more than 7.8 ms before the refresh plays the controller's
  answer before the one a console plays, which is 8.3 ms more delay while this number moves by a
  fraction of a millisecond. That was the lag that came and went before 1.8.0.
- **"refreshes from the reading to the picture": the same split**, and **`controller polls sr=`
  unchanged**: that is the console's own polling, which the part before the read depends on.
- **0 frames shown twice, 0 jumps.**

Run it with `--kernel delay=2` as well if your change touches the delay. The background is in
[INPUT_DELAY.md](INPUT_DELAY.md) and [tools/latency/README.md](../tools/latency/README.md). The
probe starts at the game's read; what comes before it follows from the console's polling. The
last word on input delay is a measurement from outside the console, as the independent tester's
was.

## Every press, and the controller's own answers

The check above gives a median. Three more tools look at each press and each poll:

```sh
python tools/latency/spread.py build/sweep/runs/RUN ...     # every press of latency runs
python tools/sweep/pad_record.py build/sweep/runs/RUN ...   # every poll of a pad record run
python tools/triage.py build/sweep/runs/RUN/wii.log         # how each game played, a line a game
```

- **`spread.py`** counts a latency run's presses by refreshes, gives the least and the most, and
  lists each press that took another number of refreshes with its game and about which frame. Its
  exit code is 1 when an online game's presses were not all alike.
- **The pad record** (`--kernel test_pad_record=1`): for every poll the kernel says whether the
  game's pad is the controller's answer at the game's read (what a console plays), the answer
  before it (8.3 ms older), or neither. It needs a controller's own inputs in the game:
  `--hands-off` (the bot plays the menus and quits the game, the controller in the Wii's port plays)
  or `--human`. With the bot's inputs every poll is "neither".
- **The test controller** (`tools/latency/tadpole`) presses by itself and sends the press's age.
  Any `--latency` run follows its presses, and `analyze.py` and `spread.py` give them rows of
  their own, measured from the press itself. With `--hands-off` the game plays its answers and
  nothing else, so the pad record covers them too. The bot's own latency runs want the port empty:
  with a controller in it some of the bot's presses read a refresh sooner than they took
  ([FINDINGS.md](FINDINGS.md), 2026-12-01).
- **`triage.py`** reads any log, a player's or a run's: the delay, the ping, the game's speed,
  frames waited, late polls, rollbacks, the timing step.
- **Presses on the clock** (`--latency --clock-presses`): the bot's own presses follow the game's
  frames, so it never presses while the game is held up, and the probe starts at the game's read:
  neither sees a press a stall delays or loses ("jump wouldn't register, then all the inputs at
  once"). With this option the Wii's bot presses d-pad left on the time base, as a person does:
  held 20 to 100 ms (over the 16.7 ms between two fresh controller answers), each 2.5 to 3.3 s
  after the last (the probe is blind for about 2.2 s after a press the game never plays), each
  read carrying the press's age and number in the analog values as the test controller's do. In a
  game its other inputs are the sticks' alone. `analyze.py` then counts, per row, presses never
  read (a number missing between two reports), presses read and never played (the probe's
  timeouts), first reads over 1.25 refreshes after the press, and presses shown a refresh or more
  later than the median; and it checks each age against the gap before its first read (an age over
  it is the instrument's error: the run's figures are not used). With `--menu-latency SECONDS` the
  same presses on the main menu give SlippWii's offline figures (2026-12-09, eight boots on the four
  Wiis: none lost or late, the first read at most 16.7 ms after the press; press to retrace 24-26 ms
  in five boots and 42-43 ms in three: the menu takes the press either just before or just after the
  game's copy, a race at the retrace that each boot keeps; [FINDINGS.md](FINDINGS.md)). Where the
  run has Dolphin's replays, `analyze.py` also counts the presses each game played from them (the
  Wii player's d-pad and L value, frame by frame): a second instrument, from the game's own record,
  for the probe's "read and never played". The PC test is `tools/sweep/test_clock_press.py`. It runs
  on any Wii (a lane needs `--net`, which a menu run ignores).

None of these sees frames shown twice in a release build (only the marker build and the probe count
them), the sound, or anything on a console without SlippWii.

## As a release has it

Test builds carry safety nets that a player's build doesn't: they bring the Wii back to the
Homebrew Channel after a hang, for one. For anything about boot, exit or hangs, run once with the
kernel as a release has it:

```sh
python tools/sweep/run_sweep.py --rounds 3 --net 30,5 --rollback 0 --no-mirror --no-profiler \
    --kernel test_control=0
```

The Wii doesn't come back by itself from this run, hung or not: the PC can't ask a release's
kernel to exit, so after its games the console sits at the character select and needs its power
button. Put it last in a batch. It also plays at the delay the card's `delay.txt` holds (what was
last chosen on the console), not the harness's 2 delay frames: look for `delay` in `wii.log`. `--usb`, `--cheats` and
`--diag-log` set those switches for the run.

## The kernel's hardware self-test

`selftest=1` in `config.ini` (a Direct search, then a synthetic lockstep match against the PC's
fake peer: `tools/online_selftest.py setup` and `run`) is in a diagnostic build only, to keep its
code and data out of a player's kernel. A release kernel ignores the line and says so in its log
(`client: selftest=1 ignored`). Build the diagnostic one with:

```sh
SO_SELFTEST=1 sh tools/build.sh      # make SO_SELFTEST=1 in Nintendont/: the kernel with so_selftest.c
```

It is never a release, and nothing else changes in it. The PC test programs
(`tests/pc/build.sh`) always have the self-test.

## Teams and Party

```sh
python tools/sweep/lobby.py --mode teams --wii-ip $SLIPPWII_WII_IP --rounds 3 --net 30 --no-mirror
python tools/sweep/lobby.py --mode teams --wii-ip $SLIPPWII_WII_IP --rounds 3 --teams 0,0,1,1 --wii-seat 3
```

Three Slippi Dolphins and the Wii. The report compares every replay with Dolphin 2's. In the
Wii's log, `game over: ... waited N frames` is how often the Wii waited for inputs, and `exi: the
game: ... delay N` is the delay it played at. `--human` lets a person play the Wii.

## Several Wiis at once

With more than one test Wii, each plays from its own checkout of the repository: a lane. Set
`SLIPPWII_LANE` (1 to 4) for every harness tool, and give each lane its own checkout (a `git worktree`
works; its toolchain and `slippi-ssbm-asm*` can be links to the first checkout's). Lane 1, or the variable
unset, is the harness as it always was. `tools/sweep/lane.py` has the rest:

- **Ports.** Lane N adds 1000 (N-1) to the matchmaking ports (43113 and up) and 10 (N-1) to the others:
  the Wii's log (51450), the PC side (51500), the stand-in (51600), Slippi 3.7.0's matchmaking (8080, 8443).
  The relay listens on 127.0.0.2 for lane 1 and on 127.1.N.2 for lane N. Each lane's test build is told its
  ports, so two Wiis never answer each other's runs.
- **Processes.** A lane's clean-up and `stop.py` touch only that lane's: the helpers started from its
  checkout, the matchmaking servers on its ports, the Dolphin copy in its own `build/sweep`. A process is
  the lane's when it runs a program from its checkout's `tools/` (not merely when the checkout's path is in
  its command line: `SLIPPWII_RUNS` puts other lanes' run folders under one checkout), so start
  `run_sweep.py` by its full path.
- **STUN** is stateless, so the lanes share one responder: with `SLIPPWII_SHARED_STUN=1` a run starts none
  of its own and leaves the shared one alone (`tools/sweep/stun_fake.py 3478 3479 19302`, kept running).
- **Results.** `SLIPPWII_RUNS` puts every lane's runs in one folder; a lane's run names end in `-LN`
  (`SLIPPWII_RUN_NAME` sets a name).
- **What lanes 2 to 4 can't do:** plain-LAN runs (their Dolphin copies have no firewall rule, so they play
  through the relay on loopback only: `--net`), Slippi 3.6.4 checkouts (its Dolphin queues on a fixed port),
  `--capture` and the test controller (`--latency --human`: the card and the controller are on one Wii), and
  lobby runs. The probe with the bot's presses is software and runs on any lane.

Builds are the same from every checkout: the same commit in two checkouts gives the same build apart from
its time and the run's test TLS root (2026-12-09).

**Wiis differ, and runs differ more.** The same cell (one build, seed 58, 38 ms each way, 6 games) on four Wiis
one after another (2026-12-08, the order 1 2 3 4 4 3 2 1) put the PC player's rollbacks a minute at 1996-1998 on
the first Wii and 2035-2053 on the fourth, which looked like a fixed offset per Wii. The next day the order changed
(the fourth Wii among the lowest), and one Wii's runs of the cell spread up to 46 a minute (2.3%) in the PC's rollbacks
and 55 in the Wii's. The fourth Wii's SD card makes Dolphin wait 3 to 4 times longer for its loading, every day. So a
comparison runs every arm in the same window, and either the arms play on the same Wii (one seed's arms back to
back, alternating which goes first) or each arm meets each Wii alike (one seed's arms at the same time on
different Wiis, turned over the seeds). Never compare a run with one from another Wii, another day, or a
calibration table.

**Four at once measures the same as one alone** (2026-12-09, the same cell, each Wii 3 runs with all four playing
and 1 run alone, the same day): the PC's rollbacks a minute 7 higher loaded on average over the Wiis (the largest
on one Wii 26), the Wii's 3 higher (16); no frame shown again or skipped in play in 72 games loaded, no Dolphin
halt in play, its speed never under 99.5%; the one-frame waits for inputs as often alone (2 runs of 12, 8 of
them the day before) as loaded. The frames shown again or skipped in the first 300 frames (the countdown included) came out 2.3 a run
higher loaded (3 Wiis of 4), not resolved: keep a start-of-play comparison's arms under the same load.

## Pitfalls

- **One harness run at a time in a checkout** (more Wiis: "Several Wiis at once"), and don't edit the
  tree while one runs. A test build swaps
  `g_online_boot.bin` and `so_test_config.inc` in the tree and puts them back at its end. If a run
  is killed: `python tools/sweep/stop.py --wii-ip $SLIPPWII_WII_IP`, then
  `git checkout Nintendont/kernel/gecko/g_online_boot.bin Nintendont/kernel/slippi_online/so_test_config.inc`.
- **`--no-profiler` for anything about smoothness.** The stall profiler's own reports delay frames,
  and its `SHOWN` counters are fooled by rollback, which rewinds the counter they read.
- **Bots change their inputs far more often than people.** Rollback numbers are the hard case.
  The harness also changes characters every game, which is harder on the first seconds of each
  game than a real set.
- **A Wii that stops answering on the network mid-run** has usually lost a cable or its adapter.
  Check that before the code.
- **A capture card** is only needed for `--capture` and `tools/menu_shot.py`.
  With one, the picture itself can be read: `--boot-arg=--rollback-marker --capture` draws each
  frame's number on it (in the engine a player has: 350 bytes more; beside the bot it fits only with
  `--boot-arg=--no-crash-report`) and
  `python tools/sweep/decode_marker.py RUN` counts the steps that are off the rhythm
  (`off_rhythm_steps`: a frame shown twice, or one left out). This is what a player sees. The
  kernel's slow polls are not: in 16 games on 2026-11-22 it counted 19 where the picture had 9 odd
  steps, and in another run none where the picture had 4. A slow poll of 20 to 25 ms mostly shows
  nothing, and a frame can come up late with every poll on time. (The old `--trace` build, which
  the decoder's other numbers come from, no longer fits the codes' region.)
  - **Which card:** `tools/sweep/capture_card.py` knows two, takes the one plugged in
    (`--capture-card` to name it), and writes `capture.json` beside the video. An I-O DATA
    GV-USB2 (720x480 at 59.94 pictures a second) sees every field: each picture brings one new
    field, and the decoder reads the marker from it, so it counts every frame shown twice or never
    shown. On a run at 83 ms (2026-12-13) its count matched the Wii's own (`rb sh`, `rb ev`) game
    by game and event by event. A 25-a-second card ("AV TO USB2.0", MJPEG) sees one field in two
    refreshes, a sample. The capture is kept lossless (x264 at qp 0, about 0.75 GB a minute of
    play); delete it once decoded.

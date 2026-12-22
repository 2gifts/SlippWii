# Offline timing: is offline play a console's?

Times button presses in Melee's offline modes (the main menu, VS, Training) with SlippWii's offline
codes and with Slippi Nintendont's, in Dolphin. No Wii and no Slippi account needed. Written because
the offline figure in docs/ROLLBACK.md ("Offline", 33.4 ms) was measured on the main menu only, and a
match can differ from it.

    python3 tools/offline_timing/run.py --iso MELEE.iso --dolphin /Applications/Dolphin.app

It needs a plain .iso of NTSC 1.02 (only read: each run patches a copy of its own), Dolphin, Python and
Docker (for devkitPPC, `build.py`). Tried on macOS with Dolphin 2609b. Results and each press's
figures go to `build/offline_timing/runs/LABEL/`. No other files of the project are touched.

## What is measured

`tools/latency_probe`, unchanged, as in the Wii's runs: from the game's read of the controller to the
refresh that shows the first frame with the press. 1 refresh is 16.7 ms, 2 are 33.4. The bot (`bot.c`)
starts real matches with changing fighters and stages, presses A, B, X or Y about once a second, and
starts the next match.

| Variant | Codes |
|---|---|
| `nintendont-pdf` | Slippi Nintendont's *Lag Reduction: PDF* (`g_lag_pd.bin`): the reference |
| `slippwii` | A SlippWii boot offline: Slippi's "Polling Drift Fix + VB", and `xfb_wait` and `offline_poll` from the committed `g_online_boot.bin` |
| `slippwii-1.8.4` | The same without `offline_poll` |
| `slippwii-1.3.1` | Without `xfb_wait` too |
| `stock` | Melee's own |

`--modes online-css` is mode 8, Slippi's online one, which in plain Melee is a debug character select: with
`offline_poll` its timing must be `slippwii-1.8.4`'s, as online play needs the read at every retrace.

Only the codes that set the timing are in, not the rest of SlippWii's or Slippi's.

## What Dolphin can and can't tell

It runs the game's real code, so it shows what the codes *can* do and why. It isn't a Wii: memory,
GPU and loading times differ, so how *often* something happens here isn't how often it happens on a
console. `--clock 1.5` (the default) is a Wii's CPU speed; `--busy-us` adds work to every frame,
`--stall-every` and `--stall-us` a hitch now and then. The last word is a console's.

## Filming a console

A refresh is 4 pictures of a 240 fps film. Use one Wii, one CRT and one controller for all of it, with
the screen and the button in the picture.

1. **Slippi Nintendont**, Lag Reduction: PDF. The reference.
2. **SlippWii, offline**, started with an account on the card, so that online play is on. (Without one
   the loader's own Lag Reduction setting is used, and it's a different test.)
3. If you can, **SlippWii online at 1 delay frame**, on a low ping.

For each: the same fighter on Final Destination, standing still, pressing X to jump. **5 matches or
more, 10 presses in each**, and a note of which match each clip is from: a match keeps its timing, so
many presses in one match are one result, not many. Count the pictures from the button going down to the
first one where the fighter moves, and take each match's average (a single press moves by up to 4
pictures, with where in the refresh it lands). The count includes the jump's own first frames, the same in
every setup: only the differences mean something.
